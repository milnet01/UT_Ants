// The descriptor layouts and the pipelines -- Pipelines.h.

#include "urender/Pipelines.h"

#include "ubundle/Bundle.h"
#include "urender/Geometry.h"
#include "urender/Models.h"
#include "urender/ShaderTypes.h"
#include "urender/Tiers.h"

#include "bloom.frag.spv.h"
#include "cluster.comp.spv.h"
#include "fog_integrate.comp.spv.h"
#include "fog_scatter.comp.spv.h"
#include "fsr_easu.frag.spv.h"
#include "fsr_easu_half.frag.spv.h"
#include "flame.frag.spv.h"
#include "flame.vert.spv.h"
#include "ember.frag.spv.h"
#include "ember.vert.spv.h"
#include "reaction.frag.spv.h"
#include "reaction.vert.spv.h"
#include "blast.frag.spv.h"
#include "blast.vert.spv.h"
#include "contact.frag.spv.h"
#include "corona.frag.spv.h"
#include "corona.vert.spv.h"
#include "mote.frag.spv.h"
#include "mote.vert.spv.h"
#include "model.vert.spv.h"
#include "model.frag.spv.h"
#include "grass.frag.spv.h"
#include "grass.vert.spv.h"
#include "fsr_rcas.frag.spv.h"
#include "fxaa.frag.spv.h"
#include "post.frag.spv.h"
#include "post.vert.spv.h"
#include "scene.frag.spv.h"
#include "scene_refract.frag.spv.h"
#include "scene.vert.spv.h"
#include "shadow.frag.spv.h"
#include "shadow_reduce.comp.spv.h"
#include "shadow.vert.spv.h"
#include "shape.frag.spv.h"
#include "shape.vert.spv.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace uta::urender {

namespace {

/// A ceiling on the texture array however generous the device: a bundle
/// needing more than this is refused rather than bound.
constexpr std::uint32_t TEXTURE_CEILING = 65536;

struct Module {
    VkDevice device = VK_NULL_HANDLE;
    VkShaderModule handle = VK_NULL_HANDLE;
    ~Module() {
        if (handle != VK_NULL_HANDLE) vkDestroyShaderModule(device, handle, nullptr);
    }
};

VkPipelineShaderStageCreateInfo stage(VkShaderStageFlagBits kind, VkShaderModule module) {
    VkPipelineShaderStageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    info.stage = kind;
    info.module = module;
    info.pName = "main";
    return info;
}

/// A descriptor set layout over `bindings`; `next` chains their flags.
Result<void> createSetLayout(VkDevice device, std::span<const VkDescriptorSetLayoutBinding> bindings,
                             VkDescriptorSetLayout& layout, std::string_view call, const void* next = nullptr) {
    VkDescriptorSetLayoutCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    info.pNext = next;
    info.bindingCount = static_cast<std::uint32_t>(bindings.size());
    info.pBindings = bindings.data();
    return created(vkCreateDescriptorSetLayout(device, &info, nullptr, &layout), layout, call);
}

/// A pipeline layout over `sets`, with one push-constant range.
Result<void> createLayout(VkDevice device, std::span<const VkDescriptorSetLayout> sets, VkPushConstantRange range,
                          VkPipelineLayout& layout, std::string_view call) {
    VkPipelineLayoutCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    info.setLayoutCount = static_cast<std::uint32_t>(sets.size());
    info.pSetLayouts = sets.data();
    info.pushConstantRangeCount = 1;
    info.pPushConstantRanges = &range;
    return created(vkCreatePipelineLayout(device, &info, nullptr, &layout), layout, call);
}

/// How many textures one scene set binds: the device's limit, capped.
std::uint32_t textureCapacityOf(VkPhysicalDevice physical) {
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(physical, &properties);
    const VkPhysicalDeviceLimits& limits = properties.limits;
    // A combined image sampler counts against both the sampled-image and the
    // sampler limits; some of each are kept back: the scene set's fixed ones,
    // bound between its buffers and the textures, and the larger of set 1's
    // uses: UTA-0489's three pictures or UTA-0273's scene copy and depth.
    constexpr std::uint32_t RESERVED = (gpu::TEXTURES - gpu::GRASS - 1) + 3;
    // maxPerStageResources counts every resource the fragment stage sees
    // together: the scene set's storage buffers, the ones kept back, the
    // textures and the colour outputs, here bounded by maxColorAttachments
    // (review-code 2026-10-15).
    const std::uint32_t besideTextures = (gpu::GRASS - gpu::FRAME + 1) + limits.maxColorAttachments;
    // A stage too small to hold those and the ones kept back leaves room for them
    // alone, so the capacity is 0 and Frame.cpp refuses every bundle at load
    // rather than binding past the limit.
    const std::uint32_t stageRoom =
        limits.maxPerStageResources >= besideTextures + RESERVED ? limits.maxPerStageResources - besideTextures
                                                                 : RESERVED;
    return std::min({limits.maxPerStageDescriptorSampledImages, limits.maxPerStageDescriptorSamplers,
                     limits.maxDescriptorSetSampledImages, limits.maxDescriptorSetSamplers, stageRoom,
                     TEXTURE_CEILING + RESERVED})
           - RESERVED;
}

/// The device every pipeline here is made on, and the flags it is made with:
/// UTA-0352's statistics capture where the Gpu keeps them, else none.
struct Making {
    VkDevice device = VK_NULL_HANDLE;
    VkPipelineCreateFlags flags = 0;
};

/// A compute pipeline running `module` over `layout`.
Result<void> createCompute(const Making& making, VkPipelineLayout layout, VkShaderModule module,
                           VkPipeline& pipeline, std::string_view call) {
    VkComputePipelineCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    info.flags = making.flags;
    info.stage = stage(VK_SHADER_STAGE_COMPUTE_BIT, module);
    info.layout = layout;
    return created(vkCreateComputePipelines(making.device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline), pipeline,
                   call);
}

/// The states every graphics pipeline here starts from; each builder overrides
/// only what its pass does differently. Depth is tested or-equal -- so the
/// sky's depth at exactly the far plane draws where nothing nearer did -- and
/// written, and applies only where the pass has a depth target. Viewport and
/// scissor are dynamic, set per pass. The front face is left
/// counter-clockwise, Vulkan's zero, unless a builder says otherwise.
struct GraphicsStates {
    VkPipelineVertexInputStateCreateInfo vertexInput{};
    VkPipelineInputAssemblyStateCreateInfo assembly{};
    VkPipelineViewportStateCreateInfo viewport{};
    VkPipelineRasterizationStateCreateInfo raster{};
    VkPipelineMultisampleStateCreateInfo multisample{};
    VkPipelineDepthStencilStateCreateInfo depth{};
    VkPipelineColorBlendStateCreateInfo blend{};
    VkPipelineRenderingCreateInfo rendering{}; ///< dynamic rendering: no VkRenderPass
    std::span<const VkDynamicState> dynamics;
};

constexpr std::array VIEWPORT_AND_SCISSOR = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};

GraphicsStates sharedStates() {
    GraphicsStates states;
    states.vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    states.assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    states.assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    states.viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    states.viewport.viewportCount = 1;
    states.viewport.scissorCount = 1;
    states.raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    states.raster.polygonMode = VK_POLYGON_MODE_FILL;
    states.raster.cullMode = VK_CULL_MODE_NONE;
    states.raster.lineWidth = 1.0f;
    states.multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    states.multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    states.depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    states.depth.depthTestEnable = VK_TRUE;
    states.depth.depthWriteEnable = VK_TRUE;
    states.depth.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    states.blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    states.rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    states.dynamics = VIEWPORT_AND_SCISSOR;
    return states;
}

/// The pipeline `states` describe; `pass` names it in a failure.
Result<VkPipeline> graphicsPipeline(const Making& making, VkPipelineLayout layout,
                                    std::span<const VkPipelineShaderStageCreateInfo> stages,
                                    const GraphicsStates& states, std::string_view pass) {
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = static_cast<std::uint32_t>(states.dynamics.size());
    dynamic.pDynamicStates = states.dynamics.data();

    VkGraphicsPipelineCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    info.pNext = &states.rendering;
    info.flags = making.flags;
    info.stageCount = static_cast<std::uint32_t>(stages.size());
    info.pStages = stages.data();
    info.pVertexInputState = &states.vertexInput;
    info.pInputAssemblyState = &states.assembly;
    info.pViewportState = &states.viewport;
    info.pRasterizationState = &states.raster;
    info.pMultisampleState = &states.multisample;
    info.pDepthStencilState =
        states.rendering.depthAttachmentFormat != VK_FORMAT_UNDEFINED ? &states.depth : nullptr;
    info.pColorBlendState = &states.blend;
    info.pDynamicState = &dynamic;
    info.layout = layout;

    VkPipeline pipeline = VK_NULL_HANDLE;
    UTA_CHECK(check(vkCreateGraphicsPipelines(making.device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline),
                    std::format("vkCreateGraphicsPipelines ({})", pass)));
    return pipeline;
}

