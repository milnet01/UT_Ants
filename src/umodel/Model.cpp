#include "umodel/Decode.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace uta::umodel {
namespace {

// UTA-0489: even a small GLB can alias the same bytes many times.
constexpr std::size_t METADATA_BUDGET = 2 * MAX_FILE_BYTES;
constexpr std::size_t ACCESSOR_BUDGET = 4 * MAX_FILE_BYTES;
constexpr std::size_t PICTURE_BUDGET = 4 * MAX_FILE_BYTES;

auto invalid(const char* reason) {
    return fail(ErrorCode::MalformedData, reason);
}

void* allocate(void* context, std::size_t bytes) {
    auto& remaining = *static_cast<std::size_t*>(context);
    if (bytes > remaining) return nullptr;
    remaining -= bytes;
    return std::malloc(bytes);
}

bool fits(const cgltf_buffer_view& view, std::size_t offset, std::size_t count, std::size_t stride, std::size_t element,
          std::size_t alignment) {
    return count && stride >= element && offset <= view.size && element <= view.size - offset &&
           count - 1 <= (view.size - offset - element) / stride && (view.offset + offset) % alignment == 0 &&
           stride % alignment == 0;
}

struct Sparse {
    cgltf_buffer buffer{};
    cgltf_buffer_view view{};
    std::vector<std::uint8_t> bytes;
};

// cgltf_accessor_read_float does not apply sparse replacements.
Result<void> expand(cgltf_accessor& a, Sparse& out) {
    const auto& s = a.sparse;
    const auto width = cgltf_component_size(s.indices_component_type);
    const auto element = cgltf_calc_size(a.type, a.component_type);
    if (s.count > a.count ||
        (s.indices_component_type != cgltf_component_type_r_8u &&
         s.indices_component_type != cgltf_component_type_r_16u &&
         s.indices_component_type != cgltf_component_type_r_32u) ||
        !fits(*s.indices_buffer_view, s.indices_byte_offset, s.count, width, width, width) ||
        !fits(*s.values_buffer_view, s.values_byte_offset, s.count, element, element,
              cgltf_component_size(a.component_type)))
        return invalid("GLB sparse accessor exceeds its view");
    out.bytes.resize(a.count * element);
    if (a.buffer_view) {
        const auto* base = cgltf_buffer_view_data(a.buffer_view) + a.offset;
        for (std::size_t i = 0; i < a.count; ++i)
            std::memcpy(out.bytes.data() + i * element, base + i * a.stride, element);
    }
    const auto* indices = cgltf_buffer_view_data(s.indices_buffer_view) + s.indices_byte_offset;
    const auto* values = cgltf_buffer_view_data(s.values_buffer_view) + s.values_byte_offset;
    std::uint32_t previous = 0;
    for (std::size_t i = 0; i < s.count; ++i) {
        std::uint32_t index = 0;
        std::memcpy(&index, indices + i * width, width);
        if (index >= a.count || (i && index <= previous)) return invalid("GLB sparse index out of range or order");
        std::memcpy(out.bytes.data() + index * element, values + i * element, element);
        previous = index;
    }
    out.view.size = out.bytes.size();
    out.buffer.data = out.bytes.data();
    out.buffer.size = out.bytes.size();
    out.view.buffer = &out.buffer;
    out.view.data = out.bytes.data();
    a.buffer_view = &out.view;
    a.stride = element;
    a.offset = 0;
    a.is_sparse = false;
    return {};
}

Result<void> validate(cgltf_data& data, const cgltf_options& options, std::vector<Sparse>& sparse) {
    if (data.nodes_count > MAX_PARTS) return invalid("GLB exceeds 128 parts");
    if (data.materials_count > MAX_MATERIALS) return invalid("GLB exceeds 32 materials");
    for (const auto& node : std::span(data.nodes, data.nodes_count)) {
        std::size_t depth = 0;
        for (auto* p = &node; p; p = p->parent) {
            if (++depth > data.nodes_count) return invalid("GLB part tree contains a cycle");
            if (depth > MAX_DEPTH) return invalid("GLB tree depth exceeds 32");
        }
    }
    for (const auto& image : std::span(data.images, data.images_count))
        if (image.uri && !std::string_view(image.uri).starts_with("data:"))
            return invalid("GLB references an external picture");
    for (const auto& buffer : std::span(data.buffers, data.buffers_count)) {
        if (buffer.uri && !std::string_view(buffer.uri).starts_with("data:"))
            return invalid("GLB references an external buffer");
        if (buffer.size > MAX_FILE_BYTES) return invalid("GLB buffer size exceeds 64 MB");
    }
    if (cgltf_load_buffers(&options, &data, nullptr) != cgltf_result_success)
        return invalid("GLB buffer truncated or invalid");
    for (auto& view : std::span(data.buffer_views, data.buffer_views_count)) {
        if (!view.buffer || !view.buffer->data || !view.size || view.offset > view.buffer->size ||
            view.size > view.buffer->size - view.offset || view.stride > 252)
            return invalid("GLB accessor buffer view out of range");
    }
    std::size_t compressed = PICTURE_BUDGET;
    for (const auto& image : std::span(data.images, data.images_count)) {
        if (!image.buffer_view) continue;
        if (image.buffer_view->size > compressed) return invalid("GLB picture references exceed 256 MB");
        compressed -= image.buffer_view->size;
    }
    std::size_t remaining = ACCESSOR_BUDGET;
    for (auto& a : std::span(data.accessors, data.accessors_count)) {
        const auto element = cgltf_calc_size(a.type, a.component_type);
        if (!element || !a.count || a.count > remaining / element || (!a.buffer_view && a.offset) ||
            (a.buffer_view &&
             !fits(*a.buffer_view, a.offset, a.count, a.stride, element, cgltf_component_size(a.component_type))))
            return invalid("GLB accessor out of range or misaligned");
        remaining -= a.count * element;
    }
    // Bound repeated reads of shared index lists during validation.
    std::size_t indices = 0;
    for (const auto& mesh : std::span(data.meshes, data.meshes_count))
        for (const auto& p : std::span(mesh.primitives, mesh.primitives_count)) {
            if (p.indices) indices += p.indices->count;
            if (indices > 3 * MAX_TRIANGLES) return invalid("GLB exceeds 300000 triangles");
        }
    sparse.reserve(static_cast<std::size_t>(std::ranges::count_if(std::span(data.accessors, data.accessors_count),
                                                                  [](const auto& a) { return a.is_sparse; })));
    for (auto& a : std::span(data.accessors, data.accessors_count)) {
        if (a.is_sparse) UTA_CHECK(expand(a, sparse.emplace_back()));
        if (a.buffer_view && a.component_type == cgltf_component_type_r_32f) {
            const auto* base = cgltf_buffer_view_data(a.buffer_view) + a.offset;
            for (std::size_t i = 0; i < a.count; ++i) {
                for (std::size_t j = 0; j < cgltf_num_components(a.type); ++j) {
                    float value;
                    std::memcpy(&value, base + i * a.stride + j * sizeof(float), sizeof(float));
                    if (!std::isfinite(value)) return invalid("GLB accessor contains a non-finite number");
                }
            }
        }
    }
    if (cgltf_validate(&data) != cgltf_result_success)
        return invalid("GLB validation failed: invalid index or accessor");
    return {};
}

Result<Picture> picture(const cgltf_image& image, bool headerOnly) {
    if (image.buffer_view)
        return decodePicture({cgltf_buffer_view_data(image.buffer_view), image.buffer_view->size}, headerOnly);
    if (!image.uri) return invalid("GLB picture has no data");
    const std::string_view uri(image.uri);
    const auto start = uri.find(";base64,");
    if (start == uri.npos) return invalid("GLB picture needs base64 or a buffer view");
    auto text = uri.substr(start + 8);
    while (text.ends_with('=')) text.remove_suffix(1);
    const std::size_t size = text.size() * 3 / 4;
    const cgltf_options options{};
    void* decoded = nullptr;
    if (!size || cgltf_load_buffer_base64(&options, size, text.data(), &decoded) != cgltf_result_success)
        return invalid("GLB picture has invalid base64");
    const std::unique_ptr<void, decltype(&std::free)> bytes(decoded, std::free);
    return decodePicture({static_cast<const std::uint8_t*>(decoded), size}, headerOnly);
}

Result<void> materialsOf(const cgltf_data& data, Model& model) {
    std::vector<int> pictures(data.images_count, -1);
    std::size_t remaining = PICTURE_BUDGET;
    auto map = [&](const cgltf_texture_view& view) -> Result<int> {
        if (!view.texture) return -1;
        const auto* image = view.texture->image;
        if (!image) return invalid("GLB texture has no picture");
        auto& index = pictures[image - data.images];
        if (index < 0) {
            UTA_TRY(auto decoded, picture(*image, false));
            if (decoded.rgba.size() > remaining) return invalid("GLB decoded pictures exceed 256 MB");
            remaining -= decoded.rgba.size();
            index = static_cast<int>(model.pictures.size());
            model.pictures.push_back(std::move(decoded));
        }
        return index;
    };
    for (const auto& src : std::span(data.materials, data.materials_count)) {
        auto& out = model.materials.emplace_back();
        const auto& pbr = src.pbr_metallic_roughness;
        std::ranges::copy(pbr.base_color_factor, out.baseColour.begin());
        std::ranges::copy(src.emissive_factor, out.emissive.begin());
        out.metallic = pbr.metallic_factor;
        out.roughness = pbr.roughness_factor;
        out.twoSided = src.double_sided != 0;
        if (src.alpha_mode == cgltf_alpha_mode_mask) out.alphaCutoff = src.alpha_cutoff;
        UTA_TRY(out.basePicture, map(pbr.base_color_texture));
        UTA_TRY(out.metallicRoughnessPicture, map(pbr.metallic_roughness_texture));
        UTA_TRY(out.emissivePicture, map(src.emissive_texture));
    }
    for (std::size_t i = 0; i < pictures.size(); ++i) {
        if (pictures[i] < 0) UTA_CHECK(picture(data.images[i], true));
    }
    return {};
}

// UTA-0489: a cyclic permutation carries +Z to forward and +Y to up
// without reversing the winding. Quaternion vector parts turn with the axes.
std::array<float, 3> axes(const float* v) {
    return {v[2], v[0], v[1]};
}

Result<Transform> transformOf(const cgltf_node& node) {
    if (!node.has_matrix)
        return Transform{axes(node.translation),
                         {node.rotation[2], node.rotation[0], node.rotation[1], node.rotation[3]},
                         axes(node.scale)};
    glm::dmat3 rotation(glm::make_mat4(node.matrix));
    glm::vec3 scale;
    for (int i = 0; i < 3; ++i) {
        const auto length = glm::length(rotation[i]);
        if (!length || length > std::numeric_limits<float>::max()) return invalid("GLB matrix has invalid scale");
        scale[i] = static_cast<float>(length);
        rotation[i] /= length;
    }
    if (glm::determinant(rotation) < 0) {
        rotation[0] *= -1;
        scale[0] *= -1;
    }
    const glm::quat q(glm::quat_cast(rotation));
    return Transform{axes(node.matrix + 12), {q.z, q.x, q.y, q.w}, axes(glm::value_ptr(scale))};
}

Result<Mesh> meshOf(const cgltf_primitive& p, std::size_t& remaining) {
    const auto* pos = cgltf_find_accessor(&p, cgltf_attribute_type_position, 0);
    const auto* normal = cgltf_find_accessor(&p, cgltf_attribute_type_normal, 0);
    const auto* uv = cgltf_find_accessor(&p, cgltf_attribute_type_texcoord, 0);
    if (!pos || pos->type != cgltf_type_vec3 || (normal && normal->type != cgltf_type_vec3) ||
        (uv && uv->type != cgltf_type_vec2))
        return invalid("GLB position, normal or UV accessor has the wrong shape");
    const auto count = p.indices ? p.indices->count : pos->count;
    const bool list = p.type == cgltf_primitive_type_triangles;
    const bool strip = p.type == cgltf_primitive_type_triangle_strip;
    if ((!list && !strip && p.type != cgltf_primitive_type_triangle_fan) || count < 3 || (list && count % 3))
        return invalid("GLB primitive needs complete triangles");
    const auto triangles = list ? count / 3 : count - 2;
    if (triangles > remaining) return invalid("GLB exceeds 300000 triangles");
    remaining -= triangles;
    Mesh mesh;
    mesh.vertices.resize(3 * triangles);
    for (std::size_t i = 0; i < triangles; ++i) {
        const auto first = list ? 3 * i : i;
        std::array corners{list || strip ? first : std::size_t{0}, first + 1, first + 2};
        if (strip && i % 2) std::swap(corners[0], corners[1]);
        auto* face = &mesh.vertices[3 * i];
        for (std::size_t k = 0; k < 3; ++k) {
            auto& v = face[k];
            const auto index = p.indices ? cgltf_accessor_read_index(p.indices, corners[k]) : corners[k];
            if (index >= pos->count) return invalid("GLB vertex index out of range");
            float values[3]{};
            cgltf_accessor_read_float(pos, index, values, 3);
            v.position = axes(values);
            if (normal) {
                cgltf_accessor_read_float(normal, index, values, 3);
                v.normal = axes(values);
            }
            if (uv) cgltf_accessor_read_float(uv, index, v.uv.data(), 2);
        }
        if (!normal) {
            const auto point = [face](int k) { return glm::dvec3(glm::make_vec3(face[k].position.data())); };
            const auto cross = glm::cross(point(1) - point(0), point(2) - point(0));
            const glm::vec3 n = glm::length(cross) > 0 ? glm::vec3(glm::normalize(cross)) : glm::vec3(0, 0, 1);
            for (int k = 0; k < 3; ++k) face[k].normal = {n.x, n.y, n.z};
        }
    }
    return mesh;
}

} // namespace

