#include "device/DeviceFixture.h"
#include "umodel/Model.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <span>
#include <utility>
#include <vector>

using namespace uta;
using namespace uta::test::render;

namespace {
constexpr unsigned SIZE = 64;
constexpr Rgba WALL{61, 121, 201, 255};

ubundle::Bundle level(float distance) {
    ubundle::Geometry geometry;
    addSquare(geometry, distance, 0, 0, 400, "wall", PF_UNLIT);
    auto bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "wall", WALL);
    return bundle;
}

umodel::Model cubes() {
    umodel::Mesh cube;
    for (unsigned axis = 0; axis < 3; ++axis) {
        for (float sign : {-1.f, 1.f}) {
            for (unsigned corner : {0u, 1u, 3u, 0u, 3u, 2u}) {
                umodel::Vertex v;
                v.normal[axis] = sign;
                v.position[axis] = 10 * sign;
                v.position[(axis + 1) % 3] = (corner & 1 ? 10.f : -10.f) * sign;
                v.position[(axis + 2) % 3] = corner & 2 ? 10.f : -10.f;
                cube.vertices.push_back(v);
            }
        }
    }
    umodel::Model model;
    model.materials.emplace_back().metallic = 0;
    model.materials[0].basePicture = 0;
    model.pictures.push_back({2, 2, std::vector<std::uint8_t>(16, 255)});
    model.parts.resize(2);
    for (auto& part : model.parts) part.meshes.push_back(cube);
    model.parts[1].parent = 0;
    model.parts[1].transform.translation[1] = 50;
    return model;
}
} // namespace

TEST_CASE("UTA-0489 models share opaque lighting and depth and survive a level change", "[device][model]") {
    removeDisplay();
    urender::Config config;
    config.width = config.height = SIZE;
    config.linearOutput = true;
    config.writesVelocity = true;
    config.tier = urender::Tier::High;
    auto renderer = requireRenderer(config);
    renderer.pinLightSeconds(0);
    auto far = level(200);
    auto near = level(50);
    auto lit = level(200);
    auto light = steadyLight({70, 0, 0}, 255, 2);
    light.saturation = 0;
    lit.lights = std::vector{light};
    auto draw = [&](const ubundle::Bundle& bundle) {
        requireOk(renderer.draw(bundle, {}));
        auto bytes = renderer.readback();
        if (!bytes) FAIL(bytes.error().message());
        return std::move(*bytes);
    };
    auto pixel = [](const auto& bytes, unsigned x = 32) { return pixelAt(bytes, SIZE, x, 32); };
    (void)draw(far);
    const auto before = draw(far);
    auto id = renderer.addModel(cubes());
    if (!id) FAIL(id.error().message());
    urender::ModelInstance instance;
    instance.model = *id;
    instance.instanceId = 37;
    instance.worldFromModel[3] = 100;
    auto show = [&] { renderer.setModels(std::span(&instance, 1)); };
    show();
    const auto red = pixel(draw(lit));
    INFO("lit face " << red);
    CHECK(red.r > 100);
    CHECK(red.g < 10);
    CHECK(red.b < 10);
    CHECK(pixel(draw(far)).r < 10);
    CHECK(pixel(draw(near)) == WALL);
    instance.held = true;
    instance.verticalFovDegrees = 90;
    show();
    CHECK(pixel(draw(near)).r < 10);
    instance.held = false;
    show();
    const auto original = draw(far);
    CHECK(pixel(original, 48).r < 10);
    CHECK(pixel(original, 16) == WALL);
    instance.parts.push_back({1, {}});
    instance.parts[0].transform.translation[1] = -50;
    show();
    const auto moved = draw(far);
    CHECK(pixel(moved).r < 10);
    CHECK(pixel(moved, 48) == WALL);
    CHECK(pixel(moved, 16).r < 10);
    auto motion = renderer.readback(urender::Renderer::Target::Velocity);
    if (!motion) FAIL(motion.error().message());
    CHECK(velocityAt(*motion, SIZE, 16, 32)[0] < -0.4f);
    CHECK(velocityAt(*motion, SIZE, 32, 32)[0] == 0);
    renderer.setModels({});
    CHECK(draw(far) == before);
    show();
    renderer.removeModel(*id);
    CHECK(draw(far) == before);
}

TEST_CASE("UTA-0489 held parts use eye axes and their own lens even at the near plane on Low", "[device][model]") {
    removeDisplay();
    urender::Config config;
    config.width = config.height = SIZE;
    config.linearOutput = true;
    config.tier = urender::Tier::Low;
    auto renderer = requireRenderer(config);
    auto model = cubes();
    model.materials[0].emissive = {0, 1, 0};
    model.materials[0].emissivePicture = 0;
    model.materials.push_back(model.materials.front());
    model.materials[1].baseColour[3] = 0.25f;
    model.materials[1].alphaCutoff = 0.5f;
    model.parts[1].meshes.front().material = 1;
    auto id = renderer.addModel(model);
    if (!id) FAIL(id.error().message());
    urender::ModelInstance instance;
    instance.model = *id;
    instance.held = true;
    instance.emissiveBrightness = 0.5f;
    instance.worldFromModel[3] = 100;
    instance.worldFromModel[7] = -50;
    renderer.setModels(std::span(&instance, 1));
    const auto wall = level(1);
    urender::Camera camera;
    camera.verticalFovDegrees = 40;
    auto check = [&] {
        requireOk(renderer.draw(wall, camera));
        auto bytes = renderer.readback();
        if (!bytes) FAIL(bytes.error().message());
        const auto green = pixelAt(*bytes, SIZE, 16, 32);
        INFO("held face " << green);
        // UTA-0053: even on Low the final colour includes bloom. The
        // emission target holds the brightness before the glow is added.
        auto emission = renderer.readback(urender::Renderer::Target::Emission);
        if (!emission) FAIL(emission.error().message());
        REQUIRE(emission->size() == SIZE * SIZE * 4 * sizeof(float));
        std::array<float, 4> source{};
        std::memcpy(source.data(), emission->data() + (32 * SIZE + 16) * sizeof(source), sizeof(source));
        CHECK(source == std::array{0.f, 0.5f, 0.f, 1.f});
        CHECK(green.r == 0);
        CHECK(green.g > srgbByte(source[1]));
        CHECK(green.b == 0);
        return pixelAt(*bytes, SIZE, 32, 32);
    };
    CHECK(check() == WALL);
    camera.location = {40, 50, 20};
    camera.rotation[1] = 16384;
    (void)check();
}
