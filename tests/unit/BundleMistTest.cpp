// UTA-0313's MIST section: how strong a map's edge mist is, from its recipe.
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
#include <limits>
#include <string_view>
#include <utility>
#include <vector>

using uta::ErrorCode;
using uta::testing::Bytes;
using uta::ubundle::Bundle;
using uta::ubundle::Mist;
using uta::ubundle::Origin;
using uta::ubundle::read;
using uta::ubundle::write;

namespace {

/// The record: the strength, one f32.
Bytes mistPayload(float strength) {
    Bytes out;
    out.f32(strength);
    return out;
}

/// A whole .utab holding `sections` in the order given.
std::vector<std::byte> fileWith(const std::vector<std::pair<std::string_view, Bytes>>& sections) {
    Bytes out;
    out.id("UTAB");
    out.u32(45); // formatVersion -- 45 since UTA-0700 kept each actor's slot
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

Bundle bundleWith(float strength) {
    Bundle bundle;
    bundle.header.origin = Origin::Authored;
    bundle.mist = Mist{.strength = strength};
    return bundle;
}

} // namespace

TEST_CASE("UTA-0313: the MIST golden bytes decode and write emits them", "[ubundle][mist]") {
    const auto result = read(fileWith({{"MIST", mistPayload(0.75f)}}));
    REQUIRE(result.has_value());
    REQUIRE(result->mist.has_value());
    CHECK(result->mist->strength == 0.75f);
    CHECK_FALSE(read(fileWith({})).value().mist.has_value());
    const auto written = write(bundleWith(0.75f));
    REQUIRE(written.has_value());
    CHECK(*written == fileWith({{"MIST", mistPayload(0.75f)}}));
}

TEST_CASE("UTA-0313: read and write each refuse a mist strength out of range or not finite", "[ubundle][mist]") {
    for (const float value : {0.0f, -0.5f, 1.001f, std::numeric_limits<float>::quiet_NaN(),
                              std::numeric_limits<float>::infinity()}) {
        CAPTURE(value);
        const auto result = read(fileWith({{"MIST", mistPayload(value)}}));
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().code() == ErrorCode::MalformedData);
        CHECK(result.error().message().starts_with("MIST: "));
        const auto written = write(bundleWith(value));
        REQUIRE_FALSE(written.has_value());
        CHECK(written.error().code() == ErrorCode::InvalidArgument);
    }
    CHECK(write(bundleWith(1.0f)).has_value());
}
