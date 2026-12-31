// Synthetic maps, packages and installs for UTA-0011's tests.
//
// docs/specs/UTA-0011-map-baker.md SS 7: fixtures are synthetic packages built
// with tests/support/UnrealPackageBuilder.h, so every case runs with no Unreal
// Tournament present (S7). Shared by BakeTest, BakeGoldenTest, BakeCliTest and
// BakeInstallTest -- four callers, past coding.md's Rule of Three.
//
// THE STANDARD FIXTURE EXERCISES EVERY ROUTE A BAKE TAKES INTO ANOTHER PACKAGE,
// which is what INV-2 needs: a texture imported from a texture package, and an
// actor whose class lives in a class package.

#pragma once

#include "upkg/Class.h"
#include "upkg/Package.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace uta::test::bake {

/// PF_Masked (UTA-0011 SS 4.6).
inline constexpr std::uint32_t MASKED = 0x00000002u;

/// A 4x4 palettised picture and its four-colour palette. Every texel and
/// colour depends on `seed`, so two seeds give two fingerprints.
struct Picture {
    std::uint32_t width = 4;
    std::uint32_t height = 4;
    std::vector<std::uint8_t> indices;
    std::vector<std::array<std::uint8_t, 4>> palette;
};

[[nodiscard]] Picture picture(std::uint8_t seed);

struct TextureSpec {
    std::string name;
    std::string group;   ///< empty: the texture sits at the package's top level
    Picture picture;
    bool format = false; ///< carries a Format property -- INV-9
    float drawScale = 0; ///< 0: carries no DrawScale property -- UTA-0109 INV-11
    float drawScaleThen = 0; ///< not 0: a second DrawScale after it -- UTA-0719
    /// UTA-0155: empty, the palette is an export beside the texture; otherwise
    /// the package the palette `<name>Pal` is imported from, as palettePackage
    /// builds one.
    std::string paletteFrom;
    /// UTA-0155: a procedural texture's class, written as `Fire.<className>`;
    /// empty for `Engine.Texture`.
    std::string className;
    /// UTA-0155: a reference, in the package this texture is added to, to the
    /// texture it names as its SourceTexture; 0 for none.
    std::int32_t sourceTexture = 0;
    /// UTA-0270: a reference to the texture it names as its GlassTexture; 0
    /// for none. And its MoveIce, written only when true.
    std::int32_t glassTexture = 0;
    bool moveIce = false;
    /// UTA-0314: carries a true bMasked property.
    bool masked = false;
    /// UTA-0275: a reference to the texture it names as its DetailTexture; 0
    /// for none.
    std::int32_t detailTexture = 0;
    /// UTA-0155: the base level keeps its size but stores no pixels, as a
    /// procedural texture's does.
    bool emptyLevel = false;
    /// UTA-0176: the palette export takes the texture's own name rather than
    /// `<name>Pal`, and comes first, as NaliFX's SHANEFX.TORCHES2 does.
    bool paletteSharesName = false;
    /// UTA-0176: a FireTexture's sparks, eight bytes each, written after its
    /// mip chain; and the three properties its still reads, each written only
    /// when not 0 or false.
    std::vector<std::array<std::uint8_t, 8>> sparks;
    std::uint8_t renderHeat = 0;
    bool rising = false;
    std::int32_t sparksLimit = 0;
    /// UTA-0286: its MaxFrameRate, written only when not 0.
    float maxFrameRate = 0;
    /// UTA-0105: Byte properties the texture stores, by name -- a liquid's
    /// settings. Written after the rest, in order.
    std::vector<std::pair<std::string, std::uint8_t>> bytes;
    /// UTA-0664: when not empty, a second palette export `<name>Pal2` of these
    /// colours, named by a second Palette property written last of all.
    std::vector<std::array<std::uint8_t, 4>> lastPalette;
    std::int32_t animNext = 0; ///< UTA-0107: the next frame, when present.
};

/// One tagged property an actor or a class default carries -- UTA-0110 SS 7.
/// Built with the functions below rather than by hand.
struct PropertySpec {
    enum class Type { Byte, Int, Bool, Vector, Rotator, Object, Name, Scale, Float, Str, Class, Coords };
    std::string name;
    Type type = Type::Byte;
    std::int32_t value = 0;                ///< Byte, Int, Bool, an Object's reference, a Scale's SheerAxis
    std::array<float, 3> vector{};         ///< Vector, and a Scale's three components
    float rate = 0;                        ///< a Scale's SheerRate
    std::array<std::int32_t, 3> rotator{}; ///< Rotator: pitch, yaw, roll
    std::string text;                      ///< Name
    float number = 0;                      ///< Float
    std::uint32_t arrayIndex = 0;          ///< Name, Int and Vector -- OutEvents(n), Paths(n), KeyPos(n)
    std::array<float, 12> coords{};        ///< Coords: origin, then the x, y and z axes
};

