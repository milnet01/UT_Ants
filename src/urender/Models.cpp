#include "urender/Models.h"

#include "urender/Placement.h"
#include "urender/Tiers.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace uta::urender {
namespace {

Result<Image> uploadPicture(Gpu& gpu, const umodel::Picture& picture, VkFormat format, VkDeviceSize& remaining) {
    const auto w = picture.width, h = picture.height;
    if (!w || !h || w > umodel::MAX_PICTURE_SIDE || h > umodel::MAX_PICTURE_SIDE || picture.rgba.size() != w * h * 4)
        return fail(ErrorCode::InvalidArgument, "Model picture needs RGBA8 pixels, 1 to 2048 a side");
    const auto levels = static_cast<std::uint32_t>(std::bit_width(std::max(w, h)));
    for (std::uint32_t i = 0; i < levels; ++i) {
        const auto bytes = 4 * std::max(1u, w >> i) * std::max(1u, h >> i);
        if (bytes > remaining) return fail(ErrorCode::OutOfMemory, "Model pictures exceed the texture budget");
        remaining -= bytes;
    }
    UTA_TRY(auto staging,
            Buffer::create(gpu, picture.rgba.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, BufferMemory::HostWrite));
    std::memcpy(staging.mapped(), picture.rgba.data(), picture.rgba.size());
    const ImageDesc desc{format, w, h, levels,
                         VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                             VK_IMAGE_USAGE_TRANSFER_SRC_BIT};
    UTA_TRY(auto image, Image::create(gpu, desc));
    UTA_CHECK(gpu.run([&](VkCommandBuffer commands) {
        image.transition(commands, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {w, h, 1};
        vkCmdCopyBufferToImage(commands, staging.handle(), image.handle(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                               &copy);
        if (levels > 1)
            image.generateMips(commands);
        else
            image.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }));
    return image;
}

glm::mat4 localMatrix(const umodel::Transform& pose) {
    const auto& q = pose.rotation;
    const auto rotation = glm::mat4_cast(glm::normalize(glm::quat(q[3], q[0], q[1], q[2])));
    return glm::translate(glm::mat4(1), glm::make_vec3(pose.translation.data())) *
           glm::scale(rotation, glm::make_vec3(pose.scale.data()));
}

gpu::Mat4 matrixOf(const glm::mat4& matrix) {
    gpu::Mat4 out;
    std::memcpy(out.data(), glm::value_ptr(matrix), sizeof(out));
    return out;
}

} // namespace

Models::Upload::~Upload() {
    if (pool) vkDestroyDescriptorPool(device, pool, nullptr);
}

Result<ModelId> Models::add(Gpu& gpu, const Pipelines& pipelines, VkSampler sampler, const umodel::Model& model) {
    if (model.parts.empty() || model.parts.size() > umodel::MAX_PARTS || model.materials.empty() ||
        model.materials.size() > umodel::MAX_MATERIALS)
        return fail(ErrorCode::InvalidArgument, "Model needs 1 to 128 parts and 1 to 32 materials");
    auto upload = std::make_unique<Upload>();
    upload->device = gpu.device();
    upload->materials = model.materials;
    std::vector<umodel::Vertex> vertices;
    for (const auto& part : model.parts) {
        int parent = part.parent;
        for (std::size_t depth = 1; parent != -1; ++depth) {
            if (depth >= umodel::MAX_DEPTH || parent < 0 || static_cast<std::size_t>(parent) >= model.parts.size())
                return fail(ErrorCode::InvalidArgument, "Invalid model parent, cycle or depth over 32");
            parent = model.parts[parent].parent;
        }
        auto& out = upload->parts.emplace_back(Part{part.parent, part.transform, {}});
        for (const auto& mesh : part.meshes) {
            if (mesh.material >= model.materials.size() || mesh.vertices.size() % 3 ||
                mesh.vertices.size() > 3 * umodel::MAX_TRIANGLES - vertices.size())
                return fail(ErrorCode::InvalidArgument,
                            "Model needs valid material indices and at most 300000 complete triangles");
            out.batches.push_back({mesh.material, static_cast<std::uint32_t>(vertices.size()),
                                   static_cast<std::uint32_t>(mesh.vertices.size())});
            vertices.insert(vertices.end(), mesh.vertices.begin(), mesh.vertices.end());
        }
    }
    UTA_TRY(upload->vertices,
            Buffer::upload(gpu, std::as_bytes(std::span(vertices)), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT));
    const auto count = static_cast<std::uint32_t>(model.materials.size());
    const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 3 * count};
    VkDescriptorPoolCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    info.maxSets = count;
    info.poolSizeCount = 1;
    info.pPoolSizes = &size;
    UTA_CHECK(created(vkCreateDescriptorPool(gpu.device(), &info, nullptr, &upload->pool), upload->pool,
                      "vkCreateDescriptorPool (model)"));
    const std::vector layouts(count, pipelines.modelSetLayout());
    VkDescriptorSetAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocation.descriptorPool = upload->pool;
    allocation.descriptorSetCount = count;
    allocation.pSetLayouts = layouts.data();
    upload->sets.resize(count);
    UTA_CHECK(check(vkAllocateDescriptorSets(gpu.device(), &allocation, upload->sets.data()),
                    "vkAllocateDescriptorSets (model)"));

    const umodel::Picture white{1, 1, {255, 255, 255, 255}};
    std::map<std::pair<int, VkFormat>, VkImageView> views;
    VkDeviceSize remaining = TIER_TEXTURE_BUDGET_BYTES - textureBytes_;
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto& m = model.materials[i];
        const std::array indices{m.basePicture, m.metallicRoughnessPicture, m.emissivePicture};
        std::array<VkDescriptorImageInfo, 3> pictures{};
        for (std::size_t j = 0; j < indices.size(); ++j) {
            const int index = indices[j];
            if (index < -1 || (index >= 0 && static_cast<std::size_t>(index) >= model.pictures.size()))
                return fail(ErrorCode::InvalidArgument, "Model material picture index out of range");
            const auto format = j == 1 && index >= 0 ? VK_FORMAT_R8G8B8A8_UNORM : VK_FORMAT_R8G8B8A8_SRGB;
            auto& view = views[{index, format}];
            if (!view) {
                UTA_TRY(auto image, uploadPicture(gpu, index < 0 ? white : model.pictures[index], format, remaining));
                view = image.view();
                upload->pictures.push_back(std::move(image));
            }
            pictures[j] = {sampler, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        }
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = upload->sets[i];
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.descriptorCount = static_cast<std::uint32_t>(pictures.size());
        write.pImageInfo = pictures.data();
        vkUpdateDescriptorSets(gpu.device(), 1, &write, 0, nullptr);
    }
    upload->bytes = TIER_TEXTURE_BUDGET_BYTES - textureBytes_ - remaining;
    textureBytes_ += upload->bytes;
    const ModelId id = next_++;
    uploads_.emplace(id, std::move(upload));
    return id;
}

void Models::set(std::span<const ModelInstance> instances) {
    instances_.assign(instances.begin(), instances.end());
    std::erase_if(instances_, [&](const ModelInstance& instance) { return !uploads_.contains(instance.model); });
    if (empty()) {
        worldDepth_ = 0;
        cut();
    }
}

void Models::remove(ModelId id) {
    const auto it = uploads_.find(id);
    if (it == uploads_.end()) return;
    textureBytes_ -= it->second->bytes;
    uploads_.erase(it);
    std::erase_if(instances_, [id](const ModelInstance& instance) { return instance.model == id; });
    if (empty()) worldDepth_ = 0;
}

Result<void> Models::prepare(const Gpu& gpu, const ubundle::Bundle& bundle, const Camera& camera, VkExtent2D region,
                             std::array<float, 2> jitter, std::uint32_t slot) {
    // UTA-0489: depth increases away from the eye. Even a wall on the near
    // plane must leave room for a held model's own depth tests.
    constexpr float HELD_DEPTH = 1.0f / 65536;
    worldDepth_ = 0;
    jitter_ = jitter;
    draws_.clear();
    current_.clear();
    std::vector<ModelMatrices> matrices;
    for (const auto& instance : instances_) {
        const auto& model = *uploads_.at(instance.model);
        glm::mat4 root(1);
        for (int row = 0; row < 3; ++row)
            for (int column = 0; column < 4; ++column) root[column][row] = instance.worldFromModel[4 * row + column];
        Camera lens = camera;
        if (instance.held) {
            if (!(instance.verticalFovDegrees > 0 && instance.verticalFovDegrees < 180))
                return fail(ErrorCode::InvalidArgument,
                            "Held model needs a vertical field of view between 0 and 180 degrees");
            worldDepth_ = HELD_DEPTH;
            lens.verticalFovDegrees = instance.verticalFovDegrees;
            // Leave room between the eye and the level camera's near plane.
            lens.nearPlane = std::min(camera.nearPlane, 0.01f);
        }
        const auto view = viewOf(instance.held ? Camera{} : camera);
        const auto projection = projectionOf(lens, region.width, region.height);
        const auto clip = multiply(projection, view);
        const auto world = instance.held ? multiply(viewToWorldOf(camera), view) : identity();
        const auto key = std::pair{instance.instanceId, instance.model};
        const auto last = previous_.find(key);
        auto& now = current_[key];
        now.resize(model.parts.size());
        std::vector<glm::mat4> local;
        for (const auto& part : model.parts) local.push_back(localMatrix(part.transform));
        for (const auto& pose : instance.parts) {
            if (pose.part >= local.size())
                return fail(ErrorCode::InvalidArgument, "Model pose part index out of range");
            local[pose.part] = localMatrix(pose.transform);
        }
        for (std::size_t i = 0; i < model.parts.size(); ++i) {
            const auto& part = model.parts[i];
            if (part.batches.empty()) continue;
            auto placed = local[i];
            for (int parent = part.parent; parent >= 0; parent = model.parts[parent].parent)
                placed = local[parent] * placed;
            placed = root * placed;
            const auto transform = matrixOf(placed);
            const auto position = multiply(world, transform);
            now[i] = multiply(clip, transform);
            const auto zone = bundle.rooms ? ubundle::zoneAt(*bundle.rooms, {position[12], position[13], position[14]},
                                                             bundle.zones ? bundle.zones->size() : 1)
                                           : 0u;
            draws_.push_back({&model, &part, static_cast<std::uint32_t>(matrices.size()), zone,
                              instance.emissiveBrightness, instance.held, glm::determinant(glm::mat3(placed)) < 0});
            matrices.push_back({position, now[i], last == previous_.end() ? now[i] : last->second[i]});
        }
    }
    if (matrices.empty()) return {};
    auto& buffer = matrices_[slot];
    const auto bytes = std::as_bytes(std::span(matrices));
    if (buffer.size() < bytes.size()) {
        UTA_TRY(buffer, Buffer::create(gpu, bytes.size(), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, BufferMemory::HostWrite));
    }
    std::memcpy(buffer.mapped(), bytes.data(), bytes.size());
    return {};
}

void Models::record(VkCommandBuffer commands, const Pipelines& pipelines, VkDescriptorSet scene, VkExtent2D region,
                    std::uint32_t slot) const {
    const auto layout = pipelines.modelLayout();
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines.model());
    for (const auto& draw : draws_) {
        VkViewport viewport{0,
                            0,
                            static_cast<float>(region.width),
                            static_cast<float>(region.height),
                            draw.held ? 0.f : worldDepth_,
                            draw.held ? worldDepth_ : 1.f};
        vkCmdSetViewport(commands, 0, 1, &viewport);
        vkCmdSetFrontFace(commands, draw.mirrored ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE);
        const std::array buffers{draw.model->vertices.handle(), matrices_[slot].handle()};
        constexpr std::array<VkDeviceSize, 2> offsets{};
        vkCmdBindVertexBuffers(commands, 0, 2, buffers.data(), offsets.data());
        for (const auto& batch : draw.part->batches) {
            const auto& m = draw.model->materials[batch.material];
            vkCmdSetCullMode(commands, m.twoSided ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT);
            const std::array sets{scene, draw.model->sets[batch.material]};
            vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 2, sets.data(), 0, nullptr);
            ModelConstants constants{
                m.baseColour, m.emissive,         m.alphaCutoff.value_or(-1.f), m.metallic, m.roughness, draw.zone, 0,
                jitter_,      draw.held ? 1u : 0u};
            for (float& value : constants.emissive) value *= draw.brightness;
            vkCmdPushConstants(commands, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                               sizeof(constants), &constants);
            vkCmdDraw(commands, batch.count, 1, batch.first, draw.index);
        }
    }
}

} // namespace uta::urender
