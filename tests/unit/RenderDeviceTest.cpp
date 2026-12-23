// UTA-0014 INV-3 -- docs/specs/UTA-0014-vulkan-draw-path.md SS 4.4.
//
// Device selection rejects a device lacking any SS 4.4 requirement, names the
// first requirement it failed, and never selects a device that fails one.
// Graded on synthetic feature sets, so no device is needed.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "urender/Device.h"
#include "urender/Renderer.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using uta::urender::DeviceCandidate;
using uta::urender::firstMissingRequirement;
using uta::urender::selectDevice;

namespace {

DeviceCandidate qualifying(std::string name, VkPhysicalDeviceType type = VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
    DeviceCandidate c;
    c.name = std::move(name);
    c.type = type;
    c.apiVersion = VK_API_VERSION_1_3;
    c.graphicsQueue = true;
    c.v13.dynamicRendering = VK_TRUE;
    c.v13.synchronization2 = VK_TRUE;
    c.v13.shaderDemoteToHelperInvocation = VK_TRUE;
    c.v12.runtimeDescriptorArray = VK_TRUE;
    c.v12.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
    c.v12.descriptorBindingPartiallyBound = VK_TRUE;
    c.v12.descriptorBindingVariableDescriptorCount = VK_TRUE;
    c.core.textureCompressionBC = VK_TRUE;
    c.core.imageCubeArray = VK_TRUE;
    c.subgroupStages = VK_SHADER_STAGE_FRAGMENT_BIT;
    c.subgroupOperations = VK_SUBGROUP_FEATURE_BALLOT_BIT;
    c.maxImageDimension2D = 8192;
    c.maxPerStageDescriptorStorageBuffers = 18;
    return c;
}

struct Missing {
    std::string requirement;
    std::function<void(DeviceCandidate&)> remove;
};

/// One row per SS 4.4 requirement, each taking exactly that one away. The
/// names are the spec table's, so a requirement checked under another name --
/// or not checked -- fails its row.
const std::vector<Missing>& missingOne() {
    static const std::vector<Missing> rows = {
        {"Vulkan 1.3", [](DeviceCandidate& c) { c.apiVersion = VK_API_VERSION_1_2; }},
        {"a graphics queue", [](DeviceCandidate& c) { c.graphicsQueue = false; }},
        {"present support", [](DeviceCandidate& c) { c.presentSupport = false; }},
        {"VK_KHR_swapchain", [](DeviceCandidate& c) { c.swapchainExtension = false; }},
        {"dynamicRendering", [](DeviceCandidate& c) { c.v13.dynamicRendering = VK_FALSE; }},
        {"synchronization2", [](DeviceCandidate& c) { c.v13.synchronization2 = VK_FALSE; }},
        {"shaderDemoteToHelperInvocation",
         [](DeviceCandidate& c) { c.v13.shaderDemoteToHelperInvocation = VK_FALSE; }},
        {"runtimeDescriptorArray", [](DeviceCandidate& c) { c.v12.runtimeDescriptorArray = VK_FALSE; }},
        {"shaderSampledImageArrayNonUniformIndexing",
         [](DeviceCandidate& c) { c.v12.shaderSampledImageArrayNonUniformIndexing = VK_FALSE; }},
        {"descriptorBindingPartiallyBound",
         [](DeviceCandidate& c) { c.v12.descriptorBindingPartiallyBound = VK_FALSE; }},
        {"descriptorBindingVariableDescriptorCount",
         [](DeviceCandidate& c) { c.v12.descriptorBindingVariableDescriptorCount = VK_FALSE; }},
        {"textureCompressionBC", [](DeviceCandidate& c) { c.core.textureCompressionBC = VK_FALSE; }},
        {"imageCubeArray", [](DeviceCandidate& c) { c.core.imageCubeArray = VK_FALSE; }},
        {"subgroup ballot in the fragment stage",
         [](DeviceCandidate& c) { c.subgroupStages = VK_SHADER_STAGE_COMPUTE_BIT; }},
        {"subgroup ballot in the fragment stage",
         [](DeviceCandidate& c) { c.subgroupOperations = VK_SUBGROUP_FEATURE_BASIC_BIT; }},
        {"2D images 8192 texels a side", [](DeviceCandidate& c) { c.maxImageDimension2D = 8191; }},
        {"18 storage buffers per stage", [](DeviceCandidate& c) { c.maxPerStageDescriptorStorageBuffers = 17; }},
    };
    return rows;
}

} // namespace

