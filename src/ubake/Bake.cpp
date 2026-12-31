// One bake and writing it -- docs/specs/UTA-0011-map-baker.md SS 4.5 to SS 4.7.

#include "ubake/Bake.h"

#include "core/FileSystem.h"
#include "core/Sha256.h"
#include "ubake/Actors.h"
#include "ubake/Builds.h"
#include "ubake/Collision.h"
#include "ubake/FireStill.h"
#include "ubake/Flames.h"
#include "ubake/Geometry.h"
#include "ubake/Grass.h"
#include "ubake/Hide.h"
#include "ubake/Housings.h"
#include "ubake/LightModel.h"
#include "ubake/Liquids.h"
#include "ubake/LightProbes.h"
#include "ubake/Lamps.h"
#include "ubake/Occlusion.h"
#include "ubake/OwnLook.h"
#include "ubake/ShadowMask.h"
#include "ubake/StillMovers.h"
#include "ubake/Movers.h"
#include "ubake/Name.h"
#include "ubake/Panes.h"
#include "ubake/PoolGlow.h"
#include "ubake/Props.h"
#include "ubake/Sounds.h"
#include "ubake/Strips.h"
#include "ubake/SurfaceRays.h"
#include "ubake/Zones.h"
#include "ubundle/Sky.h"
#include "umat/Cloth.h"
#include "umat/Derive.h"
#include "umat/Enlarge.h"
#include "umat/Fingerprint.h"
#include "umat/Generate.h"
#include "umat/Material.h"
#include "umat/Png.h"
#include "umat/Resolve.h"
#include "unav/Build.h"
#include "upkg/Class.h"
#include "upkg/Geometry.h"
#include "upkg/Level.h"
#include "upkg/Properties.h"
#include "upkg/Texture.h"
#include "urecipe/Lookup.h"

#include <algorithm>
#include <atomic>
#include <array>
#include <cmath>
#include <exception>
#include <span>
#include <expected>
#include <format>
#include <iterator>
#include <mutex>
#include <new>
#ifdef __GLIBC__
#include <malloc.h>
#endif
// UTA-0672: a sanitizer brings its own allocator, so glibc's heap sits unused
// and malloc_trim frees nothing. Its first call also sets that heap up, and
// on glibc 2.39 two job threads doing so at once corrupt its bookkeeping.
#if defined(__SANITIZE_THREAD__) || defined(__SANITIZE_ADDRESS__)
#define UTA_SANITIZED_ALLOCATOR 1
#elif defined(__has_feature)
#if __has_feature(thread_sanitizer) || __has_feature(address_sanitizer)
#define UTA_SANITIZED_ALLOCATOR 1
#endif
#endif
#include <optional>
#include <ranges>
#include <fstream>
#include <cstdint>
#include <limits>
#include <map>
#include <set>
#include <system_error>
#include <utility>
#include <variant>

namespace uta::ubake {
namespace {

std::string prefixFor(std::string_view mapName) {
    return "baking " + std::string(mapName);
}

Error malformed(std::string_view mapName, const std::string& message) {
    return Error(ErrorCode::MalformedData, prefixFor(mapName) + ": " + message);
}

/// `result`, its error prefixed "baking <map>" -- SS 4.5's refusals all name the map.
template <class T>
Result<T> withMapContext(Result<T> result, std::string_view mapName) {
    if (!result.has_value()) return std::unexpected(result.error().withContext(prefixFor(mapName)));
    return result;
}

/// The class an export is an instance of, folded; empty for a class export.
std::string classOf(const upkg::Package& package, const upkg::ExportEntry& entry) {
    if (entry.objectClass.kind() == upkg::ObjectReferenceKind::Null) return {};
    const auto name = package.objectName(entry.objectClass);
    return name.has_value() ? detail::fold(*name) : std::string{};
}

std::string nameOf(const upkg::Package& package, std::uint32_t nameIndex) {
    return std::string(package.name(nameIndex).value_or(""));
}

/// A recipe assignment as the override umat::applied takes. urecipe mirrors
/// the fields rather than linking umat, which the runtime may not (UTA-0113).
umat::CuratedOverride overrideOf(const urecipe::MaterialAssignment& assignment) {
    return {.metallic = assignment.metallic,
            .baseRoughness = assignment.baseRoughness,
            .emissive = assignment.emissive,
            .emissiveThreshold = assignment.emissiveThreshold,
            .parallaxDepth = assignment.parallaxDepth};
}

// ------------------------------------------------------------------ SS 4.6

/// Where a surface's texture reference leads. The id's two parts come from
/// the reference itself, so a texture that does not resolve still names the
/// variant it skipped.
struct TextureSite {
    std::string package; ///< materialId's `package`
    std::string path;    ///< materialId's `path`
    const upkg::Package* holder = nullptr;
    const upkg::ExportEntry* entry = nullptr;
    std::string unresolved; ///< why `holder` is null
};

/// The names of `entry`'s outers, outermost first, then its own, joined by
/// '.' -- UTA-0009 SS 4.6. None where the chain loops or is deeper than
/// MAX_OUTER_DEPTH (UTA-0692).
std::optional<std::string> exportPath(const upkg::Package& package, const upkg::ExportEntry& entry) {
    // Innermost first, joined once: prepending at each hop cost the square of
    // the chain's length (UTA-0531).
    std::vector<std::string> names{nameOf(package, entry.objectName)};
    upkg::ObjectReference outer = entry.outer;
    while (outer.kind() == upkg::ObjectReferenceKind::Export && outer.index() < package.exports().size()) {
        if (names.size() == detail::MAX_OUTER_DEPTH) return std::nullopt;
        const upkg::ExportEntry& group = package.exports()[outer.index()];
        names.push_back(nameOf(package, group.objectName));
        outer = group.outer;
    }
    std::string path = std::move(names.back());
    for (auto name = names.rbegin() + 1; name != names.rend(); ++name) path += "." + *name;
    return path;
}

/// An import followed to the package it lives in -- used for a surface's
/// texture and, since UTA-0155, for a texture's palette.
struct ImportedObject {
    std::string package;            ///< the package the chain ends at, as the name table spells it
    std::vector<std::string> names; ///< the object's name first, its outermost group last
    std::string broken;             ///< why the chain is unusable; empty when it is sound
    /// UTA-0176: the class the import names its object by, folded. UT99's
    /// linker finds an import by class as well as by name, and a package can
    /// hold two objects of one name: NaliFX's SHANEFX group holds TORCHES2 the
    /// FireTexture and TORCHES2 its Palette.
    std::string className;

