#include "BakeFixture.h"

#include "support/UnrealPackageBuilder.h"

#include <algorithm>
#include <bit>
#include <fstream>
#include <random>
#include <system_error>
#include <utility>

namespace uta::test::bake {
namespace {

void appendU8(std::vector<std::uint8_t>& into, std::uint8_t value) {
    into.push_back(value);
}

void appendU32(std::vector<std::uint8_t>& into, std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8)
        into.push_back(static_cast<std::uint8_t>((value >> shift) & 0xFFu));
}

void appendIndex(std::vector<std::uint8_t>& into, std::int32_t value) {
    const std::vector<std::uint8_t> encoded = encodeCompactIndex(value);
    into.insert(into.end(), encoded.begin(), encoded.end());
}

std::int32_t exportRef(std::size_t index) {
    return static_cast<std::int32_t>(index) + 1;
}

std::int32_t importRef(std::size_t index) {
    return -static_cast<std::int32_t>(index) - 1;
}

std::vector<std::uint8_t> emptyProperties() {
    return TaggedPropertyWriter{}.build(0);
}

std::string folded(std::string_view text) {
    std::string out{text};
    for (char& character : out)
        if (character >= 'A' && character <= 'Z') character = static_cast<char>(character - 'A' + 'a');
    return out;
}

} // namespace

// -------------------------------------------------------------- properties

PropertySpec byteProperty(std::string name, std::uint8_t value) {
    PropertySpec spec{std::move(name), PropertySpec::Type::Byte};
    spec.value = value;
    return spec;
}

PropertySpec intProperty(std::string name, std::int32_t value) {
    PropertySpec spec{std::move(name), PropertySpec::Type::Int};
    spec.value = value;
    return spec;
}

PropertySpec boolProperty(std::string name, bool value) {
    PropertySpec spec{std::move(name), PropertySpec::Type::Bool};
    spec.value = value ? 1 : 0;
    return spec;
}

PropertySpec floatProperty(std::string name, float value) {
    PropertySpec spec{std::move(name), PropertySpec::Type::Float};
    spec.number = value;
    return spec;
}

PropertySpec vectorProperty(std::string name, float x, float y, float z) {
    PropertySpec spec{std::move(name), PropertySpec::Type::Vector};
    spec.vector = {x, y, z};
    return spec;
}

PropertySpec rotatorProperty(std::string name, std::int32_t pitch, std::int32_t yaw,
                             std::int32_t roll) {
    PropertySpec spec{std::move(name), PropertySpec::Type::Rotator};
    spec.rotator = {pitch, yaw, roll};
    return spec;
}

PropertySpec objectProperty(std::string name, std::int32_t reference) {
    PropertySpec spec{std::move(name), PropertySpec::Type::Object};
    spec.value = reference;
    return spec;
}

PropertySpec classProperty(std::string name, std::int32_t reference) {
    PropertySpec spec{std::move(name), PropertySpec::Type::Class};
    spec.value = reference;
    return spec;
}

PropertySpec nameProperty(std::string name, std::string text) {
    PropertySpec spec{std::move(name), PropertySpec::Type::Name};
    spec.text = std::move(text);
    return spec;
}

PropertySpec vectorAtProperty(std::string name, std::uint32_t arrayIndex, float x, float y, float z) {
    PropertySpec spec = vectorProperty(std::move(name), x, y, z);
    spec.arrayIndex = arrayIndex;
    return spec;
}

PropertySpec intAtProperty(std::string name, std::uint32_t arrayIndex, std::int32_t value) {
    PropertySpec spec = intProperty(std::move(name), value);
    spec.arrayIndex = arrayIndex;
    return spec;
}

PropertySpec nameAtProperty(std::string name, std::uint32_t arrayIndex, std::string text) {
    PropertySpec spec{std::move(name), PropertySpec::Type::Name};
    spec.text = std::move(text);
    spec.arrayIndex = arrayIndex;
    return spec;
}

PropertySpec strProperty(std::string name, std::string text) {
    PropertySpec spec{std::move(name), PropertySpec::Type::Str};
    spec.text = std::move(text);
    return spec;
}

PropertySpec scaleProperty(std::string name, float x, float y, float z, float rate,
                           std::int32_t axis) {
    PropertySpec spec{std::move(name), PropertySpec::Type::Scale};
    spec.vector = {x, y, z};
    spec.rate = rate;
    spec.value = axis;
    return spec;
}

PropertySpec coordsProperty(std::string name, const std::array<float, 12>& coords) {
    PropertySpec spec{std::move(name), PropertySpec::Type::Coords};
    spec.coords = coords;
    return spec;
}

Picture picture(std::uint8_t seed) {
    Picture out;
    // Every index 0 to 3 appears, so the masked variant has index-0 texels to
    // cut out and ordinary ones to fill them from.
    for (std::uint32_t texel = 0; texel < out.width * out.height; ++texel)
        out.indices.push_back(static_cast<std::uint8_t>((texel * 3 + seed) % 4));
    for (std::uint32_t colour = 0; colour < 4; ++colour)
        out.palette.push_back({static_cast<std::uint8_t>(seed * 37 + colour * 60),
                               static_cast<std::uint8_t>(200 - colour * 45 + seed),
                               static_cast<std::uint8_t>(colour * 70 + seed * 11), 255});
    return out;
}

// ------------------------------------------------------------------ Packer

Packer::Packer() {
    name("None");
}

std::int32_t Packer::name(std::string_view text) {
    if (const auto found = nameIndex_.find(text); found != nameIndex_.end()) return found->second;
    const auto index = static_cast<std::int32_t>(names_.size());
    names_.emplace_back(text);
    nameIndex_.emplace(std::string(text), index);
    return index;
}

