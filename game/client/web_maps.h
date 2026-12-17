#pragma once

#if defined(__EMSCRIPTEN__)
#include <string>
#include <vector>

namespace game {

// Menu choices and network map names resolve against the same build-time
// list. Only a verified package can become a file under /assets/maps.
std::vector<std::string> web_map_names();

class WebMaps {
public:
    enum class State { Ready, Loading, Failed };
    // True suspends this action until poll() completes on a later frame.
    bool request(const std::string& path);
    State poll();
    std::string error() const;

private:
    std::string path_;
    State state_ = State::Ready;
};

}  // namespace game
#endif