    /// `<group>.<name>`, outermost first.
    [[nodiscard]] std::string path() const {
        std::string out;
        for (auto name = names.rbegin(); name != names.rend(); ++name) out += (out.empty() ? "" : ".") + *name;
        return out;
    }
};

/// Walks `import`'s outer chain in `from`, collecting names on the way, to
/// MAX_OUTER_DEPTH of them (UTA-0692).
ImportedObject walkImport(const upkg::Package& from, const upkg::ImportEntry& import) {
    ImportedObject out;
    out.className = detail::fold(nameOf(from, import.className));
    const std::span<const upkg::ImportEntry> imports = from.imports();
    const upkg::ImportEntry* current = &import;
    for (;;) {
        if (current->outer.kind() == upkg::ObjectReferenceKind::Null) {
            out.package = nameOf(from, current->objectName);
            break;
        }
        out.names.push_back(nameOf(from, current->objectName));
        if (current->outer.kind() != upkg::ObjectReferenceKind::Import
            || current->outer.index() >= imports.size() || out.names.size() > detail::MAX_OUTER_DEPTH) {
            out.broken = "its import's outer chain does not end at a package within "
                         + std::to_string(detail::MAX_OUTER_DEPTH) + " objects";
            break;
        }
        current = &imports[current->outer.index()];
    }
    return out;
}

/// Whether `candidate`'s own name and its chain of outer names match `chain`
/// -- the texture's name first, its outermost group last -- compared folded,
/// with nothing outside the chain.
bool matchesChain(const upkg::Package& holder, const upkg::ExportEntry& candidate,
                  const std::vector<std::string>& chain) {
    const upkg::ExportEntry* current = &candidate;
    for (std::size_t i = 0; i < chain.size(); ++i) {
        if (detail::fold(nameOf(holder, current->objectName)) != chain[i]) return false;
        const upkg::ObjectReference outer = current->outer;
        if (i + 1 == chain.size()) return outer.kind() == upkg::ObjectReferenceKind::Null;
        if (outer.kind() != upkg::ObjectReferenceKind::Export
            || outer.index() >= holder.exports().size())
            return false;
        current = &holder.exports()[outer.index()];
    }
    return false;
}

/// The export of `holder` an import leads to: the object's name first and its
/// outermost group last, of the class the import names -- or null where
/// `holder` holds none. Matching the class is UT99's own rule (UTA-0176); by
/// name alone 1,924 of the reference install's FireTexture imports found
/// their Palette of the same name first.
const upkg::ExportEntry* exportNamed(const upkg::Package& holder, const ImportedObject& imported) {
    std::vector<std::string> chain;
    for (const std::string& name : imported.names) chain.push_back(detail::fold(name));
    for (const upkg::ExportEntry& candidate : holder.exports()) {
        if (!matchesChain(holder, candidate, chain)) continue;
        // Not classOf(): a class export's own class reference is null, which
        // classOf() gives as "", while an import of a class names it "Class".
        const auto instanceClass = holder.objectName(candidate.objectClass);
        const std::string className =
            candidate.objectClass.kind() == upkg::ObjectReferenceKind::Null
                ? std::string("class")
                : detail::fold(instanceClass.has_value() ? std::string(*instanceClass) : std::string());
        if (className == imported.className) return &candidate;
    }
    return nullptr;
}

/// An object one of a texture's properties names, and the package holding it.
struct ObjectSite {
    const upkg::Package* holder = nullptr;
    const upkg::ExportEntry* entry = nullptr;
};

/// The object `reference` names from `from`: an export of `from`, or an import
/// followed through the resolver into the package it lives in -- a texture's
/// palette, or its SourceTexture (UTA-0155). `what` names it in a refusal.
/// A null reference is the caller's to refuse.
std::expected<ObjectSite, std::string> objectAt(const upkg::Package& from, upkg::ObjectReference reference,
                                                const upkg::PackageResolver& resolver, const std::string& what) {
    if (reference.kind() == upkg::ObjectReferenceKind::Export) {
        if (reference.index() >= from.exports().size())
            return std::unexpected("its " + what + " names an export past its package's export table");
        return ObjectSite{&from, &from.exports()[reference.index()]};
    }
    if (reference.index() >= from.imports().size())
        return std::unexpected("its " + what + " names an import past its package's import table");
    const ImportedObject imported = walkImport(from, from.imports()[reference.index()]);
    const std::string package = detail::fold(imported.package);
    if (!imported.broken.empty()) return std::unexpected("its " + what + ": " + imported.broken);
    if (imported.names.empty())
        return std::unexpected("its " + what + " reference names the package " + package + ", not an object");
    const auto found = resolver(package);
    if (!found.has_value())
        return std::unexpected("its " + what + "'s package " + package + " did not open: "
                               + std::string(found.error().message()));
    if (*found == nullptr)
        return std::unexpected("its " + what + "'s package " + package + " is not in the install, or does not open");
    const upkg::ExportEntry* const entry = exportNamed(**found, imported);
    if (entry == nullptr)
        return std::unexpected("its " + what + "'s package " + package + " holds no " + imported.path());
    return ObjectSite{*found, entry};
}

/// The object reference a property list carries under `wanted` (folded), if
/// any. The last one, as UT99 loads a list in order, each tag over the one
/// before (UTA-0664).
std::optional<upkg::ObjectReference> objectProperty(const upkg::Package& holder,
                                                    std::span<const upkg::Property> properties,
                                                    std::string_view wanted) {
    std::optional<upkg::ObjectReference> found;
    for (const upkg::Property& property : properties) {
        if (detail::fold(nameOf(holder, property.nameIndex)) != wanted) continue;
        if (const auto* const reference = std::get_if<upkg::ObjectReference>(&property.value)) found = *reference;
    }
    return found;
}

/// SS 4.6 "Which textures": an export reference is that export of the map; an
/// import reference resolves its outermost outer through the resolver, then
/// takes the export of that package whose name and outer names match, of the
/// class the import names (UTA-0176).
Result<TextureSite> siteOf(const upkg::Package& map, std::string_view mapName,
                           upkg::ObjectReference reference,
                           const upkg::PackageResolver& resolver) {
    TextureSite site;

    if (reference.kind() == upkg::ObjectReferenceKind::Export) {
        site.package = std::string(mapName);
        // A surface's texture comes out of the Model's DATA, which
        // Package::open did not validate.
        if (reference.index() >= map.exports().size()) {
            site.path = "export" + std::to_string(reference.index());
            site.unresolved = "the surface names export " + std::to_string(reference.index())
                              + ", past the map's export table";
            return site;
        }
        const upkg::ExportEntry& entry = map.exports()[reference.index()];
        std::optional<std::string> path = exportPath(map, entry);
        if (!path.has_value()) {
            site.path = "export" + std::to_string(reference.index());
            site.unresolved = "the texture's outer chain loops, or is more than "
                              + std::to_string(detail::MAX_OUTER_DEPTH) + " objects deep";
            return site;
        }
        site.holder = &map;
        site.entry = &entry;
        site.path = std::move(*path);
        return site;
    }

    // An import: walk to the root of its outer chain.
    const std::span<const upkg::ImportEntry> imports = map.imports();
    if (reference.index() >= imports.size()) {
        site.package = std::string(mapName);
        site.path = "import" + std::to_string(reference.index());
        site.unresolved = "the surface names import " + std::to_string(reference.index())
                          + ", past the map's import table";
        return site;
    }
    const ImportedObject imported = walkImport(map, imports[reference.index()]);
    site.package = imported.package;
    site.path = imported.path();

    if (!imported.broken.empty()) {
        if (site.package.empty()) site.package = std::string(mapName);
        site.unresolved = imported.broken;
        return site;
    }
    if (imported.names.empty()) {
        site.path = site.package;
        site.unresolved = "the surface's texture reference names a package, not a texture";
        return site;
    }

    UTA_TRY(const upkg::Package* const holder, resolver(detail::fold(site.package)));
    if (holder == nullptr) {
        site.unresolved = "package " + site.package + " is not in the install, or does not open";
        return site;
    }
    if (const upkg::ExportEntry* const entry = exportNamed(*holder, imported)) {
        site.holder = holder;
        site.entry = entry;
        return site;
    }
    site.unresolved = "package " + site.package + " holds no " + site.path;
    return site;
}

/// UTA-0341 SS 4.4: the texture a folded object path names -- as PLAC writes
/// an actor's Skin -- found as siteOf finds an import's: the package by its
/// first part, then the export whose outer chain and name match the rest. A
/// palette of the same name is passed over (UTA-0176's namesake).
Result<TextureSite> siteOfPath(const upkg::Package& map, std::string_view mapName, const std::string& path,
                               const upkg::PackageResolver& resolver) {
    TextureSite site;
    const auto dot = path.find('.');
    site.package = path.substr(0, dot);
    site.path = dot == std::string::npos ? std::string{} : path.substr(dot + 1);
    if (site.path.empty()) {
        site.unresolved = "the prop's skin names a package, not a texture";
        return site;
    }
    const upkg::Package* holder = &map;
    if (site.package != mapName) {
        UTA_TRY(holder, resolver(site.package));
        if (holder == nullptr) {
            site.unresolved = "package " + site.package + " is not in the install, or does not open";
            return site;
        }
    }
    for (const upkg::ExportEntry& entry : holder->exports()) {
        if (entry.objectClass.kind() == upkg::ObjectReferenceKind::Null) continue; // a class
        if (detail::fold(classOf(*holder, entry)) == "palette") continue;
        if (!detail::exportPathIs(*holder, entry, site.path)) continue;
        site.holder = holder;
        site.entry = &entry;
        return site;
    }
    site.unresolved = "package " + site.package + " holds no " + site.path;
    return site;
}

/// UTA-0177: the palette entry nearest the palette's mean colour, which a
/// texture with no picture anywhere is filled with. Alpha is not weighed.
std::size_t nearestToMean(const upkg::Palette& palette) {
    // 64-bit: long is 32 on MSVC, so a large palette would overflow there and
    // not here, and two compilers bake two answers (review-code 2026-10-15).
    if (palette.entries.empty()) return 0;
    std::array<std::int64_t, 3> sum{};
    for (const upkg::PaletteEntry& entry : palette.entries) {
        sum[0] += entry.r;
        sum[1] += entry.g;
        sum[2] += entry.b;
    }
    const auto count = static_cast<std::int64_t>(palette.entries.size());
    std::size_t nearest = 0;
    std::int64_t best = std::numeric_limits<std::int64_t>::max();
    for (std::size_t i = 0; i < palette.entries.size(); ++i) {
        const upkg::PaletteEntry& entry = palette.entries[i];
        const std::int64_t dr = entry.r - sum[0] / count;
        const std::int64_t dg = entry.g - sum[1] / count;
        const std::int64_t db = entry.b - sum[2] / count;
        if (const std::int64_t distance = dr * dr + dg * dg + db * db; distance < best) {
            best = distance;
            nearest = i;
        }
    }
    return nearest;
}

/// UTA-0286 SS 4.3: a non-flame FireTexture's fire look, or why it has none.
std::expected<ubundle::FireLook, std::string> fireLookOf(const upkg::Mip& base, std::span<const upkg::Spark> sparks,
                                                         const FireSettings& settings, const upkg::Palette& palette,
                                                         bool masked) {
    if (palette.entries.size() < 256)
        return std::unexpected(std::format("its palette has {} entries, not 256", palette.entries.size()));
    if (base.width == 0 || base.height == 0 || base.width > ubundle::FIRE_SIZE_MAX
        || base.height > ubundle::FIRE_SIZE_MAX)
        return std::unexpected(std::format("its size {}x{} is outside 1 to {} a side", base.width, base.height,
                                           ubundle::FIRE_SIZE_MAX));
    if (sparks.size() > ubundle::FIRE_SPARKS_MAX)
        return std::unexpected(std::format("it has {} sparks, more than {}", sparks.size(), ubundle::FIRE_SPARKS_MAX));
    if (!std::isfinite(settings.maxFrameRate) || settings.maxFrameRate < 0)
        return std::unexpected(std::string("its MaxFrameRate is negative or not finite"));
    ubundle::FireLook look;
    look.size = {static_cast<std::uint16_t>(base.width), static_cast<std::uint16_t>(base.height)};
    look.renderHeat = settings.renderHeat;
    look.rising = settings.rising ? 1 : 0;
    look.masked = masked ? 1 : 0;
    look.sparksLimit = settings.sparksLimit;
    look.maxFrameRate = settings.maxFrameRate;
    for (std::size_t i = 0; i < look.palette.size(); ++i)
        look.palette[i] = {palette.entries[i].r, palette.entries[i].g, palette.entries[i].b};
    for (const upkg::Spark& spark : sparks)
        look.sparks.push_back({spark.type, spark.heat, spark.x, spark.y, spark.byteA, spark.byteB, spark.byteC,
                               spark.byteD});
    return look;
}

/// UTA-0263 SS 4.2: the palette at eight evenly spaced heats, coldest first,
/// decoded to linear. A fire's texel is its heat, 0 to 255, and indexes the
/// palette directly; a shorter palette's last entry stands for the heats past
/// it. `palette` has at least one entry.
ubundle::FlameLook flameLookOf(const upkg::Palette& palette) {
    ubundle::FlameLook look;
    constexpr std::size_t HOTTEST = 255;
    const std::size_t last = look.ramp.size() - 1;
    for (std::size_t i = 0; i < look.ramp.size(); ++i) {
        const std::size_t heat = (i * HOTTEST + last / 2) / last; // rounded
        const upkg::PaletteEntry& entry = palette.entries[std::min(heat, palette.entries.size() - 1)];
        look.ramp[i] = {static_cast<float>(linearOf(entry.r)), static_cast<float>(linearOf(entry.g)),
                        static_cast<float>(linearOf(entry.b))};
    }
    return look;
}

/// UTA-0105 SS 4.2: the merged defaults of the class `entry` is an instance
/// of, or why they cannot be read. A chain that did not reach its root -- its
/// package missing, Fire.u among them -- is refused, since a default it would
/// have set reads as 0.
std::expected<std::vector<upkg::EffectiveProperty>, std::string> classDefaultsOf(
    const upkg::Package& holder, std::string_view packageName, const upkg::ExportEntry& entry,
    const upkg::PackageResolver& resolver) {
    const auto site = upkg::resolveClass(holder, packageName, entry.objectClass, resolver);
    if (!site.has_value()) return std::unexpected("its class does not resolve: " + std::string(site.error().message()));
    if (site->resolved.package == nullptr)
        return std::unexpected("its class " + site->package + "." + site->name + " is not in the install");
    const auto ancestry = upkg::readAncestry(*site->resolved.package, *site->resolved.entry, resolver);
    if (!ancestry.has_value())
        return std::unexpected("its class's ancestry does not read: " + std::string(ancestry.error().message()));
    if (ancestry->end != upkg::AncestryEnd::Root)
        return std::unexpected("its class's ancestry stops short of its root");
    auto defaults = upkg::effectiveDefaults(*ancestry);
    if (!defaults.has_value())
        return std::unexpected("its class's defaults do not read: " + std::string(defaults.error().message()));
    return std::move(*defaults);
}

/// UTA-0326 SS 4.3: a masked picture's cutout -- 1 where its alpha is at least
/// half, as shadow.frag's MASK_THRESHOLD tests it.
Cutout cutoutOf(const umat::Image& picture) {
    Cutout cutout{picture.width, picture.height, {}};
    cutout.solid.reserve(std::size_t{picture.width} * picture.height);
    for (std::size_t alpha = 3; alpha < picture.pixels.size(); alpha += picture.channels)
        cutout.solid.push_back(std::to_integer<std::uint8_t>(picture.pixels[alpha]) >= 128 ? 1 : 0);
    return cutout;
}

/// A made variant, and the texels one repeat of its texture spans on each axis
/// -- UTA-0109 SS 4.4.
struct MadeVariant {
    umat::Material material;
    double uSize = 0;
    double vSize = 0;
    /// The base level's linear mean, for the bounce -- UTA-0112 SS 4.5. Empty
    /// when no pixel of it is opaque.
    std::optional<Rgb> albedo;
    /// UTA-0263 SS 4.2: set when the picture is a flame's.
    std::optional<ubundle::FlameLook> flame;
    /// UTA-0105 SS 4.2: set for a liquid class whose settings read.
    std::optional<ubundle::LiquidLook> liquid;
    /// UTA-0105 SS 6: why a liquid class carries no look; empty otherwise.
    std::string liquidSkipped;
    /// UTA-0286 SS 4.3: set for a FireTexture that is not a flame.
    std::optional<ubundle::FireLook> fire;
    /// UTA-0286 SS 6: why such a FireTexture carries no look; empty otherwise.
    std::string fireSkipped;
    /// UTA-0161: the emit map's linear mean, which the bounce adds as the
    /// surface's own light. Empty for a material that does not glow, and for a
    /// flame, which scene.frag draws without its emit map.
    std::optional<Rgb> emission;
    std::vector<LampRectangle> lamps; ///< UTA-0157: at the emit map's own size
    /// UTA-0270: an Ice texture's GlassTexture, `<id>:glass`; empty otherwise.
    std::optional<ubundle::CompressedTexture> glass;
    /// UTA-0275: the texture's DetailTexture, `<id>:detail`; empty otherwise.
    std::optional<ubundle::CompressedTexture> detail;
    /// UTA-0277 SS 4.2: the picture's scores and SS 4.5's hash. Empty, and the
    /// hash all zero, where step 1 excludes the material whatever its picture.
    std::optional<TileScores> tileScores;
    std::array<std::byte, 32> tileHash{};
    /// UTA-0326 SS 4.3: a masked variant's cutout, from the picture as
    /// resolved; empty for an opaque one.
    std::optional<Cutout> cutout;
    /// UTA-0055 SS 4.6: the picture is on umat's cloth list.
    bool cloth = false;
    /// UTA-0293 SS 4.2: a grass picture's density; empty otherwise.
    std::optional<GreenMap> green;
    /// UTA-0181 SS 4.5: why the replacement it was given was not used; empty
    /// when it was, or it had none.
    std::string replacementSkipped{};
};

const std::string FORMAT_REFUSED = "it carries a Format property, and only palettised textures are decoded";

/// Whether a texture stores a Format property, so its pixels may not be palette
/// indices. Asked of every texture whose picture is read, a source's and a
/// detail's included (UTA-0701).
bool carriesFormat(const upkg::Package& holder, std::span<const upkg::Property> properties) {
    return std::ranges::any_of(properties, [&holder](const upkg::Property& property) {
        return detail::fold(nameOf(holder, property.nameIndex)) == "format";
    });
}

/// The texture `holder`'s property `property` names, as a grey picture at its
/// own size: each texel its palette colour's Rec. 709 luma, an index past the
/// palette 0, as a missing colour. `what` names it in a lookup's message. None
/// when it names none, does not read, is empty, stores too few pixels, or is
/// wider or taller than 65535. glassOf and detailOf differ only after this.
std::optional<umat::Image> greyOfNamed(const upkg::Package& holder, const std::vector<upkg::Property>& properties,
                                       const upkg::PackageResolver& resolver, std::string_view property,
                                       const std::string& what) {
    const auto reference = objectProperty(holder, properties, property);
    if (!reference.has_value() || reference->kind() == upkg::ObjectReferenceKind::Null) return std::nullopt;
    const auto site = objectAt(holder, *reference, resolver, what);
    if (!site.has_value()) return std::nullopt;
    const auto ownProperties = upkg::readProperties(*site->holder, *site->entry);
    if (!ownProperties.has_value()) return std::nullopt;
    if (carriesFormat(*site->holder, *ownProperties)) return std::nullopt;
    const auto paletteReference = objectProperty(*site->holder, *ownProperties, "palette");
    if (!paletteReference.has_value() || paletteReference->kind() == upkg::ObjectReferenceKind::Null)
        return std::nullopt;
    const auto paletteSite = objectAt(*site->holder, *paletteReference, resolver, what + "'s palette");
    if (!paletteSite.has_value()) return std::nullopt;
    const auto palette = upkg::readPalette(*paletteSite->holder, *paletteSite->entry);
    if (!palette.has_value()) return std::nullopt;
    const auto texture = upkg::readTexture(*site->holder, *site->entry);
    if (!texture.has_value() || texture->mips.empty()) return std::nullopt;
    const upkg::Mip& level = texture->mips[0];
    const std::size_t count = std::size_t{level.width} * level.height;
    if (count == 0 || level.pixels.size() < count || level.width > 0xFFFF || level.height > 0xFFFF)
        return std::nullopt;
    umat::Image grey{level.width, level.height, 1, std::vector<std::byte>(count)};
    for (std::size_t i = 0; i < count; ++i) {
        const auto index = static_cast<std::size_t>(level.pixels[i]);
        if (index >= palette->entries.size()) continue;
        const upkg::PaletteEntry& e = palette->entries[index];
        grey.pixels[i] = static_cast<std::byte>(std::lround(0.2126 * e.r + 0.7152 * e.g + 0.0722 * e.b));
    }
    return grey;
}

/// UTA-0270: an Ice texture's GlassTexture as a one-level BC4 picture of each
/// texel's grey -- its palette colour's Rec. 709 luma, the value the original's
/// frames show the shift follows. None when it names none, does not read, or
/// is not the Ice texture's own size, which Epic's manual requires; the look
/// then pans its source alone, as before.
std::optional<ubundle::CompressedTexture> glassOf(const upkg::Package& holder,
                                                  const std::vector<upkg::Property>& properties,
                                                  const upkg::PackageResolver& resolver, const std::string& id,
                                                  std::uint32_t width, std::uint32_t height, JobSystem& jobs) {
    const auto grey = greyOfNamed(holder, properties, resolver, "glasstexture", "GlassTexture");
    if (!grey.has_value() || grey->width != width || grey->height != height) return std::nullopt;
    auto compressed = umat::compress(id + ":glass", std::span<const umat::Image>(&*grey, 1), ubundle::BlockFormat::BC4,
                                     static_cast<std::uint16_t>(width), static_cast<std::uint16_t>(height), jobs);
    if (!compressed.has_value()) return std::nullopt;
    return std::move(*compressed);
}

/// UTA-0275: a texture's DetailTexture as a BC4 picture of each texel's grey,
/// its palette colour's Rec. 709 luma, with the whole mip chain: UT99 draws it
/// over the surface near the camera, multiplied in, so only its light and dark
/// matter and it is seen at many sizes. At its own size, which is not the
/// surface's. None when it names none or does not read; the surface is then
/// drawn without one, as before.
std::optional<ubundle::CompressedTexture> detailOf(const upkg::Package& holder,
                                                   const std::vector<upkg::Property>& properties,
                                                   const upkg::PackageResolver& resolver, const std::string& id,
                                                   JobSystem& jobs) {
    const auto grey = greyOfNamed(holder, properties, resolver, "detailtexture", "DetailTexture");
    if (!grey.has_value()) return std::nullopt;
    const std::vector<umat::Image> levels = umat::mipChain(*grey);
    auto compressed = umat::compress(id + ":detail", levels, ubundle::BlockFormat::BC4,
                                     static_cast<std::uint16_t>(grey->width), static_cast<std::uint16_t>(grey->height),
                                     jobs);
    if (!compressed.has_value()) return std::nullopt;
    return std::move(*compressed);
}

/// UTA-0294: how far each question's camera may stand off its surface and
/// stay on the surface's side of the geometry: the first of 192, 128, 96 and
/// 64 units with nothing between, else 32. The ray starts one unit off the
/// surface, so the surface itself never blocks it.
void setCameraClearance(std::vector<TileQuestion>& questions, const SurfaceRays& surfaces) {
    for (TileQuestion& question : questions) {
        const Vec3 at{question.at[0], question.at[1], question.at[2]};
        const Vec3 normal{question.normal[0], question.normal[1], question.normal[2]};
        question.clear = 32;
        for (const double step : {192.0, 128.0, 96.0, 64.0})
            if (!surfaces.blocked(at + normal, at + normal * step)) {
                question.clear = step;
                break;
            }
    }
}

/// The picture a variant shows and the palette it is read through. `mip` and
/// `palette` point at the texture's own, or at this object's members, so it is
/// never copied or moved.
struct ShownPicture {
    const upkg::Mip* mip = nullptr;
    const upkg::Palette* palette = nullptr;
    std::optional<upkg::Texture> sourceTexture; ///< UTA-0155's SourceTexture
    std::optional<upkg::Palette> sourcePalette; ///< and its own palette
    std::vector<std::byte> madeIndices;         ///< a picture made here: the fire's, or a flat fill
    upkg::Mip madeLevel;                        ///< `base` with madeIndices as its pixels

