// Rigid parts in world axes, in the file's units. No views into the GLB.

#pragma once

#include "core/Error.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace uta::umodel {

/// UTA-0489: bounds shared by file reads and model uploads.
inline constexpr std::size_t MAX_TRIANGLES = 300000;
inline constexpr std::size_t MAX_PARTS = 128;
inline constexpr std::size_t MAX_MATERIALS = 32;
inline constexpr std::size_t MAX_DEPTH = 32;
inline constexpr int MAX_PICTURE_SIDE = 2048;

struct Transform {
    std::array<float, 3> translation{};
    std::array<float, 4> rotation{0, 0, 0, 1}; ///< quaternion, xyzw
    std::array<float, 3> scale{1, 1, 1};
};

struct Vertex {
    std::array<float, 3> position{}, normal{};
    std::array<float, 2> uv{};
};

struct Mesh {
    std::uint32_t material = 0;
    std::vector<Vertex> vertices; ///< three consecutive corners per triangle
};

struct Part {
    std::string name;
    int parent = -1;     ///< root if negative
    Transform transform; ///< relative to the parent
    std::vector<Mesh> meshes;
};

struct Picture {
    std::uint32_t width = 0, height = 0;
    std::vector<std::uint8_t> rgba;
};

struct Material {
    std::array<float, 4> baseColour{1, 1, 1, 1};
    float metallic = 1, roughness = 1;
    std::array<float, 3> emissive{};
    int basePicture = -1, metallicRoughnessPicture = -1, emissivePicture = -1; ///< -1 for white
    std::optional<float> alphaCutoff;                                          ///< opaque if absent
    bool twoSided = false;
};

struct Model {
    std::vector<Part> parts;
    std::vector<Material> materials;
    std::vector<Picture> pictures;
};

/// Read a self-contained binary glTF 2 model. Skins and animations do not pose it.
[[nodiscard]] Result<Model> readGlb(std::span<const std::byte> bytes);

} // namespace uta::umodel