[[nodiscard]] PropertySpec byteProperty(std::string name, std::uint8_t value);
[[nodiscard]] PropertySpec intProperty(std::string name, std::int32_t value);
[[nodiscard]] PropertySpec boolProperty(std::string name, bool value);
[[nodiscard]] PropertySpec floatProperty(std::string name, float value);
[[nodiscard]] PropertySpec vectorProperty(std::string name, float x, float y, float z);
[[nodiscard]] PropertySpec rotatorProperty(std::string name, std::int32_t pitch, std::int32_t yaw,
                                           std::int32_t roll);
/// `reference` comes from the builder the property is added to; 0 is null.
[[nodiscard]] PropertySpec objectProperty(std::string name, std::int32_t reference);
/// A class-valued property, as a weapon's ProjectileClass -- UTA-0478.
[[nodiscard]] PropertySpec classProperty(std::string name, std::int32_t reference);
[[nodiscard]] PropertySpec nameProperty(std::string name, std::string text);
/// A Name at `arrayIndex` -- UTA-0172's `OutEvents(1)`.
[[nodiscard]] PropertySpec nameAtProperty(std::string name, std::uint32_t arrayIndex,
                                          std::string text);
/// A Str, its bytes written as they are -- UTA-0101's Title and Author.
[[nodiscard]] PropertySpec strProperty(std::string name, std::string text);
/// An Int at `arrayIndex` -- UTA-0198's `Paths(n)`.
[[nodiscard]] PropertySpec intAtProperty(std::string name, std::uint32_t arrayIndex, std::int32_t value);
/// A Vector at `arrayIndex` -- UTA-0336's `KeyPos(n)`.
[[nodiscard]] PropertySpec vectorAtProperty(std::string name, std::uint32_t arrayIndex, float x, float y, float z);
/// A struct `Scale` -- Core/Object.uc's: three f32, SheerRate as f32 and
/// SheerAxis as a byte, seventeen bytes the reader carries undecoded.
[[nodiscard]] PropertySpec scaleProperty(std::string name, float x, float y, float z,
                                         float rate = 0, std::int32_t axis = 0);
/// A struct `Coords` -- Core/Object.uc's: Origin, XAxis, YAxis and ZAxis,
/// twelve f32 the reader carries undecoded (UTA-0682's WarpCoords).
[[nodiscard]] PropertySpec coordsProperty(std::string name, const std::array<float, 12>& coords);

/// A Sound export -- UTA-0478 SS 7: its format name, then `payload` as the
/// package holds it.
struct SoundSpec {
    std::string name;
    std::string group; ///< empty: the sound sits at the package's top level
    std::vector<std::uint8_t> payload;
    /// The export declares one byte more than it holds, so upkg::readSound
    /// refuses it -- INV-5.
    bool damaged = false;
};

/// A LodMesh export's content -- UTA-0341 SS 7: one frame, its faces, wedges
/// and materials, written in docs/specs/UTA-0341-mesh-decorations.md SS 4.2's
/// layout with one sequence, "All".
struct MeshSpec {
    struct Face {
        std::array<std::uint16_t, 3> wedges{};
        std::uint16_t material = 0;
    };
    struct Wedge {
        std::uint16_t vertex = 0;
        std::uint8_t u = 0, v = 0;
    };
    struct Material {
        std::uint32_t polyFlags = 0;
        std::int32_t textureIndex = 0;
    };
    std::vector<std::array<std::int16_t, 3>> vertices; ///< each within UT99's 11-11-10 bit fields
    std::vector<Face> faces;
    std::vector<Wedge> wedges;
    std::vector<Material> materials;
    std::vector<std::int32_t> textures; ///< references from the builder; 0 is null
    std::array<float, 3> scale{1, 1, 1};
    std::array<float, 3> origin{};
    std::array<std::int32_t, 3> rotOrigin{}; ///< pitch, yaw, roll
    std::int32_t sequenceStart = 0;  ///< the "All" sequence's first frame
    std::int32_t sequenceFrames = 1; ///< and how many it runs
    /// AnimFrames 0 and no vertex stored, while FrameVerts still counts
    /// `vertices`: a mesh with nothing to draw a frame from (UTA-0531).
    bool noFrames = false;
    /// RemapAnchors, empty in every stock mesh (UTA-0667).
    std::vector<std::uint16_t> remapAnchors;
};

