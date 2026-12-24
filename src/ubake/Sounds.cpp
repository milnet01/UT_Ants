// The sounds a map's actors name, and the weapon set's sound bundle --
// docs/specs/UTA-0478-baked-sounds.md SS 4.3 and SS 4.4.

#include "ubake/Sounds.h"

#include "core/FileSystem.h"
#include "core/Sha256.h"
#include "ubake/Actors.h"
#include "upkg/Sound.h"

#include <algorithm>
#include <map>
#include <optional>
#include <span>
#include <system_error>
#include <utility>
#include <variant>

namespace uta::ubake {
namespace {

using ubundle::PropertyRecord;
using ubundle::ValueKind;

constexpr std::byte LF{0x0A};

/// The part of a folded path before its first dot: the package.
std::string packageOf(const std::string& path) { return path.substr(0, path.find('.')); }

/// Finds the Sound export a folded path names, by the path PLAC would give a
/// reference to it, so a lookup compares whole paths and never guesses at
/// groups.
class SoundFinder {
public:
    /// `map` may be null: the sound set has none.
    SoundFinder(const upkg::Package* map, std::string_view mapName, const upkg::PackageResolver& resolver)
        : map_(map), mapName_(mapName), resolver_(resolver) {}

    struct Site {
        const upkg::Package* holder = nullptr;
        const upkg::ExportEntry* entry = nullptr;
    };

    /// `holder` null where `path` names no Sound: another class's object, an
    /// object that is not there, or a package the install lacks.
    [[nodiscard]] Result<Site> find(const std::string& path) {
        const std::string package = packageOf(path);
        auto listed = packages_.find(package);
        if (listed == packages_.end()) {
            const upkg::Package* holder = map_;
            if (map_ == nullptr || package != mapName_) {
                UTA_TRY(holder, resolver_(package));
            }
            Listing listing;
            if (holder != nullptr) listing = {holder, detail::ExportFinder(*holder)};
            listed = packages_.emplace(package, std::move(listing)).first;
        }
        const auto& [holder, exports] = listed->second;
        if (holder == nullptr || package.size() == path.size()) return Site{};
        for (const upkg::ExportEntry* const entry : exports->at(std::string_view(path).substr(package.size() + 1))) {
            if (entry->objectClass.kind() == upkg::ObjectReferenceKind::Null) continue; // a class
            const auto className = holder->objectName(entry->objectClass);
            if (className.has_value() && detail::fold(*className) == "sound") return Site{holder, entry};
        }
        return Site{};
    }

private:
    struct Listing {
        const upkg::Package* holder = nullptr;
        std::optional<detail::ExportFinder> exports; ///< none where `holder` is null
    };