/// The formats of the forward targets, in attachment order: colour, velocity
/// and UTA-0053's emission. The opaque, flame and grass passes bind all three.
std::array<VkFormat, 3> forwardFormats(const TargetFormats& formats) noexcept {
    return {formats.hdr, formats.velocity, formats.emission};
}

/// A blend writing all four channels that keeps the target's alpha; the
/// caller sets how colour blends. Nothing reads the alpha: post.frag and
/// bloom.frag take .rgb alone.
VkPipelineColorBlendAttachmentState keepingTargetAlpha() noexcept {
    VkPipelineColorBlendAttachmentState blend{};
    blend.colorWriteMask =
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    blend.blendEnable = VK_TRUE;
    blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
    blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blend.alphaBlendOp = VK_BLEND_OP_ADD;
    return blend;
}

/// One pipeline statistic as text, or nothing for a value JSON cannot hold
/// or a format this does not know; either is left out.
std::optional<std::string> formatted(const VkPipelineExecutableStatisticKHR& value) {
    switch (value.format) {
    case VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_BOOL32_KHR: return value.value.b32 != VK_FALSE ? "1" : "0";
    case VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_INT64_KHR: return std::format("{}", value.value.i64);
    case VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_UINT64_KHR: return std::format("{}", value.value.u64);
    case VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_FLOAT64_KHR:
        if (!std::isfinite(value.value.f64)) return std::nullopt;
        return std::format("{}", value.value.f64);
    default: return std::nullopt;
    }
}

/// How a scene pipeline blends, and scene_'s first index (Pipelines.h).
/// UTA-0273 SS 4.4: Refract is refract_'s, past scene_'s three, and
/// UTA-0054's Edge is cutoutEdge_'s.
enum class Blending : std::uint8_t { Opaque, Translucent, Modulated, Refract, Edge };

struct SceneVariant {
    /// Opaque writes depth; Translucent and Modulated draw in the blended
    /// pass: colour alone, depth tested and not written. UTA-0271: Modulated
    /// multiplies, as UT99 draws PF_Modulated. UTA-0273: Refract draws in the
    /// blended pass too, unblended: its shader blends with the scene copy.
    /// UTA-0054: Edge draws there by its alpha, the share of the pixel covered.
    Blending blending;
    bool twoSided;
    /// UTA-0260: the vertex stage alone, writing depth and no colour.
    bool depthOnly;
    bool model = false;
};

/// scene.frag's specialization constants, in constant_id order.
struct SceneConstants {
    ParallaxSteps parallax;
    VkBool32 waterLook;
    VkBool32 tileVariation; ///< UTA-0180
    VkBool32 caustics;      ///< UTA-0215
    VkBool32 tileShuffle;   ///< UTA-0277
    VkBool32 lightTerms;    ///< UTA-0292: Config::lightTerms
    VkBool32 specular;      ///< UTA-0298
    VkBool32 writesVelocity; ///< UTA-0014 SS 4.11: Config::writesVelocity
    VkBool32 softShadows;   ///< UTA-0296
    VkBool32 fineRelief;    ///< UTA-0054
    VkBool32 cutoutEdge;    ///< UTA-0054: Blending::Edge's shader
    VkBool32 screenReflections; ///< UTA-0045
};

Result<VkPipeline> scenePipeline(const Making& making, VkPipelineLayout layout, const TargetFormats& formats,
                                 VkShaderModule vertex, VkShaderModule fragment, SceneVariant variant,
                                 SceneConstants constants) {
    // UTA-0040 SS 4.4: scene.frag's constant_id 0 and 1, so a tier with no
    // steps compiles the march out. UTA-0089 SS 4.5: constant_id 2, so a tier
    // without the water look compiles it out.
    const std::array entries = {
        VkSpecializationMapEntry{0, offsetof(SceneConstants, parallax) + offsetof(ParallaxSteps, minimum),
                                 sizeof(ParallaxSteps::minimum)},
        VkSpecializationMapEntry{1, offsetof(SceneConstants, parallax) + offsetof(ParallaxSteps, maximum),
                                 sizeof(ParallaxSteps::maximum)},
        VkSpecializationMapEntry{2, offsetof(SceneConstants, waterLook), sizeof(VkBool32)},
        VkSpecializationMapEntry{3, offsetof(SceneConstants, tileVariation), sizeof(VkBool32)}, // UTA-0180
        VkSpecializationMapEntry{4, offsetof(SceneConstants, caustics), sizeof(VkBool32)},      // UTA-0215
        VkSpecializationMapEntry{5, offsetof(SceneConstants, tileShuffle), sizeof(VkBool32)},   // UTA-0277
        VkSpecializationMapEntry{6, offsetof(SceneConstants, lightTerms), sizeof(VkBool32)},    // UTA-0292
        VkSpecializationMapEntry{7, offsetof(SceneConstants, specular), sizeof(VkBool32)},      // UTA-0298
        VkSpecializationMapEntry{8, offsetof(SceneConstants, writesVelocity), sizeof(VkBool32)},
        VkSpecializationMapEntry{9, offsetof(SceneConstants, softShadows), sizeof(VkBool32)}, // UTA-0296
        VkSpecializationMapEntry{10, offsetof(SceneConstants, fineRelief), sizeof(VkBool32)}, // UTA-0054
        VkSpecializationMapEntry{11, offsetof(SceneConstants, cutoutEdge), sizeof(VkBool32)}, // UTA-0054
        VkSpecializationMapEntry{12, offsetof(SceneConstants, screenReflections), sizeof(VkBool32)}, // UTA-0045
    };
    const VkSpecializationInfo specialization{static_cast<std::uint32_t>(entries.size()), entries.data(),
                                              sizeof(constants), &constants};
    std::array stages = {stage(VK_SHADER_STAGE_VERTEX_BIT, vertex), stage(VK_SHADER_STAGE_FRAGMENT_BIT, fragment)};
    stages[1].pSpecializationInfo = &specialization;

    // ubundle::GeometryVertex, uploaded as it is laid out in memory; then a
    // SurfaceVertex, a stream of its own: UTA-0164 SS 4.5's occlusion uv and
    // UTA-0326 SS 4.5's mask chart and texel.
    const std::array bindings = {
        VkVertexInputBindingDescription{0, sizeof(ubundle::GeometryVertex), VK_VERTEX_INPUT_RATE_VERTEX},
        VkVertexInputBindingDescription{1, sizeof(SurfaceVertex), VK_VERTEX_INPUT_RATE_VERTEX},
    };
    const std::array attributes = {
        VkVertexInputAttributeDescription{0, 0, VK_FORMAT_R32G32B32_SFLOAT,
                                          offsetof(ubundle::GeometryVertex, position)},
        VkVertexInputAttributeDescription{1, 0, VK_FORMAT_R32G32B32_SFLOAT,
                                          offsetof(ubundle::GeometryVertex, normal)},
        VkVertexInputAttributeDescription{2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(ubundle::GeometryVertex, u)},
        // UTA-0156 SS 4.4: the vertex's zone, for its ambient light.
        VkVertexInputAttributeDescription{3, 0, VK_FORMAT_R8_UINT, offsetof(ubundle::GeometryVertex, zone)},
        // UTA-0055 SS 4.5: the zone byte and the three sway bytes after it, as
        // one four-byte read; three-byte formats are not widely supported.
        VkVertexInputAttributeDescription{7, 0, VK_FORMAT_R8G8B8A8_UINT, offsetof(ubundle::GeometryVertex, zone)},
        VkVertexInputAttributeDescription{4, 1, VK_FORMAT_R32G32_SFLOAT, offsetof(SurfaceVertex, occlusionUv)},
        VkVertexInputAttributeDescription{5, 1, VK_FORMAT_R32_UINT, offsetof(SurfaceVertex, maskChart)},
        VkVertexInputAttributeDescription{6, 1, VK_FORMAT_R32G32_SFLOAT, offsetof(SurfaceVertex, maskTexel)},
    };
    GraphicsStates states = sharedStates();
    states.vertexInput.vertexBindingDescriptionCount = static_cast<std::uint32_t>(bindings.size());
    states.vertexInput.pVertexBindingDescriptions = bindings.data();
    states.vertexInput.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(attributes.size());
    states.vertexInput.pVertexAttributeDescriptions = attributes.data();
    const std::array modelBindings = {
        VkVertexInputBindingDescription{0, sizeof(umodel::Vertex), VK_VERTEX_INPUT_RATE_VERTEX},
        VkVertexInputBindingDescription{1, sizeof(ModelMatrices), VK_VERTEX_INPUT_RATE_INSTANCE}};
    std::array<VkVertexInputAttributeDescription, 15> modelAttributes{};
    if (variant.model) {
        modelAttributes[0] = {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(umodel::Vertex, position)};
        modelAttributes[1] = {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(umodel::Vertex, normal)};
        modelAttributes[2] = {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(umodel::Vertex, uv)};
        for (std::uint32_t i = 0; i < 12; ++i)
            modelAttributes[i + 3] = {i + 3, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 16 * i};
        states.vertexInput.pVertexBindingDescriptions = modelBindings.data();
        states.vertexInput.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(modelAttributes.size());
        states.vertexInput.pVertexAttributeDescriptions = modelAttributes.data();
    }
    const bool translucent = variant.blending != Blending::Opaque;

    states.raster.cullMode = variant.twoSided ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT;
    // UTA-0109 SS 4.3 winds each triangle so its corners turn about the stored
    // normal; the projection's +Y-down flip makes that clockwise on screen. It is
    // dynamic state, set per draw: a mirrored mover reverses it (Frame.cpp).
    states.raster.frontFace = VK_FRONT_FACE_CLOCKWISE;
    // UTA-0311: a mover's depth is biased away so the level wins a coplanar
    // tie. Dynamic too, set per draw: zero for the level (Frame.cpp).
    states.raster.depthBiasEnable = VK_TRUE;

    // SS 4.5: translucent batches are depth-tested and not depth-written.
    states.depth.depthWriteEnable = translucent ? VK_FALSE : VK_TRUE;

    const VkColorComponentFlags all = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT
                                      | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendAttachmentState opaque{};
    opaque.colorWriteMask = all;
    // UT99's translucency: the surface adds, and hides what is behind it in
    // proportion to its own colour. Order-independent, which matters because
    // a batch is a whole level's run and cannot be sorted.
    VkPipelineColorBlendAttachmentState blended = keepingTargetAlpha();
    blended.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
    blended.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    blended.colorBlendOp = VK_BLEND_OP_ADD;
    // UTA-0271: UT99's modulation multiplies what is behind by the surface.
    // scene.frag outputs the whole factor, so the colour behind takes it once.
    VkPipelineColorBlendAttachmentState modulating = blended;
    modulating.srcColorBlendFactor = VK_BLEND_FACTOR_DST_COLOR;
    modulating.dstColorBlendFactor = VK_BLEND_FACTOR_ZERO;
    VkPipelineColorBlendAttachmentState covering = blended;
    covering.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    covering.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;

    // The opaque pass writes colour, velocity (zero while
    // Config::writesVelocity is off) and UTA-0053's emission; the
    // translucent pass binds the colour attachment alone, which is how it writes
    // no velocity (SS 4.11).
    const std::array opaqueAttachments = {opaque, opaque, opaque};
    if (variant.depthOnly) {
        states.blend.attachmentCount = 0;
    } else if (translucent) {
        states.blend.attachmentCount = 1;
        states.blend.pAttachments = variant.blending == Blending::Modulated ? &modulating
                                    : variant.blending == Blending::Refract ? &opaque
                                    : variant.blending == Blending::Edge    ? &covering
                                                                            : &blended;
    } else {
        states.blend.attachmentCount = static_cast<std::uint32_t>(opaqueAttachments.size());
        states.blend.pAttachments = opaqueAttachments.data();
    }

    // Front face is core dynamic state from Vulkan 1.3 (VK_EXT_extended_dynamic_state
    // was promoted), so it needs no feature beyond SS 4.4's.
    static constexpr std::array dynamics = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR,
                                            VK_DYNAMIC_STATE_FRONT_FACE, VK_DYNAMIC_STATE_DEPTH_BIAS};
    states.dynamics = dynamics;
    static constexpr std::array modelDynamics = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR,
                                                 VK_DYNAMIC_STATE_FRONT_FACE, VK_DYNAMIC_STATE_CULL_MODE};
    if (variant.model) {
        states.raster.depthBiasEnable = VK_FALSE;
        states.dynamics = modelDynamics;
    }

    // UTA-0053: the opaque pass also writes emission, for the bloom chain.
    const std::array colourFormats = forwardFormats(formats);
    states.rendering.colorAttachmentCount = variant.depthOnly ? 0
                                            : translucent     ? 1
                                                              : static_cast<std::uint32_t>(colourFormats.size());
    states.rendering.pColorAttachmentFormats = colourFormats.data();
    states.rendering.depthAttachmentFormat = formats.depth;

    // UTA-0260: depth alone needs no fragment stage, and the vertex stage is
    // the forward pass's own, so both passes place a surface at one depth.
    const std::span<const VkPipelineShaderStageCreateInfo> drawn(stages.data(), variant.depthOnly ? 1 : stages.size());
    return graphicsPipeline(making, layout, drawn, states, "scene");
}