/// A cube of side 32 about the mesh origin, wound so each face's
/// (b - a) x (c - a) points out, as UT99's meshes are (UTA-0341 SS 4.3); one
/// material wearing texture slot 0, which is `texture`.
[[nodiscard]] MeshSpec cubeMesh(std::int32_t texture);

/// One mover's brush: a Model whose only node is one square -- UTA-0119 SS 7.
/// The corners are in brush space, wound so their fan runs along `normal`.
struct BrushSpec {
    std::array<std::array<float, 3>, 4> corners{};
    std::array<float, 3> normal{0, 0, 1};
    std::array<float, 3> textureU{1, 0, 0};
    std::array<float, 3> textureV{0, 1, 0};
    std::int32_t texture = 0; ///< a reference from the same builder; 0 wears none
    std::uint32_t polyFlags = 0;
    std::int32_t iSurf = 0; ///< the node's surface; past the Model's one, buildGeometry refuses
    std::int32_t iPlane = -1; ///< the node's coplanar link; naming no node, COLL refuses (UTA-0111)
    /// UTA-0318: when set, the Model's Polys hold one polygon, the square,
    /// wearing this reference, and the surface names it as its brush polygon.
    std::int32_t polyTexture = 0;
    std::int32_t brushPoly = 0; ///< the surface's iBrushPoly; -1 names none, as DM-Phobos's door
    /// When set, Polys hold first a polygon in the square's plane facing the
    /// other way, wearing this -- a thin door's back.
    std::int32_t backTexture = 0;
    /// The polygon's own authored flags, apart from the surface's built ones
    /// -- UTA-0361.
    std::uint32_t polygonFlags = 0;
};

/// A package under construction: its three tables, kept consistent, and the
/// fixups a texture's WidthOffset needs once the file's layout is known.
class Packer {
public:
    Packer();

    /// A name's index, added the first time it is asked for. `None` is 0.
    std::int32_t name(std::string_view text);

    /// An import naming a package: its outer is null.
    std::int32_t importPackage(std::string_view package);
    /// An import of `<package>.<className>`, a class.
    std::int32_t importClass(std::string_view package, std::string_view className);
    /// Any import. Repeated arguments return the first one's reference.
    std::int32_t importObject(std::string_view classPackage, std::string_view className,
                              std::int32_t outer, std::string_view objectName);

    std::int32_t addExport(std::int32_t objectClass, std::int32_t outer, std::string_view name,
                           std::vector<std::uint8_t> data);

    /// A group export of this package, added the first time it is asked for.
    std::int32_t group(std::string_view name);

    /// A palette export and a texture export using it; the texture's reference.
    std::int32_t addTexture(const TextureSpec& texture);

    /// An `Engine.Sound` export; its reference.
    std::int32_t addSound(const SoundSpec& sound);

    /// A class export named `className`, whose parent is `super` (0: a root
    /// class) and whose own defaults are `defaults`.
    std::int32_t addClass(std::string_view className, std::int32_t super = 0,
                          const std::vector<PropertySpec>& defaults = {});

    /// A tagged property list over this package's name table, `None`-terminated.
    [[nodiscard]] std::vector<std::uint8_t> properties(const std::vector<PropertySpec>& specs);

    [[nodiscard]] std::size_t exportCount() const noexcept;

    [[nodiscard]] std::vector<std::uint8_t> build() const;

private:
    struct Import {
        std::int32_t classPackage = 0;
        std::int32_t className = 0;
        std::int32_t outer = 0;
        std::int32_t objectName = 0;
    };
    struct Export {
        std::int32_t objectClass = 0;
        std::int32_t outer = 0;
        std::int32_t objectName = 0;
        std::vector<std::uint8_t> data;
        std::int32_t super = 0; ///< a class's parent, as the export table holds it
    };
    /// WidthOffset is an offset into the whole FILE (UTA-0004 SS 4.6), so it
    /// is written once the layout is known.
    struct MipFixup {
        std::size_t exportIndex = 0;
        std::size_t fieldAt = 0;   ///< where the u32 sits within the export's data
        std::size_t dataEnd = 0;   ///< where the mip's pixels end within it
    };

