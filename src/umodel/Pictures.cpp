#include "umodel/Decode.h"

#include <cstdlib>
#include <memory>

// UTA-0489: keep the bake's PNG-only symbols separate and bound PNG
// inflation even if the compressed stream exceeds the declared dimensions.
#define STB_IMAGE_STATIC
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_MALLOC(size) std::malloc(size)
#define STBI_REALLOC(block, size) ((size) <= 2 * uta::umodel::MAX_FILE_BYTES ? std::realloc(block, size) : nullptr)
#define STBI_FREE(block) std::free(block)
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

namespace uta::umodel {

Result<Picture> decodePicture(std::span<const std::uint8_t> bytes, bool headerOnly) {
    int w = 0, h = 0, channels = 0;
    const int size = static_cast<int>(bytes.size());
    if (!stbi_info_from_memory(bytes.data(), size, &w, &h, &channels))
        return fail(ErrorCode::MalformedData, "GLB picture needs a valid PNG or JPEG header");
    if (w <= 0 || h <= 0 || w > MAX_PICTURE_SIDE || h > MAX_PICTURE_SIDE)
        return fail(ErrorCode::MalformedData, "GLB picture exceeds 2048 pixels a side");
    if (headerOnly) return Picture{};
    const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels(
        stbi_load_from_memory(bytes.data(), size, &w, &h, &channels, STBI_rgb_alpha), stbi_image_free);
    if (!pixels) return fail(ErrorCode::MalformedData, "GLB picture is not a readable PNG or JPEG");
    return Picture{
        static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h), {pixels.get(), pixels.get() + w * h * 4}};
}

} // namespace uta::umodel