    const upkg::Package* map_;
    std::string mapName_;
    const upkg::PackageResolver& resolver_;
    std::map<std::string, Listing> packages_;
};

/// SS 4.3 items 2 to 4, over a set so each path is read once and the result
/// is ascending. At most `byteLimit` bytes of sound are kept.
Result<FoundSounds> soundsAt(const std::set<std::string>& paths, SoundFinder& finder, std::size_t byteLimit) {
    FoundSounds found;
    std::size_t bytesLeft = byteLimit;
    for (const std::string& path : paths) {
        UTA_TRY(const SoundFinder::Site site, finder.find(path));
        if (site.holder == nullptr) continue;
        const auto sound = upkg::readSound(*site.holder, *site.entry);
        if (!sound.has_value()) {
            found.skipped.push_back({path, std::string(sound.error().message())});
        } else if (sound->data.empty()) {
            found.skipped.push_back({path, "the sound holds no bytes"});
        } else if (found.sounds.size() == ubundle::SOUND_LIMIT) {
            found.skipped.push_back({path, "past the limit of " + std::to_string(ubundle::SOUND_LIMIT) + " sounds"});
        } else if (sound->data.size() > bytesLeft) {
            found.skipped.push_back({path, "past the limit of " + std::to_string(byteLimit) + " bytes of sounds"});
        } else {
            bytesLeft -= sound->data.size();
            found.sounds.push_back({path, std::vector<std::byte>(sound->data.begin(), sound->data.end())});
        }
    }
    return found;
}

/// The non-empty paths `records` carry under `kind`, added to `into`.
void collect(const std::vector<PropertyRecord>& records, ValueKind kind, std::set<std::string>& into) {
    for (const PropertyRecord& record : records) {
        if (record.kind != kind) continue;
        const std::string* const path = std::get_if<std::string>(&record.value);
        if (path != nullptr && !path->empty()) into.insert(*path);
    }
}

std::set<std::string> foldedSet(const std::vector<std::string>& classes) {
    std::set<std::string> out;
    for (const std::string& name : classes) out.insert(detail::fold(name));
    return out;
}

void addText(Sha256& hasher, std::string_view text) {
    hasher.add(std::as_bytes(std::span<const char>(text.data(), text.size())));
}

void addByte(Sha256& hasher, std::byte value) { hasher.add(std::span<const std::byte>(&value, 1)); }

} // namespace

Result<FoundSounds> mapSounds(const ubundle::Placements& placements, const upkg::Package& map,
                              std::string_view mapName, const upkg::PackageResolver& resolver,
                              std::size_t byteLimit) {
    std::set<std::string> paths;
    for (const ubundle::ActorPlacement& actor : placements.actors) collect(actor.properties, ValueKind::Object, paths);
    for (const ubundle::ActorClass& actorClass : placements.classes)
        collect(actorClass.defaults, ValueKind::Object, paths);
    SoundFinder finder(&map, mapName, resolver);
    return soundsAt(paths, finder, byteLimit);
}

namespace detail {

Result<SoundSet> soundSetOf(const std::vector<std::string>& classes, const std::vector<std::string>& sounds,
                            const upkg::PackageResolver& resolver) {
    SoundSet set;
    const std::set<std::string> listed = foldedSet(classes);
    std::set<std::string> paths;
    std::set<std::string> named; // by a listed class's class-valued defaults
    for (const std::string& path : listed) {
        UTA_TRY(const ubundle::ActorClass record, classRecord(path, resolver));
        if (!record.resolved) {
            set.unresolved.push_back(path);
            continue;
        }
        collect(record.defaults, ValueKind::Object, paths);
        collect(record.defaults, ValueKind::Class, named);
    }
    // One step and no further (SS 3 decision 4): a named class gives its
    // sounds, and the classes IT names are not followed.
    for (const std::string& path : named) {
        if (listed.contains(path)) continue;
        UTA_TRY(const ubundle::ActorClass record, classRecord(path, resolver));
        if (record.resolved) collect(record.defaults, ValueKind::Object, paths);
    }
    SoundFinder finder(nullptr, {}, resolver);
    // UTA-0467 SS 4.4: a path the weapons file names outright. One that is
    // not a sound is reported, where a default's is passed over: a default
    // may point at anything, and this was written down as a sound.
    for (const std::string& path : foldedSet(sounds)) {
        UTA_TRY(const SoundFinder::Site site, finder.find(path));
        if (site.holder == nullptr) set.missing.push_back(path);
        else paths.insert(path);
    }
    UTA_TRY(set.found, soundsAt(paths, finder, SOUND_BYTES_LIMIT));
    return set;
}

std::string soundSetNameOf(std::string_view bakerVersion, const std::vector<std::string>& classes,
                           const std::vector<std::string>& sounds, const std::vector<ClosureEntry>& closure) {
    // Every variable-length field ends in LF, as bakeNameOf's do.
    Sha256 hasher;
    addText(hasher, "uta-sound-set-name-2");
    addByte(hasher, LF);
    addText(hasher, bakerVersion);
    addByte(hasher, LF);
    for (const std::string& path : foldedSet(classes)) {
        addText(hasher, path);
        addByte(hasher, LF);
    }
    // A class and a sound are both dotted paths. This line has no dot, so
    // it can be neither, and a class cannot pass for a named sound.
    addText(hasher, "sounds");
    addByte(hasher, LF);
    for (const std::string& path : foldedSet(sounds)) {
        addText(hasher, path);
        addByte(hasher, LF);
    }
    addClosure(hasher, closure);
    return hex(hasher.finish());
}

Result<std::string> soundSetName(const std::vector<std::string>& classes, const std::vector<std::string>& sounds,
                                 Install& install) {
    const upkg::PackageResolver resolver = install.resolver();
    std::set<std::string> packages;
    std::set<std::string> roots = foldedSet(classes);
    roots.merge(foldedSet(sounds)); // a path's package is its first part, class or sound
    for (const std::string& path : roots) {
        const std::string root = packageOf(path);
        if (!packages.insert(root).second) continue;
        UTA_TRY(const upkg::Package* const opened, resolver(root));
        if (opened == nullptr) continue;
        UTA_TRY(const std::vector<std::string> reached, closure(*opened, resolver));
        packages.insert(reached.begin(), reached.end());
    }
    std::vector<ClosureEntry> entries;
    for (const std::string& name : packages) {
        ClosureEntry entry{name, std::nullopt};
        UTA_TRY(const upkg::Package* const opened, resolver(name));
        if (opened != nullptr) entry.digest = sha256(install.bytesOf(name));
        entries.push_back(std::move(entry));
    }
    return soundSetNameOf(bakerVersion(), classes, sounds, entries);
}

} // namespace detail

Result<SoundSetOutcome> bakeSoundSet(const SoundSetRequest& request) {
    UTA_TRY(Install install, Install::open(request.install));
    SoundSetOutcome outcome;
    UTA_TRY(outcome.name, detail::soundSetName(request.classes, request.sounds, install));
    outcome.path = request.outDir / (outcome.name + ".utab");

    std::error_code ec;
    std::filesystem::create_directories(request.outDir, ec);
    if (ec)
        return fail(ErrorCode::IoFailure, "cannot create " + detail::utf8(request.outDir) + ": " + ec.message());

    if (!request.force && detail::isCachedBake(outcome.path)) {
        outcome.verdict = Verdict::Cached;
        return outcome;
    }

    UTA_TRY(detail::SoundSet set, detail::soundSetOf(request.classes, request.sounds, install.resolver()));
    ubundle::Bundle bundle;
    bundle.header.origin = ubundle::Origin::Derived;
    bundle.header.kind = ubundle::BundleKind::Sounds;
    bundle.baker = bakerVersion();
    outcome.soundCount = set.found.sounds.size();
    for (const ubundle::BakedSound& sound : set.found.sounds) outcome.soundBytes += sound.data.size();
    bundle.sounds = std::move(set.found.sounds);
    outcome.unresolved = std::move(set.unresolved);
    outcome.missing = std::move(set.missing);
    outcome.skippedSounds = std::move(set.found.skipped);

    UTA_TRY(const std::vector<std::byte> bytes, ubundle::write(bundle));
    UTA_CHECK(uta::fs::writeFileAtomically(outcome.path, bytes));
    outcome.verdict = Verdict::Written;
    return outcome;
}

} // namespace uta::ubake