std::int32_t Packer::importObject(std::string_view classPackage, std::string_view className,
                                  std::int32_t outer, std::string_view objectName) {
    const Import wanted{name(classPackage), name(className), outer, name(objectName)};
    for (std::size_t i = 0; i < imports_.size(); ++i) {
        const Import& have = imports_[i];
        if (have.classPackage == wanted.classPackage && have.className == wanted.className
            && have.outer == wanted.outer && have.objectName == wanted.objectName)
            return importRef(i);
    }
    imports_.push_back(wanted);
    return importRef(imports_.size() - 1);
}

std::int32_t Packer::importPackage(std::string_view package) {
    return importObject("Core", "Package", 0, package);
}

std::int32_t Packer::importClass(std::string_view package, std::string_view className) {
    return importObject("Core", "Class", importPackage(package), className);
}

std::int32_t Packer::addExport(std::int32_t objectClass, std::int32_t outer, std::string_view text,
                               std::vector<std::uint8_t> data) {
    exports_.push_back(Export{objectClass, outer, name(text), std::move(data)});
    return exportRef(exports_.size() - 1);
}

std::int32_t Packer::group(std::string_view text) {
    if (const auto found = groups_.find(text); found != groups_.end()) return found->second;
    const std::int32_t reference = addExport(importClass("Core", "Package"), 0, text, {});
    groups_.emplace(std::string(text), reference);
    return reference;
}

std::int32_t Packer::addTexture(const TextureSpec& texture) {
    const std::int32_t outer = texture.group.empty() ? 0 : group(texture.group);

    std::int32_t palette = 0;
    if (texture.paletteFrom.empty()) {
        std::vector<std::uint8_t> paletteData = emptyProperties();
        appendIndex(paletteData, static_cast<std::int32_t>(texture.picture.palette.size()));
        for (const auto& colour : texture.picture.palette)
            paletteData.insert(paletteData.end(), colour.begin(), colour.end());
        palette = addExport(importClass("Engine", "Palette"), outer,
                            texture.paletteSharesName ? texture.name : texture.name + "Pal", std::move(paletteData));
    } else {
        // UTA-0155: the palette lives in another package, as 175 of the reference
        // install's textures keep theirs.
        palette = importObject("Engine", "Palette", importPackage(texture.paletteFrom), texture.name + "Pal");
    }

    TaggedPropertyWriter properties;
    properties.addObject(name("Palette"), palette);
    if (texture.format) properties.addByte(name("Format"), 1);
    if (texture.drawScale != 0) properties.addFloat(name("DrawScale"), texture.drawScale);
    if (texture.drawScaleThen != 0) properties.addFloat(name("DrawScale"), texture.drawScaleThen);
    if (texture.sourceTexture != 0) properties.addObject(name("SourceTexture"), texture.sourceTexture);
    if (texture.glassTexture != 0) properties.addObject(name("GlassTexture"), texture.glassTexture); // UTA-0270
    if (texture.moveIce) properties.addBool(name("MoveIce"), true);
    if (texture.masked) properties.addBool(name("bMasked"), true); // UTA-0314
    if (texture.detailTexture != 0) properties.addObject(name("DetailTexture"), texture.detailTexture); // UTA-0275
    if (texture.animNext != 0) properties.addObject(name("AnimNext"), texture.animNext);
    if (texture.renderHeat != 0) properties.addByte(name("RenderHeat"), texture.renderHeat);
    if (texture.rising) properties.addBool(name("bRising"), true);
    if (texture.sparksLimit != 0) properties.addInt(name("SparksLimit"), texture.sparksLimit);
    if (texture.maxFrameRate != 0) properties.addFloat(name("MaxFrameRate"), texture.maxFrameRate); // UTA-0286
    for (const auto& [property, value] : texture.bytes) properties.addByte(name(property), value);
    if (!texture.lastPalette.empty()) { // UTA-0664
        std::vector<std::uint8_t> second = emptyProperties();
        appendIndex(second, static_cast<std::int32_t>(texture.lastPalette.size()));
        for (const auto& colour : texture.lastPalette) second.insert(second.end(), colour.begin(), colour.end());
        properties.addObject(name("Palette"), addExport(importClass("Engine", "Palette"), outer,
                                                        texture.name + "Pal2", std::move(second)));
    }

    std::vector<std::uint8_t> data = properties.build(0);
    appendU8(data, 1); // one mip
    const std::size_t fieldAt = data.size();
    appendU32(data, 0); // WidthOffset, fixed up by build()
    if (texture.emptyLevel) {
        appendIndex(data, 0); // UTA-0155: the level keeps its size and stores no pixels
    } else {
        appendIndex(data, static_cast<std::int32_t>(texture.picture.indices.size()));
        data.insert(data.end(), texture.picture.indices.begin(), texture.picture.indices.end());
    }
    const std::size_t dataEnd = data.size();
    appendU32(data, texture.picture.width);
    appendU32(data, texture.picture.height);
    appendU8(data, 2); // bitsWidth: log2 of 4
    appendU8(data, 2);
    if (texture.className == "FireTexture") {
        appendIndex(data, static_cast<std::int32_t>(texture.sparks.size()));
        for (const auto& spark : texture.sparks) data.insert(data.end(), spark.begin(), spark.end());
    }

    const std::int32_t objectClass =
        texture.className.empty() ? importClass("Engine", "Texture") : importClass("Fire", texture.className);
    const std::int32_t reference = addExport(objectClass, outer, texture.name, std::move(data));
    fixups_.push_back(MipFixup{exports_.size() - 1, fieldAt, dataEnd});
    return reference;
}