TEST_CASE("INV-3: a device meeting every requirement is selected", "[render]") {
    const std::vector candidates = {qualifying("good")};
    CHECK(firstMissingRequirement(candidates[0]).empty());
    const auto chosen = selectDevice(candidates);
    REQUIRE(chosen.has_value());
    CHECK(*chosen == 0);
}

TEST_CASE("INV-3: a device lacking any one requirement is refused and the refusal names it", "[render]") {
    for (const Missing& row : missingOne()) {
        CAPTURE(row.requirement);
        DeviceCandidate candidate = qualifying("Example GPU");
        row.remove(candidate);

        CHECK_THAT(std::string(firstMissingRequirement(candidate)), ContainsSubstring(row.requirement));

        const std::vector candidates = {candidate};
        const auto chosen = selectDevice(candidates);
        REQUIRE_FALSE(chosen.has_value());
        CHECK(chosen.error().code() == uta::ErrorCode::NotFound);
        CHECK_THAT(std::string(chosen.error().message()), ContainsSubstring("Example GPU"));
        CHECK_THAT(std::string(chosen.error().message()), ContainsSubstring(row.requirement));
    }
}

TEST_CASE("INV-3: a failing device is never selected over a qualifying one", "[render]") {
    // The failing device is the PREFERRED type, so a selector that ranked
    // before it filtered would pick it.
    DeviceCandidate failing = qualifying("fast but no BC", VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU);
    failing.core.textureCompressionBC = VK_FALSE;
    const std::vector candidates = {failing, qualifying("software", VK_PHYSICAL_DEVICE_TYPE_CPU)};
    const auto chosen = selectDevice(candidates);
    REQUIRE(chosen.has_value());
    CHECK(*chosen == 1);
}

TEST_CASE("INV-3: among qualifying devices a discrete GPU is preferred to a CPU driver", "[render]") {
    const std::vector candidates = {qualifying("software", VK_PHYSICAL_DEVICE_TYPE_CPU),
                                    qualifying("discrete", VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)};
    const auto chosen = selectDevice(candidates);
    REQUIRE(chosen.has_value());
    CHECK(*chosen == 1);
}

TEST_CASE("the surfaceless path never requires present support or a swapchain", "[render]") {
    // SS 4.4: both are asked on the presenting path only, so a candidate that
    // was never asked is not refused for lacking either.
    DeviceCandidate candidate = qualifying("headless");
    candidate.presentSupport.reset();
    candidate.swapchainExtension.reset();
    CHECK(firstMissingRequirement(candidate).empty());
}

TEST_CASE("a Config naming only half of the presenting path is refused", "[render]") {
    // SS 4.3: createSurface selects the path, and the extensions must agree.
    // Refused before any instance exists, so no device is needed.
    uta::urender::Config extensionsOnly;
    extensionsOnly.width = 8;
    extensionsOnly.height = 8;
    extensionsOnly.instanceExtensions = {"VK_KHR_surface"};
    auto renderer = uta::urender::Renderer::create(extensionsOnly);
    REQUIRE_FALSE(renderer.has_value());
    CHECK(renderer.error().code() == uta::ErrorCode::InvalidArgument);
    CHECK_THAT(std::string(renderer.error().message()), ContainsSubstring("instanceExtensions"));

    uta::urender::Config surfaceOnly;
    surfaceOnly.width = 8;
    surfaceOnly.height = 8;
    surfaceOnly.createSurface = [](std::uint64_t) -> std::uint64_t { return 0; };
    renderer = uta::urender::Renderer::create(surfaceOnly);
    REQUIRE_FALSE(renderer.has_value());
    CHECK(renderer.error().code() == uta::ErrorCode::InvalidArgument);
    CHECK_THAT(std::string(renderer.error().message()), ContainsSubstring("instanceExtensions"));
}

