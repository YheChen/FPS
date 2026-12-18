#pragma once

#include <cstdint>
#include <span>

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>

// clang-format off
EM_JS(int, fps_secure_random, (unsigned char* dest, unsigned int size), {
    try {
        crypto.getRandomValues(HEAPU8.subarray(dest, dest + size));
        return 1;
    } catch (error) {
        return 0;
    }
});
// clang-format on
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <bcrypt.h>
#elif defined(__linux__)
#include <sys/random.h>
#else
#include <stdlib.h>
#endif

namespace game {

// For short, unpredictable credentials only. Never use this in simulation.
inline bool secure_random(std::span<std::uint8_t> bytes) {
#if defined(__EMSCRIPTEN__)
    return fps_secure_random(bytes.data(), static_cast<unsigned int>(bytes.size())) != 0;
#elif defined(_WIN32)
    return BCryptGenRandom(nullptr, bytes.data(), static_cast<ULONG>(bytes.size()),
                           BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
#elif defined(__linux__)
    return getrandom(bytes.data(), bytes.size(), 0) == static_cast<ssize_t>(bytes.size());
#else
    arc4random_buf(bytes.data(), bytes.size());
    return true;
#endif
}

}  // namespace game
