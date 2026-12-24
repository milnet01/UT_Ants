// The map launcher's parts that need no window -- UTA-0170.
//
// Compiled into the client and into the unit tests. Launcher.cpp is the SDL
// half. The user's decisions on UTA-0170 set the shape: every map in the
// install is listed, a picked map bakes then and the bake is kept, a map that
// fails is listed as failed, and each map has a notes box saved to one plain
// text file.

#pragma once

#include "core/Error.h"
#include "urecipe/Lookup.h"

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace uta::client {

struct MapFile {
    std::string name;            ///< the file's stem, as spelled, e.g. "MH-NivenSB"
    std::filesystem::path path;  ///< the .unr file
};

/// Every `*.unr` in the install's Maps directory, matched case-insensitively
/// as ut-bake matches it, sorted by name ignoring case. Empty when there is
/// no Maps directory.
[[nodiscard]] std::vector<MapFile> listMaps(const std::filesystem::path& install);

/// The indices of `maps` whose name contains `filter`, ignoring case. An empty
/// filter keeps every map.
[[nodiscard]] std::vector<std::size_t> filterMaps(const std::vector<MapFile>& maps, std::string_view filter);

/// UTA-0179: the `mapPrefixes` of one `ut-bake --game-types <install>` run,
/// or nothing when the run failed or gave no such array.
[[nodiscard]] std::optional<std::vector<std::string>> readMapPrefixes(std::string_view output, int exitCode);

/// UTA-0179: the maps UT99's own lists offer -- those whose name starts with
/// one of `prefixes`, ignoring case. An empty prefix offers every map, as it
/// does in the game. CityIntro, the opening movie, starts with none.
[[nodiscard]] std::vector<MapFile> playableMaps(std::vector<MapFile> maps, const std::vector<std::string>& prefixes);

/// What one `ut-bake --install ... --out ... <map>` run said, read from its
/// standard output and exit code.
struct BakeAnswer {
    bool baked = false;          ///< written or cached, with a path
    std::filesystem::path path;  ///< the bundle, when baked
    std::string failure;         ///< why not, when not baked
    /// UTA-0245: refused for its texture budget alone, which --fit-budget can
    /// get past, so the launcher offers it.
    bool overBudget = false;
    /// UTA-0191: ut-bake's own `bakerVersion`. docs/design.md rule 2 keeps
    /// uta_ubake out of a runtime target's link closure, so the viewer cannot
    /// call bakerVersion(); this report and, since UTA-0349, the bundle's own
    /// BAKR are where it appears. Empty when the report did not carry one.
    std::string bakerVersion;
};

/// ut-bake's top-level `verdict`, `path`, `bakerVersion` and `error`
/// (docs/specs/UTA-0011-map-baker.md SS 4.8). A run that wrote no JSON, or
/// said written or cached with no bundle, is a failure that names the exit
/// code; an unknown verdict is a failure that names the verdict.
[[nodiscard]] BakeAnswer readBakeAnswer(std::string_view output, int exitCode);

/// Where the launcher keeps what it writes.
struct LauncherPaths {
    std::filesystem::path bakes;    ///< ut-bake --out; derived, so under a content/ directory (design rule 15)
    std::filesystem::path notes;    ///< one <map>.txt per map, written by the user
    std::filesystem::path results;  ///< one <map>.txt per map: the last bake's outcome
    std::filesystem::path captures; ///< UTA-0191: one folder per F12 press
    std::filesystem::path marks;    ///< UTA-0386: one <map>.txt per map, written by the user
};

/// Bakes under the per-user cache, notes and results under the per-user
/// state directory, which a cache clear does not take.
[[nodiscard]] Result<LauncherPaths> launcherPaths();

/// UTA-0208: the `bakerVersion` of one `ut-bake --game-types` run, or empty
/// when it gave none.
[[nodiscard]] std::string readBakerVersion(std::string_view output);

/// A map's remembered state, shown beside its name.
struct MapResult {
    bool failed = false;
    std::string failure;       ///< why, when failed
    std::string bakerVersion;  ///< UTA-0208: the baker that made it; empty when unknown
    std::filesystem::path bundle; ///< UTA-0220: where the bake was written; empty when unknown
    std::string mapStamp;         ///< UTA-0220: mapStampOf the map when it was baked
    std::string recipeStamp;      ///< UTA-0287: recipeStampOf the map when it was baked
    bool fitted = false;          ///< UTA-0245: opened with --fit-budget, which finds this bake again
};

/// UTA-0220: the map file's size and modification time, as one string, or
/// empty when it cannot be read. A bake records it, so an edited map shows.
[[nodiscard]] std::string mapStampOf(const std::filesystem::path& map);

/// UTA-0287: the recipe file ut-bake would take for `map` and its stamp, as
/// one string, or empty when there is none. A recipe enters the bake's name,
/// so a bake records this and an added, edited or removed recipe shows.
/// `recipes` defaults to where ut-bake looks.
[[nodiscard]] std::string recipeStampOf(const std::filesystem::path& map,
                                        const urecipe::Sources& recipes = urecipe::standardSources(std::nullopt));

/// Why a successful bake is or is not the one Enter would open.
enum class BakeState {
    Current,    ///< today's baker made it, its bundle is there, the map is unchanged
    /// UTA-0408: ut-bake reported no version, so no bake can be called today's
    BakerUnknown,
    OlderBaker, ///< UTA-0208: the baker, bundle format or material library moved
    BundleGone, ///< UTA-0220: the bundle is not where the bake wrote it -- a cleared cache
    MapChanged, ///< UTA-0220: the map's size or time moved since the bake
    RecipeChanged, ///< UTA-0287: its recipe was added, edited or removed since the bake
};

/// The state of a successful bake of `map`, checked in that order. An unknown
/// value on either side is never Current: nothing then says the bake is. A
/// changed IMPORT with the map unchanged is not seen; the baker still rebakes
/// it, since its bake name hashes the imports. Added or changed replacement
/// pictures (UTA-0181 § 4.2) are not seen either, and are rebaked the same way.
[[nodiscard]] BakeState bakeState(const MapResult& result, std::string_view currentBaker,
                                  const std::filesystem::path& map,
                                  const urecipe::Sources& recipes = urecipe::standardSources(std::nullopt));

/// Whether Enter opens `result`'s bake as it is: a success that is Current.
[[nodiscard]] bool isCurrentBake(const MapResult& result, std::string_view currentBaker,
                                 const std::filesystem::path& map,
                                 const urecipe::Sources& recipes = urecipe::standardSources(std::nullopt));

/// The last outcome recorded for `map`, or nothing when it was never opened.
[[nodiscard]] std::optional<MapResult> readResult(const std::filesystem::path& results, std::string_view map);

/// UTA-0251: the bundles in `bakes` that no record in `results` made by
/// `currentBaker` names, and whose own BAKR does not name `currentBaker`
/// either (UTA-0349), sorted. The baker's version is hashed into a bake's
/// name, so a bake an older baker made is never looked for again. Only a regular `.utab` file directly in `bakes` is ever
/// listed -- no link, no directory, nothing deeper. A record names its bundle
/// by file name alone, so one spelled through a link still counts. Nothing is
/// listed when `currentBaker` is empty or the records cannot be read. A bake
/// made outside the launcher has no record, and is kept when today's baker
/// wrote it.
[[nodiscard]] std::vector<std::filesystem::path> unreachableBakes(const std::filesystem::path& bakes,
                                                                  const std::filesystem::path& results,
                                                                  std::string_view currentBaker);

/// Record that `map` opened ("baked") or failed and why.
[[nodiscard]] Result<void> writeResult(const std::filesystem::path& results, std::string_view map,
                                       const MapResult& result);

/// A map's notes, or empty when it has none. A file that is there and cannot
/// be read is an error, never empty notes: a caller would write them back.
[[nodiscard]] Result<std::string> readNotes(const std::filesystem::path& notes, std::string_view map);

/// Save a map's notes. Empty notes remove the file, so the directory holds
/// only maps somebody wrote about.
[[nodiscard]] Result<void> writeNotes(const std::filesystem::path& notes, std::string_view map,
                                      std::string_view text);

/// UTA-0190: the file `writeNotes` keeps `map`'s notes in.
[[nodiscard]] std::filesystem::path notesFile(const std::filesystem::path& notes, std::string_view map);

/// UTA-0190: add `line` to the notes `file` on a line of its own, making the
/// file when there is none.
[[nodiscard]] Result<void> appendNote(const std::filesystem::path& file, std::string_view line);

/// UTA-0386: what the user marked on a map by hand, each one line of text.
struct MapMarks {
    std::string visualName;  ///< the name the map shows, to keep track of it
    std::string duplicateOf; ///< a map this may be a copy of, to investigate; empty when none
    bool operator==(const MapMarks&) const = default;
};

/// UTA-0386: a map's marks, from lines "name: ..." and "duplicate of: ...";
/// none when it has no file. Other lines are ignored. A file that is there and
/// cannot be read is an error, as readNotes's is.
[[nodiscard]] Result<MapMarks> readMarks(const std::filesystem::path& marks, std::string_view map);

/// UTA-0386: save a map's marks, a line for each one set, with any line break
/// in a value dropped. No marks remove the file, so the directory holds only
/// maps somebody marked.
[[nodiscard]] Result<void> writeMarks(const std::filesystem::path& marks, std::string_view map,
                                      const MapMarks& marked);

/// `text` without its last UTF-8 character. Unchanged when empty.
[[nodiscard]] std::string withoutLastCharacter(std::string text);

/// `text` broken into lines of at most `width` bytes: at each newline, and
/// between words where a line would run over, or mid-word when one word is
/// longer than `width`. Always at least one line.
[[nodiscard]] std::vector<std::string> wrapText(std::string_view text, std::size_t width);

} // namespace uta::client