/// UTA-0263 SS 4.4's camera-facing flames: no vertex input -- flame.vert
/// builds each quad from its instance -- both faces, depth-tested and not
/// written, and additive into colour and emission. The pass binds all three
/// forward targets, so its formats match the opaque pass. UTA-0321's coronas
/// are drawn the same way, from instance-rate records: `input` says how. They
/// are not depth-tested (`depthTested` false): UTA-0511's corona.vert dims the
/// whole glow by how much of its light the depth leaves visible. `premultiplied`
/// (UTA-0470's blasts) lets a fragment's alpha hide what lies behind it.
Result<VkPipeline> flamePipeline(const Making& making, VkPipelineLayout layout, const TargetFormats& formats,
                                 VkShaderModule vertex, VkShaderModule fragment,
                                 const VkPipelineVertexInputStateCreateInfo* input = nullptr,
                                 bool depthTested = true, bool premultiplied = false) {
    const std::array stages = {stage(VK_SHADER_STAGE_VERTEX_BIT, vertex), stage(VK_SHADER_STAGE_FRAGMENT_BIT, fragment)};

    GraphicsStates states = sharedStates();
    if (input != nullptr) states.vertexInput = *input;
    states.raster.frontFace = VK_FRONT_FACE_CLOCKWISE;
    states.depth.depthWriteEnable = VK_FALSE;
    if (!depthTested) states.depth.depthTestEnable = VK_FALSE;

    VkPipelineColorBlendAttachmentState additive = keepingTargetAlpha();
    additive.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
    additive.dstColorBlendFactor = premultiplied ? VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA : VK_BLEND_FACTOR_ONE;
    additive.colorBlendOp = VK_BLEND_OP_ADD;
    // One state for all three: independentBlend is not enabled. Velocity is
    // added too, and flame.frag writes 0 there, so it stays exactly as it was.
    const std::array attachments = {additive, additive, additive};
    states.blend.attachmentCount = static_cast<std::uint32_t>(attachments.size());
    states.blend.pAttachments = attachments.data();

    const std::array colourFormats = forwardFormats(formats);
    states.rendering.colorAttachmentCount = static_cast<std::uint32_t>(colourFormats.size());
    states.rendering.pColorAttachmentFormats = colourFormats.data();
    states.rendering.depthAttachmentFormat = formats.depth;
    return graphicsPipeline(making, layout, stages, states, "flame");
}

/// UTA-0293 SS 4.4's grass: no vertex input -- grass.vert builds each blade
/// from its clump -- both faces, opaque, writing depth and all three forward
/// targets, as the opaque pass does.
Result<VkPipeline> grassPipeline(const Making& making, VkPipelineLayout layout, const TargetFormats& formats,
                                 VkShaderModule vertex, VkShaderModule fragment, VkBool32 writesVelocity) {
    // constant_id 0 of both stages: Config::writesVelocity (UTA-0014 SS 4.11).
    const VkSpecializationMapEntry entry{0, 0, sizeof(VkBool32)};
    const VkSpecializationInfo specialization{1, &entry, sizeof(writesVelocity), &writesVelocity};
    std::array stages = {stage(VK_SHADER_STAGE_VERTEX_BIT, vertex), stage(VK_SHADER_STAGE_FRAGMENT_BIT, fragment)};
    stages[0].pSpecializationInfo = &specialization;
    stages[1].pSpecializationInfo = &specialization;

    GraphicsStates states = sharedStates();
    states.raster.cullMode = VK_CULL_MODE_NONE;
    states.depth.depthWriteEnable = VK_TRUE;

    VkPipelineColorBlendAttachmentState opaque{};
    opaque.colorWriteMask =
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    const std::array attachments = {opaque, opaque, opaque};
    states.blend.attachmentCount = static_cast<std::uint32_t>(attachments.size());
    states.blend.pAttachments = attachments.data();

    const std::array colourFormats = forwardFormats(formats);
    states.rendering.colorAttachmentCount = static_cast<std::uint32_t>(colourFormats.size());
    states.rendering.pColorAttachmentFormats = colourFormats.data();
    states.rendering.depthAttachmentFormat = formats.depth;
    return graphicsPipeline(making, layout, stages, states, "grass");
}

