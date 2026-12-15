// Bringing up a Vulkan device -- docs/specs/UTA-0014-vulkan-draw-path.md SS 4.4.
//
// INTERNAL: this header includes Vulkan, so nothing outside urender and its
// tests may include it (INV-2).
//
// READ THE FEATURE BIT, NEVER THE EXTENSION STRING. A driver can advertise an
// extension whose feature is not usable, and a device selected on the string
// makes every draw undefined (INV-3's breaking case).

#pragma once

#include "core/Error.h"
#include "core/Log.h"

#include <vulkan/vulkan.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace uta::urender {

/// urender's log category.
extern LogCategory logRender;

/// What SS 4.4 reads about one physical device. Plain data, so INV-3 can
/// build a table of these without a device.
struct DeviceCandidate {
    std::string name;
    std::uint32_t apiVersion = 0;
    VkPhysicalDeviceType type = VK_PHYSICAL_DEVICE_TYPE_OTHER;
    bool graphicsQueue = false;
    /// Engaged on the presenting path only; the surfaceless path never asks.
    std::optional<bool> presentSupport;
    /// Whether the device lists VK_KHR_swapchain. Engaged on the presenting
    /// path only; the one requirement read from the extension list, having no
    /// feature bit.
    std::optional<bool> swapchainExtension;
    VkPhysicalDeviceFeatures core{};
    VkPhysicalDeviceVulkan12Features v12{};
    VkPhysicalDeviceVulkan13Features v13{};
    /// UTA-0325: the stages and operations subgroups support, from
    /// `VkPhysicalDeviceVulkan11Properties` -- properties, not feature bits.
    VkShaderStageFlags subgroupStages = 0;
    VkSubgroupFeatureFlags subgroupOperations = 0;
    /// UTA-0322: the widest 2D image the device makes, from
    /// `VkPhysicalDeviceLimits`.
    std::uint32_t maxImageDimension2D = 0;
    /// UTA-0461: `VkPhysicalDeviceLimits::maxSamplerAnisotropy`.
    float maxSamplerAnisotropy = 0;
    /// UTA-0545: `VkPhysicalDeviceLimits::maxPerStageDescriptorStorageBuffers`.
    std::uint32_t maxPerStageDescriptorStorageBuffers = 0;
    /// UTA-0545: `VkPhysicalDeviceVulkan11Properties::maxMemoryAllocationSize`,
    /// the largest single vkAllocateMemory the device promises.
    VkDeviceSize maxMemoryAllocationSize = 0;
};

/// The first SS 4.4 requirement `candidate` fails, in that table's order, or
/// an empty view when it meets every one.
[[nodiscard]] std::string_view firstMissingRequirement(const DeviceCandidate& candidate) noexcept;

/// UTA-0461: the anisotropy the material sampler asks for: 16, or the
/// device's limit if lower, where it offers samplerAnisotropy; else 1, which
/// is none.
[[nodiscard]] float materialAnisotropy(const DeviceCandidate& candidate) noexcept;

/// UTA-0586: whether EASU may run FSR 1's 16-bit path -- the device offers
/// both shaderFloat16 and shaderInt16, which that path's SPIR-V declares.
[[nodiscard]] bool offersHalfPrecision(const DeviceCandidate& candidate) noexcept;

/// The index of the device to use: the first that meets every requirement,
/// preferring a discrete GPU, then an integrated one, then anything else. When
/// none qualifies, NotFound naming each device and the first requirement it
/// failed -- SS 4.4's third refusal. An empty span is the second.
[[nodiscard]] Result<std::size_t> selectDevice(std::span<const DeviceCandidate> candidates);

/// "VK_ERROR_INCOMPATIBLE_DRIVER (-9)".
[[nodiscard]] std::string resultName(VkResult result);

/// OutOfMemory or Unknown carrying `call` and the VkResult, or success.
[[nodiscard]] Result<void> check(VkResult result, std::string_view call);

