#include "umodel/Model.h"
#include "ut-ants/Png.h"

#include <catch2/catch_test_macros.hpp>
#include <stb_image_write.h>

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using Bytes = std::vector<std::byte>;

void word(Bytes& bytes, std::uint32_t value) {
    for (unsigned shift = 0; shift < 32; shift += 8) bytes.push_back(std::byte(value >> shift));
}

struct File {
    std::string nodes =
        R"({"name":"body","translation":[1,2,3],"children":[1]},{"name":"slide","mesh":0,"scale":[2,3,4]})";
    std::string materials =
        R"({"pbrMetallicRoughness":{"baseColorFactor":[1,0.5,0,1],"metallicFactor":0.25,"roughnessFactor":0.5},"emissiveFactor":[0,1,0],"alphaMode":"MASK","alphaCutoff":0.2,"doubleSided":true})";
    std::string extra;
    float x = 1;
    unsigned index = 2;
    unsigned count = 3;
    unsigned offset = 0;
    Bytes image;

    Bytes bytes() const {
        Bytes bin;
        for (float value : std::array{x, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f})
            word(bin, std::bit_cast<std::uint32_t>(value));
        bin.insert(bin.end(), image.begin(), image.end());
        while (bin.size() % 4) bin.push_back(std::byte{});
        const auto start = bin.size();
        bin.resize(start + count);
        bin[start + 1] = std::byte{1};
        bin[start + 2] = std::byte(index);
        auto json = std::format(
            R"({{"asset":{{"version":"2.0"}},"buffers":[{{"byteLength":{}}}],
"bufferViews":[{{"buffer":0,"byteLength":36}},{{"buffer":0,"byteOffset":{},"byteLength":{}}}{}],
"accessors":[{{"bufferView":0,"byteOffset":{},"componentType":5126,"count":3,"type":"VEC3"}},
{{"bufferView":1,"componentType":5121,"count":{},"type":"SCALAR"}}],
"meshes":[{{"primitives":[{{"attributes":{{"POSITION":0}},"indices":1,"material":0}}]}}],
"materials":[{}],"nodes":[{}]{} }})",
            bin.size(), start, count,
            image.empty() ? "" : std::format(R"(,{{"buffer":0,"byteOffset":36,"byteLength":{}}})", image.size()),
            offset, count, materials, nodes, extra);
        while (bin.size() % 4) bin.push_back(std::byte{});
        while (json.size() % 4) json.push_back(' ');
        Bytes out;
        word(out, 0x46546c67);
        word(out, 2);
        word(out, static_cast<unsigned>(28 + json.size() + bin.size()));
        word(out, static_cast<unsigned>(json.size()));
        word(out, 0x4e4f534a);
        for (char c : json) out.push_back(std::byte(c));
        word(out, static_cast<unsigned>(bin.size()));
        word(out, 0x004e4942);
        out.insert(out.end(), bin.begin(), bin.end());
        return out;
    }

    void picture(unsigned width) {
        Bytes pixels(4 * width);
        pixels[0] = pixels[3] = std::byte{255};
        auto png = uta::client::encodePng(pixels, width, 1);
        if (!png) FAIL(png.error().message());
        image = std::move(*png);
        extra = R"(,"images":[{"bufferView":2,"mimeType":"image/png"}],"textures":[{"source":0}])";
        materials =
            R"({"pbrMetallicRoughness":{"baseColorTexture":{"index":0},"metallicRoughnessTexture":{"index":0}},"emissiveTexture":{"index":0}})";
    }
};

void refused(std::span<const std::byte> bytes, std::string_view reason) {
    CAPTURE(bytes.size(), reason);
    auto result = uta::umodel::readGlb(bytes);
    REQUIRE_FALSE(result.has_value());
    INFO(result.error().message());
    REQUIRE(result.error().message().contains(reason));
}
} // namespace

TEST_CASE("UTA-0489 reads rigid parts in world axes with flat normals and PBR materials", "[model]") {
    auto model = uta::umodel::readGlb(File{}.bytes());
    if (!model) FAIL(model.error().message());
    REQUIRE(model->parts.size() == 2);
    CHECK(model->parts[0].name == "body");
    CHECK(model->parts[0].parent == -1);
    CHECK(model->parts[0].transform.translation == std::array{3.f, 1.f, 2.f});
    const auto& slide = model->parts[1];
    CHECK(slide.name == "slide");
    CHECK(slide.parent == 0);
    CHECK(slide.transform.scale == std::array{4.f, 2.f, 3.f});
    REQUIRE(slide.meshes.size() == 1);
    CHECK(slide.meshes[0].material == 0);
    const auto& vertices = slide.meshes[0].vertices;
    REQUIRE(vertices.size() == 3);
    CHECK(vertices[0].position == std::array{0.f, 1.f, 0.f});
    CHECK(vertices[1].position == std::array{0.f, 0.f, 1.f});
    CHECK(vertices[2].position == std::array{1.f, 0.f, 0.f});
    for (auto n : vertices[0].normal) CHECK(n == 0.57735026f);
    REQUIRE(model->materials.size() == 1);
    const auto& m = model->materials.front();
    CHECK(m.baseColour == std::array{1.f, 0.5f, 0.f, 1.f});
    CHECK(m.metallic == 0.25f);
    CHECK(m.roughness == 0.5f);
    CHECK(m.emissive == std::array{0.f, 1.f, 0.f});
    CHECK(m.twoSided);
    CHECK(m.alphaCutoff == 0.2f);
}