    ShownPicture() = default;
    ShownPicture(const ShownPicture&) = delete;
    ShownPicture& operator=(const ShownPicture&) = delete;
};

/// makeVariant's step 3: which picture `texture` shows. Its stored base level,
/// unless it stores no pixels of its own:
///
/// - `fireClass`, a FireTexture: its still is simulated from its sparks,
///   through its own palette (UTA-0176). Moving it is UTA-0105's.
/// - else its SourceTexture's picture, through that texture's own palette, as
///   a still image (UTA-0155; the user's choice, 2026-09-14; moving it is
///   UTA-0105's). One hop: a source storing no pixels either is filled flat.
/// - else, naming no source, a flat fill (UTA-0177).
///
/// The base level still sets the size a repeat spans.
std::expected<void, std::string> choosePicture(ShownPicture& shown, const upkg::Package& holder,
                                               const upkg::Texture& texture, const upkg::Palette& palette,
                                               std::span<const upkg::Property> properties, bool fireClass,
                                               const upkg::PackageResolver& resolver) {
    const upkg::Mip& base = texture.mips[0];
    shown.mip = &base;
    shown.palette = &palette;
    const bool storesNoPixels = base.pixels.size() < std::size_t{base.width} * base.height;
    if (!storesNoPixels) return {};
    if (fireClass) {
        shown.madeIndices = fireStill(base.width, base.height, texture.sparks, fireSettingsOf(holder, properties));
        shown.madeLevel = base;
        shown.madeLevel.pixels = shown.madeIndices;
        shown.mip = &shown.madeLevel;
        return {};
    }
    // UTA-0177: no picture anywhere -- no pixels, and no source that has any.
    // No engine gives one (SurrealEngine leaves such a texture untouched, and
    // ucc exports a flat buffer), so it is a flat fill in the texture's own
    // colours, never magenta.
    const auto fillFlat = [&]() -> std::expected<void, std::string> {
        if (palette.entries.empty()) return std::unexpected(std::string("its palette has no entries"));
        shown.madeIndices.assign(std::size_t{base.width} * base.height,
                                 static_cast<std::byte>(nearestToMean(palette)));
        shown.madeLevel = base;
        shown.madeLevel.pixels = shown.madeIndices;
        shown.mip = &shown.madeLevel;
        shown.palette = &palette;
        return {};
    };
    const auto sourceReference = objectProperty(holder, properties, "sourcetexture");
    if (!sourceReference.has_value() || sourceReference->kind() == upkg::ObjectReferenceKind::Null) return fillFlat();
    const auto source = objectAt(holder, *sourceReference, resolver, "SourceTexture");
    if (!source.has_value()) return std::unexpected(source.error());
    const auto sourceProperties = upkg::readProperties(*source->holder, *source->entry);
    if (!sourceProperties.has_value())
        return std::unexpected("its SourceTexture's properties do not read: "
                               + std::string(sourceProperties.error().message()));
    if (carriesFormat(*source->holder, *sourceProperties)) return std::unexpected("its SourceTexture: " + FORMAT_REFUSED);
    const auto sourcePaletteReference = objectProperty(*source->holder, *sourceProperties, "palette");
    if (!sourcePaletteReference.has_value() || sourcePaletteReference->kind() == upkg::ObjectReferenceKind::Null)
        return std::unexpected(std::string("its SourceTexture names no palette"));
    const auto sourcePaletteSite = objectAt(*source->holder, *sourcePaletteReference, resolver, "SourceTexture's palette");
    if (!sourcePaletteSite.has_value()) return std::unexpected(sourcePaletteSite.error());
    auto readSourcePalette = upkg::readPalette(*sourcePaletteSite->holder, *sourcePaletteSite->entry);
    if (!readSourcePalette.has_value())
        return std::unexpected("its SourceTexture's palette does not read: "
                               + std::string(readSourcePalette.error().message()));
    shown.sourcePalette = std::move(*readSourcePalette);
    auto readSource = upkg::readTexture(*source->holder, *source->entry);
    if (!readSource.has_value())
        return std::unexpected("its SourceTexture does not read as a texture: "
                               + std::string(readSource.error().message()));
    shown.sourceTexture = std::move(*readSource);
    if (shown.sourceTexture->mips.empty()) return std::unexpected(std::string("its SourceTexture has no mip levels"));
    const upkg::Mip& picture = shown.sourceTexture->mips[0];
    // A source that is itself procedural: DamageWet's is a WaveTexture.
    if (picture.pixels.size() < std::size_t{picture.width} * picture.height) return fillFlat();
    shown.mip = &picture;
    shown.palette = &*shown.sourcePalette;
    return {};
}

/// UTA-0181 SS 4.4: a replacement picture ready for generateScaled, and the
/// factor it is stored at over the original.
struct ReplacedPicture {
    umat::Image picture;
    std::uint32_t factor = 1;
};

/// UTA-0181 SS 4.4 items 1, 2 and 4: `replacement` read, decoded, given the
/// variant's alpha and resized to `original`'s size times a factor. The error
/// arm is why it was not used (SS 4.5); the texture then keeps `original`.
std::expected<ReplacedPicture, std::string> replacedPicture(const Replacement& replacement,
                                                            const umat::Image& original, bool masked,
                                                            std::uint32_t upscaleCap) try {
    const auto bytes = fs::readFile(replacement.file);
    if (!bytes.has_value()) return std::unexpected("it does not read: " + std::string(bytes.error().message()));
    auto decoded = umat::decodePng(*bytes);
    if (!decoded.has_value()) return std::unexpected(std::string(decoded.error().message()));
    auto stretched = umat::toPowerOfTwo(*decoded);
    if (!stretched.has_value()) return std::unexpected(std::string(stretched.error().message()));
    // Item 1: the masked variant keeps the picture's own alpha; the opaque one
    // is opaque. No fill runs on a replacement.
    if (!masked)
        for (std::size_t alpha = 3; alpha < stretched->pixels.size(); alpha += 4) stretched->pixels[alpha] = std::byte{255};
    // Item 2, inside UTA-0052's output edge as any upscale is.
    const std::uint32_t factor = umat::upscaleFactor(
        original.width, original.height,
        umat::replacementFactor(original.width, original.height, stretched->width, stretched->height, upscaleCap));
    auto sized = umat::resized(*stretched, original.width * factor, original.height * factor);
    if (!sized.has_value()) return std::unexpected(std::string(sized.error().message()));
    return ReplacedPicture{std::move(*sized), factor};
} catch (const std::bad_alloc&) {
    // SS 4.5: a bad replacement never stops a bake, one too large for the
    // memory there is included (UTA-0695).
    return std::unexpected("there is not enough memory to read it");
}

/// One variant, or why it cannot be made. The error arm is a SKIP and never a
/// refusal of the bake: every failure SS 4.6 lists belongs to one texture, and
/// the bake goes on without it.
std::expected<MadeVariant, std::string> makeVariant(const TextureSite& site,
                                                    const std::string& id, bool masked,
                                                    const upkg::PackageResolver& resolver, JobSystem& jobs,
                                                    const detail::CuratedLookup& curated,
                                                    const urecipe::MaterialAssignment* assignment,
                                                    TextureCache* textureCache,
                                                    const detail::FlameLookup& isFlame,
                                                    std::uint32_t upscaleCap = ubundle::MAX_UPSCALE_FACTOR,
                                                    const Replacement* replacement = nullptr) {
    if (site.holder == nullptr) return std::unexpected(site.unresolved);
    const upkg::Package& holder = *site.holder;

    // Step 1. A Format property skips the texture -- UTA-0010 SS 4.2's rule.
    // Nothing here decodes a format other than palettised, and a block format
    // storing one byte a texel would otherwise be read as palette indices.
    const auto properties = upkg::readProperties(holder, *site.entry);
    if (!properties.has_value())
        return std::unexpected("its properties do not read: "
                               + std::string(properties.error().message()));
    if (carriesFormat(holder, *properties)) return std::unexpected(FORMAT_REFUSED);
    const auto paletteReference = objectProperty(holder, *properties, "palette");

    // Step 2. The palette reference is property DATA, so its range is checked.
    // UTA-0155: an import is followed into the package it names, through the
    // resolver the textures take -- 175 of the reference install's textures
    // keep their palette in another package.
    if (!paletteReference.has_value()
        || paletteReference->kind() == upkg::ObjectReferenceKind::Null)
        return std::unexpected(std::string("it names no palette"));
    const auto paletteSite = objectAt(holder, *paletteReference, resolver, "palette");
    if (!paletteSite.has_value()) return std::unexpected(paletteSite.error());
    const auto palette = upkg::readPalette(*paletteSite->holder, *paletteSite->entry);
    if (!palette.has_value())
        return std::unexpected("its palette does not read: " + std::string(palette.error().message()));

    // Step 3. For a procedural texture the base level is its stored still
    // picture (SS 3 decision 5).
    const auto texture = upkg::readTexture(holder, *site.entry);
    if (!texture.has_value())
        return std::unexpected("it does not read as a texture: "
                               + std::string(texture.error().message()));
    if (texture->mips.empty()) return std::unexpected(std::string("it has no mip levels"));
    const upkg::Mip& base = texture->mips[0];

    const bool storesNoPixels = base.pixels.size() < std::size_t{base.width} * base.height;
    // A picture made here is as large as the file says, and nothing else bounds
    // that: 65535 a side with no pixels would allocate gigabytes, refusing the
    // whole bake (review-code 2026-09-26). umat refuses above it in any case.
    constexpr std::uint32_t MADE_EDGE_LIMIT = ubundle::MAX_TEXTURE_EDGE;
    if (storesNoPixels && (base.width > MADE_EDGE_LIMIT || base.height > MADE_EDGE_LIMIT))
        return std::unexpected(std::format("it has no picture and says it is {}x{}, above {} a side",
                                           base.width, base.height, MADE_EDGE_LIMIT));
    const auto className = holder.objectName(site.entry->objectClass);
    const std::string foldedClass = className.has_value() ? detail::fold(*className) : std::string();
    // UTA-0176: a FireTexture stores no pixels and names no SourceTexture --
    // UT99 draws it from its sparks every frame.
    const bool fireClass = storesNoPixels && foldedClass == "firetexture";
    ShownPicture shown;
    if (auto chosen = choosePicture(shown, holder, *texture, *palette, *properties, fireClass, resolver);
        !chosen.has_value())
        return std::unexpected(chosen.error());

    // Step 4. UTA-0010 SS 4.5's order: the defaults, then the curated
    // library's entry for this picture, then the map recipe's assignment.
    umat::MaterialSettings settings{};
    std::optional<ubundle::FlameLook> flame;
    bool cloth = false;
    if (const auto fingerprint = umat::pictureFingerprint(*shown.mip, *shown.palette)) {
        cloth = umat::isCloth(*fingerprint); // UTA-0055 SS 4.6, keyed as the flame list is
        if (const umat::CuratedOverride* const entry = curated(*fingerprint))
            settings = umat::applied(settings, *entry);
        // UTA-0263 SS 4.1: the flame list is keyed by the same fingerprint. A
        // flame keeps its still as well, so the steps below run unchanged.
        if (!shown.palette->entries.empty() && isFlame(*fingerprint)) flame = flameLookOf(*shown.palette);
    }
    // UTA-0286 SS 4.3: a FireTexture the flame list does not name replays in
    // the renderer from its sparks; it keeps its still as well.
    std::optional<ubundle::FireLook> fire;
    std::string fireSkipped;
    if (fireClass && !flame.has_value()) {
        auto look = fireLookOf(base, texture->sparks, fireSettingsOf(holder, *properties), *palette, masked);
        if (look.has_value()) fire = std::move(*look);
        else fireSkipped = std::move(look).error();
    }
    // UTA-0113 SS 4.5: field by field, so a recipe setting only `metallic`
    // keeps a library `emissive`; its upscale is set directly.
    if (assignment != nullptr) {
        settings = umat::applied(settings, overrideOf(*assignment));
        if (assignment->upscale.has_value()) settings.requestedUpscale = *assignment->upscale;
    }
    // UTA-0341 SS 4.4: a skin only props wear is enlarged at most PROP_UPSCALE.
    settings.requestedUpscale = std::min(settings.requestedUpscale, upscaleCap);

    // UTA-0105 SS 4.1: a liquid class carries its own settings, its class's
    // defaults under them. The still above is unchanged by it.
    std::optional<ubundle::LiquidLook> liquid;
    std::string liquidSkipped;
    if (const auto kind = liquidKindOf(foldedClass)) {
        const auto defaults = classDefaultsOf(holder, site.package, *site.entry, resolver);
        if (!defaults.has_value()) {
            liquidSkipped = defaults.error();
        } else {
            // Array index 0 only: every setting read here is a scalar.
            const LiquidSetting setting = [&](std::string_view wanted) -> std::optional<std::uint8_t> {
                for (const upkg::Property& property : *properties | std::views::reverse) // the last, as textureScale
                    if (property.arrayIndex == 0 && detail::fold(nameOf(holder, property.nameIndex)) == wanted)
                        if (const auto* value = std::get_if<std::uint8_t>(&property.value)) return *value;
                for (const upkg::EffectiveProperty& effective : *defaults)
                    if (effective.property.arrayIndex == 0 && detail::fold(effective.name) == wanted)
                        if (const auto* value = std::get_if<std::uint8_t>(&effective.property.value)) return *value;
                return std::nullopt;
            };
            liquid = liquidLookOf(*kind, setting, base.width, base.height, *palette);
            // UTA-0270: MoveIce is a Bool, so the byte lookup above cannot read it.
            if (liquid.has_value() && liquid->kind == ubundle::LiquidKind::Ice) {
                std::optional<bool> moveIce;
                for (const upkg::Property& property : *properties)
                    if (property.arrayIndex == 0 && detail::fold(nameOf(holder, property.nameIndex)) == "moveice")
                        if (const auto* value = std::get_if<bool>(&property.value)) moveIce = *value;
                if (!moveIce.has_value())
                    for (const upkg::EffectiveProperty& effective : *defaults)
                        if (effective.property.arrayIndex == 0 && detail::fold(effective.name) == "moveice")
                            if (const auto* value = std::get_if<bool>(&effective.property.value)) moveIce = *value;
                liquid->moveIce = moveIce.value_or(false) ? 1 : 0;
            }
            if (!liquid.has_value())
                liquidSkipped = std::format("its size {}x{} is outside 1 to {} a side", base.width, base.height,
                                            ubundle::LIQUID_SIZE_MAX);
        }
    } else if (foldedClass == "texture" && !masked && stillWaterNamed(id)) {
        // UTA-0279: water a mapper drew as a still picture moves as water too.
        liquid = stillWaterLook(base.width, base.height);
    }

    // Step 5.
    const auto resolved = umat::resolve(*shown.mip, *shown.palette, masked);
    if (!resolved.has_value())
        return std::unexpected("umat::resolve refused it: " + std::string(resolved.error().message()));
    // UTA-0246: a picture that is not a power of two a side -- doom2tex's
    // 64x72 -- is stretched to the next one up; generate takes no other.
    // uSize and vSize below still come from `base`, so it maps as before.
    const auto rgba = umat::toPowerOfTwo(*resolved);
    if (!rgba.has_value())
        return std::unexpected("umat::toPowerOfTwo refused it: " + std::string(rgba.error().message()));
    // UTA-0181 SS 4.4: the player's picture in place of the resolved one.
    // uSize and vSize still come from `base`, so it maps as the original did.
    std::optional<ReplacedPicture> replaced;
    std::string replacementSkipped;
    if (replacement != nullptr) {
        auto picture = replacedPicture(*replacement, *rgba, masked, upscaleCap);
        if (picture.has_value()) replaced = std::move(*picture);
        else replacementSkipped = std::move(picture).error();
    }
    const umat::Image& drawn = replaced.has_value() ? replaced->picture : *rgba;
    // UTA-0148: generate is a pure function of id, picture and settings, so a
    // material made by an earlier bake is taken from the cache instead. A
    // replaced one bypasses it: generateScaled makes something else of the
    // same picture.
    std::optional<TextureCacheKey> key;
    std::optional<umat::Material> kept;
    if (textureCache != nullptr && !replaced.has_value()) {
        key = textureCacheKey(id, *rgba, settings);
        kept = textureCache->find(*key, id);
    }
    auto material = replaced.has_value() ? umat::generateScaled(id, replaced->picture, replaced->factor, settings, jobs)
                    : kept.has_value()   ? Result<umat::Material>(std::move(*kept))
                                         : umat::generate(id, *rgba, settings, jobs);
    if (key.has_value() && !kept.has_value() && material.has_value())
        textureCache->store(*key, *material);
    if (!material.has_value())
        return std::unexpected("umat::generate refused it: "
                               + std::string(material.error().message()));
    const double scale = detail::textureScale(holder, *properties);
    // UTA-0161: the emit map is the picture where its height reaches the
    // threshold (umat's emissiveOf); its mean is taken at the picture's own
    // size, before generate's upscale, as the albedo is.
    std::optional<Rgb> emission;
    std::vector<LampRectangle> lamps;
    if (settings.emissive && !flame.has_value()) {
        const auto emit = umat::emissiveOf(drawn, umat::heightOf(drawn), settings.emissiveThreshold);
        emission = meanAlbedo(emit);
        // UTA-0157: even a fire or liquid showing only its still stays flat.
        if (!masked && foldedClass != "firetexture" && !liquidKindOf(foldedClass) && !liquid
            && (assignment == nullptr || assignment->housing.value_or(true)))
            lamps = lampRectangles(emit);
    }
    std::optional<ubundle::CompressedTexture> glass;
    if (liquid.has_value() && liquid->kind == ubundle::LiquidKind::Ice)
        glass = glassOf(holder, *properties, resolver, id, base.width, base.height, jobs);
    std::optional<ubundle::CompressedTexture> detail = detailOf(holder, *properties, resolver, id, jobs);
    // UTA-0277 SS 4.2 step 1: a liquid, flame or fire carries its own look, and
    // a masked variant's holes would move. Judged on the picture as resolved,
    // before any stretch or upscale. The look made decides, not the class.
    std::optional<TileScores> tileScores;
    std::array<std::byte, 32> tileHash{};
    if (!masked && !carriesOwnLook(liquid, flame, fire)) {
        tileScores = ubake::tileScores(*resolved);
        tileHash = pictureHash(*resolved);
    }
    return MadeVariant{
        .material = std::move(*material),
        .uSize = base.width * scale,
        .vSize = base.height * scale,
        .albedo = meanAlbedo(drawn),
        .flame = flame,
        .liquid = liquid,
        .liquidSkipped = std::move(liquidSkipped),
        .fire = std::move(fire),
        .fireSkipped = std::move(fireSkipped),
        .emission = emission,
        .lamps = std::move(lamps),
        .glass = std::move(glass),
        .detail = std::move(detail),
        .tileScores = tileScores,
        .tileHash = tileHash,
        .cutout = masked ? std::optional<Cutout>(cutoutOf(*resolved)) : std::nullopt,
        .cloth = cloth,
        // UTA-0293 SS 4.2: read on the picture as resolved, a texel of which
        // spans `scale` world units.
        .green = isGroundCover(id) && !masked && !carriesOwnLook(liquid, flame, fire)
                     ? greenMapOf(*resolved, scale)
                     : std::nullopt,
        .replacementSkipped = std::move(replacementSkipped),
    };
}

struct Materials {
    std::vector<ubundle::CompressedTexture> textures;
    /// UTA-0113 SS 4.5: each recipe assignment naming a texture the map does
    /// not use, ascending.
    std::vector<std::string> recipeUnused;
    std::vector<ubundle::MaterialRecord> records;
    std::vector<SkippedTexture> skipped;
    /// UTA-0105 SS 6: liquid variants made with no liquid look, and why.
    std::vector<SkippedTexture> skippedLiquids;
    /// UTA-0286 SS 6: non-flame FireTextures made with no fire look, and why.
    std::vector<SkippedTexture> skippedFires;
    /// UTA-0181 SS 4.5: replacements left unused, each file once.
    std::vector<SkippedReplacement> skippedReplacements;
    /// What a surface wears, by (texture reference, masked) -- the lookup GEOM
    /// is built with (UTA-0109 SS 4.4). A variant not made has no entry.
    std::map<std::pair<std::int32_t, bool>, SurfaceMaterial> bySurface;
    /// Each made material's reflectance for the bounce, by id -- UTA-0112
    /// SS 4.5. A material whose base level has no opaque pixel holds
    /// DEFAULT_ALBEDO.
    std::map<std::string, Rgb, std::less<>> albedo;
    /// UTA-0326 SS 4.3: each masked material's cutout, by id.
    Cutouts cutouts;
    /// UTA-0161: each glowing material's mean emission, by id. A material
    /// that does not glow has no entry.
    std::map<std::string, Rgb, std::less<>> emission;
    /// Each made material's index in `records`, by id -- what FLAM names.
    std::map<std::string, std::uint32_t, std::less<>> recordIndex;
    /// UTA-0277 SS 4.2: each material's scores, by id; none where step 1
    /// excludes it.
    std::map<std::string, TileScores, std::less<>> tileScores;
    /// UTA-0293 SS 4.2: each grass material's density, by id.
    std::map<std::string, GreenMap, std::less<>> green;
};

/// UTA-0314: a texture's own bMasked masks every surface wearing it, as the
/// original's renderer does, so PF_MASKED is set on those surfaces before any
/// step reads their flags. A reference that does not resolve, or whose
/// properties do not read, is left alone: step 7 reports it.
Result<void> maskByTexture(const upkg::Package& map, std::string_view mapName,
                           const std::vector<upkg::Model*>& models,
                           const upkg::PackageResolver& resolver) {
    std::map<std::int32_t, bool> masked; // by texture reference, each resolved once
    for (upkg::Model* model : models)
        for (upkg::BspSurf& surf : model->surfs) {
            if (surf.texture.kind() == upkg::ObjectReferenceKind::Null) continue;
            auto found = masked.find(surf.texture.raw());
            if (found == masked.end()) {
                UTA_TRY(const TextureSite site, siteOf(map, mapName, surf.texture, resolver));
                bool flag = false;
                if (site.holder != nullptr && site.entry != nullptr) {
                    const Result<bool> read = upkg::isMaskedTexture(*site.holder, *site.entry);
                    flag = read.has_value() && *read;
                }
                found = masked.emplace(surf.texture.raw(), flag).first;
            }
            if (found->second) surf.polyFlags |= PF_MASKED;
        }
    return {};
}

/// UTA-0350 SS 4.2: every surface wearing one of `textures` -- unmasked
/// material ids, as a recipe names them -- becomes sky, before any step reads
/// the flags. Returns the named textures some surface wears.
Result<std::set<std::string, std::less<>>> skyByTexture(const upkg::Package& map, std::string_view mapName,
                                                        const std::vector<upkg::Model*>& models,
                                                        const upkg::PackageResolver& resolver,
                                                        const std::vector<std::string>& textures) {
    const std::set<std::string, std::less<>> named(textures.begin(), textures.end());
    std::set<std::string, std::less<>> worn;
    std::map<std::int32_t, bool> isSky; // by texture reference, each resolved once
    for (upkg::Model* model : models)
        for (upkg::BspSurf& surf : model->surfs) {
            if (surf.texture.kind() == upkg::ObjectReferenceKind::Null) continue;
            auto found = isSky.find(surf.texture.raw());
            if (found == isSky.end()) {
                UTA_TRY(const TextureSite site, siteOf(map, mapName, surf.texture, resolver));
                const std::string id = umat::materialId(site.package, site.path, false);
                const bool sky = named.contains(id);
                if (sky) worn.insert(id);
                found = isSky.emplace(surf.texture.raw(), sky).first;
            }
            if (found->second) surf.polyFlags |= PF_FAKE_BACKDROP;
        }
    return worn;
}

Result<Materials> bakeMaterials(const upkg::Package& map, std::string_view mapName,
                                const std::vector<const upkg::Model*>& models,
                                const upkg::PackageResolver& resolver, JobSystem& jobs,
                                const detail::CuratedLookup& curated, TextureCache* textureCache,
                                const detail::FlameLookup& isFlame, const urecipe::Recipe* recipe,
                                const std::vector<std::pair<TextureSite, bool>>& propSkins,
                                std::span<const Replacement> replacements) {
    // Which variants each distinct reference needs. A map's surfaces name a
    // few hundred textures thousands of times, so each is resolved once. The
    // level's Model and every mover's contribute alike -- UTA-0119 SS 4.6.
    struct Needs {
        bool opaque = false;
        bool masked = false;
    };
    std::map<std::int32_t, Needs> byReference;
    for (const upkg::Model* model : models)
        for (const upkg::BspSurf& surf : model->surfs) {
            if (surf.texture.kind() == upkg::ObjectReferenceKind::Null) continue;
            Needs& needs = byReference[surf.texture.raw()];
            // The surface's PF_MASKED decides, which maskByTexture has already
            // set wherever the texture's own bMasked is true (UTA-0314). Surfaces
            // sharing any other texture disagree about index 0 (UTA-0009 SS 2
            // item 4).
            if ((surf.polyFlags & PF_MASKED) != 0)
                needs.masked = true;
            else
                needs.opaque = true;
        }

    struct Variant {
        const TextureSite* site = nullptr;
        bool masked = false;
        std::vector<std::int32_t> references; ///< every reference resolving to it
        const urecipe::MaterialAssignment* assignment = nullptr; ///< the recipe's, for both variants
        bool propOnly = false; ///< UTA-0341 SS 4.4: no level surface wears it
        const Replacement* replacement = nullptr; ///< UTA-0181: the player's picture, for both variants
    };
    // UTA-0113: a recipe names a texture without #masked, so both of its
    // variants take the assignment.
    std::map<std::string, const urecipe::MaterialAssignment*, std::less<>> assigned;
    if (recipe != nullptr)
        for (const urecipe::MaterialAssignment& assignment : recipe->materials)
            assigned.emplace(assignment.texture, &assignment);
    // UTA-0181 SS 4.5: a texture's replacement, where it has exactly one that
    // read; the rest are reported now, once each, and the texture keeps its
    // own picture.
    Materials out;
    std::map<std::string, std::vector<const Replacement*>, std::less<>> byKey;
    for (const Replacement& replacement : replacements) byKey[replacement.key()].push_back(&replacement);
    const auto replacementOf = [&](const TextureSite& site, const urecipe::MaterialAssignment* assignment)
        -> const Replacement* {
        if (assignment != nullptr && assignment->replacement == false) return nullptr; // SS 4.6
        // UTA-0721: the map's own folder may name a texture whole, for this map
        // alone, and that wins.
        const std::string package = detail::fold(site.package), path = detail::fold(site.path);
        auto found = byKey.find(detail::fold(mapName) + "/" + package + "." + path);
        if (found == byKey.end()) found = byKey.find(package + "/" + path);
        if (found == byKey.end() || found->second.empty()) return nullptr;
        const std::vector<const Replacement*>& files = found->second;
        if (files.size() == 1 && files.front()->digest.has_value()) return files.front();
        for (const Replacement* const file : files)
            out.skippedReplacements.push_back(SkippedReplacement{
                file->file, files.size() > 1 ? std::format("{} files name this texture; none is used", files.size())
                                             : std::string("it could not be read")});
        byKey.erase(found); // reported once
        return nullptr;
    };
    std::set<std::string, std::less<>> used; // each texture's unmasked id
    std::vector<TextureSite> sites;
    sites.reserve(byReference.size() + propSkins.size()); // `placed` points into it
    std::map<std::string, Variant> variants; // by material id: ascending bytewise
    for (const auto& [raw, needs] : byReference) {
        UTA_TRY(TextureSite site, siteOf(map, mapName, upkg::ObjectReference{raw}, resolver));
        sites.push_back(std::move(site));
        const TextureSite* const placed = &sites.back();
        const std::string texture = umat::materialId(placed->package, placed->path, false);
        const auto found = assigned.find(texture);
        const urecipe::MaterialAssignment* const assignment = found == assigned.end() ? nullptr : found->second;
        const Replacement* const replacement = replacementOf(*placed, assignment);
        used.insert(texture);
        // Two references can resolve to one texture, so a variant keeps every
        // reference naming it and each surface still finds its material.
        if (needs.opaque)
            variants.try_emplace(umat::materialId(placed->package, placed->path, false),
                                 Variant{placed, false, {}, assignment, false, replacement})
                .first->second.references.push_back(raw);
        if (needs.masked)
            variants.try_emplace(umat::materialId(placed->package, placed->path, true),
                                 Variant{placed, true, {}, assignment, false, replacement})
                .first->second.references.push_back(raw);
    }

    // UTA-0341 SS 4.4: each prop skin's variant, made as a surface's is. No
    // surface reference names it; a prop finds it by id.
    for (const auto& [skin, masked] : propSkins) {
        sites.push_back(skin);
        const TextureSite* const placed = &sites.back();
        const std::string texture = umat::materialId(placed->package, placed->path, false);
        const auto found = assigned.find(texture);
        const urecipe::MaterialAssignment* const assignment = found == assigned.end() ? nullptr : found->second;
        used.insert(texture);
        // A variant a surface already asked for keeps its surface's size.
        variants.try_emplace(umat::materialId(placed->package, placed->path, masked),
                             Variant{placed, masked, {}, assignment, true, replacementOf(*placed, assignment)});
    }

    // UTA-0149's sibling UTA-0148: a few variants are made at once, each also
    // spreading its own work over the job system (a job that waits runs
    // queued work, INV-10 of UTA-0002, so nesting cannot deadlock). The
    // results are still TAKEN in id order, which is what keeps TEXS
    // independent of which job finishes first (INV-1). IN_FLIGHT bounds how
    // many variants' working images exist at once, so peak memory stays near
    // IN_FLIGHT variants'. The Install resolver opens and caches, and is not safe
    // from two threads, so it is called under a lock; the packages it hands
    // back are only read.
    constexpr std::size_t IN_FLIGHT = 4;
    std::mutex resolving;
    const upkg::PackageResolver locked = [&](std::string_view name) {
        const std::scoped_lock hold(resolving);
        return resolver(name);
    };
    std::vector<std::pair<const std::string*, const Variant*>> ordered;
    ordered.reserve(variants.size());
    for (const auto& [id, variant] : variants) ordered.emplace_back(&id, &variant);

    for (const auto& [texture, assignment] : assigned)
        if (!used.contains(texture)) out.recipeUnused.push_back(texture);
    // UTA-0581: IN_FLIGHT lanes, each taking the next variant the moment its
    // last one is made, so no variant waits on a slower one to start.
    std::vector<std::optional<std::expected<MadeVariant, std::string>>> results(ordered.size());
    std::vector<std::string> causes(ordered.size()); // what() of a variant that threw
    std::atomic<std::size_t> next{0};
    const std::size_t lanes = std::min(IN_FLIGHT, ordered.size());
    static_cast<void>(jobs.parallelFor(lanes, [&](std::size_t) {
        for (std::size_t i = next.fetch_add(1); i < ordered.size(); i = next.fetch_add(1)) {
            const auto& [id, variant] = ordered[i];
            try {
                results[i].emplace(makeVariant(*variant->site, *id, variant->masked, locked, jobs, curated,
                                            variant->assignment, textureCache, isFlame,
                                            variant->propOnly ? PROP_UPSCALE : ubundle::MAX_UPSCALE_FACTOR,
                                            variant->replacement));
            } catch (const std::exception& e) {
                causes[i] = e.what(); // its slot stays empty
            }
#if defined(__GLIBC__) && !defined(UTA_SANITIZED_ALLOCATOR)
            // Measured: the working images are allocated on worker threads,
            // and glibc keeps each thread's arena at its high water, so
            // without this a bake's peak rose by over 100 MB. Handing freed
            // pages back after each variant keeps it near a one-at-a-time bake's.
            malloc_trim(0);
#endif
        }
    }));
    // A variant that threw left its slot empty. A lane takes ascending
    // indices, so the first empty slot in id order is one that threw, and the
    // refusal does not depend on which job ran first.
    for (std::size_t i = 0; i < ordered.size(); ++i)
        if (!results[i].has_value())
            return fail(ErrorCode::Unknown, "making material " + *ordered[i].first + " threw"
                                                + (causes[i].empty() ? "" : ": " + causes[i]));
    for (std::size_t i = 0; i < ordered.size(); ++i) {
        const std::string& id = *ordered[i].first;
        const Variant& variant = *ordered[i].second;
        auto made = std::move(*results[i]);
        if (!made.has_value()) {
            out.skipped.push_back(SkippedTexture{id, std::move(made).error()});
            continue;
        }
        // UTA-0040 SS 4.3: a masked variant is a cut-out, which parallax would
        // move off its geometry, so it carries no depth.
        out.recordIndex.emplace(id, static_cast<std::uint32_t>(out.records.size()));
        out.records.push_back(ubundle::MaterialRecord{made->material.id, made->material.metallic,
                                                      variant.masked ? std::uint8_t{0} : made->material.parallaxDepth,
                                                      made->flame, made->liquid, std::move(made->fire),
                                                      ubundle::TileKind::Fixed, made->tileHash});
        // UTA-0272: a liquid, flame or fire keeps its own look, never a pane's.
        out.records.back().pane = isGlassPane(id) && !carriesOwnLook(out.records.back());
        if (made->liquid && made->liquid->kind == ubundle::LiquidKind::Wet && variant.assignment != nullptr)
            out.records.back().acid = variant.assignment->acid; // UTA-0686
        if (made->tileScores.has_value()) out.tileScores.emplace(id, *made->tileScores);
        if (!made->liquidSkipped.empty())
            out.skippedLiquids.push_back(SkippedTexture{id, std::move(made->liquidSkipped)});
        if (!made->fireSkipped.empty())
            out.skippedFires.push_back(SkippedTexture{id, std::move(made->fireSkipped)});
        // Both variants of a texture share one file; it is reported once.
        if (!made->replacementSkipped.empty()
            && std::ranges::none_of(out.skippedReplacements, [&](const SkippedReplacement& skipped) {
                   return skipped.file == variant.replacement->file;
               }))
            out.skippedReplacements.push_back(
                SkippedReplacement{variant.replacement->file, std::move(made->replacementSkipped)});
        out.albedo.emplace(id, made->albedo.value_or(Rgb{DEFAULT_ALBEDO, DEFAULT_ALBEDO, DEFAULT_ALBEDO}));
        if (made->emission.has_value()) out.emission.emplace(id, *made->emission);
        if (made->cutout.has_value()) out.cutouts.emplace(id, std::move(*made->cutout));
        if (made->green.has_value()) out.green.emplace(id, std::move(*made->green));
        for (ubundle::CompressedTexture& texture : made->material.maps)
            out.textures.push_back(std::move(texture));
        if (made->glass.has_value()) out.textures.push_back(std::move(*made->glass)); // UTA-0270
        if (made->detail.has_value()) out.textures.push_back(std::move(*made->detail)); // UTA-0275
        for (const std::int32_t raw : variant.references)
            out.bySurface.emplace(
                std::pair{raw, variant.masked},
                SurfaceMaterial{id, made->uSize, made->vSize, made->cloth,
                                made->liquid.has_value() && made->liquid->kind != ubundle::LiquidKind::Ice, made->lamps});
    }
    return out;
}

/// UTA-0277 SS 4.2 and SS 4.5: each material's tile kind, once the level's
/// surfaces are known, and the questions for the Unsure ones. A material no
/// surface spans two repeats of is excluded (step 1), so its hash is cleared
/// and no answer can move it.
std::vector<TileQuestion> judgeTileKinds(Materials& materials,
                                         const std::map<std::string, TileSurfaces, std::less<>>& surfaces,
                                         const TileLimits& limits) {
    std::vector<TileQuestion> questions;
    for (ubundle::MaterialRecord& record : materials.records) {
        const auto scores = materials.tileScores.find(record.id);
        const auto found = surfaces.find(record.id);
        if (scores == materials.tileScores.end() || found == surfaces.end() || !found->second.spansTwo) {
            record.tileKind = ubundle::TileKind::Fixed;
            record.tileHash = {};
            continue;
        }
        record.tileKind = judgeTile(scores->second, limits);
        if (record.tileKind != ubundle::TileKind::Unsure) continue;
        const TileSurfaces& where = found->second;
        questions.push_back(TileQuestion{record.id, detail::hex(record.tileHash), scores->second.lines,
                                         scores->second.spots, where.surfaces, where.at, where.normal,
                                         where.extent});
    }
    // Most surfaces first; the id breaks a tie, so the order is the bake's own.
    std::ranges::stable_sort(questions, [](const TileQuestion& a, const TileQuestion& b) {
        return a.surfaces > b.surfaces;
    });
    return questions;
}

// ------------------------------------------------------------------ SS 4.7

/// What every light-probe gather of one map shares -- UTA-0112 SS 4.8.
struct ProbeScene {
    const ubundle::Geometry& geometry;
    const ubundle::CollisionTree& level;
    const AlbedoLookup& albedo;
    const OwnLightLookup& own;
    const std::optional<ProbeReach>& reach;
    const std::optional<Vec3>& sky;
    const std::optional<ubundle::PaintedSky>& painted;
    std::span<const ubundle::CollisionTree> filled{}; ///< bakeLightProbes'
    const PoolGlow* pools = nullptr;                  ///< bakeLightProbes'
};

/// LPRB: the map's light probes, and the two layers the recipe's lamps may
/// add, each gathered from its own set of lights at the probes' lattice:
/// - the probes: the map's own lights whole, the switched-off ones back in
///   their export order, so off draws a bake with no switch-off; and the sun
///   (UTA-0256 SS 4.7);
/// - `switched`, when a lamp restores a light: sky, glow and sun included,
///   the switched-off lights out (SS 4.7);
/// - `added`, when a lamp adds: the adding lamps' bounce alone, with no sky,
///   glow or sun, which the probes already hold (SS 4.3 step 5).
Result<ubundle::LightProbes> mapLightProbes(const ProbeScene& scene, const Actors& actors,
                                            const std::optional<std::vector<ubundle::AddedLamp>>& lamps,
                                            const std::optional<ubundle::Sun>& sun, JobSystem& jobs,
                                            std::string_view mapName) {
    std::vector<ubundle::Light> mapLights = actors.lights;
    if (lamps)
        for (const ubundle::AddedLamp& lamp : *lamps)
            if (lamp.restores) mapLights.push_back(lamp.light);
    std::ranges::sort(mapLights, {}, &ubundle::Light::exportIndex);
    std::vector<ubundle::Light> probeLights = bakedLights(mapLights, actors.placements);
    if (sun) probeLights.push_back(ubundle::lightOfSun(*sun)); // SS 4.4: the base layer, never `added`
    UTA_TRY(ubundle::LightProbes probes,
            withMapContext(bakeLightProbes(scene.geometry, scene.level, probeLights, scene.albedo, jobs, scene.reach,
                                   scene.own, scene.sky, scene.painted, PROBE_CELL_LIMIT, scene.filled,
                                   scene.pools),
                   mapName));
    // Each further layer stands at the probes' own lattice, or the baker is at
    // fault.
    // `which` names the layer in the refusal.
    const auto cubesOf = [&probes](const ubundle::LightProbes& layer, std::string_view which)
        -> Result<std::vector<std::array<std::array<float, 3>, 6>>> {
        const auto misplaced = [which] {
            return fail(ErrorCode::MalformedData,
                        std::format("lamps: the {} probes do not stand where the level's do -- a baker fault", which));
        };
        if (layer.probes.size() != probes.probes.size()) return misplaced();
        std::vector<std::array<std::array<float, 3>, 6>> cubes;
        cubes.reserve(layer.probes.size());
        for (std::size_t p = 0; p < layer.probes.size(); ++p) {
            if (layer.probes[p].cell != probes.probes[p].cell) return misplaced();
            cubes.push_back(layer.probes[p].cube);
        }
        return cubes;
    };
    // Bounce does not add across lights, so `switched` is a whole second
    // gather and not a difference.
    if (lamps && std::ranges::any_of(*lamps, &ubundle::AddedLamp::restores)) {
        std::vector<ubundle::Light> onLights = bakedLights(actors.lights, actors.placements);
        if (sun) onLights.push_back(ubundle::lightOfSun(*sun));
        UTA_TRY(const ubundle::LightProbes layer,
                withMapContext(bakeLightProbes(scene.geometry, scene.level, onLights, scene.albedo, jobs, scene.reach,
                                       scene.own, scene.sky, scene.painted, PROBE_CELL_LIMIT, scene.filled,
                                       scene.pools),
                       mapName));
        UTA_TRY(probes.switched, cubesOf(layer, "switched-off"));
    }
    std::vector<ubundle::Light> lampLights;
    if (lamps)
        for (const ubundle::AddedLamp& lamp : *lamps)
            if (!lamp.restores) lampLights.push_back(lamp.light);
    if (!lampLights.empty()) {
        UTA_TRY(const ubundle::LightProbes layer,
                withMapContext(bakeLightProbes(scene.geometry, scene.level, bakedLights(lampLights, actors.placements),
                                       scene.albedo, jobs, scene.reach, {}, std::nullopt, std::nullopt,
                                       PROBE_CELL_LIMIT, scene.filled),
                       mapName));
        UTA_TRY(probes.added, cubesOf(layer, "added-lamp"));
    }
    return probes;
}

} // namespace

namespace detail {

bool isCachedBake(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    std::array<char, ubundle::HEADER_SIZE> header{};
    file.read(header.data(), static_cast<std::streamsize>(header.size()));
    if (file.gcount() != static_cast<std::streamsize>(header.size())) return false;
    return ubundle::readHeader(std::as_bytes(std::span<const char>(header))).has_value();
}

} // namespace detail

Result<BakeResult> bake(const upkg::Package& map, std::string_view mapName, Install& install,
                        JobSystem& jobs) {
    return detail::bake(map, mapName, install.resolver(), jobs, &umat::curated,
                        umat::TEXTURE_BUDGET_BYTES);
}

namespace detail {

// ------------------------------------------------------------ SS 4.5 steps 1-2

Result<const upkg::ExportEntry*> findLevel(const upkg::Package& map, std::string_view mapName) {
    const upkg::ExportEntry* found = nullptr;
    std::size_t count = 0;
    for (const upkg::ExportEntry& entry : map.exports()) {
        if (classOf(map, entry) != "level") continue;
        if (found == nullptr) found = &entry;
        ++count;
    }
    if (count == 0) return std::unexpected(malformed(mapName, "the map has no Level export"));
    if (count > 1)
        return std::unexpected(malformed(mapName, "the map has " + std::to_string(count)
                                                      + " Level exports, and a bake reads one"));
    return found;
}

Result<const upkg::ExportEntry*> findModel(const upkg::Package& map, const upkg::Level& level,
                                           std::string_view mapName) {
    // `Level::model` comes out of the export's DATA, which Package::open did
    // not validate, so its range is checked here rather than trusted.
    if (level.model.kind() != upkg::ObjectReferenceKind::Export
        || level.model.index() >= map.exports().size())
        return std::unexpected(malformed(mapName, "the level names no Model export of the map"));
    const upkg::ExportEntry& entry = map.exports()[level.model.index()];
    if (classOf(map, entry) != "model")
        return std::unexpected(malformed(
            mapName, "the level's Model reference names an export of class '"
                         + std::string(map.objectName(entry.objectClass).value_or("?"))
                         + "', not Model"));
    return &entry;
}

double textureScale(const upkg::Package& holder, std::span<const upkg::Property> properties) {
    // UTA-0719: a repeated property keeps its last value, as the engine's
    // loading does, and a scale under any real one (0.04 is the library's
    // least, 2026-12-24) is held up, since a texture place is divided by it.
    constexpr double LEAST = 1.0 / 1024;
    for (const upkg::Property& property : properties | std::views::reverse) {
        if (fold(nameOf(holder, property.nameIndex)) != "drawscale") continue;
        const auto* const value = std::get_if<float>(&property.value);
        return value != nullptr && std::isfinite(*value) && *value > 0 ? std::max<double>(*value, LEAST) : 1.0;
    }
    return 1.0;
}

Result<TextureExport> resolveTexture(const upkg::Package& map, std::string_view mapName,
                                     upkg::ObjectReference reference,
                                     const upkg::PackageResolver& resolver) {
    UTA_TRY(const TextureSite site, siteOf(map, mapName, reference, resolver));
    return TextureExport{site.holder, site.entry};
}

Result<BakeResult> bake(const upkg::Package& map, std::string_view mapName,
                        const upkg::PackageResolver& resolver, JobSystem& jobs,
                        const CuratedLookup& curated, std::uint64_t budgetBytes,
                        TextureCache* textureCache, const FlameLookup& isFlame,
                        const urecipe::Recipe* recipe, const TileLimits& tileLimits,
                        std::span<const Replacement> replacements) {
    // UTA-0129: each step below is a phase, in the order docs/specs/
    // UTA-0129-benchmark-tool.md SS 4.2 lists. No phase is opened inside a job.
    PhaseTimes times;
    std::optional<PhaseScope> phase(std::in_place, &times, "level");

    // 1. The level, and 2. its world.
    UTA_TRY(const upkg::ExportEntry* const levelExport, findLevel(map, mapName));
    UTA_TRY(const upkg::Level level, withMapContext(upkg::readLevel(map, *levelExport), mapName));
    UTA_TRY(const upkg::ExportEntry* const modelExport, findModel(map, level, mapName));
    UTA_TRY(upkg::Model model, withMapContext(upkg::readModel(map, *modelExport), mapName));

    // 3. ROOM, with default options; the report rides along.
    phase.emplace(&times, "rooms");
    UTA_TRY(umap::RoomBuildResult rooms, withMapContext(umap::buildRoomMap(model), mapName));

    // 4. NAVG and WIRG.
    phase.emplace(&times, "nav");
    UTA_TRY(unav::NavGraph nav, withMapContext(unav::buildNavGraph(map, level, resolver), mapName));
    phase.emplace(&times, "wiring");
    UTA_TRY(unav::WiringGraph wiring, withMapContext(unav::buildWiringGraph(map), mapName));

    // 5. PLAC and LITE -- UTA-0110 SS 4.7, moved ahead of the materials by
    // UTA-0119 SS 4.6: the movers are found from them.
    phase.emplace(&times, "actors");
    UTA_TRY(Actors actors, withMapContext(buildActors(map, mapName, level, resolver), mapName));
    // UTA-0156 SS 4.3: each zone's ambient and fog flag, from the actors step 5 placed.
    std::vector<ubundle::Zone> zones = buildZones(model, actors.placements);
    // UTA-0156 SS 4.5: the level's brightness rides on every light, ahead of
    // step 11's probes, which light the level with the same records.
    const float levelBrightness = levelBrightnessOf(actors.placements);
    for (ubundle::Light& light : actors.lights) light.levelBrightness = levelBrightness;

    // 6. The movers, and each one's Model -- UTA-0119 SS 4.6. A Model that
    // does not read keeps its refusal's own code, naming the actor (INV-9).
    phase.emplace(&times, "movers");
    UTA_TRY(const std::vector<MoverSite> movers, withMapContext(findMovers(map, actors.placements), mapName));
    std::vector<upkg::Model> moverModels;
    moverModels.reserve(movers.size());
    for (const MoverSite& mover : movers) {
        auto read = upkg::readModel(map, *mover.model);
        if (!read.has_value())
            return std::unexpected(
                read.error()
                    .withContext("reading mover " + actors.placements.actors[mover.placement].path)
                    .withContext(prefixFor(mapName)));
        // UTA-0318: a surface wearing no texture wears its brush polygon's.
        wearBrushPolygonTextures(map, *read);
        moverModels.push_back(std::move(*read));
    }

    // 6b. The props, and each one's mesh -- UTA-0341 SS 4.1. Ahead of the
    // materials, which make their skins.
    phase.emplace(&times, "props");
    FoundProps props = findProps(actors.placements, map, mapName, resolver);
    // Each distinct skin and variant once, by a key naming its source.
    std::map<std::string, TextureSite> skinSites;
    std::vector<std::pair<TextureSite, bool>> propSkins;
    const auto skinKey = [](const SkinSource& skin) {
        return skin.path.empty() ? skin.holderName + "#" + std::to_string(skin.reference.raw()) : skin.path;
    };
    for (const PropSite& prop : props.props)
        for (std::size_t m = 0; m < prop.skins.size(); ++m) {
            const SkinSource& skin = prop.skins[m];
            if (skin.empty()) continue;
            auto known = skinSites.find(skinKey(skin));
            if (known == skinSites.end()) {
                UTA_TRY(TextureSite site, skin.path.empty()
                                              ? siteOf(*skin.holder, skin.holderName, skin.reference, resolver)
                                              : siteOfPath(map, mapName, skin.path, resolver));
                known = skinSites.emplace(skinKey(skin), std::move(site)).first;
            }
            const bool masked = wantsMasked(prop.mesh->materials[m].polyFlags | prop.addedFlags);
            propSkins.emplace_back(known->second, masked);
        }
    // UTA-0510: each corona light's Skin, made as a prop's skin is. The
    // renderer finds it by the folded path PLAC writes the Skin as, which is
    // the id it is made under (UTA-0110 INV-8, umat::materialId).
    std::set<std::string, std::less<>> coronaSkins;
    for (const ubundle::Light& light : actors.lights) {
        if (!light.corona) continue;
        const ubundle::ActorPlacement* const actor = ubundle::placementAt(actors.placements, light.exportIndex);
        if (actor == nullptr) continue;
        const ubundle::PropertyRecord* const named = ubundle::resolvedProperty(
            "skin", ubundle::ValueKind::Object, *actor, actors.placements.classes[actor->classIndex]);
        const auto* const path = named == nullptr ? nullptr : std::get_if<std::string>(&named->value);
        if (path == nullptr || path->empty() || !coronaSkins.insert(*path).second) continue;
        auto known = skinSites.find(*path);
        if (known == skinSites.end()) {
            UTA_TRY(TextureSite site, siteOfPath(map, mapName, *path, resolver));
            known = skinSites.emplace(*path, std::move(site)).first;
        }
        propSkins.emplace_back(known->second, false);
    }

    // 7. TEXS and MATS, over the level's Model and every mover's.
    phase.emplace(&times, "materials");
    std::set<std::string, std::less<>> skyWorn;
    {
        std::vector<upkg::Model*> masking{&model};
        for (upkg::Model& moverModel : moverModels) masking.push_back(&moverModel);
        UTA_CHECK(maskByTexture(map, mapName, masking, resolver));
        // UTA-0350 SS 4.2: a map with a sky of its own needs no painted one.
        if (recipe != nullptr && recipe->sky) {
            if (ubundle::skyViewOf(actors.placements))
                return std::unexpected(Error(ErrorCode::InvalidArgument,
                                             "the recipe's [sky] is for a map that only paints its sky, "
                                             "and this map has a sky zone")
                                           .withContext(prefixFor(mapName)));
            UTA_TRY(skyWorn, skyByTexture(map, mapName, masking, resolver, recipe->sky->textures));
        }
    }
    std::vector<const upkg::Model*> surfaced{&model};
    for (const upkg::Model& moverModel : moverModels) surfaced.push_back(&moverModel);
    UTA_TRY(Materials materials,
            bakeMaterials(map, mapName, surfaced, resolver, jobs, curated, textureCache, isFlame, recipe, propSkins,
                          replacements));
    // UTA-0350 SS 4.2: a sky texture no surface wears is reported as an unused
    // assignment is.
    if (recipe != nullptr && recipe->sky) {
        for (const std::string& texture : recipe->sky->textures)
            if (!skyWorn.contains(texture)) materials.recipeUnused.push_back(texture);
        std::ranges::sort(materials.recipeUnused);
        const auto repeated = std::ranges::unique(materials.recipeUnused);
        materials.recipeUnused.erase(repeated.begin(), repeated.end());
    }

    // 8. GEOM, each surface wearing the variant step 7 made for it --
    // UTA-0109 SS 4.4.
    phase.emplace(&times, "geometry");
    const MaterialLookup lookup = [&materials](upkg::ObjectReference texture,
                                               bool masked) -> const SurfaceMaterial* {
        const auto found = materials.bySurface.find({texture.raw(), masked});
        return found == materials.bySurface.end() ? nullptr : &found->second;
    };

    // UTA-0263 SS 4.3: the level's flame sheets become FLAM records, and so
    // leave GEOM. Movers' surfaces are never sheets. Timed as geometry.
    const FlameMaterialLookup flameMaterial = [&](upkg::ObjectReference texture,
                                                  bool masked) -> std::optional<std::uint32_t> {
        const SurfaceMaterial* const made = lookup(texture, masked);
        if (made == nullptr) return std::nullopt;
        const auto index = materials.recordIndex.find(made->id);
        if (index == materials.recordIndex.end() || !materials.records[index->second].flame.has_value())
            return std::nullopt;
        return index->second;
    };
    FlameSheets flames = findFlameSheets(model, flameMaterial);
    // UTA-0109 SS 4.6: the recipe's hidden brushes leave GEOM with the
    // sheets, and their openings are covered.
    Hiding hiding;
    if (recipe != nullptr && !recipe->hidden.empty()) {
        UTA_TRY(hiding, withMapContext(hideBrushes(map, model, recipe->hidden), mapName));
    }
    std::vector<std::uint32_t> omitted;
    std::ranges::set_union(flames.surfaces, hiding.surfaces, std::back_inserter(omitted));
    SwayReport sway; // UTA-0055 SS 4.2
    ubundle::Geometry housings;
    UTA_TRY(ubundle::Geometry geometry, withMapContext(buildGeometry(model, lookup, zones.size(), omitted, &sway,
                                                             &rooms.map, hiding.covers, &housings),
                                               mapName));
    // UTA-0331: the shapes the recipe builds join GEOM here, so every later
    // step sees them as the level's own surfaces.
    if (recipe != nullptr && !recipe->builds.empty()) {
        std::map<std::string, const SurfaceMaterial*, std::less<>> wornById;
        for (const auto& [surface, material] : materials.bySurface) wornById.emplace(material.id, &material);
        const WornTextureLookup worn = [&wornById](std::string_view texture) -> WornTexture {
            for (const bool masked : {false, true})
                if (const auto found = wornById.find(std::string(texture) + (masked ? "#masked" : ""));
                    found != wornById.end())
                    return {.material = found->second, .masked = masked};
            return {};
        };
        UTA_TRY(const ubundle::Geometry built,
                withMapContext(buildShapes(recipe->builds, worn, rooms.map, zones.size()), mapName));
        geometry = mergeGeometry({&geometry, &built});
    }
    std::vector<TileQuestion> tileQuestions = judgeTileKinds(materials, tileSurfaces(model, lookup, omitted, hiding.covers), tileLimits);

    // Two steps ask the drawn surfaces what blocks a ray, so they share one
    // SurfaceRays, and the "strips" phase times both.
    phase.emplace(&times, "strips");
    {
        const SurfaceRays surfaces(geometry);
        // UTA-0162 SS 4.2: rows of lights become strips here, before step 11's
        // probes gather them, so the probes and LITE see the same strips.
        // After step 8, because rule 5 asks the drawn surfaces whether a
        // member sees the next (UTA-0255).
        markStrips(actors.lights,
                   [&surfaces](const Vec3& from, const Vec3& to) { return surfaces.blocked(from, to); });
        // UTA-0294: each tile question's camera clearance, TileQuestion::clear.
        setCameraClearance(tileQuestions, surfaces);
    }
    // UTA-0263 SS 4.5: after the strips, so no flame names an absorbed light.
    assignFlameLights(flames.flames, actors.lights);

    // UTA-0341 SS 4.3 and SS 4.4: each prop placed, wearing what step 7 made.
    // Timed as geometry.
    const PropMaterialLookup propMaterial = [&](const SkinSource& skin, bool masked) -> std::optional<std::string> {
        if (skin.empty()) return std::nullopt;
        const auto site = skinSites.find(skinKey(skin));
        if (site == skinSites.end()) return std::nullopt;
        std::string id = umat::materialId(site->second.package, site->second.path, masked);
        if (!materials.recordIndex.contains(id)) return std::nullopt;
        return id;
    };
    std::map<std::uint32_t, ubundle::Geometry> placedProps; // by the actor's export index
    for (const PropSite& prop : props.props)
        placedProps.emplace(prop.exportIndex, placeProp(prop, propMaterial, rooms.map, zones.size()));
    const PropShapeLookup propShape = [&placedProps](std::uint32_t exportIndex) -> const ubundle::Geometry* {
        const auto found = placedProps.find(exportIndex);
        return found == placedProps.end() ? nullptr : &found->second;
    };

    // UTA-0256 SS 4.3: the recipe's lamps, copied from lights with strips
    // marked and from the flames just found.
    std::optional<std::vector<ubundle::AddedLamp>> lamps;
    if (recipe != nullptr && !recipe->lamps.empty()) {
        phase.emplace(&times, "lamps");
        UTA_TRY(lamps, withMapContext(buildLamps(map, model, recipe->lamps, actors.lights, actors.placements, lookup, flames,
                                         rooms.map, zones.size(), propShape),
                              mapName));
    }
    // UTA-0701: a hidden brush's flames go with its surfaces. After the lamps,
    // whose fitting may be a brush the recipe hides where it stood.
    for (std::size_t k = flames.flames.size(); k-- > 0;) {
        if (!std::ranges::includes(hiding.surfaces, flames.sources[k])) continue;
        flames.flames.erase(flames.flames.begin() + static_cast<std::ptrdiff_t>(k));
        flames.sources.erase(flames.sources.begin() + static_cast<std::ptrdiff_t>(k));
    }
    // UTA-0256 SS 4.7: the lights the recipe switches off leave LITE after the
    // lamps are copied, so a lamp may copy one, and come back as LAMP records
    // that restore them, after the records that add.
    if (recipe != nullptr && !recipe->switchedOff.empty()) {
        phase.emplace(&times, "lamps");
        UTA_TRY(std::vector<ubundle::AddedLamp> restoring,
                withMapContext(switchOff(map, recipe->switchedOff, actors.lights, flames.flames), mapName));
        if (!lamps) lamps.emplace();
        for (ubundle::AddedLamp& record : restoring) lamps->push_back(std::move(record));
    }

    // 9. MOVR, in export order -- UTA-0119 SS 4.5.
    phase.emplace(&times, "mover-shapes");
    std::vector<ubundle::MoverShape> shapes;
    shapes.reserve(movers.size());
    for (std::size_t i = 0; i < movers.size(); ++i) {
        UTA_TRY(ubundle::MoverShape shape,
                withMapContext(buildMover(movers[i], moverModels[i], actors.placements, lookup), mapName));
        // UTA-0156 SS 4.3: a mover takes the zone at its placed location.
        const std::uint8_t zone = ubundle::zoneAt(rooms.map, shape.location, zones.size());
        for (ubundle::GeometryVertex& vertex : shape.geometry.vertices) vertex.zone = zone;
        shapes.push_back(std::move(shape));
    }

    // 10. COLL: the level's tree, then each mover's, in export order, from
    // the Model step 6 read -- UTA-0111 SS 4.6.
    phase.emplace(&times, "collision");
    ubundle::Collision collision;
    UTA_TRY(collision.level, withMapContext(buildCollision(model), mapName));
    collision.movers.reserve(movers.size());
    for (std::size_t i = 0; i < movers.size(); ++i) {
        UTA_TRY(ubundle::MoverCollision tree,
                withMapContext(buildMoverCollision(movers[i], moverModels[i], actors.placements), mapName));
        collision.movers.push_back(std::move(tree));
    }
    if (recipe != nullptr) collision.builds = solidShapes(recipe->builds);
    // UTA-0721: what is hidden and covers nothing stops nothing.
    bool opened = false;
    for (const std::vector<std::uint32_t>& nodes : hiding.freed) opened |= openSpace(collision.level, nodes);

    // 11. LPRB -- UTA-0112 SS 4.8: one bounce of the static lights, gathered at
    // lattice points near the level's surfaces. A batch with no material
    // reflects DEFAULT_ALBEDO, as a material with no opaque pixel does (SS 4.5).
    phase.emplace(&times, "light-probes");
    const AlbedoLookup albedo = [&materials](std::string_view id) {
        const auto found = materials.albedo.find(id);
        return found == materials.albedo.end() ? Rgb{DEFAULT_ALBEDO, DEFAULT_ALBEDO, DEFAULT_ALBEDO}
                                               : found->second;
    };
    // UTA-0161: a glowing material adds its mean emission to what it sends
    // on, and a liquid drawn PF_Unlit sends on its picture.
    const OwnLightLookup own = [&materials](std::string_view id) {
        OwnLight out;
        if (const auto found = materials.emission.find(id); found != materials.emission.end())
            out.emission = found->second;
        if (const auto index = materials.recordIndex.find(id); index != materials.recordIndex.end())
            out.unlitGlows = materials.records[index->second].liquid.has_value();
        return out;
    };
    // UTA-0338 SS 4.2: the recipe's sun, carrying the level's brightness as
    // every light does. It is no actor, so bakedLights would not keep it.
    std::optional<ubundle::Sun> sun;
    if (recipe != nullptr && recipe->sun)
        sun = ubundle::Sun{.yaw = static_cast<std::int32_t>(recipe->sun->yaw),
                           .pitch = static_cast<std::int32_t>(recipe->sun->pitch),
                           .hue = recipe->sun->hue,
                           .saturation = recipe->sun->saturation,
                           .brightness = recipe->sun->brightness,
                           .levelBrightness = levelBrightness};
    // SS 4.12 item 2 (UTA-0292): a ray meeting the sky carries on from where
    // the renderer draws the sky from.
    std::optional<Vec3> sky;
    if (const auto view = ubundle::skyViewOf(actors.placements))
        sky = Vec3{view->location[0], view->location[1], view->location[2]};
    // UTA-0350 SS 4.3: the recipe's painted sky, linear, its cover a share.
    // UTA-0383: stored as a picture is, so the screen's exposure shows the
    // recipe's colours; stored as shown, it drew near white and lit the map
    // five times over.
    std::optional<ubundle::PaintedSky> painted;
    if (recipe != nullptr && recipe->sky) {
        const auto linear = [](const std::array<std::uint8_t, 3>& srgb) {
            std::array<float, 3> out{};
            for (std::size_t c = 0; c < 3; ++c)
                out[c] = static_cast<float>(linearOf(srgb[c]) / ubundle::PAINTED_SKY_EXPOSURE);
            return out;
        };
        painted = ubundle::PaintedSky{.top = linear(recipe->sky->top),
                                      .horizon = linear(recipe->sky->horizon),
                                      .clouds = static_cast<float>(recipe->sky->clouds) / 100.0f,
                                      .hazeStart = static_cast<float>(recipe->sky->haze) / 100.0f};
    }
    // SS 4.6 step 2: the navigation points' reach, else (UTA-0375) the
    // level's own bounding box.
    std::optional<ProbeReach> reach = probeReachOf(actors.placements);
    if (!reach) reach = levelReachOf(model);
    // UTA-0721: a build may stand where the space was opened, so there a probe
    // must miss it. Elsewhere builds stay unasked, as every map was baked.
    const std::span<const ubundle::CollisionTree> filled =
        opened ? std::span<const ubundle::CollisionTree>(collision.builds) : std::span<const ubundle::CollisionTree>{};
    const PoolGlow pools(geometry, rooms.map, zones); // SS 4.14
    UTA_TRY(ubundle::LightProbes probes,
            mapLightProbes(ProbeScene{.geometry = geometry,
                                      .level = collision.level,
                                      .albedo = albedo,
                                      .own = own,
                                      .reach = reach,
                                      .sky = sky,
                                      .painted = painted,
                                      .filled = filled,
                                      .pools = &pools},
                           actors, lamps, sun, jobs, mapName));

    // UTA-0157: the frames receive both atlases but intercept no light.
    // Keep the original ray targets, including each still mover, for both.
    std::optional<ubundle::Geometry> blockers;
    if (!housings.indices.empty()) {
        auto drawn = mergeGeometry({&geometry, &housings});
        blockers = chartedGeometry(geometry, shapes);
        if (!blockers) blockers = std::move(geometry);
        geometry = std::move(drawn);
    }
    const auto* targets = blockers ? &*blockers : nullptr;

    // 11b. AOCC -- UTA-0164 SS 4.4: how enclosed each texel of each lit
    // surface is. A level with no GEOM has no AOCC.
    phase.reset();
    std::optional<ubundle::Occlusion> occlusion;
    if (!geometry.vertices.empty()) {
        phase.emplace(&times, "occlusion");
        // UTA-0439 SS 4.3: over GEOM and each still mover after it, placed.
        const std::optional<ubundle::Geometry> charted = chartedGeometry(geometry, shapes);
        UTA_TRY(ubundle::Occlusion baked,
                withMapContext(bakeOcclusion(charted ? *charted : geometry, jobs, OCCLUSION_TEXEL_SIZE, targets),
                               mapName));
        occlusion = std::move(baked);
    }

    BakeResult result;
    // UTA-0292 SS 4.2: the lookups' answers for each record, before the
    // records move into the bundle.
    result.materialLight.reserve(materials.records.size());
    for (const ubundle::MaterialRecord& record : materials.records)
        result.materialLight.push_back({record.id, albedo(record.id), own(record.id)});
    result.rooms = std::move(rooms.report);
    result.skipped = std::move(materials.skipped);
    result.skippedFlames = std::move(flames.skipped);
    result.skippedLiquids = std::move(materials.skippedLiquids);
    result.skippedFires = std::move(materials.skippedFires);
    result.skippedReplacements = std::move(materials.skippedReplacements);
    std::ranges::sort(result.skippedReplacements, {}, &SkippedReplacement::file); // by path, as Bake.h says
    result.sway = sway;
    result.housings = static_cast<std::uint32_t>(housings.batches.size());
    result.recipeUnused = std::move(materials.recipeUnused);
    result.tileQuestions = std::move(tileQuestions);

    // Every section is written, and empty where the level has none, so a
    // present but empty section says the level was examined (UTA-0008 SS 4.4).
    // Derived: a bake read an install (docs/design.md rule 15).
    result.bundle.header.origin = ubundle::Origin::Derived;
    result.bundle.header.kind = ubundle::BundleKind::Map;
    result.bundle.rooms = std::move(rooms.map);
    result.bundle.nav = std::move(nav);
    result.bundle.wiring = std::move(wiring);
    result.bundle.textures = std::move(materials.textures);
    result.bundle.materials = std::move(materials.records);
    result.bundle.geometry = std::move(geometry);
    result.bundle.placements = std::move(actors.placements);
    result.bundle.lights = std::move(actors.lights);
    result.bundle.movers = std::move(shapes);
    result.bundle.collision = std::move(collision);
    result.bundle.lightProbes = std::move(probes);
    result.bundle.zones = std::move(zones);
    result.bundle.occlusion = std::move(occlusion);
    result.bundle.flames = std::move(flames.flames);
    result.bundle.lamps = std::move(lamps);
    result.bundle.sun = sun;
    result.bundle.paintedSky = painted;
    // UTA-0053: the recipe's percentages as the factors the renderer applies.
    if (recipe != nullptr && recipe->grade)
        result.bundle.grade = ubundle::Grade{.contrast = static_cast<float>(recipe->grade->contrast) / 100.0f,
                                             .saturation = static_cast<float>(recipe->grade->saturation) / 100.0f,
                                             .warmth = static_cast<float>(recipe->grade->warmth) / 100.0f};
    if (recipe != nullptr && recipe->mist)
        result.bundle.mist = ubundle::Mist{.strength = static_cast<float>(recipe->mist->strength) / 100.0f};
    // UTA-0349: which baker made it, so the launcher keeps a current bake it
    // holds no record of.
    result.bundle.baker = bakerVersion();

    // 11c. SMSK -- UTA-0326 SS 4.6: what each lit texel sees of each light
    // that never moves. It reads the sections above, so it runs once they are
    // in the bundle. A level with no GEOM vertex, or no litDirectly light, has
    // none.
    const bool lampLit = result.bundle.lamps
                         && std::ranges::any_of(*result.bundle.lamps, [](const ubundle::AddedLamp& lamp) {
                                return ubundle::litDirectly(lamp.light);
                            });
    if (!result.bundle.geometry->vertices.empty()
        && (lampLit || result.bundle.sun || std::ranges::any_of(*result.bundle.lights, [](const ubundle::Light& light) {
               return ubundle::litDirectly(light);
           }))) {
        phase.emplace(&times, "shadow-mask");
        UTA_TRY(ubundle::ShadowMask mask,
                withMapContext(bakeShadowMask(result.bundle, jobs, materials.cutouts, targets), mapName));
        result.bundle.shadowMask = std::move(mask);
    }

    // 11d. VEGE -- UTA-0293 SS 4.2: grass on the floors, lit through the
    // charts SMSK just gave their vertices, so it runs after it.
    phase.emplace(&times, "grass");
    Planted planted = plantGrass(result.bundle, [&materials](std::string_view id) -> const GreenMap* {
        const auto found = materials.green.find(id);
        return found == materials.green.end() ? nullptr : &found->second;
    });
    result.bundle.grass = std::move(planted.grass);

    // 11e. PROP -- UTA-0341 SS 4.5: every placed prop, merged. A map with none
    // writes none.
    phase.emplace(&times, "prop-merge");
    {
        std::vector<const ubundle::Geometry*> parts;
        for (const auto& [exportIndex, shape] : placedProps)
            if (!shape.indices.empty()) parts.push_back(&shape);
        if (!parts.empty()) result.bundle.props = mergeGeometry(parts);
        result.skippedProps = std::move(props.skipped);
    }
    result.grassSpacing = planted.spacing;

    // 11f. SNDS -- UTA-0478 SS 4.3: every sound an actor or its class names.
    // A map naming none carries an empty section.
    phase.emplace(&times, "sounds");
    {
        UTA_TRY(FoundSounds sounds, mapSounds(*result.bundle.placements, map, mapName, resolver));
        result.bundle.sounds = std::move(sounds.sounds);
        result.skippedSounds = std::move(sounds.skipped);
    }

    // 12. The budget, over every map of every material.
    phase.emplace(&times, "budget");
    result.budget = umat::measure(*result.bundle.textures, budgetBytes);
    phase.reset();
    result.phases = times.phases();
    return result;
}

} // namespace detail

namespace {

/// The outermost package an import lives in, and whether the import IS that
/// package (its outer is null). Empty when the chain does not end at a
/// package: an outer that is an export or out of range, or a loop. Bounded by
/// the import table, as walkImport is: a chain that ends visits each import
/// once at most.
std::pair<std::string, bool> homeOf(const upkg::Package& package, const upkg::ImportEntry& import) {
    const upkg::ImportEntry* at = &import;
    for (std::size_t hops = 0; hops <= package.imports().size(); ++hops) {
        if (at->outer.kind() == upkg::ObjectReferenceKind::Null) {
            const auto name = package.name(at->objectName);
            return {name.has_value() ? detail::fold(*name) : std::string{}, at == &import};
        }
        if (at->outer.kind() != upkg::ObjectReferenceKind::Import || at->outer.index() >= package.imports().size())
            return {};
        at = &package.imports()[at->outer.index()];
    }
    return {};
}

/// UTA-0141: the clashes that change what `readers` get, over the names in
/// `closure`. A shadowed file is opened here only, never through the resolver.
Result<std::vector<PackageClash>> clashesOf(const std::vector<const upkg::Package*>& readers,
                                            const std::vector<std::string>& closure, Install& install) {
    std::vector<PackageClash> clashes;
    const upkg::PackageResolver resolver = install.resolver();
    for (const std::string& package : closure) {
        const std::vector<std::filesystem::path> shadowed = install.shadowedFiles(package);
        if (shadowed.empty()) continue;
        UTA_TRY(const upkg::Package* const winner, resolver(package));
        // Reserved up front: each Package views its bytes, which must not move.
        std::vector<std::vector<std::byte>> bytes;
        std::vector<std::pair<std::filesystem::path, upkg::Package>> losers;
        // A shadowed file that does not read or open may hold what the winner
        // lacks, so it is named with the holders rather than dropped unseen.
        std::vector<std::filesystem::path> unreadable;
        bytes.reserve(shadowed.size());
        for (const std::filesystem::path& file : shadowed) {
            auto read = uta::fs::readFile(file);
            if (!read.has_value()) {
                unreadable.push_back(file);
                continue;
            }
            bytes.push_back(std::move(*read));
            if (auto opened = upkg::Package::open(bytes.back()); opened.has_value())
                losers.emplace_back(file, std::move(*opened));
            else
                unreadable.push_back(file);
        }
        std::optional<std::string> object;
        std::vector<std::filesystem::path> holders;
        for (const upkg::Package* reader : readers) {
            for (const upkg::ImportEntry& import : reader->imports()) {
                const auto [home, isPackage] = homeOf(*reader, import);
                if (isPackage || home != package) continue;
                // The whole group chain and the class, as the texture step
                // resolves an import: a same-named object in another group is
                // a different object.
                // A member of a class -- a property, a function -- is skipped:
                // an engine release may reshape its own classes' members, and
                // the game adapts old maps to that itself. UT 469's Engine.u
                // made Actor.Touching an ArrayProperty; maps built for 436
                // import it as an ObjectProperty and load fine.
                if (import.outer.kind() == upkg::ObjectReferenceKind::Import
                    && import.outer.index() < reader->imports().size()) {
                    const upkg::ImportEntry& outer = reader->imports()[import.outer.index()];
                    const auto outerClass = reader->name(outer.className);
                    if (outerClass.has_value() && detail::fold(*outerClass) == "class") continue;
                }
                const ImportedObject imported = walkImport(*reader, import);
                if (!imported.broken.empty() || imported.names.empty()) continue;
                if (winner != nullptr && exportNamed(*winner, imported) != nullptr) continue;
                for (const auto& [file, loser] : losers)
                    if (exportNamed(loser, imported) != nullptr) holders.push_back(file);
                holders.insert(holders.end(), unreadable.begin(), unreadable.end());
                if (!holders.empty()) {
                    object = package + "." + imported.path();
                    break;
                }
            }
            if (object.has_value()) break;
        }
        if (object.has_value()) clashes.push_back({package, *object, install.pathOf(package), holders});
    }
    return clashes;
}

} // namespace

Result<BakeOutcome> bakeToDirectory(const BakeRequest& request, JobSystem& jobs) {
    // UTA-0129: each step is a phase, and an outcome carries the ones that ran.
    PhaseTimes times;
    std::optional<PhaseScope> phase(std::in_place, &times, "open-install");
    UTA_TRY(Install install, Install::open(request.install));
    phase.emplace(&times, "read-map");
    UTA_TRY(const std::vector<std::byte> mapBytes, uta::fs::readFile(request.map));
    const std::string mapName = detail::mapNameOf(request.map);
    // UTA-0113 SS 4.3: the recipe, before the name, which covers it.
    UTA_TRY(const std::optional<urecipe::Found> recipe,
            urecipe::find(request.recipes, mapName, sha256(mapBytes)));
    const urecipe::Recipe* const recipeIn = recipe.has_value() ? &recipe->recipe : nullptr;

    // 1. The name, before anything is baked -- it is what finds a cached one.
    phase.emplace(&times, "name");
    BakeOutcome outcome;
    std::vector<Replacement> replacements; // UTA-0181 SS 4.2: what the name counted
    UTA_TRY(outcome.name, detail::bakeName(mapBytes, mapName, install, recipeIn, request.replacements, &replacements, &jobs));
    if (recipe.has_value()) outcome.recipe = recipe->path;
    outcome.path = request.outDir / (outcome.name + ".utab");
    phase.emplace(&times, "closure");
    UTA_TRY(const upkg::Package map, withMapContext(upkg::Package::open(mapBytes), mapName));
    UTA_TRY(const std::vector<std::string> imported, detail::closure(map, install.resolver()));
    std::vector<const upkg::Package*> readers{&map};
    const upkg::PackageResolver resolver = install.resolver();
    for (const std::string& package : imported) {
        UTA_TRY(const upkg::Package* const opened, resolver(package));
        if (opened != nullptr) readers.push_back(opened);
    }
    phase.emplace(&times, "clashes");
    UTA_TRY(outcome.clashes, clashesOf(readers, imported, install));
    phase.reset();
    const auto finished = [&] {
        phase.reset();
        outcome.phases = times.phases();
    };

    std::error_code ec;
    std::filesystem::create_directories(request.outDir, ec);
    if (ec)
        return fail(ErrorCode::IoFailure,
                    "cannot create " + detail::utf8(request.outDir) + ": " + ec.message());

    // 2. A cached bake is the outcome unless forced. A file there that
    // readHeader refuses is baked over.
    if (!request.force && detail::isCachedBake(outcome.path)) {
        outcome.verdict = Verdict::Cached;
        finished();
        return outcome;
    }
    // UTA-0245: one asking to fit takes a fitted bake already there too.
    const std::string fitted = detail::fittedName(outcome.name, request.budgetBytes);
    const std::filesystem::path fittedPath = request.outDir / (fitted + ".utab");
    if (request.fitBudget && !request.force && detail::isCachedBake(fittedPath)) {
        outcome.verdict = Verdict::Cached;
        outcome.name = fitted;
        outcome.path = fittedPath;
        finished();
        return outcome;
    }

    // 3. Bake, then the budget. Over it, nothing is written -- UTA-0052's
    // never-degrade rule.
    phase.emplace(&times, "bake");
    std::optional<TextureCache> textureCache;
    if (!request.textureCache.empty()) textureCache.emplace(request.textureCache);
    UTA_TRY(BakeResult result, detail::bake(map, mapName, install.resolver(), jobs, &umat::curated,
                                            request.budgetBytes,
                                            textureCache ? &*textureCache : nullptr, umat::isFlame,
                                            recipeIn, {}, replacements));
    times.adopt(result.phases);
    if (textureCache) {
        result.textureCacheHits = textureCache->hits();
        result.textureCacheMisses = textureCache->misses();
        textureCache->trim();
    }
    phase.reset();
    if (!umat::enforceBudget(result.budget).has_value()) {
        // UTA-0245: asked to, shrink until it fits, under its own name.
        if (request.fitBudget && result.bundle.textures) {
            phase.emplace(&times, "fit-budget");
            outcome.fitted = umat::fitToBudget(*result.bundle.textures, request.budgetBytes);
            result.budget = umat::measure(*result.bundle.textures, request.budgetBytes);
            phase.reset();
        }
        if (!outcome.fitted || !outcome.fitted->fits) {
            outcome.verdict = Verdict::OverBudget;
            outcome.result = std::move(result);
            finished();
            return outcome;
        }
        outcome.name = fitted;
        outcome.path = fittedPath;
    }

    // 4. Written atomically: a crash leaves the old file or none (SS 6).
    phase.emplace(&times, "encode");
    UTA_TRY(const std::vector<std::byte> bytes, ubundle::write(result.bundle));
    phase.emplace(&times, "write-file");
    UTA_CHECK(uta::fs::writeFileAtomically(outcome.path, bytes));
    outcome.verdict = Verdict::Written;
    outcome.result = std::move(result);
    finished();
    return outcome;
}

} // namespace uta::ubake