/// check(), for a create or allocate that writes `handle`: on failure the
/// handle is reset to VK_NULL_HANDLE, since Vulkan leaves an output undefined
/// then and the owner's destructor would destroy whatever it holds
/// (review-code 2026-10-15).
template <typename Handle>
[[nodiscard]] Result<void> created(VkResult result, Handle& handle, std::string_view call) {
    if (result != VK_SUCCESS) handle = VK_NULL_HANDLE;
    return check(result, call);
}

/// UTA-0545: Vulkan's count-then-fill pair, `ask(&count, nullptr)` then
/// `ask(&count, data)`. A fill answering VK_INCOMPLETE -- the list grew
/// between the two -- asks both again. A failed call is an error naming
/// `call`, never an empty list.
template <typename T, typename Ask>
[[nodiscard]] Result<std::vector<T>> enumerated(const Ask& ask, std::string_view call) {
    for (;;) {
        std::uint32_t count = 0;
        UTA_CHECK(check(ask(&count, static_cast<T*>(nullptr)), call));
        std::vector<T> items(count);
        const VkResult filled = ask(&count, items.data());
        if (filled == VK_INCOMPLETE) continue;
        UTA_CHECK(check(filled, call));
        items.resize(count);
        return items;
    }
}

/// The instance, the chosen device and its one graphics queue.
///
/// Destroying it waits for the device to go idle and destroys the device, then
/// the instance. Every resource made from it must be gone first, which is the
/// Renderer's job: it declares its Gpu first so it is destroyed last.
class Gpu {
public:
    /// SS 4.4's three refusals: no instance, no physical device, or no device
    /// meeting every requirement. With `createSurface` set -- SS 4.3's
    /// presenting path -- the instance also enables `instanceExtensions`, the
    /// surface is made from it before a device is chosen, and the device must
    /// present to it.
    /// UTA-0352: with `shaderStatistics`, the device also keeps its
    /// compiler's statistics per pipeline where it offers them.
    /// UTA-0586: with `halfPrecision`, shaderFloat16 and shaderInt16 are
    /// enabled where the device offers both; without it, neither is.
    [[nodiscard]] static Result<std::unique_ptr<Gpu>> create(
        bool validation, std::span<const std::string> instanceExtensions = {},
        const std::function<std::uint64_t(std::uint64_t)>& createSurface = {}, bool shaderStatistics = false,
        bool halfPrecision = true);

    Gpu(const Gpu&) = delete;
    Gpu& operator=(const Gpu&) = delete;
    ~Gpu();

