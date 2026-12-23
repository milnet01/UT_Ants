// Bringing up a Vulkan device -- docs/specs/UTA-0014-vulkan-draw-path.md SS 4.4.

#include "urender/Device.h"

#include "core/Log.h"
#include "ubundle/Bundle.h"
#include "urender/ShaderTypes.h"
#include "urender/Shadows.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <utility>
#include <vector>

namespace uta::urender {

LogCategory logRender("urender");

namespace {

struct Requirement {
    std::string_view name;
    bool (*met)(const DeviceCandidate&);
};

/// UTA-0322: the widest image the renderer makes -- Medium's shadow atlas, or a
/// bundle's shadow mask at its largest.
constexpr std::uint32_t WIDEST_IMAGE = std::max(FINE_SHADOW_DETAIL.atlasSize, ubundle::SHADOW_MASK_ATLAS_LIMIT);
static_assert(WIDEST_IMAGE == 8192, "the requirement's name below says 8192");

/// UTA-0545: the scene set's storage buffers reach every stage, and the fog
/// set adds its volume lights to the compute stage (Pipelines.cpp).
constexpr std::uint32_t STORAGE_BUFFERS_PER_STAGE = (gpu::GRASS - gpu::FRAME + 1) + 1;
static_assert(STORAGE_BUFFERS_PER_STAGE == 18, "the requirement's name below says 18");

/// SS 4.4's table, in its order. The first a device fails is the one its
/// refusal names. Gpu::create's feature-enable chain is its twin: a feature
/// required here is enabled there, so an edit to one is made to both.
const auto REQUIREMENTS = std::to_array<Requirement>({
    {"Vulkan 1.3", [](const DeviceCandidate& c) { return c.apiVersion >= VK_API_VERSION_1_3; }},
    {"a graphics queue", [](const DeviceCandidate& c) { return c.graphicsQueue; }},
    {"present support on its graphics queue",
     [](const DeviceCandidate& c) { return !c.presentSupport.has_value() || *c.presentSupport; }},
    {"VK_KHR_swapchain",
     [](const DeviceCandidate& c) { return !c.swapchainExtension.has_value() || *c.swapchainExtension; }},
    {"dynamicRendering", [](const DeviceCandidate& c) { return c.v13.dynamicRendering == VK_TRUE; }},
    {"synchronization2", [](const DeviceCandidate& c) { return c.v13.synchronization2 == VK_TRUE; }},
    {"shaderDemoteToHelperInvocation",
     [](const DeviceCandidate& c) { return c.v13.shaderDemoteToHelperInvocation == VK_TRUE; }},
    {"runtimeDescriptorArray",
     [](const DeviceCandidate& c) { return c.v12.runtimeDescriptorArray == VK_TRUE; }},
    {"shaderSampledImageArrayNonUniformIndexing",
     [](const DeviceCandidate& c) { return c.v12.shaderSampledImageArrayNonUniformIndexing == VK_TRUE; }},
    {"descriptorBindingPartiallyBound",
     [](const DeviceCandidate& c) { return c.v12.descriptorBindingPartiallyBound == VK_TRUE; }},
    {"descriptorBindingVariableDescriptorCount",
     [](const DeviceCandidate& c) { return c.v12.descriptorBindingVariableDescriptorCount == VK_TRUE; }},
    {"textureCompressionBC",
     [](const DeviceCandidate& c) { return c.core.textureCompressionBC == VK_TRUE; }},
    {"imageCubeArray", [](const DeviceCandidate& c) { return c.core.imageCubeArray == VK_TRUE; }}, // UTA-0301
    {"subgroup ballot in the fragment stage",
     [](const DeviceCandidate& c) {
         return (c.subgroupStages & VK_SHADER_STAGE_FRAGMENT_BIT) != 0
                && (c.subgroupOperations & VK_SUBGROUP_FEATURE_BALLOT_BIT) != 0;
     }},
    {"2D images 8192 texels a side", [](const DeviceCandidate& c) { return c.maxImageDimension2D >= WIDEST_IMAGE; }},
    {"18 storage buffers per stage",
     [](const DeviceCandidate& c) { return c.maxPerStageDescriptorStorageBuffers >= STORAGE_BUFFERS_PER_STAGE; }},
});

int preference(VkPhysicalDeviceType type) noexcept {
    switch (type) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return 0;
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 1;
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return 2;
    case VK_PHYSICAL_DEVICE_TYPE_CPU: return 3;
    default: return 4;
    }
}

constexpr const char* VALIDATION_LAYER = "VK_LAYER_KHRONOS_validation";

/// SS 4.3's integer handle back to a VkSurfaceKHR, which is a pointer where the
/// platform's pointers are 64-bit and a 64-bit integer elsewhere.
VkSurfaceKHR surfaceFrom(std::uint64_t handle) noexcept {
#if VK_USE_64_BIT_PTR_DEFINES == 1
    return reinterpret_cast<VkSurfaceKHR>(static_cast<std::uintptr_t>(handle));
#else
    return static_cast<VkSurfaceKHR>(handle);
#endif
}

/// UTA-0645: a failed call is an error, not a missing layer.
Result<bool> layerInstalled(const char* wanted) {
    UTA_TRY(const std::vector<VkLayerProperties> layers,
            enumerated<VkLayerProperties>(
                [](std::uint32_t* count, VkLayerProperties* items) {
                    return vkEnumerateInstanceLayerProperties(count, items);
                },
                "vkEnumerateInstanceLayerProperties"));
    return std::ranges::any_of(layers, [wanted](const VkLayerProperties& layer) {
        return std::strcmp(layer.layerName, wanted) == 0;
    });
}

/// The first queue family with graphics that, on the presenting path, can also
/// present to `surface`.
std::optional<std::uint32_t> familyOf(VkPhysicalDevice device, VkSurfaceKHR surface) {
    std::uint32_t count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(device, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(device, &count, families.data());
    for (std::uint32_t i = 0; i < count; ++i) {
        if ((families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) == 0) continue;
        if (surface != VK_NULL_HANDLE) {
            VkBool32 supported = VK_FALSE;
            if (vkGetPhysicalDeviceSurfaceSupportKHR(device, i, surface, &supported) != VK_SUCCESS || !supported)
                continue;
        }
        return i;
    }
    return std::nullopt;
}

Result<DeviceCandidate> describe(VkPhysicalDevice device, VkSurfaceKHR surface) {
    DeviceCandidate candidate;

    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(device, &properties);
    candidate.name = properties.deviceName;
    candidate.apiVersion = properties.apiVersion;
    candidate.type = properties.deviceType;

    candidate.v12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    candidate.v13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    candidate.v12.pNext = &candidate.v13;
    VkPhysicalDeviceFeatures2 features{};
    features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    features.pNext = &candidate.v12;
    // A 1.0 device cannot be asked for the 1.2 and 1.3 structs; it fails the
    // first requirement regardless, so its features are left false.
    if (properties.apiVersion >= VK_API_VERSION_1_3) {
        vkGetPhysicalDeviceFeatures2(device, &features);
        candidate.core = features.features;
        VkPhysicalDeviceVulkan11Properties v11{};
        v11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_PROPERTIES;
        VkPhysicalDeviceProperties2 properties2{};
        properties2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        properties2.pNext = &v11;
        vkGetPhysicalDeviceProperties2(device, &properties2);
        candidate.subgroupStages = v11.subgroupSupportedStages;
        candidate.subgroupOperations = v11.subgroupSupportedOperations;
        candidate.maxImageDimension2D = properties2.properties.limits.maxImageDimension2D;
        candidate.maxSamplerAnisotropy = properties2.properties.limits.maxSamplerAnisotropy;
        candidate.maxPerStageDescriptorStorageBuffers =
            properties2.properties.limits.maxPerStageDescriptorStorageBuffers;
        candidate.maxMemoryAllocationSize = v11.maxMemoryAllocationSize;
    }
    candidate.v12.pNext = nullptr;
    candidate.v13.pNext = nullptr;

    std::uint32_t familyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(device, &familyCount, nullptr);
    std::vector<VkQueueFamilyProperties> families(familyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(device, &familyCount, families.data());
    candidate.graphicsQueue = std::ranges::any_of(families, [](const VkQueueFamilyProperties& f) {
        return (f.queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0;
    });

    // SS 4.4: both asked on the presenting path only.
    if (surface != VK_NULL_HANDLE) {
        candidate.presentSupport = familyOf(device, surface).has_value();
        // UTA-0545: a failed call is an error, not a missing VK_KHR_swapchain.
        UTA_TRY(const std::vector<VkExtensionProperties> extensions,
                enumerated<VkExtensionProperties>(
                    [device](std::uint32_t* count, VkExtensionProperties* items) {
                        return vkEnumerateDeviceExtensionProperties(device, nullptr, count, items);
                    },
                    "vkEnumerateDeviceExtensionProperties"));
        candidate.swapchainExtension = std::ranges::any_of(extensions, [](const VkExtensionProperties& e) {
            return std::strcmp(e.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0;
        });
    }
    return candidate;
}

/// UTA-0352: whether `device` reports its compiler's statistics per pipeline.
/// Not a requirement: a device without it draws the same, and reports none.
/// UTA-0645: a failed call is an error, not a missing extension.
Result<bool> offersShaderStatistics(VkPhysicalDevice device) {
    UTA_TRY(const std::vector<VkExtensionProperties> extensions,
            enumerated<VkExtensionProperties>(
                [device](std::uint32_t* count, VkExtensionProperties* items) {
                    return vkEnumerateDeviceExtensionProperties(device, nullptr, count, items);
                },
                "vkEnumerateDeviceExtensionProperties"));
    if (!std::ranges::any_of(extensions, [](const VkExtensionProperties& e) {
            return std::strcmp(e.extensionName, VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME) == 0;
        }))
        return false;
    VkPhysicalDevicePipelineExecutablePropertiesFeaturesKHR executables{};
    executables.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_EXECUTABLE_PROPERTIES_FEATURES_KHR;
    VkPhysicalDeviceFeatures2 features{};
    features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    features.pNext = &executables;
    vkGetPhysicalDeviceFeatures2(device, &features);
    return executables.pipelineExecutableInfo == VK_TRUE;
}

} // namespace

std::string_view firstMissingRequirement(const DeviceCandidate& candidate) noexcept {
    for (const Requirement& requirement : REQUIREMENTS)
        if (!requirement.met(candidate)) return requirement.name;
    return {};
}

float materialAnisotropy(const DeviceCandidate& candidate) noexcept {
    constexpr float MOST = 16; // DOOM_Ants' DOOM-0600 measured 16x at a flat frame time
    if (candidate.core.samplerAnisotropy != VK_TRUE || !(candidate.maxSamplerAnisotropy > 1)) return 1;
    return std::min(MOST, candidate.maxSamplerAnisotropy);
}

bool offersHalfPrecision(const DeviceCandidate& candidate) noexcept {
    return candidate.v12.shaderFloat16 == VK_TRUE && candidate.core.shaderInt16 == VK_TRUE;
}

Result<std::size_t> selectDevice(std::span<const DeviceCandidate> candidates) {
    if (candidates.empty())
        return fail(ErrorCode::NotFound, "the Vulkan instance enumerated no physical device");

    std::optional<std::size_t> best;
    std::string refusals;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const std::string_view missing = firstMissingRequirement(candidates[i]);
        if (missing.empty()) {
            if (!best || preference(candidates[i].type) < preference(candidates[*best].type)) best = i;
        } else {
            refusals += std::format("{}{} lacks {}", refusals.empty() ? "" : "; ", candidates[i].name,
                                    missing);
        }
    }
    if (best) return *best;
    return fail(ErrorCode::NotFound,
                std::format("no Vulkan device meets docs/specs/UTA-0014-vulkan-draw-path.md SS 4.4: {}",
                            refusals));
}

std::string resultName(VkResult result) {
    const char* name = "an unnamed VkResult";
    switch (result) {
    case VK_SUCCESS: name = "VK_SUCCESS"; break;
    case VK_NOT_READY: name = "VK_NOT_READY"; break;
    case VK_TIMEOUT: name = "VK_TIMEOUT"; break;
    case VK_INCOMPLETE: name = "VK_INCOMPLETE"; break;
    case VK_SUBOPTIMAL_KHR: name = "VK_SUBOPTIMAL_KHR"; break;
    case VK_ERROR_OUT_OF_HOST_MEMORY: name = "VK_ERROR_OUT_OF_HOST_MEMORY"; break;
    case VK_ERROR_OUT_OF_DEVICE_MEMORY: name = "VK_ERROR_OUT_OF_DEVICE_MEMORY"; break;
    case VK_ERROR_INITIALIZATION_FAILED: name = "VK_ERROR_INITIALIZATION_FAILED"; break;
    case VK_ERROR_DEVICE_LOST: name = "VK_ERROR_DEVICE_LOST"; break;
    case VK_ERROR_MEMORY_MAP_FAILED: name = "VK_ERROR_MEMORY_MAP_FAILED"; break;
    case VK_ERROR_LAYER_NOT_PRESENT: name = "VK_ERROR_LAYER_NOT_PRESENT"; break;
    case VK_ERROR_EXTENSION_NOT_PRESENT: name = "VK_ERROR_EXTENSION_NOT_PRESENT"; break;
    case VK_ERROR_FEATURE_NOT_PRESENT: name = "VK_ERROR_FEATURE_NOT_PRESENT"; break;
    case VK_ERROR_INCOMPATIBLE_DRIVER: name = "VK_ERROR_INCOMPATIBLE_DRIVER"; break;
    case VK_ERROR_TOO_MANY_OBJECTS: name = "VK_ERROR_TOO_MANY_OBJECTS"; break;
    case VK_ERROR_FORMAT_NOT_SUPPORTED: name = "VK_ERROR_FORMAT_NOT_SUPPORTED"; break;
    case VK_ERROR_FRAGMENTED_POOL: name = "VK_ERROR_FRAGMENTED_POOL"; break;
    case VK_ERROR_OUT_OF_POOL_MEMORY: name = "VK_ERROR_OUT_OF_POOL_MEMORY"; break;
    case VK_ERROR_SURFACE_LOST_KHR: name = "VK_ERROR_SURFACE_LOST_KHR"; break;
    case VK_ERROR_OUT_OF_DATE_KHR: name = "VK_ERROR_OUT_OF_DATE_KHR"; break;
    default: break;
    }
    return std::format("{} ({})", name, static_cast<int>(result));
}

Result<void> check(VkResult result, std::string_view call) {
    if (result == VK_SUCCESS) return {};
    const ErrorCode code = result == VK_ERROR_OUT_OF_HOST_MEMORY || result == VK_ERROR_OUT_OF_DEVICE_MEMORY
                               ? ErrorCode::OutOfMemory
                               : ErrorCode::Unknown;
    return fail(code, std::format("{} returned {}", call, resultName(result)));
}

namespace {

/// UTA-0138: every warning and error the validation layer reports is logged,
/// and errors are counted, so a device test can fail on one.
VKAPI_ATTR VkBool32 VKAPI_CALL onValidationMessage(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                   VkDebugUtilsMessageTypeFlagsEXT,
                                                   const VkDebugUtilsMessengerCallbackDataEXT* data, void* user) {
    auto* log = static_cast<Gpu::ValidationLog*>(user);
    const char* message = data != nullptr && data->pMessage != nullptr ? data->pMessage : "(no message)";
    if ((severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0) {
        // Counted under the lock, after `first` is written, so run never reads
        // a count with no message yet (review-code 2026-10-15).
        const std::scoped_lock lock(log->mutex);
        if (log->errors.load() == 0) log->first = message;
        log->errors.fetch_add(1);
        UTA_LOG(logRender, LogLevel::Error, "validation: {}", message);
    } else {
        UTA_LOG(logRender, LogLevel::Warning, "validation: {}", message);
    }
    return VK_FALSE; // never abort the call that raised it
}

VkDebugUtilsMessengerCreateInfoEXT messengerInfo(Gpu::ValidationLog* log) {
    VkDebugUtilsMessengerCreateInfoEXT info{};
    info.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    info.messageSeverity =
        VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    info.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                       VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    info.pfnUserCallback = onValidationMessage;
    info.pUserData = log;
    return info;
}

} // namespace

Result<std::unique_ptr<Gpu>> Gpu::create(bool validation, std::span<const std::string> instanceExtensions,
                                         const std::function<std::uint64_t(std::uint64_t)>& createSurface,
                                         bool shaderStatistics, bool halfPrecision) {
    std::unique_ptr<Gpu> gpu(new Gpu());

    std::vector<const char*> layers;
    if (validation) {
        UTA_TRY(const bool installed, layerInstalled(VALIDATION_LAYER));
        if (installed) {
            layers.push_back(VALIDATION_LAYER);
        } else {
            // SS 6: logged, because a silent absence turns a validation-clean
            // claim into an unfalsifiable one.
            UTA_LOG(logRender, LogLevel::Warning,
                    "validation was requested and {} is not installed, so this run is NOT validation-checked",
                    VALIDATION_LAYER);
        }
    }

    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "UT_Ants";
    app.pEngineName = "UT_Ants";
    app.apiVersion = VK_API_VERSION_1_3;

    // SS 4.3: the caller's window's extensions, and none on the surfaceless path.
    std::vector<const char*> extensionNames;
    for (const std::string& name : instanceExtensions) extensionNames.push_back(name.c_str());
    // UTA-0138: the validation layer provides VK_EXT_debug_utils itself.
    const bool messenger = !layers.empty();
    if (messenger) extensionNames.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    // Chained into the instance too, so creating and destroying it is checked.
    const VkDebugUtilsMessengerCreateInfoEXT instanceMessenger = messengerInfo(gpu->log_.get());
    VkInstanceCreateInfo instanceInfo{};
    instanceInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    instanceInfo.pApplicationInfo = &app;
    instanceInfo.enabledLayerCount = static_cast<std::uint32_t>(layers.size());
    instanceInfo.ppEnabledLayerNames = layers.data();
    instanceInfo.enabledExtensionCount = static_cast<std::uint32_t>(extensionNames.size());
    instanceInfo.ppEnabledExtensionNames = extensionNames.data();
    if (messenger) instanceInfo.pNext = &instanceMessenger;
    if (const VkResult r = vkCreateInstance(&instanceInfo, nullptr, &gpu->instance_); r != VK_SUCCESS) {
        gpu->instance_ = VK_NULL_HANDLE;
        return fail(ErrorCode::NotFound,
                    std::format("there is no Vulkan instance: vkCreateInstance returned {} -- no loader, "
                                "or no driver behind it",
                                resultName(r)));
    }

    if (messenger) {
        const auto create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(gpu->instance_, "vkCreateDebugUtilsMessengerEXT"));
        const VkDebugUtilsMessengerCreateInfoEXT info = messengerInfo(gpu->log_.get());
        if (create == nullptr || create(gpu->instance_, &info, nullptr, &gpu->messenger_) != VK_SUCCESS) {
            gpu->messenger_ = VK_NULL_HANDLE;
            UTA_LOG(logRender, LogLevel::Warning,
                    "validation is loaded but its messenger was not made, so errors are NOT counted");
        }
    }

    // SS 4.3: the surface is made from THIS instance, so a device chosen from it
    // can present to it. Destroyed with the Gpu, before the instance.
    if (createSurface) {
        const auto instance = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(gpu->instance_));
        gpu->surface_ = surfaceFrom(createSurface(instance));
        if (gpu->surface_ == VK_NULL_HANDLE)
            return fail(ErrorCode::NotFound, "createSurface made no surface from the renderer's instance");
    }

    const VkInstance instance = gpu->instance_;
    UTA_TRY(const std::vector<VkPhysicalDevice> devices,
            enumerated<VkPhysicalDevice>(
                [instance](std::uint32_t* count, VkPhysicalDevice* items) {
                    return vkEnumeratePhysicalDevices(instance, count, items);
                },
                "vkEnumeratePhysicalDevices"));

    std::vector<DeviceCandidate> candidates;
    candidates.reserve(devices.size());
    for (VkPhysicalDevice device : devices) {
        UTA_TRY(DeviceCandidate candidate, describe(device, gpu->surface_));
        candidates.push_back(std::move(candidate));
    }
    UTA_TRY(const std::size_t chosen, selectDevice(candidates));

    gpu->physical_ = devices[chosen];
    gpu->name_ = candidates[chosen].name;
    gpu->type_ = candidates[chosen].type;
    gpu->anisotropy_ = urender::materialAnisotropy(candidates[chosen]);
    gpu->halfPrecision_ = halfPrecision && urender::offersHalfPrecision(candidates[chosen]);
    gpu->maxAllocation_ = candidates[chosen].maxMemoryAllocationSize;
    // Always engaged for a selected device: a graphics queue, and on the
    // presenting path present support, are requirements.
    gpu->family_ = familyOf(gpu->physical_, gpu->surface_).value_or(0);
    vkGetPhysicalDeviceMemoryProperties(gpu->physical_, &gpu->memory_);

    // Enable exactly what SS 4.4 required (REQUIREMENTS, this chain's twin),
    // and nothing else -- but UTA-0352's statistics, where the caller asked
    // and the device offers them, UTA-0461's anisotropy and UTA-0586's 16-bit
    // arithmetic, where the device offers them.
    if (shaderStatistics) {
        UTA_TRY(gpu->shaderStatistics_, offersShaderStatistics(gpu->physical_));
    }
    VkPhysicalDevicePipelineExecutablePropertiesFeaturesKHR enableExecutables{};
    enableExecutables.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_EXECUTABLE_PROPERTIES_FEATURES_KHR;
    enableExecutables.pipelineExecutableInfo = VK_TRUE;
    VkPhysicalDeviceVulkan13Features enable13{};
    enable13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    enable13.dynamicRendering = VK_TRUE;
    enable13.synchronization2 = VK_TRUE;
    // glslc targeting Vulkan 1.3 compiles `discard` to OpDemoteToHelperInvocation.
    enable13.shaderDemoteToHelperInvocation = VK_TRUE;
    if (gpu->shaderStatistics_) enable13.pNext = &enableExecutables;
    VkPhysicalDeviceVulkan12Features enable12{};
    enable12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    enable12.pNext = &enable13;
    enable12.runtimeDescriptorArray = VK_TRUE;
    enable12.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
    enable12.descriptorBindingPartiallyBound = VK_TRUE;
    enable12.descriptorBindingVariableDescriptorCount = VK_TRUE;
    enable12.shaderFloat16 = gpu->halfPrecision_ ? VK_TRUE : VK_FALSE;
    VkPhysicalDeviceFeatures2 enable{};
    enable.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    enable.pNext = &enable12;
    enable.features.textureCompressionBC = VK_TRUE;
    enable.features.imageCubeArray = VK_TRUE; // UTA-0301
    enable.features.samplerAnisotropy = gpu->anisotropy_ > 1 ? VK_TRUE : VK_FALSE;
    enable.features.shaderInt16 = gpu->halfPrecision_ ? VK_TRUE : VK_FALSE;

    const float priority = 1.0f;
    VkDeviceQueueCreateInfo queueInfo{};
    queueInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queueInfo.queueFamilyIndex = gpu->family_;
    queueInfo.queueCount = 1;
    queueInfo.pQueuePriorities = &priority;

    // VK_KHR_swapchain on the presenting path only (INV-4), and UTA-0352's
    // statistics on either path only where asked for.
    std::vector<const char*> deviceExtensions;
    if (gpu->surface_ != VK_NULL_HANDLE) deviceExtensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    if (gpu->shaderStatistics_) deviceExtensions.push_back(VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME);
    VkDeviceCreateInfo deviceInfo{};
    deviceInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    deviceInfo.pNext = &enable;
    deviceInfo.queueCreateInfoCount = 1;
    deviceInfo.pQueueCreateInfos = &queueInfo;
    deviceInfo.enabledExtensionCount = static_cast<std::uint32_t>(deviceExtensions.size());
    deviceInfo.ppEnabledExtensionNames = deviceExtensions.empty() ? nullptr : deviceExtensions.data();
    UTA_CHECK(created(vkCreateDevice(gpu->physical_, &deviceInfo, nullptr, &gpu->device_), gpu->device_, "vkCreateDevice"));
    vkGetDeviceQueue(gpu->device_, gpu->family_, 0, &gpu->queue_);

    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = gpu->family_;
    UTA_CHECK(created(vkCreateCommandPool(gpu->device_, &poolInfo, nullptr, &gpu->pool_), gpu->pool_, "vkCreateCommandPool"));

    UTA_LOG(logRender, LogLevel::Info, "Vulkan device: {}", gpu->name_);
    return gpu;
}

Gpu::~Gpu() {
    if (device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
        if (pool_ != VK_NULL_HANDLE) vkDestroyCommandPool(device_, pool_, nullptr);
        vkDestroyDevice(device_, nullptr);
    }
    if (surface_ != VK_NULL_HANDLE) vkDestroySurfaceKHR(instance_, surface_, nullptr);
    if (messenger_ != VK_NULL_HANDLE) {
        if (const auto destroy = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
                vkGetInstanceProcAddr(instance_, "vkDestroyDebugUtilsMessengerEXT")))
            destroy(instance_, messenger_, nullptr);
    }
    if (instance_ != VK_NULL_HANDLE) vkDestroyInstance(instance_, nullptr);
}

Result<std::uint32_t> Gpu::memoryType(std::uint32_t allowed, VkMemoryPropertyFlags wanted) const {
    for (std::uint32_t i = 0; i < memory_.memoryTypeCount; ++i)
        if ((allowed & (1u << i)) != 0 && (memory_.memoryTypes[i].propertyFlags & wanted) == wanted) return i;
    return fail(ErrorCode::NotFound,
                std::format("{} has no memory type with properties {:#x} among {:#x}", name_, wanted, allowed));
}

Result<void> Gpu::run(const std::function<void(VkCommandBuffer)>& record) {
    if (failedAfterRecording_)
        return fail(ErrorCode::Unknown, "an earlier GPU submission failed, so the tracked image layouts are wrong");
    VkCommandBufferAllocateInfo allocate{};
    allocate.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocate.commandPool = pool_;
    allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocate.commandBufferCount = 1;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    UTA_CHECK(check(vkAllocateCommandBuffers(device_, &allocate, &commands), "vkAllocateCommandBuffers"));

    VkFence fence = VK_NULL_HANDLE;
    const auto release = [&] {
        if (fence != VK_NULL_HANDLE) vkDestroyFence(device_, fence, nullptr);
        vkFreeCommandBuffers(device_, pool_, 1, &commands);
    };

    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (auto r = check(vkBeginCommandBuffer(commands, &begin), "vkBeginCommandBuffer"); !r) {
        release();
        return r;
    }
    record(commands);
    if (auto r = check(vkEndCommandBuffer(commands), "vkEndCommandBuffer"); !r) {
        failedAfterRecording_ = true;
        release();
        return r;
    }

    VkFenceCreateInfo fenceInfo{};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    if (auto r = created(vkCreateFence(device_, &fenceInfo, nullptr, &fence), fence, "vkCreateFence"); !r) {
        failedAfterRecording_ = true;
        release();
        return r;
    }

    VkCommandBufferSubmitInfo buffer{};
    buffer.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    buffer.commandBuffer = commands;
    VkSubmitInfo2 submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submit.commandBufferInfoCount = 1;
    submit.pCommandBufferInfos = &buffer;
    Result<void> outcome = check(vkQueueSubmit2(queue_, 1, &submit, fence), "vkQueueSubmit2");
    if (outcome) outcome = check(vkWaitForFences(device_, 1, &fence, VK_TRUE, UINT64_MAX), "vkWaitForFences");
    if (!outcome) failedAfterRecording_ = true;
    release();
    if (!outcome) return outcome;
    return validationOutcome();
}

Result<void> Gpu::validationOutcome() const {
    if (failOnValidationError_) {
        if (const std::uint32_t errors = log_->errors.load(); errors > 0) {
            const std::scoped_lock lock(log_->mutex);
            return fail(ErrorCode::Unknown, std::format("the Vulkan validation layer reported {} error(s); the first: {}",
                                                        errors, log_->first));
        }
    }
    return {};
}

Result<void> Gpu::submit(VkCommandBuffer commands, VkFence fence, const std::function<void(VkCommandBuffer)>& record,
                         VkSemaphore wait, VkPipelineStageFlags2 waitStage, VkSemaphore signal) {
    if (failedAfterRecording_)
        return fail(ErrorCode::Unknown, "an earlier GPU submission failed, so the tracked image layouts are wrong");
    UTA_CHECK(check(vkResetCommandBuffer(commands, 0), "vkResetCommandBuffer"));
    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    UTA_CHECK(check(vkBeginCommandBuffer(commands, &begin), "vkBeginCommandBuffer"));
    record(commands);
    // From here a failure leaves the tracked layouts ahead of the GPU's.
    Result<void> outcome = check(vkEndCommandBuffer(commands), "vkEndCommandBuffer");
    if (outcome) outcome = check(vkResetFences(device_, 1, &fence), "vkResetFences");
    if (outcome) {
        VkCommandBufferSubmitInfo buffer{};
        buffer.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
        buffer.commandBuffer = commands;
        VkSemaphoreSubmitInfo waitInfo{};
        waitInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
        waitInfo.semaphore = wait;
        waitInfo.stageMask = waitStage;
        VkSemaphoreSubmitInfo signalInfo{};
        signalInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
        signalInfo.semaphore = signal;
        signalInfo.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        VkSubmitInfo2 submitInfo{};
        submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
        submitInfo.commandBufferInfoCount = 1;
        submitInfo.pCommandBufferInfos = &buffer;
        submitInfo.waitSemaphoreInfoCount = wait != VK_NULL_HANDLE ? 1 : 0;
        submitInfo.pWaitSemaphoreInfos = &waitInfo;
        submitInfo.signalSemaphoreInfoCount = signal != VK_NULL_HANDLE ? 1 : 0;
        submitInfo.pSignalSemaphoreInfos = &signalInfo;
        outcome = check(vkQueueSubmit2(queue_, 1, &submitInfo, fence), "vkQueueSubmit2");
    }
    if (!outcome) failedAfterRecording_ = true;
    return outcome;
}

Result<void> Gpu::wait(VkFence fence) {
    if (Result<void> waited = check(vkWaitForFences(device_, 1, &fence, VK_TRUE, UINT64_MAX), "vkWaitForFences");
        !waited) {
        failedAfterRecording_ = true;
        return waited;
    }
    return validationOutcome();
}

} // namespace uta::urender