TEST_CASE("an instance with no physical device is refused as having none", "[render]") {
    const auto chosen = selectDevice({});
    REQUIRE_FALSE(chosen.has_value());
    CHECK_THAT(std::string(chosen.error().message()), ContainsSubstring("no physical device"));
}

TEST_CASE("UTA-0586: EASU takes the 16-bit path only on a device offering 16-bit floats and integers") {
    using uta::urender::offersHalfPrecision;
    DeviceCandidate c = qualifying("card");
    CHECK_FALSE(offersHalfPrecision(c));
    c.v12.shaderFloat16 = VK_TRUE;
    CHECK_FALSE(offersHalfPrecision(c)); // floats without integers
    c.core.shaderInt16 = VK_TRUE;
    CHECK(offersHalfPrecision(c));
    c.v12.shaderFloat16 = VK_FALSE;
    CHECK_FALSE(offersHalfPrecision(c)); // integers without floats
    // A requirement it does not add: a device without either still qualifies.
    c.core.shaderInt16 = VK_FALSE;
    CHECK(firstMissingRequirement(c).empty());
}

TEST_CASE("UTA-0461: the material sampler asks for 16x anisotropy or the device's limit and none without the feature") {
    using uta::urender::materialAnisotropy;
    DeviceCandidate c = qualifying("card");
    c.maxSamplerAnisotropy = 16;
    CHECK(materialAnisotropy(c) == 1); // the limit alone, without the feature: none
    c.core.samplerAnisotropy = VK_TRUE;
    CHECK(materialAnisotropy(c) == 16);
    c.maxSamplerAnisotropy = 8;
    CHECK(materialAnisotropy(c) == 8); // a lower limit caps it
    c.maxSamplerAnisotropy = 64;
    CHECK(materialAnisotropy(c) == 16); // a higher one does not raise it
    c.maxSamplerAnisotropy = 1;
    CHECK(materialAnisotropy(c) == 1);
    c.maxSamplerAnisotropy = 0; // a driver breaking Vulkan's floor of 16 still gets a valid 1
    CHECK(materialAnisotropy(c) == 1);
    // A requirement it does not add: a device without it still qualifies.
    c.core.samplerAnisotropy = VK_FALSE;
    CHECK(firstMissingRequirement(c).empty());
}

// UTA-0545: Vulkan's count-then-fill lists, on fake calls, since no real
// driver can be made to fail one or to grow its list between the two.

TEST_CASE("UTA-0545: a list that grows between the count and the fill is asked for again", "[render]") {
    std::vector<int> list{1, 2};
    int fills = 0;
    const auto ask = [&](std::uint32_t* count, int* items) -> VkResult {
        if (items == nullptr) {
            *count = static_cast<std::uint32_t>(list.size());
            return VK_SUCCESS;
        }
        if (++fills == 1) list.push_back(3); // a device arrives after the count
        const auto written = std::min(*count, static_cast<std::uint32_t>(list.size()));
        std::copy_n(list.begin(), written, items);
        *count = written;
        return written < list.size() ? VK_INCOMPLETE : VK_SUCCESS;
    };
    const auto got = uta::urender::enumerated<int>(ask, "vkEnumerateExample");
    REQUIRE(got.has_value());
    CHECK(*got == std::vector<int>{1, 2, 3});
}

TEST_CASE("UTA-0545: a failed count or fill is an error naming the call and never an empty list", "[render]") {
    for (const bool countFails : {true, false}) {
        CAPTURE(countFails);
        const auto ask = [&](std::uint32_t* count, int* items) -> VkResult {
            if (items == nullptr) {
                *count = 2;
                return countFails ? VK_ERROR_OUT_OF_HOST_MEMORY : VK_SUCCESS;
            }
            return VK_ERROR_OUT_OF_HOST_MEMORY;
        };
        const auto got = uta::urender::enumerated<int>(ask, "vkEnumerateExample");
        REQUIRE_FALSE(got.has_value());
        CHECK_THAT(std::string(got.error().message()), ContainsSubstring("vkEnumerateExample"));
    }
}
