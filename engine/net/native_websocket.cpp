#include "engine/net/native_websocket.h"

#include <curl/curl.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "engine/core/log.h"
#include "engine/core/secure_random.h"
#include "engine/net/websocket_handshake.h"

namespace eng {
namespace {

// Match WebSocketHost's limits. A slow reader cannot back up input forever.
constexpr std::size_t kFrameBytes = 64 * 1024;
constexpr std::size_t kMessageBytes = 4 * kFrameBytes;
constexpr std::size_t kQueueBytes = 4 * kMessageBytes;

struct CurlRuntime {
    const bool ready = curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
    ~CurlRuntime() {
        if (ready)
            curl_global_cleanup();
    }
};

// libcurl 8.24 upgrades on a 101 without checking Sec-WebSocket-Accept.
// Supply our own OS-generated key and validate the reply before allowing
// the game to send ClientHello, which can contain a profile credential.
struct Upgrade {
    std::string expected;
    bool upgrade = false;
    bool connection = false;
    bool accepted = false;
    bool invalid = false;

    bool valid() const { return upgrade && connection && accepted && !invalid; }

    static bool equal(std::string_view a, std::string_view b) {
        return a.size() == b.size() && curl_strnequal(a.data(), b.data(), a.size()) != 0;
    }

    static std::string_view trim(std::string_view text) {
        const auto begin = text.find_first_not_of(" \t\r\n");
        return begin == text.npos
                   ? std::string_view{}
                   : text.substr(begin, text.find_last_not_of(" \t\r\n") - begin + 1);
    }

    static std::size_t header(char* data, std::size_t size, std::size_t count, void* user) {
        auto& self = *static_cast<Upgrade*>(user);
        const std::string_view line(data, size * count);
        const auto colon = line.find(':');
        if (line.starts_with("HTTP/")) {
            self.upgrade = self.connection = self.accepted = self.invalid = false;
        } else if (colon != line.npos) {
            const auto key = line.substr(0, colon);
            auto value = trim(line.substr(colon + 1));
            if (equal(key, "Sec-WebSocket-Accept")) {
                if (self.accepted || value != self.expected)
                    self.invalid = true;
                self.accepted = true;
            } else if (equal(key, "Upgrade")) {
                self.upgrade = equal(value, "websocket");
            } else if (equal(key, "Connection")) {
                while (!value.empty()) {
                    const auto comma = value.find(',');
                    if (equal(trim(value.substr(0, comma)), "upgrade"))
                        self.connection = true;
                    if (comma == value.npos)
                        break;
                    value.remove_prefix(comma + 1);
                }
            } else if (equal(key, "Sec-WebSocket-Protocol") ||
                       equal(key, "Sec-WebSocket-Extensions")) {
                self.invalid = true;
            }
        }
        return size * count;
    }
};

// The multi interface advances DNS, TCP, TLS and the upgrade in poll().
// After the upgrade the easy handle stays attached for connect-only I/O.
// No worker callbacks can outlive the game session.
class NativeWebSocket final : public IClientTransport {
public:
    bool start(const std::string& url, const char* trust_file) {
        if (!easy_ || !multi_)
            return false;
        std::array<std::uint8_t, 16> nonce{};
        if (!secure_random(nonce))
            return false;
        const auto key = websocket_base64(nonce);
        reply_.expected = websocket_accept(key);
        headers_.reset(curl_slist_append(nullptr, ("Sec-WebSocket-Key: " + key).c_str()));
        if (!headers_)
            return false;
        auto set = [&](CURLoption option, auto value) {
            return curl_easy_setopt(easy_.get(), option, value) == CURLE_OK;
        };
        if (!set(CURLOPT_URL, url.c_str()) || !set(CURLOPT_PROTOCOLS_STR, "ws,wss") ||
            !set(CURLOPT_DISALLOW_USERNAME_IN_URL, 1L) || !set(CURLOPT_FOLLOWLOCATION, 0L) ||
            !set(CURLOPT_NOSIGNAL, 1L) || !set(CURLOPT_TIMEOUT_MS, 12000L) ||
            !set(CURLOPT_SSL_VERIFYPEER, 1L) || !set(CURLOPT_SSL_VERIFYHOST, 2L) ||
            !set(CURLOPT_HTTPHEADER, headers_.get()) ||
            !set(CURLOPT_HEADERFUNCTION, &Upgrade::header) || !set(CURLOPT_HEADERDATA, &reply_) ||
            !set(CURLOPT_CONNECT_ONLY, 2L))
            return false;
        if (trust_file && !set(CURLOPT_CAINFO, trust_file))
            return false;
        attached_ = curl_multi_add_handle(multi_.get(), easy_.get()) == CURLM_OK;
        return attached_;
    }

    ~NativeWebSocket() override { disconnect(); }

