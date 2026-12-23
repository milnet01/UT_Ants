// The MIST section: how strong a map's edge mist is, from its recipe --
// UTA-0313.
//
// One f32. Its rule is its own, so it is validated as soon as it is decoded.

#include "Sections.h"

#include <utility>

namespace uta::ubundle::detail {

Result<Mist> readMist(Cursor& cursor) {
    Mist mist;
    UTA_TRY(mist.strength, cursor.readF32());
    return mist;
}

Result<void> validateMist(const Mist& mist, ErrorCode code) {
    // `NaN` fails both comparisons, so it is refused with the out-of-range values.
    if (!(mist.strength > 0 && mist.strength <= 1)) return fail(code, "MIST: the strength is not in (0, 1]");
    return {};
}

Result<std::vector<std::byte>> encodeMist(const Mist& mist) {
    Sink sink;
    sink.putF32(mist.strength);
    return std::move(sink).finish("MIST");
}

} // namespace uta::ubundle::detail