    std::vector<std::string> names_;
    std::map<std::string, std::int32_t, std::less<>> nameIndex_;
    std::vector<Import> imports_;
    std::vector<Export> exports_;
    std::map<std::string, std::int32_t, std::less<>> groups_;
    std::vector<MipFixup> fixups_;
};

/// Builds a map: textures, a Model over them, a Level naming it, and actors.
class MapBuilder {
public:
    enum class ModelTarget { Model, Null, NotAModel };

    MapBuilder();

    /// A texture the map itself exports; the reference a surface names it by.
    std::int32_t addTexture(const TextureSpec& texture);

    /// A texture the map imports as `<package>.<group>.<name>`, or as
    /// `<package>.<name>` when `group` is empty, naming it by `className` --
    /// which the bake matches, as UT99's linker does (UTA-0176).
    std::int32_t importTexture(std::string_view package, std::string_view group,
                               std::string_view name, std::string_view className = "Texture");

    /// A sound the map imports as `<package>.<group>.<name>`, or as
    /// `<package>.<name>` when `group` is empty -- UTA-0478.
    std::int32_t importSound(std::string_view package, std::string_view group, std::string_view name);
    /// A sound the map itself holds.
    std::int32_t addSound(const SoundSpec& sound);

    /// `drawn` false gives the surface a node of NO vertices, so it sits in
    /// the file with nothing drawing it -- UTA-0201's `drawnNodes` of 0, and
    /// the only shape this builder could not express before.
    MapBuilder& addSurface(std::int32_t texture, std::uint32_t polyFlags = 0, bool drawn = true);
    /// The last surface added is polygon `poly` of actor `actor`, by its
    /// position among the actors -- UTA-0213.
    MapBuilder& ownSurface(std::size_t actor, std::int32_t poly);
    /// The last surface added faces zone `zone`: its node's front zone, which
    /// is 0 unless set -- UTA-0380.
    MapBuilder& zoneSurface(std::uint8_t zone);
    /// The last surface added draws this square instead of the next 64-unit
    /// floor square, its corners wound so their fan runs along `normal` --
    /// UTA-0263's upright and crossed flame sheets.
    MapBuilder& shapeSurface(const std::array<std::array<float, 3>, 4>& corners,
                             const std::array<float, 3>& normal);

    /// A class the map imports as `<package>.<className>`; its reference.
    std::int32_t importClass(std::string_view package, std::string_view className);
    /// A class the map itself exports, as Packer::addClass.
    std::int32_t addClass(std::string_view className, std::int32_t super = 0,
                          const std::vector<PropertySpec>& defaults = {});
    /// An object of `Core.<className>` -- a Function or a State -- named
    /// `name` inside `outer`, with no data: only the export table says it is
    /// there (UTA-0527).
    std::int32_t addMember(std::string_view className, std::int32_t outer, std::string_view name);

    /// An actor of `<package>.<className>`, named `<className><n>`, where n is
    /// its position among the actors.
    MapBuilder& addActorOfClass(std::string_view package, std::string_view className,
                                std::vector<PropertySpec> properties = {});
    /// An actor named `name` of the class `classReference` names.
    MapBuilder& addActor(std::string_view name, std::int32_t classReference,
                         std::vector<PropertySpec> properties = {});
    /// An actor in the level's list whose export holds `data` as it is -- a
    /// property block that does not read, for UTA-0224.
    MapBuilder& addRawActor(std::string_view name, std::int32_t classReference, std::vector<std::uint8_t> data);
    /// A reach spec from actor `from` to actor `to`, by their positions among
    /// the actors, carrying the collision size and flags given -- UTA-0121
    /// INV-11 -- and the file's pruned byte (UTA-0266).
    MapBuilder& addReachSpec(std::size_t from, std::size_t to, std::int32_t collisionRadius,
                             std::int32_t collisionHeight, std::int32_t reachFlags,
                             std::uint8_t pruned = 0);
    /// One more slot in the level's actor list naming actor `actor`, by its
    /// position among the actors, after every actor's own slot -- UTA-0124.
    MapBuilder& repeatActorSlot(std::size_t actor);
    /// Null slots ahead of the first actor's, so no actor's slot is its
    /// position among the actors -- UTA-0481.
    MapBuilder& leadWithNullSlots(std::size_t count);

    /// A Model export holding `brush`'s square, for an actor to name through
    /// its Brush property; its reference.
    std::int32_t addBrushModel(const BrushSpec& brush);