TEST_CASE("UTA-0489 decodes a shared embedded picture", "[model]") {
    File file;
    file.picture(1);
    auto model = uta::umodel::readGlb(file.bytes());
    if (!model) FAIL(model.error().message());
    REQUIRE(model->pictures.size() == 1);
    CHECK(model->pictures[0].rgba == std::vector<std::uint8_t>{255, 0, 0, 255});
    REQUIRE(model->materials.size() == 1);
    CHECK(model->materials[0].basePicture == 0);
    CHECK(model->materials[0].metallicRoughnessPicture == 0);
    CHECK(model->materials[0].emissivePicture == 0);
}

TEST_CASE("UTA-0489 reads an embedded JPEG into opaque RGBA", "[model]") {
    File file;
    const auto append = [](void* context, void* data, int length) {
        auto& image = *static_cast<Bytes*>(context);
        const auto* bytes = static_cast<const std::byte*>(data);
        image.insert(image.end(), bytes, bytes + length);
    };
    const std::array<std::uint8_t, 3> white{255, 255, 255};
    REQUIRE(stbi_write_jpg_to_func(append, &file.image, 1, 1, 3, white.data(), 100) != 0);
    file.extra = R"(,"images":[{"bufferView":2,"mimeType":"image/jpeg"}],"textures":[{"source":0}])";
    file.materials = R"({"emissiveTexture":{"index":0}})";
    auto model = uta::umodel::readGlb(file.bytes());
    if (!model) FAIL(model.error().message());
    REQUIRE(model->pictures.size() == 1);
    CHECK(model->pictures[0].rgba == std::vector<std::uint8_t>{255, 255, 255, 255});
}

TEST_CASE("UTA-0489 refuses every truncation of a GLB", "[model]") {
    const auto bytes = File{}.bytes();
    for (std::size_t i = 0; i < bytes.size(); ++i) refused(std::span(bytes).first(i), "truncated");
}

TEST_CASE("UTA-0489 bounds model resources and rejects malformed GLB data", "[model]") {
    File file;
    SECTION("file") {
        refused(Bytes(64 * 1024 * 1024 + 1), "64");
    }
    SECTION("triangles") {
        file.count = 900003;
        refused(file.bytes(), "300000");
    }
    SECTION("parts") {
        for (int i = 2; i < 129; ++i) file.nodes += ",{}";
        refused(file.bytes(), "128");
    }
    SECTION("materials") {
        for (int i = 1; i < 33; ++i) file.materials += ",{}";
        refused(file.bytes(), "32 materials");
    }
    SECTION("tree depth") {
        file.nodes.clear();
        for (int i = 1; i <= 32; ++i) file.nodes += std::format(R"({{"children":[{}]}},)", i);
        file.nodes += "{}";
        refused(file.bytes(), "depth");
    }
    SECTION("picture") {
        file.picture(2049);
        refused(file.bytes(), "2048");
    }
    SECTION("unused picture") {
        file.picture(2049);
        file.materials = "{}";
        refused(file.bytes(), "2048");
    }
    SECTION("negative index") {
        file.nodes = R"({"mesh":-1})";
        refused(file.bytes(), "index");
    }
    SECTION("index") {
        file.index = 3;
        refused(file.bytes(), "index");
    }
    SECTION("accessor") {
        file.offset = 4;
        refused(file.bytes(), "accessor");
    }
    SECTION("cycle") {
        file.nodes = R"({"children":[1]},{"children":[0]})";
        refused(file.bytes(), "cycle");
    }
    SECTION("binary infinity") {
        file.x = std::numeric_limits<float>::infinity();
        refused(file.bytes(), "finite");
    }
    SECTION("json infinity") {
        file.nodes = R"({"translation":[1e99,0,0]})";
        refused(file.bytes(), "finite");
    }
    SECTION("external") {
        file.extra = R"(,"images":[{"uri":"outside.png"}])";
        refused(file.bytes(), "external");
    }
}

TEST_CASE("UTA-0489 a matrix and a quaternion turn about the converted axis", "[model]") {
    File file;
    file.nodes = R"({"matrix":[-1,0,0,0,0,1,0,0,0,0,-1,0,1,2,3,1]},{"rotation":[0,1,0,0]})";
    auto model = uta::umodel::readGlb(file.bytes());
    if (!model) FAIL(model.error().message());
    REQUIRE(model->parts.size() == 2);
    CHECK(model->parts[0].transform.translation == std::array{3.f, 1.f, 2.f});
    for (const auto& part : model->parts) CHECK(part.transform.rotation == std::array{0.f, 0.f, 1.f, 0.f});
}