/// UTA-0019 SS 4.8's stand-in shapes: ShapeInstance records at instance rate
/// and no per-vertex input -- shape.vert makes each kind's mesh -- into the
/// colour target alone, depth-tested against the level. The back faces are
/// culled, so a shape that blends covers each pixel once. `blended` writes no
/// depth and mixes by alpha; otherwise depth is written, so one opaque shape
/// hides another behind it whatever their order. The target's alpha is kept,
/// as the translucent pass keeps it.
Result<VkPipeline> shapePipeline(const Making& making, VkPipelineLayout layout, const TargetFormats& formats,
                                 VkShaderModule vertex, VkShaderModule fragment, bool blended) {
    const std::array stages = {stage(VK_SHADER_STAGE_VERTEX_BIT, vertex), stage(VK_SHADER_STAGE_FRAGMENT_BIT, fragment)};
    const VkVertexInputBindingDescription binding{0, sizeof(gpu::ShapeInstance), VK_VERTEX_INPUT_RATE_INSTANCE};
    const std::array attributes = {
        VkVertexInputAttributeDescription{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(gpu::ShapeInstance, a)},
        VkVertexInputAttributeDescription{1, 0, VK_FORMAT_R32_UINT, offsetof(gpu::ShapeInstance, kind)},
        VkVertexInputAttributeDescription{2, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(gpu::ShapeInstance, b)},
        VkVertexInputAttributeDescription{3, 0, VK_FORMAT_R32_SFLOAT, offsetof(gpu::ShapeInstance, radius)},
        VkVertexInputAttributeDescription{4, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(gpu::ShapeInstance, colour)},
        VkVertexInputAttributeDescription{5, 0, VK_FORMAT_R32_SFLOAT, offsetof(gpu::ShapeInstance, halfHeight)},
    };
    GraphicsStates states = sharedStates();
    states.vertexInput.vertexBindingDescriptionCount = 1;
    states.vertexInput.pVertexBindingDescriptions = &binding;
    states.vertexInput.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(attributes.size());
    states.vertexInput.pVertexAttributeDescriptions = attributes.data();
    states.raster.cullMode = VK_CULL_MODE_BACK_BIT;
    // shape.vert winds every triangle one way about its outward normal; seen
    // through this renderer's view and projection, that is clockwise.
    states.raster.frontFace = VK_FRONT_FACE_CLOCKWISE;
    states.depth.depthWriteEnable = blended ? VK_FALSE : VK_TRUE;
    states.rendering.depthAttachmentFormat = formats.depth;
    if (fragment == VK_NULL_HANDLE)
        return graphicsPipeline(making, layout, std::span(stages).first(1), states, "shape depth");

    VkPipelineColorBlendAttachmentState over = keepingTargetAlpha();
    over.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    over.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    over.colorBlendOp = VK_BLEND_OP_ADD;
    states.blend.attachmentCount = 1;
    states.blend.pAttachments = &over;

    states.rendering.colorAttachmentCount = 1;
    states.rendering.pColorAttachmentFormats = &formats.hdr;
    return graphicsPipeline(making, layout, stages, states, blended ? "shape blended" : "shape");
}

