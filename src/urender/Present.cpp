// Putting a frame on the caller's surface -- docs/specs/UTA-0014-vulkan-draw-path.md
// SS 4.3. Swapchain.h says what grades it.
//
// UTA-0653 SS 4.3: THE FRAME IS NOT WAITED FOR. Acquire signals the frame
// slot's semaphore, the frame's blit waits on it, and present waits on the
// semaphore the frame signals for its image.

#include "urender/Resources.h"
#include "urender/Swapchain.h"

#include <cstdint>
#include <span>
#include <vector>

namespace uta::urender {

namespace {

VkBufferImageCopy overlayCopy(const OverlayRect& rect, VkDeviceSize bufferOffset) {
    VkBufferImageCopy copy{};
    copy.bufferOffset = bufferOffset; // rows tightly packed: the run is one colour
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageOffset = {static_cast<std::int32_t>(rect.x), static_cast<std::int32_t>(rect.y), 0};
    copy.imageExtent = {rect.width, rect.height, 1};
    return copy;
}

/// UTA-0452: the black rectangles -- the text's box and UTA-0019's crosshair
/// edge -- then the white ones over them. Two copies with a barrier between,
/// since a white rectangle overlaps a black one and one copy's regions may
/// not overlap each other (OverlayLayout keeps each colour's apart). Every
/// write is a transfer write, so the blit before is ordered by the same
/// barrier shape. Every rectangle reads from the start of its colour's run,
/// which pixelCount sizes to the largest.
void recordOverlay(VkCommandBuffer commands, VkImage target, const OverlayLayout& overlay, VkBuffer pixels) {
    const auto afterLastWrite = [&] {
        transitionImage(commands, target, VK_IMAGE_ASPECT_COLOR_BIT, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    };
    const auto copyAll = [&](std::span<const OverlayRect> rects, VkDeviceSize offset) {
        std::vector<VkBufferImageCopy> copies;
        copies.reserve(rects.size());
        for (const OverlayRect& rect : rects)
            if (rect.width != 0 && rect.height != 0) copies.push_back(overlayCopy(rect, offset));
        if (copies.empty()) return;
        afterLastWrite();
        vkCmdCopyBufferToImage(commands, pixels, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               static_cast<std::uint32_t>(copies.size()), copies.data());
    };
    std::vector<OverlayRect> black;
    black.reserve(overlay.edges.size() + 1);
    black.push_back(overlay.backing);
    black.insert(black.end(), overlay.edges.begin(), overlay.edges.end());
    copyAll(black, 0);
    copyAll(overlay.lit, overlay.pixelCount() * 4);
}

} // namespace

Result<std::optional<std::uint32_t>> Swapchain::acquire(VkSemaphore ready) {
    if (empty()) return std::optional<std::uint32_t>{};

    std::uint32_t index = 0;
    const VkResult acquired = vkAcquireNextImageKHR(device_, handle_, UINT64_MAX, ready, VK_NULL_HANDLE, &index);
    if (acquired == VK_ERROR_OUT_OF_DATE_KHR) {
        stale_ = true;
        return std::optional<std::uint32_t>{};
    }
    if (acquired == VK_SUBOPTIMAL_KHR) stale_ = true; // still presentable; rebuilt next frame
    else UTA_CHECK(check(acquired, "vkAcquireNextImageKHR"));
    return std::optional<std::uint32_t>{index};
}

void Swapchain::recordBlit(VkCommandBuffer commands, Image& output, std::uint32_t index,
                           const OverlayLayout& overlay, VkBuffer overlayPixels) {
    const VkImage target = images_[index];
    output.transition(commands, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    // Every pixel is overwritten, so the image's last contents are not kept.
    // UTA-0653 SS 4.3: from the transfer stage the acquire semaphore is waited
    // at, so the layout change follows the image's release by the presentation
    // engine.
    VkImageMemoryBarrier2 acquired{};
    acquired.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    acquired.srcStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
    acquired.dstStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
    acquired.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    acquired.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    acquired.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    acquired.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    acquired.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    acquired.image = target;
    acquired.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkDependencyInfo dependency{};
    dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency.imageMemoryBarrierCount = 1;
    dependency.pImageMemoryBarriers = &acquired;
    vkCmdPipelineBarrier2(commands, &dependency);
    VkImageBlit blit{};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.srcOffsets[1] = {static_cast<std::int32_t>(output.desc().width),
                          static_cast<std::int32_t>(output.desc().height), 1};
    blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.dstOffsets[1] = {static_cast<std::int32_t>(extent_.width), static_cast<std::int32_t>(extent_.height), 1};
    vkCmdBlitImage(commands, output.handle(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, target,
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_NEAREST);
    if (!overlay.empty() && overlayPixels != VK_NULL_HANDLE) recordOverlay(commands, target, overlay, overlayPixels);
    transitionImage(commands, target, VK_IMAGE_ASPECT_COLOR_BIT, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
}

Result<void> Swapchain::present(VkQueue queue, std::uint32_t index) {
    VkPresentInfoKHR info{};
    info.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    info.swapchainCount = 1;
    info.pSwapchains = &handle_;
    info.pImageIndices = &index;
    const VkSemaphore rendered = rendered_.at(index);
    info.waitSemaphoreCount = 1;
    info.pWaitSemaphores = &rendered;
    const VkResult presented = vkQueuePresentKHR(queue, &info);
    if (presented == VK_ERROR_OUT_OF_DATE_KHR || presented == VK_SUBOPTIMAL_KHR) {
        stale_ = true;
        return {};
    }
    return check(presented, "vkQueuePresentKHR");
}

} // namespace uta::urender
