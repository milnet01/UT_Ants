// The level's placed actors, their classes and their lights --
// docs/specs/UTA-0110-lights-and-placements.md SS 4.5 and SS 4.6.
//
// SCOPE: this transcribes. Which classes matter, and what each actor becomes,
// is resolution, which is UTA-0023's and runs when an actor spawns (ADR-0004).

#pragma once

#include "core/Error.h"
#include "ubundle/Bundle.h"
#include "upkg/Class.h"
#include "upkg/Level.h"
#include "upkg/Package.h"

#include <array>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace uta::ubake {

struct Actors {
    ubundle::Placements placements;
    std::vector<ubundle::Light> lights; ///< strictly ascending by exportIndex
};

/// Every actor `level` places, the classes they belong to with their ancestry
/// and merged defaults, and the lights among them. `mapName` is the map's
/// folded stem.
///
/// An actor slot that is not an export of the map is MalformedData naming the
/// slot; one naming an export an earlier slot named is skipped, so the actor is
/// placed once (SS 4.5 step 1). A class that does not resolve is recorded as
/// such, and is not a refusal (SS 4.5).
[[nodiscard]] Result<Actors> buildActors(const upkg::Package& map, std::string_view mapName,
                                         const upkg::Level& level,
                                         const upkg::PackageResolver& resolver);

namespace detail {

/// UTA-0110 SS 4.6's order, which UTA-0119 SS 4.4 reuses: the actor's own
/// record named `name` (folded) at array index 0 that `fits`, else its class's
/// default that does, else none. A record of the right name that does not fit
/// is passed over, and the next source is tried.
[[nodiscard]] const ubundle::PropertyRecord* resolvedRecord(
    std::string_view name, const std::vector<ubundle::PropertyRecord>& own,
    const std::vector<ubundle::PropertyRecord>& defaults,
    const std::function<bool(const ubundle::PropertyRecord&)>& fits);

/// resolvedRecord's common case: a record fits when it is of `kind`. A float
/// or a vector comes back as stored, NaN and infinity included: what such a
/// value becomes is the caller's to say, and each caller says it beside its
/// read.
[[nodiscard]] const ubundle::PropertyRecord* resolvedRecord(std::string_view name, ubundle::ValueKind kind,
                                                            const std::vector<ubundle::PropertyRecord>& own,
                                                            const std::vector<ubundle::PropertyRecord>& defaults);

/// A Vector property by resolvedRecord's order, else the origin. A part that
/// is not finite reads as 0, so a crafted map's NaN or infinity reaches no
/// vertex, zone lookup or probe box (UTA-0403, UTA-0542). The one home of
/// that rule; a mover's PrePivot is refused instead (UTA-0217).
[[nodiscard]] std::array<float, 3> finiteVector(std::string_view name, const std::vector<ubundle::PropertyRecord>& own,
                                                const std::vector<ubundle::PropertyRecord>& defaults);

/// UTA-0478 SS 4.4: the class a folded `<package>.<class>` path names, with
/// its ancestry and merged defaults, as buildActors makes one for a placed
/// actor's class. A package or class that is not there comes back with
/// `resolved` false, and is not a refusal.
[[nodiscard]] Result<ubundle::ActorClass> classRecord(const std::string& path,
                                                      const upkg::PackageResolver& resolver);

/// The most exports, or the most imports, an object path may be made of. A
/// bound of this project's (UTA-0692): the engine nests a function's local in
/// a function, a state, a class and a package. A path is built for each
/// reference to an object, so without a bound a file whose exports each sit
/// inside the one before would ask for the square of its size.
inline constexpr std::size_t MAX_OUTER_DEPTH = 16;

/// UTA-0110 SS 4.3's path of one export of `package`, which goes by
/// `packageName` -- the spelling PLAC gives a reference to it.
[[nodiscard]] Result<std::string> pathOfExport(const upkg::Package& package, std::string_view packageName,
                                               const upkg::ExportEntry& entry);

/// Whether `folded` is `entry`'s path inside `package`: pathOfExport's without
/// the package's name. Read from the inside out without building the path, so
/// a mismatch ends at the first name that differs (UTA-0531). False for an
/// export that has no path.
[[nodiscard]] bool exportPathIs(const upkg::Package& package, const upkg::ExportEntry& entry,
                                std::string_view folded);

/// Finds a package's exports by path. Making one passes over the export table
/// once; a lookup then tries only the exports whose own name ends as the path
/// does, so many lookups do not walk the table each (UTA-0693). It keeps no
/// path, only names. `package` must outlive it.
class ExportFinder {
public:
    explicit ExportFinder(const upkg::Package& package);

    /// Every export exportPathIs matches to `folded`, in the table's order: a
    /// package can hold several objects of one path, of different classes.
    [[nodiscard]] std::vector<const upkg::ExportEntry*> at(std::string_view folded) const;

private:
    const upkg::Package* package_;
    /// By the part of each folded name after its last dot, for a name may
    /// hold a dot itself.
    std::map<std::string, std::vector<const upkg::ExportEntry*>, std::less<>> byLastPart_;
};

} // namespace detail

} // namespace uta::ubake