std::int32_t Packer::addSound(const SoundSpec& sound) {
    const std::int32_t outer = sound.group.empty() ? 0 : group(sound.group);
    std::vector<std::uint8_t> data = emptyProperties();
    appendIndex(data, name("WAV"));
    const std::size_t fieldAt = data.size();
    appendU32(data, 0); // NextOffset, fixed up by build() as a mip's WidthOffset is
    appendIndex(data, static_cast<std::int32_t>(sound.payload.size()) + (sound.damaged ? 1 : 0));
    data.insert(data.end(), sound.payload.begin(), sound.payload.end());
    const std::size_t dataEnd = data.size();
    const std::int32_t reference = addExport(importClass("Engine", "Sound"), outer, sound.name, std::move(data));
    fixups_.push_back(MipFixup{exports_.size() - 1, fieldAt, dataEnd});
    return reference;
}

std::int32_t Packer::addClass(std::string_view className, std::int32_t super,
                              const std::vector<PropertySpec>& defaults) {
    ClassExportWriter writer;
    writer.setSuperField(super).setFriendlyName(name(className)).setDefaults(properties(defaults));
    const std::int32_t reference =
        addExport(0, 0, className, writer.build(68)); // a null class: a class export
    exports_.back().super = super;
    return reference;
}

std::vector<std::uint8_t> Packer::properties(const std::vector<PropertySpec>& specs) {
    TaggedPropertyWriter writer;
    for (const PropertySpec& spec : specs) {
        const std::int32_t key = name(spec.name);
        switch (spec.type) {
        case PropertySpec::Type::Byte: writer.addByte(key, static_cast<std::uint8_t>(spec.value)); break;
        case PropertySpec::Type::Int:
            if (spec.arrayIndex != 0) writer.addIntAt(key, spec.arrayIndex, spec.value);
            else writer.addInt(key, spec.value);
            break;
        case PropertySpec::Type::Bool: writer.addBool(key, spec.value != 0); break;
        case PropertySpec::Type::Vector:
            if (spec.arrayIndex != 0)
                writer.addVectorAt(key, spec.arrayIndex, spec.vector[0], spec.vector[1], spec.vector[2]);
            else writer.addVector(key, spec.vector[0], spec.vector[1], spec.vector[2]);
            break;
        case PropertySpec::Type::Rotator:
            writer.addRotator(key, spec.rotator[0], spec.rotator[1], spec.rotator[2]);
            break;
        case PropertySpec::Type::Object: writer.addObject(key, spec.value); break;
        case PropertySpec::Type::Class: writer.addClass(key, spec.value); break;
        case PropertySpec::Type::Name:
            if (spec.arrayIndex != 0) writer.addNameAt(key, spec.arrayIndex, name(spec.text));
            else writer.addName(key, name(spec.text));
            break;
        case PropertySpec::Type::Float: writer.addFloat(key, spec.number); break;
        case PropertySpec::Type::Str: writer.addStr(key, spec.text); break;
        case PropertySpec::Type::Scale: {
            std::vector<std::uint8_t> raw;
            for (const float part : spec.vector) appendU32(raw, std::bit_cast<std::uint32_t>(part));
            appendU32(raw, std::bit_cast<std::uint32_t>(spec.rate));
            appendU8(raw, static_cast<std::uint8_t>(spec.value));
            writer.addUndecodedStruct(key, name("Scale"), raw);
            break;
        }
        case PropertySpec::Type::Coords: {
            std::vector<std::uint8_t> raw;
            for (const float part : spec.coords) appendU32(raw, std::bit_cast<std::uint32_t>(part));
            writer.addUndecodedStruct(key, name("Coords"), raw);
            break;
        }
        }
    }
    return writer.build(0);
}

std::size_t Packer::exportCount() const noexcept {
    return exports_.size();
}

std::vector<std::uint8_t> Packer::build() const {
    UnrealPackageBuilder builder;
    for (const std::string& text : names_) builder.addName(text);
    for (const Import& import : imports_)
        builder.addImport(
            ImportEntry{import.classPackage, import.className, import.outer, import.objectName});
    for (const Export& object : exports_) {
        ExportEntry entry;
        entry.objectClass = object.objectClass;
        entry.super = object.super;
        entry.outer = object.outer;
        entry.objectName = object.objectName;
        entry.serialData = object.data;
        builder.addExport(entry);
    }
    std::vector<std::uint8_t> bytes = builder.build();
    if (fixups_.empty()) return bytes;

    // Where each export landed, read back rather than recomputed: the builder
    // owns the layout, and a second copy of it here would drift.
    std::vector<std::size_t> offsets;
    {
        const auto package = upkg::Package::open(asBytes(bytes));
        if (!package.has_value()) return bytes; // every case using it then fails on it
        for (const MipFixup& fixup : fixups_)
            offsets.push_back(package->exports()[fixup.exportIndex].serialOffset);
    }
    for (std::size_t i = 0; i < fixups_.size(); ++i) {
        const auto value = static_cast<std::uint32_t>(offsets[i] + fixups_[i].dataEnd);
        for (std::size_t part = 0; part < 4; ++part)
            bytes[offsets[i] + fixups_[i].fieldAt + part] =
                static_cast<std::uint8_t>((value >> (8 * part)) & 0xFFu);
    }
    return bytes;
}

// -------------------------------------------------------------- MapBuilder

