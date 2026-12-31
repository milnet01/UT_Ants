#include "Textures.h"

#include "core/Ascii.h"
#include "ubake/Actors.h"
#include "ubake/Bake.h"
#include "ubake/Movers.h"
#include "ubake/Props.h"
#include "upkg/Geometry.h"
#include "upkg/Level.h"
#include "upkg/Texture.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>

namespace uta::tools::texture_enlarge {
namespace {

Result<void> addTexture(TextureSet& textures, const upkg::Package& holder, std::string_view package,
                        const upkg::ExportEntry& entry, bool masked) {
    UTA_TRY(std::string path, ubake::detail::pathOfExport(holder, package, entry));
    path.erase(0, package.size() + 1);
    const auto found = textures.try_emplace({std::string(package), std::move(path)},
                                             TextureSource{&holder, &entry, masked}).first;
    if (found->second.entry != &entry) found->second.entry = nullptr;
    found->second.masked |= masked;
    return {};
}

bool isTexture(const upkg::Package& package, const upkg::ExportEntry& entry) {
    const auto name = package.objectName(entry.objectClass).value_or("");
    return upkg::isModelledTextureClass(name) || equalsIgnoringAsciiCase(name, "WaterTexture");
}

} // namespace

Result<void> collectTextures(TextureSet& textures, const upkg::Package& package,
                             std::string_view name, bool map, const upkg::PackageResolver& resolver,
                             const std::function<void(std::string_view)>& failed) {
    const auto add = [&](const upkg::Package& holder, std::string_view packageName,
                         const upkg::ExportEntry& entry, bool masked) {
        const auto added = addTexture(textures, holder, packageName, entry, masked);
        if (!added) failed(added.error().message());
    };
    if (!map) {
        for (const auto& entry : package.exports())
            if (isTexture(package, entry)) add(package, name, entry, false);
        return {};
    }

    std::map<const upkg::Package*, std::string> packageNames{{&package, std::string(name)}};
    const upkg::PackageResolver namedResolver = [&](std::string_view requested) -> Result<const upkg::Package*> {
        if (requested == name) return &package;
        UTA_TRY(const upkg::Package* const holder, resolver(requested));
        if (holder) packageNames.try_emplace(holder, requested);
        return holder;
    };
    UTA_TRY(const auto* const levelExport, ubake::detail::findLevel(package, name));
    UTA_TRY(const auto level, upkg::readLevel(package, *levelExport));
    UTA_TRY(const auto* const modelExport, ubake::detail::findModel(package, level, name));
    UTA_TRY(const auto model, upkg::readModel(package, *modelExport));
    UTA_TRY(const auto actors, ubake::buildActors(package, name, level, namedResolver));
    UTA_TRY(const auto movers, ubake::findMovers(package, actors.placements));

    std::map<std::int32_t, bool> references;
    const auto collectSurfaces = [&](const upkg::Model& surfaces) {
        for (const auto& surface : surfaces.surfs)
            if (surface.texture.kind() != upkg::ObjectReferenceKind::Null)
                references[surface.texture.raw()] |= ubake::wantsMasked(surface.polyFlags);
    };
    collectSurfaces(model);
    for (const auto& mover : movers) {
        auto brush = upkg::readModel(package, *mover.model);
        if (!brush) {
            failed(brush.error().message());
            continue;
        }
        ubake::wearBrushPolygonTextures(package, *brush);
        collectSurfaces(*brush);
    }
    const auto addReference = [&](const upkg::Package& holder, std::string_view holderName,
                                  upkg::ObjectReference reference, bool masked, std::string context) {
        const auto source = ubake::detail::resolveTexture(holder, holderName, reference, namedResolver);
        if (!source) failed(context + ": " + std::string(source.error().message()));
        else if (!source->entry) failed("could not resolve " + context);
        else add(*source->holder, packageNames.at(source->holder), *source->entry, masked);
    };
    for (const auto& [raw, masked] : references)
        addReference(package, name, upkg::ObjectReference(raw), masked, "surface texture reference " + std::to_string(raw));

    std::map<const upkg::Package*, ubake::detail::ExportFinder> finders;
    const auto props = ubake::findProps(actors.placements, package, name, namedResolver);
    for (const auto& prop : props.props)
        for (std::size_t slot = 0; slot < prop.skins.size(); ++slot) {
            const auto& skin = prop.skins[slot];
            if (skin.empty()) continue;
            const bool masked = ubake::wantsMasked(prop.mesh->materials[slot].polyFlags | prop.addedFlags);
            if (skin.path.empty()) {
                packageNames.try_emplace(skin.holder, skin.holderName);
                addReference(*skin.holder, skin.holderName, skin.reference, masked, "skin of " + prop.actorPath);
                continue;
            }
            const std::string_view path = skin.path;
            const std::size_t dot = path.find('.');
            const auto packagePart = path.substr(0, dot);
            const auto holder = namedResolver(packagePart);
            if (!holder || !*holder || dot == std::string_view::npos) {
                failed("could not resolve skin " + skin.path);
                continue;
            }
            auto& finder = finders.try_emplace(*holder, **holder).first->second;
            const upkg::ExportEntry* picked = nullptr;
            for (const auto* entry : finder.at(path.substr(dot + 1)))
                if (isTexture(**holder, *entry)) {
                    picked = entry;
                    break;
                }
            if (picked) add(**holder, packagePart, *picked, masked);
            else failed("could not resolve skin " + skin.path);
        }
    return {};
}

} // namespace uta::tools::texture_enlarge
