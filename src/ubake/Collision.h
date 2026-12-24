// A level's collision tree and each mover's --
// docs/specs/UTA-0111-level-collision.md SS 4.3 and SS 4.4.
//
// SCOPE: transcribe, do not interpret (SS 3 decision 3). Every node field is
// the Model's own value. Which nodes are solid, how an extent is tested and
// which extra flags a caller passes are the readers' -- UTA-0457, UTA-0017
// and UTA-0114, to SS 4.5.
//
// THE SAME BYTES ON EVERY COMPILER, as Movers.h: a mover's tree is moved by a
// subtraction, a multiplication, a division and a square root in double, and
// nothing else.

#pragma once

#include "core/Error.h"
#include "ubake/Movers.h"
#include "ubundle/Bundle.h"
#include "upkg/Geometry.h"

#include <cstdint>
#include <span>

namespace uta::ubake {

/// A Model's collision tree, by SS 4.3.
///
/// MalformedData, naming the node, for each of SS 4.3's refusals, and naming
/// the Model for a rootOutside other than 0 or 1. Every refusal reaches the
/// nodes buildGeometry skips too: an invisible node can still be solid.
[[nodiscard]] Result<ubundle::CollisionTree> buildCollision(const upkg::Model& model);

/// UTA-0721: empties the space of one brush the recipe hides with no cover,
/// so nothing stops on what is no longer drawn. `brushNodes` are the nodes its
/// surfaces own. Every solid leaf the brush reaches is split by the brush's own
/// planes, in nodes added at the tree's end, and what lies inside them all is
/// made empty; solid outside them stays, and no node already there moves. The
/// hulls still describe the Model.
///
/// False, the tree untouched, where the brush is not a convex solid: fewer
/// than four planes, or a corner past one.
bool openSpace(ubundle::CollisionTree& tree, std::span<const std::uint32_t> brushNodes);

/// One mover's tree, by SS 4.4, from its Model already read, in the pivot
/// space of its MOVR shape.
///
/// buildCollision's refusal comes back naming the actor; a MainScale with a
/// zero component is refused as buildMover refuses it.
[[nodiscard]] Result<ubundle::MoverCollision> buildMoverCollision(const MoverSite& mover,
                                                                  const upkg::Model& model,
                                                                  const ubundle::Placements& actors);

} // namespace uta::ubake
