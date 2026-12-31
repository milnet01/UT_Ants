#include "umodel/Decode.h"

#include <charconv>
#include <cmath>
#include <cstring>
#include <limits>
#include <system_error>

namespace {

// UTA-0489: cgltf's atoi would turn a negative index into a missing
// reference and its atof accepts infinities. Remember either during parse.
thread_local bool badNumber;

template <typename T> T number(const char* token) {
    T value{};
    const char* end = token + std::strlen(token);
    const auto result = std::from_chars(token, end, value);
    if (result.ec != std::errc{} || result.ptr != end || !std::isfinite(value) ||
        (std::numeric_limits<T>::is_integer && value < 0)) {
        badNumber = true;
        return 0;
    }
    return value;
}

} // namespace

#define CGLTF_ATOI(token) number<int>(token)
#define CGLTF_ATOLL(token) number<long long>(token)
#define CGLTF_ATOF(token) number<float>(token)
#define CGLTF_IMPLEMENTATION
#include <cgltf.h>

namespace uta::umodel {

Result<cgltf_data*> parse(const cgltf_options& options, std::span<const std::byte> bytes) {
    badNumber = false;
    cgltf_data* data = nullptr;
    const auto status = cgltf_parse(&options, bytes.data(), bytes.size(), &data);
    if (badNumber) {
        cgltf_free(data);
        return fail(ErrorCode::MalformedData,
                    "GLB needs finite numbers and non-negative in-range index and size values");
    }
    if (status == cgltf_result_out_of_memory) return fail(ErrorCode::OutOfMemory, "GLB metadata exceeds memory limit");
    if (status != cgltf_result_success)
        return fail(ErrorCode::MalformedData, "Invalid GLB structure, node cycle or out-of-range index");
    return data;
}

} // namespace uta::umodel