/// SS 4.8's tile pass. Both faces cast -- a shadow must not leak through a
/// wall seen edge-on from its back -- and a slope-scaled rasterisation depth
/// bias is what keeps a lit surface from shadowing itself. shadows.glsl applies
/// no normal offset. A `fragment` of VK_NULL_HANDLE builds it with no fragment
/// stage, for the draws with no holes to cut (UTA-0585).
Result<VkPipeline> shadowPipeline(const Making& making, VkPipelineLayout layout, VkFormat depthFormat,
                                  VkShaderModule vertex, VkShaderModule fragment) {
    const std::array stages = {stage(VK_SHADER_STAGE_VERTEX_BIT, vertex),
                               stage(VK_SHADER_STAGE_FRAGMENT_BIT, fragment)};
    const VkVertexInputBindingDescription binding{0, sizeof(ubundle::GeometryVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    const std::array attributes = {
        VkVertexInputAttributeDescription{0, 0, VK_FORMAT_R32G32B32_SFLOAT,
                                          offsetof(ubundle::GeometryVertex, position)},
        VkVertexInputAttributeDescription{1, 0, VK_FORMAT_R32G32B32_SFLOAT,
                                          offsetof(ubundle::GeometryVertex, normal)},
        VkVertexInputAttributeDescription{2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(ubundle::GeometryVertex, u)},
    };
    GraphicsStates states = sharedStates();
    states.vertexInput.vertexBindingDescriptionCount = 1;
    states.vertexInput.pVertexBindingDescriptions = &binding;
    states.vertexInput.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(attributes.size());
    states.vertexInput.pVertexAttributeDescriptions = attributes.data();
    states.raster.depthBiasEnable = VK_TRUE;
    states.raster.depthBiasConstantFactor = 1.25f;
    states.raster.depthBiasSlopeFactor = 1.75f;
    states.rendering.depthAttachmentFormat = depthFormat;
    const bool solid = fragment == VK_NULL_HANDLE;
    const std::span<const VkPipelineShaderStageCreateInfo> drawn(stages.data(), solid ? 1 : stages.size());
    return graphicsPipeline(making, layout, drawn, states, solid ? "shadow solid" : "shadow");
}

/// A full-target pass. `additive` adds into what the target holds -- UTA-0053's
/// bloom upsample -- where every other use replaces it.
Result<VkPipeline> postPipeline(const Making& making, VkPipelineLayout layout, VkFormat output, VkShaderModule vertex,
                                VkShaderModule fragment, bool additive = false) {
    const std::array stages = {stage(VK_SHADER_STAGE_VERTEX_BIT, vertex),
                               stage(VK_SHADER_STAGE_FRAGMENT_BIT, fragment)};
    GraphicsStates states = sharedStates();
    VkPipelineColorBlendAttachmentState attachment{};
    attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT
                                | VK_COLOR_COMPONENT_A_BIT;
    if (additive) {
        attachment.blendEnable = VK_TRUE;
        attachment.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        attachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
        attachment.colorBlendOp = VK_BLEND_OP_ADD;
        // The source's alpha replaces the target's. Nothing reads it:
        // bloom.frag writes 1 and takes .rgb alone, as post.frag does.
        attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        attachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        attachment.alphaBlendOp = VK_BLEND_OP_ADD;
    }
    states.blend.attachmentCount = 1;
    states.blend.pAttachments = &attachment;
    states.rendering.colorAttachmentCount = 1;
    states.rendering.pColorAttachmentFormats = &output;
    return graphicsPipeline(making, layout, stages, states, "post");
}

} // namespace

Result<VkShaderModule> shaderModule(VkDevice device, std::span<const std::uint32_t> words) {
    VkShaderModuleCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    info.codeSize = words.size_bytes();
    info.pCode = words.data();
    VkShaderModule module = VK_NULL_HANDLE;
    UTA_CHECK(check(vkCreateShaderModule(device, &info, nullptr, &module), "vkCreateShaderModule"));
    return module;
}

/// What making a pipeline that shares scene.frag takes. Those are nearly all
/// the time a renderer takes to make on a CPU driver, so a test makes only the
/// ones it draws with (UTA-0722).
struct Pipelines::SceneMaker {
    Making making;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    TargetFormats formats;
    SceneConstants constants{}; ///< the plain ones; `make` sets a variant's own
    Module vertex, fragment;
    Module refractFragment; ///< UTA-0273: null below Ultra
    Result<void> failure;   ///< the first `filled` met

    /// The pipeline `variant` describes, with highlights where `glossy`.
    [[nodiscard]] Result<VkPipeline> make(SceneVariant variant, bool glossy) const {
        SceneConstants own = constants;
        // UTA-0451: highlights cost every fragment of a pipeline that compiles
        // them, in registers, whether or not it shows one; so only glossy
        // materials draw with them.
        own.specular = glossy ? VK_TRUE : VK_FALSE;
        own.cutoutEdge = variant.blending == Blending::Edge ? VK_TRUE : VK_FALSE;
        const VkShaderModule shader =
            variant.blending == Blending::Refract ? refractFragment.handle : fragment.handle;
        return scenePipeline(making, layout, formats, vertex.handle, shader, variant, own);
    }

    /// `slot`, made now if it is empty; null once any has failed.
    [[nodiscard]] VkPipeline filled(VkPipeline& slot, SceneVariant variant, bool glossy) {
        if (slot != VK_NULL_HANDLE || !failure) return slot;
        const Result<VkPipeline> made = make(variant, glossy);
        if (made) slot = *made;
        else failure = std::unexpected(made.error());
        return slot;
    }
};

Pipelines::Pipelines() = default;

Result<std::unique_ptr<Pipelines>> Pipelines::create(const Gpu& gpu, const TargetFormats& formats, Tier tier,
                                                     bool lightTerms, bool specular, bool writesVelocity,
                                                     bool onDemand) {
    std::unique_ptr<Pipelines> p(new Pipelines());
    p->device_ = gpu.device();
    p->captured_ = gpu.capturesShaderStatistics();
    p->halfPrecision_ = gpu.halfPrecision();
    p->textureCapacity_ = textureCapacityOf(gpu.physical());
    p->formats_ = formats;
    UTA_CHECK(p->createSceneSet());
    UTA_CHECK(p->createPostSet());
    UTA_CHECK(p->createScenePipelines(formats, tier, lightTerms, specular, writesVelocity,
                                      onDemand && !p->captured_));
    // The output stage and the bloom chain share post.vert.
    Module postVertex{p->device_};
    UTA_TRY(postVertex.handle, shaderModule(p->device_, post_vert_spv));
    UTA_CHECK(p->createOutputPipelines(formats, postVertex.handle));
    UTA_CHECK(p->createBloomChain(formats, postVertex.handle));
    if (enabled(Feature::ContactShade, tier)) { // UTA-0054
        Module contactFragment{p->device_};
        UTA_TRY(contactFragment.handle, shaderModule(p->device_, contact_frag_spv));
        UTA_TRY(p->contact_, postPipeline({p->device_, p->createFlags()}, p->sceneLayout_, formats.contact,
                                          postVertex.handle, contactFragment.handle));
    }
    UTA_CHECK(p->createClusters());
    UTA_CHECK(p->createFog());
    UTA_CHECK(p->createShadow(formats));
    UTA_CHECK(p->createShapes(formats, p->highlights_ && !lightTerms && enabled(Feature::ScreenReflections, tier)));
    return p;
}

VkPipelineCreateFlags Pipelines::createFlags() const noexcept {
    return captured_ ? VkPipelineCreateFlags{VK_PIPELINE_CREATE_CAPTURE_STATISTICS_BIT_KHR} : VkPipelineCreateFlags{0};
}

/// The scene set every scene, cluster, fog and shadow pass binds, and the
/// scene passes' layout over it.
Result<void> Pipelines::createSceneSet() {
    const VkShaderStageFlags everyStage =
        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
    std::array<VkDescriptorSetLayoutBinding, gpu::TEXTURES + 1> bindings{};
    std::array<VkDescriptorBindingFlags, gpu::TEXTURES + 1> bindingFlags{};
    for (std::uint32_t i = gpu::FRAME; i <= gpu::GRASS; ++i)
        bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, everyStage, nullptr};
    // UTA-0015: the fog's first stage reads shadows too.
    bindings[gpu::SHADOW_ATLAS] = {gpu::SHADOW_ATLAS, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                                   VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[gpu::FOG_VOLUME] = {gpu::FOG_VOLUME, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                                 VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    bindings[gpu::SHADOW_DEPTHS] = {gpu::SHADOW_DEPTHS, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                                    VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    bindings[gpu::SUN_SHADOW_ATLAS] = {gpu::SUN_SHADOW_ATLAS, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                                       VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    bindings[gpu::ROOM_PICTURES] = {gpu::ROOM_PICTURES, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                                    VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    bindings[gpu::TEXTURES] = {gpu::TEXTURES, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, textureCapacity_,
                               VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    // descriptorBindingPartiallyBound is what lets an absent :emit slot go
    // unbound; the variable count is what sizes the array to the bundle.
    bindingFlags[gpu::TEXTURES] =
        VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT;
    VkDescriptorSetLayoutBindingFlagsCreateInfo flagInfo{};
    flagInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;
    flagInfo.bindingCount = static_cast<std::uint32_t>(bindingFlags.size());
    flagInfo.pBindingFlags = bindingFlags.data();
    UTA_CHECK(createSetLayout(device_, bindings, sceneSetLayout_, "vkCreateDescriptorSetLayout (scene)", &flagInfo));
    // UTA-0273 SS 4.3: set 1, the scene copy and the depth, which only the
    // refracting pipelines' shader declares, and UTA-0511's coronas the depth
    // in their vertex shader. A set of its own because the texture array, of
    // variable count, must stay the last binding of set 0.
    const std::array refractBindings = {
        VkDescriptorSetLayoutBinding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
                                     nullptr},
        VkDescriptorSetLayoutBinding{1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                                     VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
    };
    UTA_CHECK(createSetLayout(device_, refractBindings, refractSetLayout_, "vkCreateDescriptorSetLayout (refract)"));
    const std::array sets = {sceneSetLayout_, refractSetLayout_};
    return createLayout(device_, sets,
                        {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(gpu::DrawConstants)},
                        sceneLayout_, "vkCreatePipelineLayout (scene)");
}

/// The output stage's set and layout. Binding 0 is the pass's source;
/// binding 1 is UTA-0053's bloom, which only post.frag reads.
Result<void> Pipelines::createPostSet() {
    const std::array postBindings = {
        VkDescriptorSetLayoutBinding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
                                     nullptr},
        VkDescriptorSetLayoutBinding{1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
                                     nullptr},
    };
    UTA_CHECK(createSetLayout(device_, postBindings, postSetLayout_, "vkCreateDescriptorSetLayout (post)"));
    return createLayout(device_, std::span(&postSetLayout_, 1),
                        {VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(gpu::PostConstants)}, postLayout_,
                        "vkCreatePipelineLayout (post)");
}

/// The forward pass's six scene pipelines and, where highlights are on,
/// UTA-0451's six glossy ones; UTA-0054's cut-out edges from Medium;
/// UTA-0273's two refracting ones at Ultra; two depth pipelines (UTA-0260); UTA-0263's flames, UTA-0215's water specks and
/// UTA-0321's coronas; UTA-0291's embers and UTA-0280's reactions from Medium;
/// and UTA-0293's grass from High. UTA-0722: `onDemand` leaves the ones that
/// share scene.frag -- scene, glossy, edge and refracting -- to their first use.
Result<void> Pipelines::createScenePipelines(const TargetFormats& formats, Tier tier, bool lightTerms,
                                             bool specular, bool writesVelocity, bool onDemand) {
    const Making making{device_, createFlags()};
    const SceneConstants sceneConstants{parallaxStepsOf(tier),
                                        enabled(Feature::WaterLook, tier) ? VK_TRUE : VK_FALSE,
                                        enabled(Feature::TileVariation, tier) ? VK_TRUE : VK_FALSE,
                                        enabled(Feature::Caustics, tier) ? VK_TRUE : VK_FALSE,
                                        enabled(Feature::TileShuffle, tier) ? VK_TRUE : VK_FALSE,
                                        lightTerms ? VK_TRUE : VK_FALSE,
                                        VK_FALSE,
                                        writesVelocity ? VK_TRUE : VK_FALSE,
                                        enabled(Feature::SoftShadows, tier) ? VK_TRUE : VK_FALSE,
                                        enabled(Feature::FineRelief, tier) ? VK_TRUE : VK_FALSE,
                                        VK_FALSE,
                                        enabled(Feature::ScreenReflections, tier) ? VK_TRUE : VK_FALSE};
    highlights_ = specular && enabled(Feature::Specular, tier);
    softCutouts_ = enabled(Feature::SoftCutouts, tier); // UTA-0054
    refracts_ = enabled(Feature::WaterRefraction, tier); // UTA-0273 SS 4.5
    sceneMaker_ = std::unique_ptr<SceneMaker>(
        new SceneMaker{making, sceneLayout_, formats, sceneConstants, {device_}, {device_}, {device_}, {}});
    SceneMaker& maker = *sceneMaker_;
    UTA_TRY(maker.vertex.handle, shaderModule(device_, scene_vert_spv));
    UTA_TRY(maker.fragment.handle, shaderModule(device_, scene_frag_spv));
    if (refracts_) {
        UTA_TRY(maker.refractFragment.handle, shaderModule(device_, scene_refract_frag_spv));
    }
    for (const bool twoSided : {false, true}) {
        UTA_TRY(depth_[twoSided],
                maker.make({.blending = Blending::Opaque, .twoSided = twoSided, .depthOnly = true}, false));
    }
    if (!onDemand) {
        for (const std::uint32_t sides : {0u, gpu::PF_TWO_SIDED}) {
            for (const bool glossy : {false, true}) {
                if (glossy && !highlights_) continue;
                for (const std::uint32_t blending : {0u, gpu::PF_TRANSLUCENT, gpu::PF_MODULATED})
                    (void)sceneFor(blending | sides, glossy);
                (void)cutoutEdgeFor(sides, glossy);
            }
            (void)refractFor(sides);
        }
        UTA_CHECK(sceneFailure());
        sceneMaker_.reset();
    }
    // UTA-0263 SS 4.4.
    Module flameVertex{device_}, flameFragment{device_};
    UTA_TRY(flameVertex.handle, shaderModule(device_, flame_vert_spv));
    UTA_TRY(flameFragment.handle, shaderModule(device_, flame_frag_spv));
    UTA_TRY(flame_, flamePipeline(making, sceneLayout_, formats, flameVertex.handle, flameFragment.handle));
    // UTA-0291: below Medium nothing draws embers, so nothing is made.
    if (enabled(Feature::Embers, tier)) {
        Module emberVertex{device_}, emberFragment{device_};
        UTA_TRY(emberVertex.handle, shaderModule(device_, ember_vert_spv));
        UTA_TRY(emberFragment.handle, shaderModule(device_, ember_frag_spv));
        UTA_TRY(ember_, flamePipeline(making, sceneLayout_, formats, emberVertex.handle, emberFragment.handle, nullptr,
                                      true, true));
    }
    // UTA-0280: bubbling liquids, from ReactionPoint records at instance rate.
    if (enabled(Feature::LiquidReactions, tier)) {
        const VkVertexInputBindingDescription binding{0, sizeof(gpu::ReactionPoint), VK_VERTEX_INPUT_RATE_INSTANCE};
        const std::array attributes = {
            VkVertexInputAttributeDescription{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(gpu::ReactionPoint, location)},
            VkVertexInputAttributeDescription{1, 0, VK_FORMAT_R32_UINT, offsetof(gpu::ReactionPoint, material)},
            VkVertexInputAttributeDescription{2, 0, VK_FORMAT_R32_UINT, offsetof(gpu::ReactionPoint, unlit)},
        };
        VkPipelineVertexInputStateCreateInfo input = sharedStates().vertexInput;
        input.vertexBindingDescriptionCount = 1;
        input.pVertexBindingDescriptions = &binding;
        input.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(attributes.size());
        input.pVertexAttributeDescriptions = attributes.data();
        Module vertex{device_}, fragment{device_};
        UTA_TRY(vertex.handle, shaderModule(device_, reaction_vert_spv));
        UTA_TRY(fragment.handle, shaderModule(device_, reaction_frag_spv));
        UTA_TRY(reaction_,
                flamePipeline(making, sceneLayout_, formats, vertex.handle, fragment.handle, &input, true, true));
    }
    // UTA-0215: the water's specks are drawn as the flames are.
    Module moteVertex{device_}, moteFragment{device_};
    UTA_TRY(moteVertex.handle, shaderModule(device_, mote_vert_spv));
    UTA_TRY(moteFragment.handle, shaderModule(device_, mote_frag_spv));
    UTA_TRY(mote_, flamePipeline(making, sceneLayout_, formats, moteVertex.handle, moteFragment.handle));
    // UTA-0321: the lights' coronas, from CoronaInstance records at instance rate.
    const VkVertexInputBindingDescription coronaBinding{0, sizeof(gpu::CoronaInstance), VK_VERTEX_INPUT_RATE_INSTANCE};
    const std::array coronaAttributes = {
        VkVertexInputAttributeDescription{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(gpu::CoronaInstance, location)},
        VkVertexInputAttributeDescription{1, 0, VK_FORMAT_R32_SFLOAT, offsetof(gpu::CoronaInstance, scale)},
        VkVertexInputAttributeDescription{2, 0, VK_FORMAT_R32_UINT, offsetof(gpu::CoronaInstance, hue)},
        VkVertexInputAttributeDescription{3, 0, VK_FORMAT_R32_UINT, offsetof(gpu::CoronaInstance, saturation)},
        VkVertexInputAttributeDescription{4, 0, VK_FORMAT_R32_UINT, offsetof(gpu::CoronaInstance, brightness)},
        VkVertexInputAttributeDescription{5, 0, VK_FORMAT_R32_SFLOAT, offsetof(gpu::CoronaInstance, strength)},
        VkVertexInputAttributeDescription{6, 0, VK_FORMAT_R32_UINT, offsetof(gpu::CoronaInstance, material)},
    };
    VkPipelineVertexInputStateCreateInfo coronaInput = sharedStates().vertexInput;
    coronaInput.vertexBindingDescriptionCount = 1;
    coronaInput.pVertexBindingDescriptions = &coronaBinding;
    coronaInput.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(coronaAttributes.size());
    coronaInput.pVertexAttributeDescriptions = coronaAttributes.data();
    Module coronaVertex{device_}, coronaFragment{device_};
    UTA_TRY(coronaVertex.handle, shaderModule(device_, corona_vert_spv));
    UTA_TRY(coronaFragment.handle, shaderModule(device_, corona_frag_spv));
    UTA_TRY(corona_,
            flamePipeline(making, sceneLayout_, formats, coronaVertex.handle, coronaFragment.handle, &coronaInput,
                          false));
    // UTA-0470: explosions, from BlastInstance records at instance rate.
    const VkVertexInputBindingDescription blastBinding{0, sizeof(gpu::BlastInstance), VK_VERTEX_INPUT_RATE_INSTANCE};
    const std::array blastAttributes = {
        VkVertexInputAttributeDescription{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(gpu::BlastInstance, centre)},
        VkVertexInputAttributeDescription{1, 0, VK_FORMAT_R32_SFLOAT, offsetof(gpu::BlastInstance, radius)},
        VkVertexInputAttributeDescription{2, 0, VK_FORMAT_R32_SFLOAT, offsetof(gpu::BlastInstance, age)},
        VkVertexInputAttributeDescription{3, 0, VK_FORMAT_R32_UINT, offsetof(gpu::BlastInstance, look)},
        VkVertexInputAttributeDescription{4, 0, VK_FORMAT_R32_UINT, offsetof(gpu::BlastInstance, seed)},
        VkVertexInputAttributeDescription{5, 0, VK_FORMAT_R32_SFLOAT, offsetof(gpu::BlastInstance, gain)},
        VkVertexInputAttributeDescription{6, 0, VK_FORMAT_R32_UINT, offsetof(gpu::BlastInstance, zone)},
    };
    VkPipelineVertexInputStateCreateInfo blastInput = sharedStates().vertexInput;
    blastInput.vertexBindingDescriptionCount = 1;
    blastInput.pVertexBindingDescriptions = &blastBinding;
    blastInput.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(blastAttributes.size());
    blastInput.pVertexAttributeDescriptions = blastAttributes.data();
    Module blastVertex{device_}, blastFragment{device_};
    UTA_TRY(blastVertex.handle, shaderModule(device_, blast_vert_spv));
    UTA_TRY(blastFragment.handle, shaderModule(device_, blast_frag_spv));
    UTA_TRY(blast_, flamePipeline(making, sceneLayout_, formats, blastVertex.handle, blastFragment.handle, &blastInput,
                                  true, true));
    // UTA-0293 SS 4.6: below High nothing draws grass, so nothing is made.
    if (enabled(Feature::Grass, tier)) {
        Module grassVertex{device_}, grassFragment{device_};
        UTA_TRY(grassVertex.handle, shaderModule(device_, grass_vert_spv));
        UTA_TRY(grassFragment.handle, shaderModule(device_, grass_frag_spv));
        UTA_TRY(grass_, grassPipeline(making, sceneLayout_, formats, grassVertex.handle, grassFragment.handle,
                                       writesVelocity ? VK_TRUE : VK_FALSE));
    }
    return {};
}

/// The output stage: post.frag into the output, UTA-0154's FSR 1 stages and
/// UTA-0053's FXAA. The upscale input, FXAA's copy of it and EASU's output are
/// display-format images; RCAS and the other FXAA write the output.
Result<void> Pipelines::createOutputPipelines(const TargetFormats& formats, VkShaderModule postVertex) {
    const Making making{device_, createFlags()};
    Module postFragment{device_}, easuFragment{device_}, rcasFragment{device_}, fxaaFragment{device_};
    UTA_TRY(postFragment.handle, shaderModule(device_, post_frag_spv));
    std::span<const std::uint32_t> easuSpirv = fsr_easu_frag_spv;
    if (halfPrecision_) easuSpirv = fsr_easu_half_frag_spv; // UTA-0586: FSR 1's 16-bit path
    UTA_TRY(easuFragment.handle, shaderModule(device_, easuSpirv));
    UTA_TRY(rcasFragment.handle, shaderModule(device_, fsr_rcas_frag_spv));
    UTA_TRY(fxaaFragment.handle, shaderModule(device_, fxaa_frag_spv));
    UTA_TRY(post_, postPipeline(making, postLayout_, formats.output, postVertex, postFragment.handle));
    UTA_TRY(upscaleInput_, postPipeline(making, postLayout_, formats.display, postVertex, postFragment.handle));
    UTA_TRY(easu_, postPipeline(making, postLayout_, formats.display, postVertex, easuFragment.handle));
    UTA_TRY(rcas_, postPipeline(making, postLayout_, formats.output, postVertex, rcasFragment.handle));
    UTA_TRY(fxaa_, postPipeline(making, postLayout_, formats.output, postVertex, fxaaFragment.handle));
    UTA_TRY(fxaaToDisplay_, postPipeline(making, postLayout_, formats.display, postVertex, fxaaFragment.handle));
    return {};
}

/// UTA-0053's bloom chain: one sampled source per set, BloomConstants
/// pushed, a downsample that replaces and an upsample that adds.
Result<void> Pipelines::createBloomChain(const TargetFormats& formats, VkShaderModule postVertex) {
    const Making making{device_, createFlags()};
    const VkDescriptorSetLayoutBinding sourceBinding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                                                     VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    UTA_CHECK(createSetLayout(device_, std::span(&sourceBinding, 1), bloomSetLayout_,
                              "vkCreateDescriptorSetLayout (bloom)"));
    UTA_CHECK(createLayout(device_, std::span(&bloomSetLayout_, 1),
                           {VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(gpu::BloomConstants)}, bloomLayout_,
                           "vkCreatePipelineLayout (bloom)"));
    Module bloomFragment{device_};
    UTA_TRY(bloomFragment.handle, shaderModule(device_, bloom_frag_spv));
    UTA_TRY(bloomDownsample_, postPipeline(making, bloomLayout_, formats.emission, postVertex, bloomFragment.handle));
    UTA_TRY(bloomUpsample_,
            postPipeline(making, bloomLayout_, formats.emission, postVertex, bloomFragment.handle, true));
    return {};
}

/// SS 4.6's light-culling pass, over the scene layout.
Result<void> Pipelines::createClusters() {
    Module clusterCompute{device_};
    UTA_TRY(clusterCompute.handle, shaderModule(device_, cluster_comp_spv));
    return createCompute({device_, createFlags()}, sceneLayout_, clusterCompute.handle, clusters_,
                         "vkCreateComputePipelines (clusters)");
}

/// UTA-0015 SS 4.4's fog volume: set 1 is gpu::FogBinding's, over the scene
/// set, with FogConstants pushed. UTA-0333's haze shadow copy shares the layout.
Result<void> Pipelines::createFog() {
    constexpr VkShaderStageFlags COMPUTE = VK_SHADER_STAGE_COMPUTE_BIT;
    const std::array fogBindings = {
        VkDescriptorSetLayoutBinding{gpu::FOG_SCATTERING, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, COMPUTE, nullptr},
        VkDescriptorSetLayoutBinding{gpu::FOG_INTEGRATED, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, COMPUTE, nullptr},
        VkDescriptorSetLayoutBinding{gpu::FOG_VOLUME_LIGHTS, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, COMPUTE, nullptr},
        VkDescriptorSetLayoutBinding{gpu::FOG_HAZE_SHADOW, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, COMPUTE, nullptr},
        VkDescriptorSetLayoutBinding{gpu::FOG_HISTORY, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, COMPUTE, nullptr},
    };
    UTA_CHECK(createSetLayout(device_, fogBindings, fogSetLayout_, "vkCreateDescriptorSetLayout (fog)"));
    const std::array<VkDescriptorSetLayout, 2> fogSets{sceneSetLayout_, fogSetLayout_};
    UTA_CHECK(createLayout(device_, fogSets, {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(gpu::FogConstants)}, fogLayout_,
                           "vkCreatePipelineLayout (fog)"));
    const Making making{device_, createFlags()};
    Module scatterCompute{device_}, integrateCompute{device_}, reduceCompute{device_};
    UTA_TRY(scatterCompute.handle, shaderModule(device_, fog_scatter_comp_spv));
    UTA_TRY(integrateCompute.handle, shaderModule(device_, fog_integrate_comp_spv));
    UTA_TRY(reduceCompute.handle, shaderModule(device_, shadow_reduce_comp_spv));
    UTA_CHECK(createCompute(making, fogLayout_, scatterCompute.handle, fogScatter_,
                            "vkCreateComputePipelines (fog scatter)"));
    UTA_CHECK(createCompute(making, fogLayout_, integrateCompute.handle, fogIntegrate_,
                            "vkCreateComputePipelines (fog integrate)"));
    return createCompute(making, fogLayout_, reduceCompute.handle, hazeShadow_,
                         "vkCreateComputePipelines (haze shadow)");
}

/// SS 4.8's tile pass: the scene set, with the tile pass's own push constants.
Result<void> Pipelines::createShadow(const TargetFormats& formats) {
    UTA_CHECK(createLayout(device_, std::span(&sceneSetLayout_, 1),
                           {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(gpu::ShadowConstants)},
                           shadowLayout_, "vkCreatePipelineLayout (shadow)"));
    Module shadowVertex{device_}, shadowFragment{device_};
    UTA_TRY(shadowVertex.handle, shaderModule(device_, shadow_vert_spv));
    UTA_TRY(shadowFragment.handle, shaderModule(device_, shadow_frag_spv));
    UTA_TRY(shadow_, shadowPipeline({device_, createFlags()}, shadowLayout_, formats.depth, shadowVertex.handle,
                                    shadowFragment.handle));
    UTA_TRY(shadowSolid_, shadowPipeline({device_, createFlags()}, shadowLayout_, formats.depth, shadowVertex.handle,
                                         VK_NULL_HANDLE));
    return {};
}

/// UTA-0019 SS 4.8's stand-in shapes: a layout of their own, no set and
/// ShapeConstants pushed, and the two pipelines over it.
Result<void> Pipelines::createShapes(const TargetFormats& formats, bool screenReflections) {
    UTA_CHECK(createLayout(device_, {}, {VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(gpu::ShapeConstants)}, shapeLayout_,
                           "vkCreatePipelineLayout (shape)"));
    const Making making{device_, createFlags()};
    Module shapeVertex{device_}, shapeFragment{device_};
    UTA_TRY(shapeVertex.handle, shaderModule(device_, shape_vert_spv));
    UTA_TRY(shapeFragment.handle, shaderModule(device_, shape_frag_spv));
    UTA_TRY(shapeOpaque_,
            shapePipeline(making, shapeLayout_, formats, shapeVertex.handle, shapeFragment.handle, false));
    UTA_TRY(shapeBlended_,
            shapePipeline(making, shapeLayout_, formats, shapeVertex.handle, shapeFragment.handle, true));
    if (screenReflections) {
        UTA_TRY(shapeDepth_, shapePipeline(making, shapeLayout_, formats, shapeVertex.handle, VK_NULL_HANDLE, false));
    }
    return {};
}

Result<void> Pipelines::prepareModels(Tier tier, const Config& config) {
    if (model_ != VK_NULL_HANDLE) return {};
    const VkDescriptorSetLayoutBinding pictures{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 3,
                                                 VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    if (!modelSetLayout_)
        UTA_CHECK(createSetLayout(device_, std::span(&pictures, 1), modelSetLayout_, "vkCreateDescriptorSetLayout (model)"));
    const std::array sets{sceneSetLayout_, modelSetLayout_};
    if (!modelLayout_)
        UTA_CHECK(createLayout(device_, sets, {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                               0, sizeof(ModelConstants)}, modelLayout_, "vkCreatePipelineLayout (model)"));
    Module vertex{device_}, fragment{device_};
    UTA_TRY(vertex.handle, shaderModule(device_, model_vert_spv));
    UTA_TRY(fragment.handle, shaderModule(device_, model_frag_spv));
    SceneConstants constants{};
    constants.caustics = enabled(Feature::Caustics, tier);
    constants.lightTerms = config.lightTerms;
    constants.specular = highlights_;
    constants.writesVelocity = config.writesVelocity;
    constants.softShadows = enabled(Feature::SoftShadows, tier);
    UTA_TRY(model_, scenePipeline({device_, createFlags()}, modelLayout_, formats_, vertex.handle, fragment.handle,
                                  {Blending::Opaque, false, false, true}, constants));
    return {};
}

Pipelines::~Pipelines() {
    for (const auto& [name, pipeline] : named())
        if (pipeline != VK_NULL_HANDLE) vkDestroyPipeline(device_, pipeline, nullptr);
    if (bloomLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device_, bloomLayout_, nullptr);
    if (bloomSetLayout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device_, bloomSetLayout_, nullptr);
    if (fogLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device_, fogLayout_, nullptr);
    if (fogSetLayout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device_, fogSetLayout_, nullptr);
    if (shapeLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device_, shapeLayout_, nullptr);
    if (shadowLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device_, shadowLayout_, nullptr);
    if (sceneLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device_, sceneLayout_, nullptr);
    if (modelLayout_) vkDestroyPipelineLayout(device_, modelLayout_, nullptr);
    if (modelSetLayout_) vkDestroyDescriptorSetLayout(device_, modelSetLayout_, nullptr);
    if (postLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device_, postLayout_, nullptr);
    if (sceneSetLayout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device_, sceneSetLayout_, nullptr);
    if (refractSetLayout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device_, refractSetLayout_, nullptr);
    if (postSetLayout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device_, postSetLayout_, nullptr);
}

VkPipeline Pipelines::sceneFor(std::uint32_t polyFlags, bool glossy) {
    // UTA-0271: PF_Translucent wins over PF_Modulated, as in UT99's renderers.
    const Blending blending = (polyFlags & gpu::PF_TRANSLUCENT) != 0  ? Blending::Translucent
                              : (polyFlags & gpu::PF_MODULATED) != 0 ? Blending::Modulated
                                                                      : Blending::Opaque;
    const bool twoSided = (polyFlags & gpu::PF_TWO_SIDED) != 0;
    const bool highlit = glossy && highlights_;
    VkPipeline& slot = (highlit ? glossy_ : scene_)[std::to_underlying(blending)][twoSided ? 1 : 0];
    return sceneMaker_ ? sceneMaker_->filled(slot, {blending, twoSided, false}, highlit) : slot;
}

VkPipeline Pipelines::cutoutEdgeFor(std::uint32_t polyFlags, bool glossy) {
    if (!softCutouts_) return VK_NULL_HANDLE;
    const bool twoSided = (polyFlags & gpu::PF_TWO_SIDED) != 0;
    const bool highlit = glossy && highlights_;
    VkPipeline& slot = cutoutEdge_[highlit ? 1 : 0][twoSided ? 1 : 0];
    return sceneMaker_ ? sceneMaker_->filled(slot, {Blending::Edge, twoSided, false}, highlit) : slot;
}

VkPipeline Pipelines::refractFor(std::uint32_t polyFlags) {
    if (!refracts_) return VK_NULL_HANDLE;
    const bool twoSided = (polyFlags & gpu::PF_TWO_SIDED) != 0;
    VkPipeline& slot = refract_[twoSided ? 1 : 0];
    return sceneMaker_ ? sceneMaker_->filled(slot, {Blending::Refract, twoSided, false}, false) : slot;
}

Result<void> Pipelines::sceneFailure() const { return sceneMaker_ ? sceneMaker_->failure : Result<void>{}; }

VkPipeline Pipelines::depthFor(std::uint32_t polyFlags) const noexcept {
    return depth_[(polyFlags & gpu::PF_TWO_SIDED) != 0 ? 1 : 0];
}

std::vector<std::pair<std::string, VkPipeline>> Pipelines::named() const {
    std::vector<std::pair<std::string, VkPipeline>> out;
    constexpr std::array<std::string_view, 3> BLENDING_NAMES{"opaque", "translucent", "modulated"};
    for (std::size_t blending = 0; blending < scene_.size(); ++blending)
        for (std::size_t twoSided = 0; twoSided < 2; ++twoSided)
            out.emplace_back(std::format("scene {}{}", BLENDING_NAMES[blending], twoSided == 1 ? " two-sided" : ""),
                             scene_[blending][twoSided]);
    // UTA-0451: after the plain ones, so a reader of the first rows is unmoved.
    for (std::size_t blending = 0; blending < glossy_.size(); ++blending)
        for (std::size_t twoSided = 0; twoSided < 2; ++twoSided)
            if (glossy_[blending][twoSided] != VK_NULL_HANDLE)
                out.emplace_back(std::format("scene {}{} glossy", BLENDING_NAMES[blending],
                                             twoSided == 1 ? " two-sided" : ""),
                                 glossy_[blending][twoSided]);
    for (std::size_t glossy = 0; glossy < 2; ++glossy)
        for (std::size_t twoSided = 0; twoSided < 2; ++twoSided)
            if (cutoutEdge_[glossy][twoSided] != VK_NULL_HANDLE)
                out.emplace_back(std::format("scene cut-out edge{}{}", twoSided == 1 ? " two-sided" : "",
                                             glossy == 1 ? " glossy" : ""),
                                 cutoutEdge_[glossy][twoSided]);
    for (std::size_t twoSided = 0; twoSided < 2; ++twoSided)
        if (refract_[twoSided] != VK_NULL_HANDLE)
            out.emplace_back(twoSided == 1 ? "scene refract two-sided" : "scene refract", refract_[twoSided]);
    out.emplace_back("depth", depth_[0]);
    if (model_) out.emplace_back("model", model_);
    out.emplace_back("depth two-sided", depth_[1]);
    if (grass_ != VK_NULL_HANDLE) out.emplace_back("grass", grass_); // UTA-0293: High and up
    if (ember_ != VK_NULL_HANDLE) out.emplace_back("ember", ember_); // UTA-0291: Medium and up
    if (reaction_ != VK_NULL_HANDLE) out.emplace_back("reaction", reaction_); // UTA-0280: Medium and up
    if (contact_ != VK_NULL_HANDLE) out.emplace_back("contact", contact_); // UTA-0054: Medium and up
    if (shapeDepth_ != VK_NULL_HANDLE) out.emplace_back("shape depth", shapeDepth_); // UTA-0045
    for (const auto& [name, pipeline] :
         std::initializer_list<std::pair<std::string_view, VkPipeline>>{
             {"flame", flame_}, {"mote", mote_}, {"corona", corona_}, {"blast", blast_}, {"post", post_}, {"upscale input", upscaleInput_}, {"easu", easu_},
             {"rcas", rcas_}, {"fxaa", fxaa_}, {"fxaa to upscale input", fxaaToDisplay_}, {"bloom downsample", bloomDownsample_}, {"bloom upsample", bloomUpsample_},
             {"clusters", clusters_}, {"fog scatter", fogScatter_}, {"fog integrate", fogIntegrate_},
             {"haze shadow", hazeShadow_}, {"shadow", shadow_}, {"shadow solid", shadowSolid_}, {"shape", shapeOpaque_},
             {"shape blended", shapeBlended_}})
        out.emplace_back(std::string(name), pipeline);
    return out;
}

std::vector<ShaderStatistics> Pipelines::statistics() const {
    if (!captured_) return {};
    // Extension commands: the loader exports only the core ones.
    const auto executables = reinterpret_cast<PFN_vkGetPipelineExecutablePropertiesKHR>(
        vkGetDeviceProcAddr(device_, "vkGetPipelineExecutablePropertiesKHR"));
    const auto statisticsOf = reinterpret_cast<PFN_vkGetPipelineExecutableStatisticsKHR>(
        vkGetDeviceProcAddr(device_, "vkGetPipelineExecutableStatisticsKHR"));
    if (executables == nullptr || statisticsOf == nullptr) return {};
    std::vector<ShaderStatistics> out;
    for (const auto& [name, pipeline] : named()) {
        VkPipelineInfoKHR info{};
        info.sType = VK_STRUCTURE_TYPE_PIPELINE_INFO_KHR;
        info.pipeline = pipeline;
        std::uint32_t count = 0;
        // A query that fails is reported as such rather than dropped, so a
        // missing pipeline is seen.
        if (executables(device_, &info, &count, nullptr) != VK_SUCCESS) {
            out.push_back({name, "(not reported)", {}});
            continue;
        }
        std::vector<VkPipelineExecutablePropertiesKHR> stages(count);
        for (VkPipelineExecutablePropertiesKHR& stage : stages)
            stage.sType = VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_PROPERTIES_KHR;
        if (executables(device_, &info, &count, stages.data()) != VK_SUCCESS) {
            out.push_back({name, "(not reported)", {}});
            continue;
        }
        for (std::uint32_t index = 0; index < count; ++index) {
            ShaderStatistics stats{name, stages[index].name, {}};
            VkPipelineExecutableInfoKHR executable{};
            executable.sType = VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_INFO_KHR;
            executable.pipeline = pipeline;
            executable.executableIndex = index;
            std::uint32_t valueCount = 0;
            if (statisticsOf(device_, &executable, &valueCount, nullptr) == VK_SUCCESS) {
                std::vector<VkPipelineExecutableStatisticKHR> values(valueCount);
                for (VkPipelineExecutableStatisticKHR& value : values)
                    value.sType = VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_STATISTIC_KHR;
                if (statisticsOf(device_, &executable, &valueCount, values.data()) == VK_SUCCESS) {
                    for (const VkPipelineExecutableStatisticKHR& value : values)
                        if (std::optional<std::string> number = formatted(value))
                            stats.values.emplace_back(value.name, std::move(*number));
                }
            }
            out.push_back(std::move(stats));
        }
    }
    return out;
}

} // namespace uta::urender
