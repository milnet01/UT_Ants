// UTA-0489: model uploads belong to the renderer, independent of the level.

#pragma once

#include "core/Error.h"
#include "umodel/Model.h"
#include "urender/Device.h"
#include "urender/Pipelines.h"
#include "urender/Renderer.h"
#include "urender/Resources.h"
#include "urender/ShaderTypes.h"

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <utility>
#include <span>
#include <vector>

namespace uta::urender {

struct ModelMatrices {
    gpu::Mat4 world, clip, previous;
};

struct ModelConstants {
    std::array<float, 4> base;
    std::array<float, 3> emissive;
    float cutoff, metallic, roughness;
    std::uint32_t zoneIndex, polyFlags;
    std::array<float, 2> jitter;
    std::uint32_t held;
};
static_assert(sizeof(ModelConstants) == 60);

class Models {
public:
    [[nodiscard]] Result<ModelId> add(Gpu& gpu, const Pipelines& pipelines, VkSampler sampler,
                                      const umodel::Model& model);
    void remove(ModelId id);
    void set(std::span<const ModelInstance> instances);
    void cut() { previous_.clear(); }
    [[nodiscard]] bool empty() const { return instances_.empty(); }
    [[nodiscard]] float worldDepth() const { return worldDepth_; }
    [[nodiscard]] Result<void> prepare(const Gpu& gpu, const ubundle::Bundle& bundle, const Camera& camera,
                                       VkExtent2D region, std::array<float, 2> jitter, std::uint32_t slot);
    void record(VkCommandBuffer commands, const Pipelines& pipelines, VkDescriptorSet scene, VkExtent2D region,
                std::uint32_t slot) const;
    void submitted() { previous_.swap(current_); }

private:
    struct Batch {
        std::uint32_t material, first, count;
    };
    struct Part {
        int parent;
        umodel::Transform transform;
        std::vector<Batch> batches;
    };
    struct Upload {
        VkDevice device = VK_NULL_HANDLE;
        VkDescriptorPool pool = VK_NULL_HANDLE;
        std::vector<VkDescriptorSet> sets;
        std::vector<umodel::Material> materials;
        std::vector<Image> pictures;
        VkDeviceSize bytes = 0;
        Buffer vertices;
        std::vector<Part> parts;
        ~Upload();
    };
    struct Draw {
        const Upload* model;
        const Part* part;
        std::uint32_t index, zone;
        float brightness;
        bool held, mirrored;
    };
    using History = std::map<std::pair<std::uint64_t, ModelId>, std::vector<gpu::Mat4>>;
    History previous_, current_;
    std::map<ModelId, std::unique_ptr<Upload>> uploads_;
    ModelId next_ = 1;
    VkDeviceSize textureBytes_ = 0;
    std::vector<ModelInstance> instances_;
    std::vector<Draw> draws_;
    std::array<Buffer, FRAMES_IN_FLIGHT> matrices_;
    std::array<float, 2> jitter_{};
    float worldDepth_ = 0;
};

} // namespace uta::urender
