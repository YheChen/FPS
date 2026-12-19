#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include <glm/glm.hpp>

namespace eng {

// Atlas cells, in row order starting at the top left.
enum class DecalKind : std::uint8_t { Concrete, Metal, Scorch, Blood };

struct Decal {
    glm::vec3 position{};
    glm::vec3 right{};  // full side vectors in the plane of the surface
    glm::vec3 up{};
    glm::vec2 atlas_origin{};
    float age_seconds = 0.0f;

    float opacity() const;
};

// A ring in draw order. New impacts cover older ones, including after wrap.
class DecalPool {
public:
    static constexpr std::size_t kCapacity = 256;

    void add(DecalKind kind, glm::vec3 position, glm::vec3 normal, float size_metres,
             float rotation_radians = 0.0f);
    // Arbitrary artwork uses the same 2x2 layout in a separate atlas.
    void add_tile(std::uint8_t tile, glm::vec3 position, glm::vec3 normal, float size_metres,
                  float rotation_radians = 0.0f);
    void update(float dt_seconds);
    void clear() { first_ = count_ = 0; }
    std::size_t alive() const { return count_; }
    const Decal& operator[](std::size_t i) const { return decals_[(first_ + i) % kCapacity]; }

private:
    std::array<Decal, kCapacity> decals_{};
    std::size_t first_ = 0;
    std::size_t count_ = 0;
};

}  // namespace eng