MapBuilder::MapBuilder() = default;

std::int32_t MapBuilder::addTexture(const TextureSpec& texture) {
    return packer_.addTexture(texture);
}

std::int32_t MapBuilder::importTexture(std::string_view package, std::string_view group,
                                       std::string_view name, std::string_view className) {
    std::int32_t outer = packer_.importPackage(package);
    if (!group.empty()) outer = packer_.importObject("Core", "Package", outer, group);
    return packer_.importObject(className == "Texture" ? "Engine" : "Fire", className, outer, name);
}

std::int32_t MapBuilder::importSound(std::string_view package, std::string_view group, std::string_view name) {
    std::int32_t outer = packer_.importPackage(package);
    if (!group.empty()) outer = packer_.importObject("Core", "Package", outer, group);
    return packer_.importObject("Engine", "Sound", outer, name);
}

std::int32_t MapBuilder::addSound(const SoundSpec& sound) { return packer_.addSound(sound); }

MapBuilder& MapBuilder::addSurface(std::int32_t texture, std::uint32_t polyFlags, bool drawn) {
    surfaces_.push_back(Surface{texture, polyFlags, drawn});
    return *this;
}

MapBuilder& MapBuilder::shapeSurface(const std::array<std::array<float, 3>, 4>& corners,
                                     const std::array<float, 3>& normal) {
    surfaces_.back().corners = corners;
    surfaces_.back().normal = normal;
    return *this;
}

MapBuilder& MapBuilder::ownSurface(std::size_t actor, std::int32_t poly) {
    surfaces_.back().brush = actor;
    surfaces_.back().brushPoly = poly;
    return *this;
}

MapBuilder& MapBuilder::zoneSurface(std::uint8_t zone) {
    surfaces_.back().zone = zone;
    return *this;
}

std::int32_t MapBuilder::importClass(std::string_view package, std::string_view className) {
    return packer_.importClass(package, className);
}

std::int32_t MapBuilder::addClass(std::string_view className, std::int32_t super,
                                  const std::vector<PropertySpec>& defaults) {
    return packer_.addClass(className, super, defaults);
}

std::int32_t MapBuilder::addMember(std::string_view className, std::int32_t outer, std::string_view name) {
    return packer_.addExport(packer_.importClass("Core", className), outer, name, {});
}

MapBuilder& MapBuilder::addActorOfClass(std::string_view package, std::string_view className,
                                        std::vector<PropertySpec> properties) {
    return addActor(std::string(className) + std::to_string(actors_.size()),
                    packer_.importClass(package, className), std::move(properties));
}

MapBuilder& MapBuilder::addActor(std::string_view name, std::int32_t classReference,
                                 std::vector<PropertySpec> properties) {
    actors_.push_back(Actor{std::string(name), classReference, std::move(properties)});
    return *this;
}

MapBuilder& MapBuilder::addRawActor(std::string_view name, std::int32_t classReference,
                                    std::vector<std::uint8_t> data) {
    actors_.push_back(Actor{std::string(name), classReference, {}, std::move(data)});
    return *this;
}

MapBuilder& MapBuilder::addReachSpec(std::size_t from, std::size_t to,
                                     std::int32_t collisionRadius, std::int32_t collisionHeight,
                                     std::int32_t reachFlags, std::uint8_t pruned) {
    reaches_.push_back(Reach{from, to, collisionRadius, collisionHeight, reachFlags, pruned});
    return *this;
}

std::int32_t MapBuilder::addBrushModel(const BrushSpec& brush) {
    ModelExportWriter model;
    std::array<float, 3> low = brush.corners[0];
    std::array<float, 3> high = brush.corners[0];
    for (const auto& corner : brush.corners)
        for (std::size_t axis = 0; axis < 3; ++axis) {
            low[axis] = std::min(low[axis], corner[axis]);
            high[axis] = std::max(high[axis], corner[axis]);
        }
    model.setBounds(low, high, true);
    // Vectors 0, 1 and 2 are the surface's normal, TextureU and TextureV.
    model.addVector(brush.normal).addVector(brush.textureU).addVector(brush.textureV);
    for (const auto& corner : brush.corners) model.addPoint(corner);
    for (std::int32_t k = 0; k < 4; ++k) model.addVert(k);

    ModelExportWriter::Node square;
    square.normal = brush.normal;
    square.iSurf = brush.iSurf;
    square.iVertPool = 0;
    square.numVertices = 4;
    square.iPlane = brush.iPlane;
    model.addNode(square);

    ModelExportWriter::Surf surf;
    surf.texture = brush.texture;
    surf.polyFlags = brush.polyFlags;
    surf.pBase = 0;
    surf.vNormal = 0;
    surf.vTextureU = 1;
    surf.vTextureV = 2;
    surf.iBrushPoly = brush.brushPoly;
    model.addSurf(surf);
    if (brush.polyTexture != 0) {
        PolygonSpec polygon;
        polygon.vertices.assign(brush.corners.begin(), brush.corners.end());
        polygon.normal = brush.normal;
        polygon.textureU = brush.textureU;
        polygon.textureV = brush.textureV;
        polygon.texture = brush.polyTexture;
        polygon.polyFlags = brush.polygonFlags;
        std::vector<PolygonSpec> polygons{polygon};
        if (brush.backTexture != 0) {
            PolygonSpec back = polygon;
            back.normal = {-polygon.normal[0], -polygon.normal[1], -polygon.normal[2]};
            back.texture = brush.backTexture;
            polygons.insert(polygons.begin(), back);
        }
        model.setPolys(packer_.addExport(packer_.importClass("Engine", "Polys"), 0,
                                         "Polys" + std::to_string(brushes_), polysExportData(polygons)));
    }

    return packer_.addExport(packer_.importClass("Engine", "Model"), 0,
                             "Brush" + std::to_string(brushes_++), model.build());
}

