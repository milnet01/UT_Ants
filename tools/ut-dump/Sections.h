// ut-dump's report on one package, as Sections.cpp writes it -- UTA-0012.
// Compiled into the ut-dump binary and into the unit tests, as Cli.cpp is.

#pragma once

#include "upkg/Class.h"
#include "upkg/Properties.h"

#include <cstddef>
#include <filesystem>
#include <optional>
#include <ostream>
#include <set>
#include <string>
#include <vector>

namespace uta::ubake {
class MeshBottoms;
} // namespace uta::ubake

namespace uta::dump {

/// The most polygons and corners, counted together, `--brushes` prints for one
/// package. A bound of this project's (UTA-0710): each actor prints its brush
/// whole, so a small file of many actors naming one large brush would print
/// without end.
inline constexpr std::size_t BRUSH_CORNER_LIMIT = std::size_t{1} << 22;

/// The opt-in sections the command line asked for, one per flag.
struct Sections {
    bool navGraph = false;
    bool wiringGraph = false;
    /// UTA-0508: the classes `wiring.actors` is limited to, folded; absent for all.
    std::optional<std::set<std::string>> wiringClasses;
    bool surfaceList = false;
    /// UTA-0523: `surfaces.nodePolygons`, each drawn node's world polygon.
    bool nodePolygons = false;
    bool lighting = false;
    bool brushes = false;
    std::size_t brushCornerLimit = BRUSH_CORNER_LIMIT; ///< lowered by a test alone
    /// UTA-0497: the points `zoneAt` looks up; absent when neither option is given.
    std::optional<std::vector<uta::upkg::Vector3>> zoneAt;
    /// UTA-0522: `embedded`, each placed monster's, item's and decoration's
    /// reading against the level's solid.
    bool embedded = false;
    /// UTA-0669: `lights`, each actor the baker reads as a light.
    bool lights = false;
    /// UTA-0670: the points `lightAt` reads the light at; absent without
    /// --light-at-file.
    std::optional<std::vector<uta::upkg::Vector3>> lightAt;
};

/// One package's JSON object, read from `path` with class ancestry resolved
/// through `resolver`; after a separating comma unless it is the `first`. A
/// package that does not open is reported inside the object. `meshBottoms`
/// keeps `embedded`'s mesh reads across packages; one per `resolver`.
void dumpPackage(std::ostream& out, const std::filesystem::path& path, const uta::upkg::PackageResolver& resolver,
                 uta::ubake::MeshBottoms& meshBottoms, const Sections& sections, bool first);

} // namespace uta::dump