Result<Model> readGlb(std::span<const std::byte> bytes) try {
    if (bytes.size() > MAX_FILE_BYTES) return invalid("GLB exceeds 64 MB");
    if (bytes.size() < 20) return invalid("GLB header truncated");
    std::uint32_t length, json;
    std::memcpy(&length, bytes.data() + 8, 4);
    std::memcpy(&json, bytes.data() + 12, 4);
    if (length != bytes.size() || json % 4 || json > length - 20) return invalid("GLB truncated or invalid length");
    std::vector<std::byte> aligned;
    if (reinterpret_cast<std::uintptr_t>(bytes.data()) % 4) {
        aligned.assign(bytes.begin(), bytes.end());
        bytes = aligned;
    }
    std::size_t budget = METADATA_BUDGET;
    cgltf_options options{};
    options.type = cgltf_file_type_glb;
    options.memory = {allocate, [](void*, void* ptr) { std::free(ptr); }, &budget};
    UTA_TRY(auto* raw, parse(options, bytes));
    const std::unique_ptr<cgltf_data, decltype(&cgltf_free)> data(raw, cgltf_free);
    std::vector<Sparse> sparse;
    UTA_CHECK(validate(*data, options, sparse));
    Model model;
    UTA_CHECK(materialsOf(*data, model));
    std::size_t remaining = MAX_TRIANGLES;
    for (const auto& node : std::span(data->nodes, data->nodes_count)) {
        auto& part = model.parts.emplace_back();
        if (node.name) {
            cgltf_decode_string(node.name);
            part.name = node.name;
        }
        if (node.parent) part.parent = static_cast<int>(node.parent - data->nodes);
        UTA_TRY(part.transform, transformOf(node));
        if (!node.mesh) continue;
        for (const auto& p : std::span(node.mesh->primitives, node.mesh->primitives_count)) {
            UTA_TRY(auto mesh, meshOf(p, remaining));
            if (!p.material && model.materials.size() == data->materials_count) {
                if (model.materials.size() == MAX_MATERIALS)
                    return invalid("GLB exceeds 32 materials including default");
                model.materials.emplace_back();
            }
            mesh.material = static_cast<std::uint32_t>(p.material ? cgltf_material_index(data.get(), p.material)
                                                                  : data->materials_count);
            part.meshes.push_back(std::move(mesh));
        }
    }
    return model;
} catch (const std::bad_alloc&) {
    return fail(ErrorCode::OutOfMemory, "Not enough memory to read GLB");
}

} // namespace uta::umodel
