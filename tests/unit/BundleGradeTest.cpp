// UTA-0053's GRAD section: the map's colour grade, from its recipe.
//
// THE GOLDEN BYTES ARE AUTHORED HERE, never produced by `write`, for
// BundleTextureTest.cpp's reason: a transposition present in both the reader
// and the writer round-trips perfectly.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "ubundle/Bundle.h"

#include "Bytes.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <functional>
#include <limits>
#include <string_view>
#include <utility>
#include <vector>

using uta::ErrorCode;
using uta::testing::Bytes;
using uta::ubundle::Bundle;
using uta::ubundle::Grade;
using uta::ubundle::Origin;
using uta::ubundle::read;
using uta::ubundle::write;

namespace {

/// Every field different, so a swap shows.
Grade goldenGrade() { return Grade{.contrast = 1.25f, .saturation = 0.75f, .warmth = -0.5f}; }

/// The record: contrast, saturation and warmth, three f32.
Bytes gradePayload(const Grade& grade) {
    Bytes out;
    out.f32(grade.contrast);
    out.f32(grade.saturation);
    out.f32(grade.warmth);
    return out;
}

/// A whole .utab holding `sections` in the order given.
std::vector<std::byte> fileWith(const std::vector<std::pair<std::string_view, Bytes>>& sections) {
    Bytes out;
    out.id("UTAB");
    out.u32(42); // formatVersion -- 42 since UTA-0684 gave zones their motion
    out.u8(1);   // origin: Authored
    out.u8(0);   // kind: Map
    out.u16(0);  // reserved
    out.u32(static_cast<std::uint32_t>(sections.size()));
    std::uint64_t offset = 16 + 24 * sections.size();
    for (const auto& [id, payload] : sections) {
        out.id(id);
        out.u64(offset);
        out.u64(payload.size());
        out.u32(0); // compression and reserved
        offset += payload.size();
    }
    for (const auto& section : sections) out.append(section.second);
    return out.data();
}

Bundle bundleWith(const Grade& grade) {
    Bundle bundle;
    bundle.header.origin = Origin::Authored;
    bundle.grade = grade;
    return bundle;
}

} // namespace

TEST_CASE("UTA-0053: the GRAD golden bytes decode to the grade they encode", "[ubundle][grade]") {
    const auto result = read(fileWith({{"GRAD", gradePayload(goldenGrade())}}));
    REQUIRE(result.has_value());
    REQUIRE(result->grade.has_value());
    CHECK(result->grade->contrast == 1.25f);
    CHECK(result->grade->saturation == 0.75f);
    CHECK(result->grade->warmth == -0.5f);
    CHECK_FALSE(read(fileWith({})).value().grade.has_value());
}

TEST_CASE("UTA-0053: write emits GRAD as the golden bytes", "[ubundle][grade]") {
    const auto written = write(bundleWith(goldenGrade()));
    REQUIRE(written.has_value());
    CHECK(*written == fileWith({{"GRAD", gradePayload(goldenGrade())}}));
}

TEST_CASE("UTA-0053: read and write each refuse a grade field out of range or not finite", "[ubundle][grade]") {
    struct Field {
        std::function<float&(Grade&)> of;
        float low, high;
    };
    const std::vector<Field> fields = {
        {[](Grade& g) -> float& { return g.contrast; }, 0.5f, 2.0f},
        {[](Grade& g) -> float& { return g.saturation; }, 0.0f, 2.0f},
        {[](Grade& g) -> float& { return g.warmth; }, -1.0f, 1.0f},
    };
    for (std::size_t k = 0; k < fields.size(); ++k) {
        const Field& field = fields[k];
        for (const float value : {field.low - 0.001f, field.high + 0.001f, std::numeric_limits<float>::quiet_NaN(),
                                  std::numeric_limits<float>::infinity()}) {
            CAPTURE(k, value);
            Grade grade = goldenGrade();
            field.of(grade) = value;
            const auto result = read(fileWith({{"GRAD", gradePayload(grade)}}));
            REQUIRE_FALSE(result.has_value());
            CHECK(result.error().code() == ErrorCode::MalformedData);
            CHECK(result.error().message().starts_with("GRAD: "));
            const auto written = write(bundleWith(grade));
            REQUIRE_FALSE(written.has_value());
            CHECK(written.error().code() == ErrorCode::InvalidArgument);
        }
        // The bounds themselves are in range.
        for (const float edge : {field.low, field.high}) {
            CAPTURE(k, edge);
            Grade grade = goldenGrade();
            field.of(grade) = edge;
            CHECK(read(fileWith({{"GRAD", gradePayload(grade)}})).has_value());
            CHECK(write(bundleWith(grade)).has_value());
        }
    }
}
