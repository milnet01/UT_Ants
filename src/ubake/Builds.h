// ubake: the shapes a map's recipe builds -- UTA-0331.
//
// A build is straight beams, each a closed prism between two points: a post, a
// rope, a cannon's barrel or its wheel. The bake merges them into GEOM, so
// they are lit, shadow and are shadowed as the level's own surfaces are.
//
// A SAIL (UTA-0721) is one thin two-sided sheet cut into a grid, bellied out by
// its recipe, and moved by the renderer as SwayKind::Sail. It is not solid.
//
// A BEAM IS SOLID (UTA-0688), as a tree of its own beside the level's: COLL's
// level tree is UT99's own transcribed (UTA-0111 SS 3 decision 3). The map's
// routes were built without these shapes, so a recipe must keep them clear.
//
// THE SAME BYTES ON EVERY COMPILER: in double, through core/Angles.h's
// portable sine and a square root.

#pragma once

#include "core/Error.h"
#include "ubake/Geometry.h"
#include "ubundle/Bundle.h"
#include "umap/Rooms.h"
#include "urecipe/Recipe.h"

#include <cstddef>
#include <functional>
#include <string_view>
#include <vector>

namespace uta::ubake {

/// Beams of this many sides or more are drawn round: their sides share
/// smoothed normals. Fewer, and each side is flat.
inline constexpr std::uint32_t ROUND_SIDES = 8;

/// UTA-0721: the most units between a sail's cuts. scene.vert's shortest sail
/// wave is over three of them long, so none is dropped (UTA-0055 SS 4.5).
inline constexpr double SAIL_CELL = 256;

/// What a surface wearing `texture` -- a recipe's name for one, folded --
/// wears, and whether that is its masked variant; nullptr where the map wears
/// it nowhere.
struct WornTexture {
    const SurfaceMaterial* material = nullptr;
    bool masked = false;
};
using WornTextureLookup = std::function<WornTexture(std::string_view texture)>;

/// Every copy of every build, in the world. Each beam takes the zone at its
/// middle, each piece of a sail the zone at its own. A texture runs along a beam by its V and round it by its U, one
/// texel to a unit.
///
/// Refuses MalformedData naming the build when a texture is one the map wears
/// nowhere. urecipe's BUILD_REACH already keeps every corner inside
/// MAX_COORDINATE.
[[nodiscard]] Result<ubundle::Geometry> buildShapes(const std::vector<urecipe::Build>& builds,
                                                    const WornTextureLookup& worn, const umap::RoomMap& rooms,
                                                    std::size_t zoneCount);

/// The same beams as solids, for COLL's `builds`: one convex tree a beam, its
/// points the corners drawn.
[[nodiscard]] std::vector<ubundle::CollisionTree> solidShapes(const std::vector<urecipe::Build>& builds);

} // namespace uta::ubake