std::int32_t MapBuilder::addRawExport(std::string_view package, std::string_view className,
                                      std::string_view name, std::vector<std::uint8_t> data) {
    return packer_.addExport(packer_.importClass(package, className), 0, name, std::move(data));
}

std::vector<std::uint8_t> MapBuilder::lodMeshBytes(const MeshSpec& mesh, bool lod) {
    std::vector<std::uint8_t> out = packer_.properties({});
    const auto appendI32 = [&out](std::int32_t value) { appendU32(out, static_cast<std::uint32_t>(value)); };
    const auto appendFloat = [&out](float value) { appendU32(out, std::bit_cast<std::uint32_t>(value)); };
    const auto appendU16 = [&out](std::uint16_t value) {
        out.push_back(static_cast<std::uint8_t>(value & 0xFFu));
        out.push_back(static_cast<std::uint8_t>(value >> 8));
    };
    const auto appendVector = [&appendFloat](const std::array<float, 3>& value) {
        for (const float component : value) appendFloat(component);
    };
    std::array<float, 3> low{}, high{};
    for (const auto& vertex : mesh.vertices)
        for (std::size_t axis = 0; axis < 3; ++axis) {
            low[axis] = std::min(low[axis], static_cast<float>(vertex[axis]));
            high[axis] = std::max(high[axis], static_cast<float>(vertex[axis]));
        }
    const auto appendBoundsAndSphere = [&] {
        appendVector(low);
        appendVector(high);
        appendU8(out, 1);
        appendVector({0, 0, 0});
        appendFloat(0);
    };
    const auto empty = [&out] { appendIndex(out, 0); };
    const auto lazyOffset = [&appendI32] { appendI32(0); };

    appendBoundsAndSphere();
    lazyOffset();
    appendIndex(out, mesh.noFrames ? 0 : static_cast<std::int32_t>(mesh.vertices.size()));
    for (const auto& vertex : mesh.noFrames ? std::vector<std::array<std::int16_t, 3>>{} : mesh.vertices) {
        const auto bits = [](std::int16_t value, unsigned width) {
            return static_cast<std::uint32_t>(value) & ((1u << width) - 1u);
        };
        appendU32(out, bits(vertex[0], 11) | (bits(vertex[1], 11) << 11) | (bits(vertex[2], 10) << 22));
    }
    lazyOffset();
    if (lod) {
        empty(); // Tris
    } else {
        // UTA-0450: each face as an FMeshTri -- its wedges' vertices and
        // texture coordinates, then its material's flags and texture slot.
        appendIndex(out, static_cast<std::int32_t>(mesh.faces.size()));
        for (const MeshSpec::Face& face : mesh.faces) {
            for (const std::uint16_t wedge : face.wedges) appendU16(mesh.wedges[wedge].vertex);
            for (const std::uint16_t wedge : face.wedges) {
                appendU8(out, mesh.wedges[wedge].u);
                appendU8(out, mesh.wedges[wedge].v);
            }
            appendU32(out, mesh.materials[face.material].polyFlags);
            appendI32(mesh.materials[face.material].textureIndex);
        }
    }
    appendIndex(out, 1); // AnimSeqs: "All", group None, its frames, no notifies
    appendIndex(out, packer_.name("All"));
    appendIndex(out, packer_.name("None"));
    appendI32(mesh.sequenceStart);
    appendI32(mesh.sequenceFrames);
    empty();
    appendFloat(30);
    lazyOffset();
    empty(); // Connects
    appendBoundsAndSphere();
    lazyOffset();
    empty(); // VertLinks
    appendIndex(out, static_cast<std::int32_t>(mesh.textures.size()));
    for (const std::int32_t texture : mesh.textures) appendIndex(out, texture);
    empty(); // BoundingBoxes
    empty(); // BoundingSpheres
    appendI32(static_cast<std::int32_t>(mesh.vertices.size()));
    appendI32(mesh.noFrames ? 0 : 1);
    appendU32(out, 0xFFFFFFFFu);
    appendU32(out, 0);
    appendVector(mesh.scale);
    appendVector(mesh.origin);
    for (const std::int32_t angle : mesh.rotOrigin) appendI32(angle);
    appendI32(0);
    appendI32(0);
    empty(); // TextureLOD
    if (!lod) return out; // a Mesh ends here
    empty(); // CollapsePointThus
    empty(); // FaceLevel
    appendIndex(out, static_cast<std::int32_t>(mesh.faces.size()));
    for (const MeshSpec::Face& face : mesh.faces) {
        for (const std::uint16_t wedge : face.wedges) appendU16(wedge);
        appendU16(face.material);
    }
    empty(); // CollapseWedgeThus
    appendIndex(out, static_cast<std::int32_t>(mesh.wedges.size()));
    for (const MeshSpec::Wedge& wedge : mesh.wedges) {
        appendU16(wedge.vertex);
        appendU8(out, wedge.u);
        appendU8(out, wedge.v);
    }
    appendIndex(out, static_cast<std::int32_t>(mesh.materials.size()));
    for (const MeshSpec::Material& material : mesh.materials) {
        appendU32(out, material.polyFlags);
        appendI32(material.textureIndex);
    }
    empty(); // SpecialFaces
    for (int setting = 0; setting < 8; ++setting) appendI32(0);
    appendIndex(out, static_cast<std::int32_t>(mesh.remapAnchors.size()));
    for (const std::uint16_t anchor : mesh.remapAnchors) appendU16(anchor);
    appendI32(static_cast<std::int32_t>(mesh.vertices.size())); // OldFrameVerts (UTA-0667)
    return out;
}