    void poll(std::vector<NetEvent>& out) override {
        using enum NetEvent::Type;
        if (attached_ && !open_)
            advance(out);
        if (open_) {
            flush();
            // Bound work per frame even on a saturated connection.
            for (int i = 0; i < 128 && open_; ++i)
                if (!receive(out))
                    break;
        }
        if (!attached_ && !reported_) {
            out.push_back({Disconnected, 0, NetChannel::Reliable, {}});
            reported_ = true;
        }
    }

    void send(std::span<const std::uint8_t> data, NetChannel, bool) override {
        if (!open_ || data.empty())
            return;
        if (data.size() > kFrameBytes || pending_.size() >= 512 ||
            data.size() > kQueueBytes - queued_) {
            disconnect();
            return;
        }
        queued_ += data.size();
        pending_.emplace_back(data.begin(), data.end());
        flush();
    }

    void disconnect() override {
        if (!attached_)
            return;
        curl_multi_remove_handle(multi_.get(), easy_.get());
        attached_ = open_ = false;
        easy_.reset();
        multi_.reset();
        pending_.clear();
    }

    std::uint32_t rtt_ms() const override { return 0; }
    const NetStats& stats() const override { return stats_; }

private:
    void advance(std::vector<NetEvent>& out) {
        int running = 0;
        if (curl_multi_perform(multi_.get(), &running) != CURLM_OK) {
            disconnect();
            return;
        }
        int left = 0;
        const auto* done = curl_multi_info_read(multi_.get(), &left);
        if (!done)
            return;
        long code = 0;
        if (done->msg != CURLMSG_DONE || done->data.result != CURLE_OK ||
            curl_easy_getinfo(easy_.get(), CURLINFO_RESPONSE_CODE, &code) != CURLE_OK ||
            code != 101 || !reply_.valid()) {
            log::warn("WebSocket upgrade failed (HTTP {}, {})", code,
                      curl_easy_strerror(done->data.result));
            disconnect();
            return;
        }
        open_ = true;
        out.push_back({NetEvent::Type::Connected, 0, NetChannel::Reliable, {}});
    }

    void flush() {
        while (!pending_.empty()) {
            const auto& packet = pending_.front();
            const auto remaining = packet.size() - offset_;
            std::size_t sent = 0;
            const auto result = curl_ws_send(easy_.get(), packet.data() + offset_, remaining, &sent,
                                             0, CURLWS_BINARY);
            if (result == CURLE_AGAIN)
                return;
            if (result != CURLE_OK || sent == 0 || sent > remaining) {
                disconnect();
                return;
            }
            offset_ += sent;
            if (offset_ < packet.size())
                return;
            stats_.bytes_sent += packet.size();
            ++stats_.packets_sent;
            queued_ -= packet.size();
            pending_.pop_front();
            offset_ = 0;
        }
    }

    bool receive(std::vector<NetEvent>& out) {
        std::array<std::uint8_t, 16384> buffer;
        std::size_t size = 0;
        const curl_ws_frame* meta = nullptr;
        const auto result = curl_ws_recv(easy_.get(), buffer.data(), buffer.size(), &size, &meta);
        if (result == CURLE_AGAIN)
            return false;
        if (result != CURLE_OK || !meta || (meta->flags & CURLWS_CLOSE)) {
            disconnect();
            return false;
        }
        // libcurl answers pings. Control frames can interrupt a binary message.
        if (!(meta->flags & CURLWS_BINARY))
            return true;
        if (size > kMessageBytes - incoming_.size() || meta->bytesleft < 0 ||
            meta->bytesleft > static_cast<curl_off_t>(kMessageBytes - incoming_.size() - size)) {
            disconnect();
            return false;
        }
        incoming_.insert(incoming_.end(), buffer.data(), buffer.data() + size);
        if (!meta->bytesleft && !(meta->flags & CURLWS_CONT) && !incoming_.empty()) {
            stats_.bytes_received += incoming_.size();
            ++stats_.packets_received;
            out.push_back({NetEvent::Type::Message, 0, NetChannel::Reliable, std::move(incoming_)});
            incoming_.clear();
        }
        return true;
    }

    Upgrade reply_;
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers_{nullptr,
                                                                         curl_slist_free_all};
    std::unique_ptr<CURLM, decltype(&curl_multi_cleanup)> multi_{curl_multi_init(),
                                                                 curl_multi_cleanup};
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> easy_{curl_easy_init(), curl_easy_cleanup};
    bool attached_ = false;
    bool open_ = false;
    bool reported_ = false;
    std::vector<std::uint8_t> incoming_;
    std::deque<std::vector<std::uint8_t>> pending_;
    std::size_t offset_ = 0;
    std::size_t queued_ = 0;
    NetStats stats_;
};
}  // namespace

std::unique_ptr<IClientTransport> make_native_websocket(const std::string& url,
                                                        const char* trust_file) {
    static const CurlRuntime runtime;
    if (!runtime.ready || !(url.starts_with("wss://") || url.starts_with("ws://")) ||
        url.find('\0') != std::string::npos)
        return nullptr;
    auto transport = std::make_unique<NativeWebSocket>();
    if (!transport->start(url, trust_file))
        return nullptr;
    return transport;
}

}  // namespace eng
