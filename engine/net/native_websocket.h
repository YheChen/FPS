#pragma once

#include <memory>
#include <string>

#include "engine/net/client_transport.h"

namespace eng {
// Internal entry point for desktop and the local TLS test. A test may provide
// its own CA file. Certificate and hostname verification are unconditional.
std::unique_ptr<IClientTransport> make_native_websocket(const std::string& url,
                                                        const char* trust_file = nullptr);
}  // namespace eng