    /// An export of class `<package>.<className>` holding `data` as it is,
    /// for a case that needs bytes no builder writes; its reference.
    std::int32_t addRawExport(std::string_view package, std::string_view className,
                              std::string_view name, std::vector<std::uint8_t> data);
    /// UTA-0341: a LodMesh export's bytes for `mesh`, over this map's names.
    /// `lod` false writes a Mesh instead (UTA-0450): the faces as Tris, and
    /// none of a LodMesh's own tables.
    [[nodiscard]] std::vector<std::uint8_t> lodMeshBytes(const MeshSpec& mesh, bool lod = true);
    /// UTA-0341: an `Engine.LodMesh` export named `name` holding `mesh`, inside
    /// `outer` (UTA-0662: any reference, an import included); its
    /// reference.
    std::int32_t addLodMesh(std::string_view name, const MeshSpec& mesh, std::int32_t outer = 0);
    /// UTA-0450: an `Engine.Mesh` export named `name` holding `mesh`.
    std::int32_t addMesh(std::string_view name, const MeshSpec& mesh);
    /// An export of class `<package>.<className>` that is not an actor,
    /// carrying `properties` -- a LevelSummary, for UTA-0101; its reference.
    std::int32_t addObject(std::string_view package, std::string_view className,
                           std::string_view name, const std::vector<PropertySpec>& properties);
    MapBuilder& setLevelCount(int count);
    /// A second, larger Model export the level does not name -- INV-13.
    MapBuilder& addDecoyModel();
    MapBuilder& setModelTarget(ModelTarget target);
    /// The level's node 0's coplanar link, -1 unless set -- UTA-0111 INV-7.
    MapBuilder& setFloorCoplanar(std::int32_t iPlane);
    /// Zone `zone`'s zoneActor is actor `actor`, by its position among the
    /// actors; null unless set -- UTA-0335. Zone 1 is above the floor, zone 2
    /// below it.
    MapBuilder& setZoneActor(std::int32_t zone, std::size_t actor);
    /// The level Model's bounding box; -64 to 64 on each axis unless set. A
    /// map with no navigation point places its probes inside it (UTA-0375).
    MapBuilder& setLevelBounds(std::array<float, 3> low, std::array<float, 3> high);

    [[nodiscard]] std::vector<std::uint8_t> build() const;

    /// The rooms the level's own Model yields, and the decoy's.
    static constexpr std::size_t ROOMS = 2;
    static constexpr std::size_t DECOY_ROOMS = 3;

private:
    Packer packer_;
    struct Surface {
        std::int32_t texture = 0;
        std::uint32_t polyFlags = 0;
        bool drawn = true;
        std::optional<std::size_t> brush;
        std::int32_t brushPoly = 0;
        std::uint8_t zone = 0;
        std::optional<std::array<std::array<float, 3>, 4>> corners;
        std::array<float, 3> normal{0, 0, 1};
    };
    std::vector<Surface> surfaces_;
    struct Actor {
        std::string name;
        std::int32_t classReference = 0;
        std::vector<PropertySpec> properties;
        /// Set: the export's bytes as they are, in place of `properties`.
        std::optional<std::vector<std::uint8_t>> raw;
    };
    /// Exported after everything else the builder holds, so an actor's export
    /// index is never its position among the actors.
    std::vector<Actor> actors_;
    struct Reach {
        std::size_t from = 0, to = 0;
        std::int32_t collisionRadius = 0, collisionHeight = 0, reachFlags = 0;
        std::uint8_t pruned = 0;
    };
    std::vector<Reach> reaches_;
    std::vector<std::size_t> repeatedSlots_;
    std::size_t leadingNullSlots_ = 0;
    int brushes_ = 0;
    int levelCount_ = 1;
    bool decoy_ = false;
    ModelTarget target_ = ModelTarget::Model;
    std::int32_t floorCoplanar_ = -1;
    std::vector<std::pair<std::int32_t, std::size_t>> zoneActors_;
    std::array<float, 3> levelLow_{-64.0F, -64.0F, -64.0F};
    std::array<float, 3> levelHigh_{64.0F, 64.0F, 64.0F};
};

/// A texture package: each texture and its palette.
[[nodiscard]] std::vector<std::uint8_t> texturePackage(const std::vector<TextureSpec>& textures);

/// UTA-0478: a package holding `sounds`.
[[nodiscard]] std::vector<std::uint8_t> soundPackage(const std::vector<SoundSpec>& sounds);

/// UTA-0155: a package holding only palettes, `<name>Pal` for each texture at
/// its top level, as a texture whose `paletteFrom` names this package imports.
[[nodiscard]] std::vector<std::uint8_t> palettePackage(const std::vector<TextureSpec>& textures);

