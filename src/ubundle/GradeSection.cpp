// The GRAD section: the colour grade a map's recipe gives it -- UTA-0053.
//
// Three f32: contrast, saturation and warmth. Its rules are its own, so it is
// validated as soon as it is decoded.

#include "Sections.h"

#include <utility>

namespace uta::ubundle::detail {

Result<Grade> readGrade(Cursor& cursor) {
    Grade grade;
    UTA_TRY(grade.contrast, cursor.readF32());
    UTA_TRY(grade.saturation, cursor.readF32());
    UTA_TRY(grade.warmth, cursor.readF32());
    return grade;
}

Result<void> validateGrade(const Grade& grade, ErrorCode code) {
    // `NaN` fails every comparison, so it is refused with the out-of-range values.
    if (!(grade.contrast >= 0.5f && grade.contrast <= 2))
        return fail(code, "GRAD: contrast is not in [0.5, 2]");
    if (!(grade.saturation >= 0 && grade.saturation <= 2))
        return fail(code, "GRAD: saturation is not in [0, 2]");
    if (!(grade.warmth >= -1 && grade.warmth <= 1)) return fail(code, "GRAD: warmth is not in [-1, 1]");
    return {};
}

Result<std::vector<std::byte>> encodeGrade(const Grade& grade) {
    Sink sink;
    sink.putF32(grade.contrast);
    sink.putF32(grade.saturation);
    sink.putF32(grade.warmth);
    return std::move(sink).finish("GRAD");
}

} // namespace uta::ubundle::detail
