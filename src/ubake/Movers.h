// A level's movers and their shapes -- docs/specs/UTA-0119-mover-shapes.md
// SS 4.3 to SS 4.5.
//
// SCOPE: which actors are movers, and each one's shape in pivot space. Placing
// a shape in the world is the renderer's, to SS 4.5's formula; moving one is
// not yet queued.
//
// THE SAME BYTES ON EVERY COMPILER, as Geometry.h: the transform here is a
// subtraction, a multiplication and a division in double, and no sine or
// cosine, which is why SS 3 decision 2 leaves the rotation to the renderer.

#pragma once

#include "core/Error.h"
#include "ubake/Geometry.h"
#include "ubundle/Bundle.h"
#include "upkg/Geometry.h"
#include "upkg/Package.h"

#include <array>
#include <cstddef>
#include <vector>

namespace uta::ubake {

/// One mover: its placement in PLAC, and its Brush's Model export.
struct MoverSite {
    std::size_t placement = 0;                ///< into Placements::actors
    const upkg::ExportEntry* model = nullptr; ///< a Model export of the map
    bool still = false;                       ///< UTA-0439 SS 4.1: the map can never move it
};

/// The movers among `actors`, by SS 4.3, in export order, each marked still
/// by UTA-0439 SS 4.1.
///
/// MalformedData, naming the actor, when a mover's own Brush names no Model
/// export of the map. An actor whose Brush is null is not a mover. `actors`
/// is as buildActors gives it, every classIndex naming a class; that is not
/// checked here (UTA-0403).
[[nodiscard]] Result<std::vector<MoverSite>> findMovers(const upkg::Package& map,
                                                        const ubundle::Placements& actors);

/// A mover's pivot space -- SS 4.4: its MainScale, resolved as doubles, and
/// its PrePivot, as floats.
struct PivotSpace {
    std::array<double, 3> mainScale{1, 1, 1};
    std::array<float, 3> prePivot{};

    /// `p` in pivot space: MainScale times (p - PrePivot), per axis in double,
    /// stored as float -- SS 4.5 step 2. UTA-0111 SS 4.4 moves a collision
    /// tree's points with this same function, so a corner a shape and a tree
    /// both hold is the same float.
    [[nodiscard]] std::array<float, 3> point(const std::array<float, 3>& p) const noexcept;
};

/// `mover`'s pivot space, by SS 4.4. MalformedData, naming the actor, for a
/// MainScale with a zero component, or a MainScale or PrePivot that is not
/// finite.
[[nodiscard]] Result<PivotSpace> pivotSpaceOf(const MoverSite& mover,
                                              const ubundle::Placements& actors);

/// Where a mover stands as the map stores it: SS 4.5 step 4's Location,
/// Rotation and PostScale, through its class defaults. A location part that
/// is not finite reads as 0, a scale part as 1.
struct MoverPose {
    std::array<float, 3> location{};
    std::array<std::int32_t, 3> rotation{}; ///< pitch, yaw, roll; 65536 to a turn
    std::array<float, 3> postScale{1, 1, 1};
};

/// `mover`'s pose, as buildMover places its shape; UTA-0677's ut-dump reads
/// it to place the mover's collision tree.
[[nodiscard]] MoverPose poseOf(const MoverSite& mover, const ubundle::Placements& actors);

/// UTA-0318: each surface of a mover's `model` that wears no texture takes
/// the texture of its brush polygon in the Model's Polys -- the one UT99
/// draws. That polygon is `iBrushPoly` where it names one; otherwise the one
/// lying in the surface's plane and facing its way, as on DM-Phobos's secret
/// door, whose surfaces name none. A Model with no Polys, Polys that do not
/// read, or a surface no polygon matches leaves the surface as it was: it is
/// drawn as before, not refused.
void wearBrushPolygonTextures(const upkg::Package& map, upkg::Model& model);

/// One mover's shape, by SS 4.4 and SS 4.5, from its Model already read.
/// Nothing on it sways (UTA-0055 SS 4.1): `lookup`'s cloth and water marks
/// are ignored.
///
/// buildGeometry's refusal comes back with its own code, naming the actor
/// (INV-9); a MainScale with a zero component, or a MainScale or PrePivot
/// that is not finite, is MalformedData, naming it. So is a Location, a
/// PostScale or a point, in pivot space or as placed, past MAX_COORDINATE.
[[nodiscard]] Result<ubundle::MoverShape> buildMover(const MoverSite& mover,
                                                     const upkg::Model& model,
                                                     const ubundle::Placements& actors,
                                                     const MaterialLookup& lookup);

} // namespace uta::ubake