/// A package holding the class `className` and its root parent
/// `<className>Base`, which carries a light's defaults: LightType 1 and
/// LightBrightness 64 -- UTA-0110 SS 7.
[[nodiscard]] std::vector<std::uint8_t> classPackage(std::string_view className);

/// The Engine package the mover cases resolve -- UTA-0119 SS 7: `Brush`, a
/// root class whose bStatic default is true; `Mover` under it, whose default
/// is false; and the sizeless `Actor` export tinyPackage("Actor") holds.
[[nodiscard]] std::vector<std::uint8_t> enginePackage();

/// UTA-0105 SS 7: the Fire package the liquid cases resolve -- FractalTexture,
/// a root class; WaterTexture under it, whose WaveAmp default is
/// FIRE_DEFAULT_WAVEAMP; WetTexture and WaveTexture under that; and IceTexture
/// under FractalTexture, whose pan speeds default to 128.
[[nodiscard]] std::vector<std::uint8_t> firePackage();
inline constexpr std::uint8_t FIRE_DEFAULT_WAVEAMP = 77;

/// A package that opens and holds one sizeless export named `exportName`.
[[nodiscard]] std::vector<std::uint8_t> tinyPackage(std::string_view exportName);

/// What most cases bake: a map named `dm-fixture` whose surfaces name a map
/// texture in a group (masked and unmasked), a map texture with no group, and
/// `TexPkg.Metal.Plate`; and whose level holds one actor of `ActorPkg.Lamp`,
/// a light by its class's defaults, carrying a location and a hue of its own;
/// and a mover of `Engine.Mover` wearing `TexPkg.Metal.Door`, which no level
/// surface wears.
struct Fixture {
    MapBuilder map;
    std::vector<TextureSpec> packageTextures; ///< what TexPkg holds
};

[[nodiscard]] Fixture standardFixture();

inline constexpr std::string_view MAP_NAME = "dm-fixture";

/// The material ids the standard fixture makes, ascending.
inline const std::vector<std::string> STANDARD_MATERIALS = {
    "dm-fixture.base.wall",
    "dm-fixture.base.wall#masked",
    "dm-fixture.floor",
    "texpkg.metal.door",
    "texpkg.metal.plate",
};

/// Packages held in memory, opened on first use, with a resolver over them
/// -- a stand-in for an Install when no file needs to exist.
class MemoryPackages {
public:
    /// `name` is folded as the resolver expects its input.
    void add(const std::string& name, std::vector<std::uint8_t> bytes);
    [[nodiscard]] upkg::PackageResolver resolver();

private:
    std::map<std::string, std::vector<std::uint8_t>, std::less<>> bytes_;
    std::map<std::string, upkg::Package, std::less<>> opened_;
};

/// The standard fixture's other packages: TexPkg, ActorPkg, Core and Engine.
[[nodiscard]] MemoryPackages memoryPackagesFor(const Fixture& fixture);

/// Writes `bytes` to `path`, creating its directory.
void writeFile(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes);

/// Writes an install holding the standard fixture's packages under `root`:
/// System/Core.u, Engine.u, Botpack.u and ActorPkg.u, Textures/TexPkg.utx,
/// and the map as Maps/DM-Fixture.unr. Returns the map's path.
std::filesystem::path writeInstall(const std::filesystem::path& root, const Fixture& fixture);

/// A directory that removes itself, as CoreFileSystemTest.cpp's does.
class TempDir {
public:
    TempDir();
    ~TempDir();
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

private:
    std::filesystem::path path_;
};

[[nodiscard]] std::vector<std::byte> asByteVector(const std::vector<std::uint8_t>& bytes);

/// Sets an environment variable for one test and restores it.
class EnvScope {
public:
    EnvScope(const char* name, const std::string& value) : name_(name) {
        if (const char* previous = std::getenv(name)) previous_ = previous;
        set(value.c_str());
    }
    ~EnvScope() { set(previous_ ? previous_->c_str() : nullptr); }
    EnvScope(const EnvScope&) = delete;
    EnvScope& operator=(const EnvScope&) = delete;

private:
    void set(const char* value) {
#ifdef _WIN32
        _putenv_s(name_, value ? value : "");
#else
        if (value) ::setenv(name_, value, 1);
        else ::unsetenv(name_);
#endif
    }
    const char* name_;
    std::optional<std::string> previous_;
};

} // namespace uta::test::bake
