#include <cstddef>
#include <cstdint>
#include <cstdlib>

#include "engine/core/log.h"
#include "tests/fuzz/cases.h"

// Rejected inputs are expected. Keep sanitizer output visible and avoid
// filling the runner's disk with one warning per invalid field.
extern "C" int LLVMFuzzerInitialize(int*, char***) {
    eng::log::set_level(eng::log::Level::Off);
    return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (!fps_test::exercise(FPS_FUZZ_FAMILY, {data, size}))
        std::abort();
    return 0;
}