std::int32_t MapBuilder::addLodMesh(std::string_view name, const MeshSpec& mesh, std::int32_t outer) {
    std::vector<std::uint8_t> bytes = lodMeshBytes(mesh);
    return packer_.addExport(packer_.importClass("Engine", "LodMesh"), outer, name, std::move(bytes));
}

std::int32_t MapBuilder::addMesh(std::string_view name, const MeshSpec& mesh) {
    std::vector<std::uint8_t> bytes = lodMeshBytes(mesh, false);
    return packer_.addExport(packer_.importClass("Engine", "Mesh"), 0, name, std::move(bytes));
}

MeshSpec cubeMesh(std::int32_t texture) {
    MeshSpec mesh;
    for (int corner = 0; corner < 8; ++corner)
        mesh.vertices.push_back({static_cast<std::int16_t>(corner & 1 ? 16 : -16),
                                 static_cast<std::int16_t>(corner & 2 ? 16 : -16),
                                 static_cast<std::int16_t>(corner & 4 ? 16 : -16)});
    // Each side as two triangles over corner indices, (b - a) x (c - a) out.
    const std::array<std::array<std::uint16_t, 4>, 6> sides = {{
        {0, 2, 3, 1}, // -z
        {4, 5, 7, 6}, // +z
        {0, 1, 5, 4}, // -y
        {2, 6, 7, 3}, // +y
        {0, 4, 6, 2}, // -x
        {1, 3, 7, 5}, // +x
    }};
    for (const auto& side : sides) {
        const auto first = static_cast<std::uint16_t>(mesh.wedges.size());
        const std::array<std::array<std::uint8_t, 2>, 4> uv = {{{0, 0}, {255, 0}, {255, 255}, {0, 255}}};
        for (std::size_t k = 0; k < 4; ++k) mesh.wedges.push_back({side[k], uv[k][0], uv[k][1]});
        mesh.faces.push_back({{first, static_cast<std::uint16_t>(first + 1), static_cast<std::uint16_t>(first + 2)}, 0});
        mesh.faces.push_back({{first, static_cast<std::uint16_t>(first + 2), static_cast<std::uint16_t>(first + 3)}, 0});
    }
    mesh.materials.push_back({0, 0});
    mesh.textures.push_back(texture);
    return mesh;
}

std::int32_t MapBuilder::addObject(std::string_view package, std::string_view className,
                                   std::string_view name, const std::vector<PropertySpec>& properties) {
    const std::int32_t classReference = packer_.importClass(package, className);
    return packer_.addExport(classReference, 0, name, packer_.properties(properties));
}

MapBuilder& MapBuilder::setLevelCount(int count) {
    levelCount_ = count;
    return *this;
}

MapBuilder& MapBuilder::addDecoyModel() {
    decoy_ = true;
    return *this;
}

MapBuilder& MapBuilder::repeatActorSlot(std::size_t actor) {
    repeatedSlots_.push_back(actor);
    return *this;
}

MapBuilder& MapBuilder::leadWithNullSlots(std::size_t count) {
    leadingNullSlots_ = count;
    return *this;
}

MapBuilder& MapBuilder::setModelTarget(ModelTarget target) {
    target_ = target;
    return *this;
}

MapBuilder& MapBuilder::setFloorCoplanar(std::int32_t iPlane) {
    floorCoplanar_ = iPlane;
    return *this;
}

MapBuilder& MapBuilder::setZoneActor(std::int32_t zone, std::size_t actor) {
    zoneActors_.emplace_back(zone, actor);
    return *this;
}

MapBuilder& MapBuilder::setLevelBounds(std::array<float, 3> low, std::array<float, 3> high) {
    levelLow_ = low;
    levelHigh_ = high;
    return *this;
}