    [[nodiscard]] VkInstance instance() const noexcept { return instance_; }
    [[nodiscard]] VkPhysicalDevice physical() const noexcept { return physical_; }
    [[nodiscard]] VkDevice device() const noexcept { return device_; }
    [[nodiscard]] VkQueue queue() const noexcept { return queue_; }
    /// The caller's surface, destroyed with this; null on the surfaceless path.
    [[nodiscard]] VkSurfaceKHR surface() const noexcept { return surface_; }
    [[nodiscard]] std::uint32_t queueFamily() const noexcept { return family_; }
    [[nodiscard]] const std::string& name() const noexcept { return name_; }
    [[nodiscard]] VkPhysicalDeviceType type() const noexcept { return type_; }
    /// UTA-0352: whether pipelines made from this can report their statistics.
    [[nodiscard]] bool capturesShaderStatistics() const noexcept { return shaderStatistics_; }
    /// UTA-0461: the material sampler's maxAnisotropy; 1 where the device
    /// offers none, and samplerAnisotropy is then not enabled.
    [[nodiscard]] float materialAnisotropy() const noexcept { return anisotropy_; }
    /// UTA-0586: whether shaderFloat16 and shaderInt16 are enabled, so EASU
    /// runs FSR 1's 16-bit path.
    [[nodiscard]] bool halfPrecision() const noexcept { return halfPrecision_; }
    /// UTA-0545: the largest single allocation the device promises.
    [[nodiscard]] VkDeviceSize maxAllocation() const noexcept { return maxAllocation_; }
    /// The summed size of the heaps flagged VK_MEMORY_HEAP_DEVICE_LOCAL_BIT --
    /// UTA-0051 SS 4.3's input to the default tier.
    [[nodiscard]] std::uint64_t deviceLocalBytes() const noexcept {
        std::uint64_t total = 0;
        for (std::uint32_t i = 0; i < memory_.memoryHeapCount; ++i)
            if ((memory_.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0) total += memory_.memoryHeaps[i].size;
        return total;
    }

    /// A memory type allowed by `allowed` with every one of `wanted`.
    [[nodiscard]] Result<std::uint32_t> memoryType(std::uint32_t allowed,
                                                   VkMemoryPropertyFlags wanted) const;

    /// Record with `record` into a fresh command buffer, submit it, and wait
    /// for it to finish. UTA-0138: with `failOnValidationError` set, it fails
    /// once the validation layer has reported any error, naming the first.
    /// UTA-0442: once a submit fails after recording, every later call fails too:
    /// the recording moved each image's tracked layout and the GPU never did.
    [[nodiscard]] Result<void> run(const std::function<void(VkCommandBuffer)>& record);

    /// UTA-0653: one frame slot's submission, which returns without waiting.
    /// Records with `record` into `commands` (from commandPool(), reset here),
    /// resets `fence` and submits, waiting on `wait` at `waitStage` and
    /// signalling `signal` where they are given. `fence` signals when the
    /// frame finishes; wait() waits for it. The UTA-0442 rule holds as run's.
    [[nodiscard]] Result<void> submit(VkCommandBuffer commands, VkFence fence,
                                      const std::function<void(VkCommandBuffer)>& record,
                                      VkSemaphore wait = VK_NULL_HANDLE, VkPipelineStageFlags2 waitStage = 0,
                                      VkSemaphore signal = VK_NULL_HANDLE);
    /// UTA-0653: wait for a fence submit() was given, then fail as run does
    /// where the validation layer has reported an error.
    [[nodiscard]] Result<void> wait(VkFence fence);
    [[nodiscard]] VkCommandPool commandPool() const noexcept { return pool_; }

    /// UTA-0138: whether the validation layer is loaded and reporting here.
    [[nodiscard]] bool validating() const noexcept { return messenger_ != VK_NULL_HANDLE; }
    /// UTA-0138: the error messages the validation layer has reported so far.
    [[nodiscard]] std::uint32_t validationErrors() const noexcept { return log_->errors.load(); }
    void failOnValidationError(bool fail) noexcept { failOnValidationError_ = fail; }

    /// UTA-0138: what the messenger's callback writes. On the heap, so the
    /// pointer the layer holds stays valid for the Gpu's life.
    struct ValidationLog {
        std::atomic<std::uint32_t> errors{0};
        std::mutex mutex;
        std::string first; ///< the first error's message
    };

private:
    Gpu() = default;
    [[nodiscard]] Result<void> validationOutcome() const;

    VkInstance instance_ = VK_NULL_HANDLE;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    VkPhysicalDevice physical_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue queue_ = VK_NULL_HANDLE;
    std::uint32_t family_ = 0;
    VkCommandPool pool_ = VK_NULL_HANDLE;
    bool failedAfterRecording_ = false; ///< UTA-0442
    VkPhysicalDeviceMemoryProperties memory_{};
    VkPhysicalDeviceType type_ = VK_PHYSICAL_DEVICE_TYPE_OTHER;
    std::string name_;
    VkDebugUtilsMessengerEXT messenger_ = VK_NULL_HANDLE;
    std::unique_ptr<ValidationLog> log_ = std::make_unique<ValidationLog>();
    bool failOnValidationError_ = false;
    bool shaderStatistics_ = false;
    float anisotropy_ = 1;
    bool halfPrecision_ = false;
    VkDeviceSize maxAllocation_ = 0; ///< UTA-0545
};

} // namespace uta::urender
