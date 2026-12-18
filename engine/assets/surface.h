#pragma once

#include <cstdint>

namespace eng {

// The material tag carried by map collision, including both faces of a ray crossing.
enum class Surface : std::uint32_t { Default = 0, Metal = 1, Concrete, Brick, Wood, Glass, Dirt };

}  // namespace eng