std::vector<std::uint8_t> MapBuilder::build() const {
    Packer packer = packer_;

    std::vector<std::int32_t> actors;
    for (const Actor& actor : actors_)
        actors.push_back(packer.addExport(actor.classReference, 0, actor.name,
                                          actor.raw ? *actor.raw : packer.properties(actor.properties)));

    // The level's world: one plane with a zone on each side, inside a cube the
    // room builder samples at its default spacing -- RoomBuildTest.cpp's
    // twoZoneModel, as bytes. Zone 0 is the engine's null zone.
    ModelExportWriter model;
    model.setBounds(levelLow_, levelHigh_, true);
    ModelExportWriter::Node floor;
    floor.normal = {0.0F, 0.0F, 1.0F};
    floor.iLeaf = {1, 0};
    floor.iPlane = floorCoplanar_;
    model.addNode(floor).setZoneCount(3).addLeaf(1).addLeaf(2);
    for (const auto& [zone, actor] : zoneActors_) model.setZoneActor(zone, actors.at(actor));

    // Each surface draws a 64-unit square, one above the next, so the golden
    // bake covers GEOM (UTA-0109 SS 7). Its node hangs off no other, so the
    // room builder's descent from node 0 never reaches it. Vectors 0, 1 and 2
    // are every surface's normal, TextureU and TextureV.
    model.addVector({0.0F, 0.0F, 1.0F}).addVector({1.0F, 0.0F, 0.0F}).addVector({0.0F, 1.0F, 0.0F});
    // A shaped surface's normal is a vector of its own, after those three.
    std::int32_t vectors = 3;
    for (std::size_t i = 0; i < surfaces_.size(); ++i) {
        const float z = 8.0F * static_cast<float>(i);
        const auto first = static_cast<std::int32_t>(4 * i);
        const Surface& shaped = surfaces_[i];
        if (shaped.corners.has_value())
            for (const auto& corner : *shaped.corners) model.addPoint(corner);
        else
            for (const auto& [x, y] : {std::pair{0.0F, 0.0F}, {64.0F, 0.0F}, {64.0F, 64.0F}, {0.0F, 64.0F}})
                model.addPoint({x, y, z});
        for (std::int32_t k = 0; k < 4; ++k) model.addVert(first + k);
        std::int32_t normal = 0;
        if (shaped.corners.has_value()) {
            model.addVector(shaped.normal);
            normal = vectors++;
        }

        ModelExportWriter::Node square;
        square.normal = shaped.normal;
        square.w = shaped.corners.has_value()
                       ? shaped.normal[0] * (*shaped.corners)[0][0] + shaped.normal[1] * (*shaped.corners)[0][1]
                             + shaped.normal[2] * (*shaped.corners)[0][2]
                       : z;
        square.iSurf = static_cast<std::int32_t>(i);
        square.iVertPool = first;
        square.iZone = {0, surfaces_[i].zone};
        // 0 vertices draws nothing, which is how a surface present in the file
        // reaches nobody's screen (UTA-0201).
        square.numVertices = surfaces_[i].drawn ? 4 : 0;
        model.addNode(square);

        ModelExportWriter::Surf surf;
        surf.texture = surfaces_[i].texture;
        surf.polyFlags = surfaces_[i].polyFlags;
        surf.pBase = first;
        surf.vNormal = normal;
        surf.vTextureU = 1;
        surf.vTextureV = 2;
        if (surfaces_[i].brush.has_value()) surf.actor = actors.at(*surfaces_[i].brush);
        surf.iBrushPoly = surfaces_[i].brushPoly;
        model.addSurf(surf);
    }
    const std::int32_t modelRef =
        packer.addExport(packer.importClass("Engine", "Model"), 0, "Model0", model.build());

    if (decoy_) {
        // Larger in every table the baker could rank by -- nodes, leaves,
        // zones and surfaces -- and yielding a different room count, so a
        // baker taking the largest Model shows in ROOM.
        ModelExportWriter bigger;
        bigger.setBounds({-64.0F, -64.0F, -64.0F}, {64.0F, 64.0F, 64.0F}, true);
        ModelExportWriter::Node split;
        split.normal = {0.0F, 0.0F, 1.0F};
        split.iFront = 1;
        split.iLeaf = {-1, 2};
        ModelExportWriter::Node east;
        east.normal = {1.0F, 0.0F, 0.0F};
        east.iLeaf = {0, 1};
        bigger.addNode(split).addNode(east).setZoneCount(4).addLeaf(1).addLeaf(2).addLeaf(3);
        // One undrawn node for each square the level's own Model carries, so
        // the decoy stays the larger in nodes too. Like those squares, none
        // hangs off another node, so the decoy's room count does not move.
        for (std::size_t i = 0; i < surfaces_.size(); ++i) bigger.addNode(ModelExportWriter::Node{});
        for (int copy = 0; copy < 2; ++copy)
            for (const Surface& surface : surfaces_) bigger.addSurf(surface.texture, surface.polyFlags);
        packer.addExport(packer.importClass("Engine", "Model"), 0, "Model1", bigger.build());
    }

    std::int32_t target = modelRef;
    if (target_ == ModelTarget::Null) target = 0;
    if (target_ == ModelTarget::NotAModel) target = actors.empty() ? exportRef(0) : actors.front();

    for (int index = 0; index < levelCount_; ++index) {
        LevelExportWriter level;
        level.setProperties(emptyProperties());
        for (std::size_t null = 0; null < leadingNullSlots_; ++null) level.addActor(0);
        for (const std::int32_t actor : actors) level.addActor(actor);
        for (const std::size_t repeat : repeatedSlots_) level.addActor(actors.at(repeat));
        level.addActor(0); // a null slot, as a stock map's array is full of
        for (const Reach& reach : reaches_)
            level.addReachSpec(100, actors.at(reach.from), actors.at(reach.to), reach.collisionRadius,
                               reach.collisionHeight, reach.reachFlags, reach.pruned);
        level.setModel(target);
        level.setTrailerFloat(1.0F);
        packer.addExport(packer.importClass("Engine", "Level"), 0, "MyLevel", level.build());
    }
    return packer.build();
}

// ------------------------------------------------------------ the packages

std::vector<std::uint8_t> texturePackage(const std::vector<TextureSpec>& textures) {
    Packer packer;
    for (const TextureSpec& texture : textures) packer.addTexture(texture);
    return packer.build();
}

std::vector<std::uint8_t> palettePackage(const std::vector<TextureSpec>& textures) {
    Packer packer;
    for (const TextureSpec& texture : textures) {
        std::vector<std::uint8_t> data = emptyProperties();
        appendIndex(data, static_cast<std::int32_t>(texture.picture.palette.size()));
        for (const auto& colour : texture.picture.palette) data.insert(data.end(), colour.begin(), colour.end());
        packer.addExport(packer.importClass("Engine", "Palette"), 0, texture.name + "Pal", std::move(data));
    }
    return packer.build();
}

std::vector<std::uint8_t> classPackage(std::string_view className) {
    Packer packer;
    const std::int32_t base =
        packer.addClass(std::string(className) + "Base", 0,
                        {byteProperty("LightType", 1), byteProperty("LightBrightness", 64)});
    packer.addClass(className, base);
    return packer.build();
}

std::vector<std::uint8_t> soundPackage(const std::vector<SoundSpec>& sounds) {
    Packer packer;
    for (const SoundSpec& sound : sounds) packer.addSound(sound);
    return packer.build();
}

std::vector<std::uint8_t> enginePackage() {
    Packer packer;
    const std::int32_t brush = packer.addClass("Brush", 0, {boolProperty("bStatic", true)});
    packer.addClass("Mover", brush, {boolProperty("bStatic", false)});
    packer.addExport(0, 0, "Actor", {});
    return packer.build();
}

std::vector<std::uint8_t> firePackage() {
    Packer packer;
    const std::int32_t fractal = packer.addClass("FractalTexture");
    const std::int32_t water =
        packer.addClass("WaterTexture", fractal, {byteProperty("WaveAmp", FIRE_DEFAULT_WAVEAMP)});
    packer.addClass("WetTexture", water);
    packer.addClass("WaveTexture", water);
    packer.addClass("IceTexture", fractal,
                    {byteProperty("HorizPanSpeed", 128), byteProperty("VertPanSpeed", 128)});
    return packer.build();
}

std::vector<std::uint8_t> tinyPackage(std::string_view exportName) {
    Packer packer;
    packer.addExport(0, 0, exportName, {});
    return packer.build();
}

Fixture standardFixture() {
    Fixture fixture;
    fixture.packageTextures = {TextureSpec{"Plate", "Metal", picture(3), false}};
    MapBuilder& map = fixture.map;
    const std::int32_t wall = map.addTexture(TextureSpec{"Wall", "Base", picture(1), false});
    const std::int32_t floor = map.addTexture(TextureSpec{"Floor", "", picture(2), false});
    const std::int32_t plate = map.importTexture("TexPkg", "Metal", "Plate");
    map.addSurface(wall).addSurface(wall, MASKED).addSurface(floor).addSurface(plate);
    map.addActorOfClass("ActorPkg", "Lamp",
                        {vectorProperty("Location", 16.0F, 32.0F, 48.0F), byteProperty("LightHue", 40)});

    // A mover wearing a texture no level surface wears, so the golden bake
    // covers MOVR and a material only a mover makes (UTA-0119 SS 7).
    fixture.packageTextures.push_back(TextureSpec{"Door", "Metal", picture(4), false});
    BrushSpec door;
    door.corners = {{{0, 0, 0}, {64, 0, 0}, {64, 0, 64}, {0, 0, 64}}};
    door.normal = {0, -1, 0};
    door.textureV = {0, 0, 1};
    door.texture = map.importTexture("TexPkg", "Metal", "Door");
    map.addActor("Door0", map.importClass("Engine", "Mover"),
                 {objectProperty("Brush", map.addBrushModel(door)),
                  vectorProperty("Location", 128.0F, 0.0F, 0.0F)});
    return fixture;
}

// --------------------------------------------------------- MemoryPackages

void MemoryPackages::add(const std::string& name, std::vector<std::uint8_t> bytes) {
    bytes_[folded(name)] = std::move(bytes);
}

upkg::PackageResolver MemoryPackages::resolver() {
    return [this](std::string_view name) -> Result<const upkg::Package*> {
        const std::string key = folded(name);
        if (const auto opened = opened_.find(key); opened != opened_.end()) return &opened->second;
        const auto bytes = bytes_.find(key);
        if (bytes == bytes_.end()) return nullptr;
        auto package = upkg::Package::open(asBytes(bytes->second));
        if (!package.has_value()) return nullptr;
        return &opened_.emplace(key, std::move(*package)).first->second;
    };
}

MemoryPackages memoryPackagesFor(const Fixture& fixture) {
    MemoryPackages packages;
    packages.add("texpkg", texturePackage(fixture.packageTextures));
    packages.add("actorpkg", classPackage("Lamp"));
    packages.add("core", tinyPackage("Object"));
    packages.add("engine", enginePackage());
    return packages;
}

// ------------------------------------------------------------------ disk

void writeFile(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

std::filesystem::path writeInstall(const std::filesystem::path& root, const Fixture& fixture) {
    writeFile(root / "System" / "Core.u", tinyPackage("Object"));
    writeFile(root / "System" / "Engine.u", enginePackage());
    writeFile(root / "System" / "Botpack.u", tinyPackage("DeathMatchPlus"));
    writeFile(root / "System" / "ActorPkg.u", classPackage("Lamp"));
    writeFile(root / "Textures" / "TexPkg.utx", texturePackage(fixture.packageTextures));
    const std::filesystem::path map = root / "Maps" / "DM-Fixture.unr";
    writeFile(map, fixture.map.build());
    return map;
}

TempDir::TempDir() {
    // Not getpid(): Windows is a first-class target and does not have it.
    static const unsigned long long salt = std::random_device{}();
    static int counter = 0;
    path_ = std::filesystem::temp_directory_path()
            / ("uta-bake-test-" + std::to_string(salt) + "-" + std::to_string(counter++));
    std::filesystem::create_directories(path_);
}

TempDir::~TempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path_, ec);
}

std::vector<std::byte> asByteVector(const std::vector<std::uint8_t>& bytes) {
    std::vector<std::byte> out(bytes.size());
    for (std::size_t i = 0; i < bytes.size(); ++i) out[i] = static_cast<std::byte>(bytes[i]);
    return out;
}

} // namespace uta::test::bake
