// The section codecs Bundle.cpp dispatches to, one .cpp file each.
//
// INTERNAL to uta_ubundle. Each section changes for its own reason -- ROOM
// with umap, NAVG and WIRG with unav, TEXS with umat, and the rest with
// ubake -- so each lives in its own
// file, and work on one does not share a file with work on another
// (UTA-0091). Bundle.cpp keeps the
// framing: the header, the section table, and read and write.
//
// docs/specs/UTA-0008-bundle-container-and-origin.md SS 4.6 to SS 4.9,
// docs/specs/UTA-0052-texture-memory-budget.md SS 4.3 for TEXS,
// docs/specs/UTA-0011-map-baker.md SS 4.10 for MATS,
// docs/specs/UTA-0109-map-geometry.md SS 4.2 for GEOM, and
// docs/specs/UTA-0110-lights-and-placements.md SS 4.3 and SS 4.4 for PLAC
// and LITE, docs/specs/UTA-0119-mover-shapes.md SS 4.2 for MOVR, and
// docs/specs/UTA-0111-level-collision.md SS 4.2 for COLL, and
// docs/specs/UTA-0112-baked-light-probes.md SS 4.2 for LPRB, and UTA-0156
// and UTA-0164's specs, SS 4.1 each, for ZONE and AOCC, and
// docs/specs/UTA-0263-shader-flames.md SS 4.3 for FLAM, and
// docs/specs/UTA-0326-baked-shadow-mask.md SS 4.2 for SMSK, and
// docs/specs/UTA-0256-added-lamps.md SS 4.2 for LAMP, and
// docs/specs/UTA-0338-baked-sun.md SS 4.2 for SUN, and
// docs/specs/UTA-0350-painted-skies.md SS 4.3 for PSKY, and
// docs/specs/UTA-0293-grass.md SS 4.3 for VEGE, and BakerSection.cpp's
// own header for BAKR (UTA-0349), and docs/specs/UTA-0478-baked-sounds.md
// SS 4.1 for SNDS, and GradeSection.cpp's own header for GRAD (UTA-0053), and
// docs/specs/UTA-0341-mesh-decorations.md SS 4.5 for PROP, and
// MistSection.cpp's own header for MIST (UTA-0313).

#pragma once

#include "Codec.h"

#include "ubundle/Bundle.h"

#include <cstddef>
#include <string>
#include <vector>

namespace uta::ubundle::detail {

constexpr SectionId ID_ROOM = {'R', 'O', 'O', 'M'};
constexpr SectionId ID_NAVG = {'N', 'A', 'V', 'G'};
constexpr SectionId ID_WIRG = {'W', 'I', 'R', 'G'};
constexpr SectionId ID_TEXS = {'T', 'E', 'X', 'S'};
constexpr SectionId ID_MATS = {'M', 'A', 'T', 'S'};
constexpr SectionId ID_GEOM = {'G', 'E', 'O', 'M'};
constexpr SectionId ID_PLAC = {'P', 'L', 'A', 'C'};
constexpr SectionId ID_LITE = {'L', 'I', 'T', 'E'};
constexpr SectionId ID_MOVR = {'M', 'O', 'V', 'R'};
constexpr SectionId ID_COLL = {'C', 'O', 'L', 'L'};
constexpr SectionId ID_LPRB = {'L', 'P', 'R', 'B'};
constexpr SectionId ID_ZONE = {'Z', 'O', 'N', 'E'};
constexpr SectionId ID_AOCC = {'A', 'O', 'C', 'C'};
constexpr SectionId ID_FLAM = {'F', 'L', 'A', 'M'};
constexpr SectionId ID_SMSK = {'S', 'M', 'S', 'K'};
constexpr SectionId ID_LAMP = {'L', 'A', 'M', 'P'};
constexpr SectionId ID_SUN = {'S', 'U', 'N', ' '};
constexpr SectionId ID_PSKY = {'P', 'S', 'K', 'Y'};
constexpr SectionId ID_VEGE = {'V', 'E', 'G', 'E'};
/// UTA-0341 SS 4.5: a Geometry under GEOM's rules, read and checked by GEOM's
/// own codec.
constexpr SectionId ID_PROP = {'P', 'R', 'O', 'P'};
/// UTA-0478 SS 4.1.
constexpr SectionId ID_SNDS = {'S', 'N', 'D', 'S'};
constexpr SectionId ID_BAKR = {'B', 'A', 'K', 'R'};
/// UTA-0053.
constexpr SectionId ID_GRAD = {'G', 'R', 'A', 'D'};
constexpr SectionId ID_MIST = {'M', 'I', 'S', 'T'};

// Structural validation -- SS 4.9.
//
// Every check runs before `read` returns, and `write` runs the same checks
// over the structure it was handed. Validating in the accessors instead is
// what UTA-0003's INV-6 records the cost of: uta::unav::edgesFrom builds a
// std::span from firstEdge and edgeCount with no guard of its own, so a run
// reaching past `edges` is undefined behaviour in the CONSUMER and not a
// wrong answer this library can be blamed for later.
//
// `code` is MalformedData on the read path and InvalidArgument on the write
// path: the same rule, blamed on the file or on the caller.

// ROOM -- RoomSection.cpp.
[[nodiscard]] Result<umap::RoomMap> readRoomMap(Cursor& cursor);
[[nodiscard]] Result<void> validateRoomMap(const umap::RoomMap& map, ErrorCode code);
[[nodiscard]] Result<std::vector<std::byte>> encodeRoomMap(const umap::RoomMap& map);

// NAVG -- NavSection.cpp.
[[nodiscard]] Result<unav::NavGraph> readNavGraph(Cursor& cursor);
[[nodiscard]] Result<void> validateNavGraph(const unav::NavGraph& graph, ErrorCode code);
[[nodiscard]] Result<std::vector<std::byte>> encodeNavGraph(const unav::NavGraph& graph);

// WIRG -- WiringSection.cpp.
[[nodiscard]] Result<unav::WiringGraph> readWiringGraph(Cursor& cursor);
[[nodiscard]] Result<void> validateWiringGraph(const unav::WiringGraph& graph, ErrorCode code);
[[nodiscard]] Result<std::vector<std::byte>> encodeWiringGraph(const unav::WiringGraph& graph);

// TEXS -- TextureSection.cpp. No post-decode validator: UTA-0052's INV-1 and
// INV-2 are decode-time refusals applied inside the element reader.
[[nodiscard]] Result<std::vector<CompressedTexture>> readTextures(Cursor& cursor);
/// The rules readTextures applies, for write: the block format, UTA-0052's
/// INV-2 and INV-1, so a writer never emits a texture read would refuse.
[[nodiscard]] Result<void> validateTextures(const std::vector<CompressedTexture>& textures, ErrorCode code);
/// Each level LZ4-compressed where that pays (UTA-0512), so the section's size
/// is known only once it is encoded.
[[nodiscard]] Result<std::vector<std::byte>> encodeTextures(const std::vector<CompressedTexture>& textures);

// MATS -- MaterialSection.cpp, UTA-0011 SS 4.10. The metallic byte is refused
// inside the element reader; the id order is the validator's.
[[nodiscard]] Result<std::vector<MaterialRecord>> readMaterials(Cursor& cursor);
[[nodiscard]] Result<void> validateMaterials(const std::vector<MaterialRecord>& materials,
                                             ErrorCode code);
[[nodiscard]] Result<std::vector<std::byte>> encodeMaterials(const std::vector<MaterialRecord>& materials);

// GEOM -- GeometrySection.cpp, UTA-0109 SS 4.2. Every rule is the validator's;
// nothing is refused inside an element reader.
[[nodiscard]] Result<Geometry> readGeometry(Cursor& cursor);
[[nodiscard]] Result<void> validateGeometry(const Geometry& geometry, ErrorCode code);
[[nodiscard]] Result<std::vector<std::byte>> encodeGeometry(const Geometry& geometry);

// PLAC -- PlacementSection.cpp, UTA-0110 SS 4.3 and SS 4.4. A kind byte the
// reader cannot decode, and every bool byte, are refused inside the element
// readers -- a bool in memory holds no other value, so those have no write
// side. Every other rule is the validator's, on both paths.
[[nodiscard]] Result<Placements> readPlacements(Cursor& cursor);
[[nodiscard]] Result<void> validatePlacements(const Placements& placements, ErrorCode code);
[[nodiscard]] Result<std::vector<std::byte>> encodePlacements(const Placements& placements);

// LITE -- LightSection.cpp, UTA-0110 SS 4.4. The bool bytes in the element
// reader, the order in the validator.
/// SS 4.4: the export index, three f32, three i32, twelve bytes and four
/// bools; then UTA-0162 SS 4.1's strip byte and two ends of three f32; then
/// UTA-0156 SS 4.5's level brightness, one f32 -- fixed. Here, not in
/// LightSection.cpp, because LAMP carries the same record. A third copy,
/// in Python, is scripts/map-analyser.py's `LIGHT_SIZE`.
constexpr std::uint64_t LIGHT_SIZE = 73;
[[nodiscard]] Result<std::vector<Light>> readLights(Cursor& cursor);
[[nodiscard]] Result<void> validateLights(const std::vector<Light>& lights, ErrorCode code);
[[nodiscard]] Result<std::vector<std::byte>> encodeLights(const std::vector<Light>& lights);
/// One record, and one record's rules other than the order -- also LAMP's.
[[nodiscard]] Result<Light> readLight(Cursor& cursor);
void putLight(Sink& sink, const Light& light);
[[nodiscard]] Result<void> validateLight(const Light& light, const std::string& where, ErrorCode code);

// MOVR -- MoverSection.cpp, UTA-0119 SS 4.2. Every rule is the validator's:
// the order here, and each shape's geometry by validateGeometry's.
[[nodiscard]] Result<std::vector<MoverShape>> readMovers(Cursor& cursor);
[[nodiscard]] Result<void> validateMovers(const std::vector<MoverShape>& movers, ErrorCode code);
[[nodiscard]] Result<std::vector<std::byte>> encodeMovers(const std::vector<MoverShape>& movers);

// COLL -- CollisionSection.cpp, UTA-0111 SS 4.2. A bool byte other than 0 or
// 1 is refused inside the element readers; every other rule is the
// validator's, on both paths.
[[nodiscard]] Result<Collision> readCollision(Cursor& cursor);
[[nodiscard]] Result<void> validateCollision(const Collision& collision, ErrorCode code);
[[nodiscard]] Result<std::vector<std::byte>> encodeCollision(const Collision& collision);

// LPRB -- LightProbeSection.cpp, UTA-0112 SS 4.2. Every rule is the
// validator's, on both paths.
[[nodiscard]] Result<LightProbes> readLightProbes(Cursor& cursor);
[[nodiscard]] Result<void> validateLightProbes(const LightProbes& probes, ErrorCode code);
[[nodiscard]] Result<std::vector<std::byte>> encodeLightProbes(const LightProbes& probes);

// ZONE -- ZoneSection.cpp, UTA-0156 SS 4.1 and SS 4.2. The count is the
// validator's. Which zone a vertex names is a rule across GEOM, MOVR, LAMP and
// ZONE, so validateVertexZones runs once every section is decoded.
[[nodiscard]] Result<std::vector<Zone>> readZones(Cursor& cursor);
[[nodiscard]] Result<void> validateZones(const std::vector<Zone>& zones, ErrorCode code);
[[nodiscard]] Result<std::vector<std::byte>> encodeZones(const std::vector<Zone>& zones);
[[nodiscard]] Result<void> validateVertexZones(const Bundle& bundle, ErrorCode code);

// AOCC -- OcclusionSection.cpp, UTA-0164 SS 4.1. Its own rules are the
// validator's. Its uv count against GEOM's vertices is a rule across two
// sections, so validateOcclusionVertices runs once every section is decoded.
[[nodiscard]] Result<Occlusion> readOcclusion(Cursor& cursor);
[[nodiscard]] Result<void> validateOcclusion(const Occlusion& occlusion, ErrorCode code);
[[nodiscard]] Result<std::vector<std::byte>> encodeOcclusion(const Occlusion& occlusion);
[[nodiscard]] Result<void> validateOcclusionVertices(const Bundle& bundle, ErrorCode code);

// UTA-0439 SS 4.2: whose vertices chartedVertexCount counted, for AOCC's and
// SMSK's count messages -- "GEOM ", or "GEOM and its still movers ".
[[nodiscard]] std::string chartedVertexOwnersWording(const Bundle& bundle);

// FLAM -- FlameSection.cpp, UTA-0263 SS 4.3. Each record names a MATS
// record and a LITE index, so validateFlames is a rule across sections and
// runs once every section is decoded.
[[nodiscard]] Result<std::vector<Flame>> readFlames(Cursor& cursor);
[[nodiscard]] Result<std::vector<std::byte>> encodeFlames(const std::vector<Flame>& flames);
[[nodiscard]] Result<void> validateFlames(const Bundle& bundle, ErrorCode code);
/// SS 4.3's record: u32 material, three f32 of base, f32 width, f32 height,
/// u32 seed, i32 light. Here because LAMP carries the same record.
constexpr std::uint64_t FLAME_RECORD = 32;
/// One record -- also LAMP's.
[[nodiscard]] Result<Flame> readFlame(Cursor& cursor);
void putFlame(Sink& sink, const Flame& flame);
/// `lights` is how many light indices the record may name; 0 allows only -1.
[[nodiscard]] Result<void> validateFlame(const Bundle& bundle, const Flame& flame, std::size_t lights,
                                         const std::string& where, ErrorCode code);

// SMSK -- ShadowMaskSection.cpp, UTA-0326 SS 4.2. Its own rules are the
// validator's. Its vertex counts against GEOM and its lights against LITE are
// rules across sections, so validateShadowMaskAcross runs once every section
// is decoded.
[[nodiscard]] Result<ShadowMask> readShadowMask(Cursor& cursor);
[[nodiscard]] Result<void> validateShadowMask(const ShadowMask& mask, ErrorCode code);
[[nodiscard]] Result<std::vector<std::byte>> encodeShadowMask(const ShadowMask& mask);
[[nodiscard]] Result<void> validateShadowMaskAcross(const Bundle& bundle, ErrorCode code);

// LAMP -- LampSection.cpp, UTA-0256 SS 4.2. A lamp's flames name MATS, and
// LPRB's added cubes are counted against LAMP, so validateLamps runs once
// every section is decoded.
[[nodiscard]] Result<std::vector<AddedLamp>> readLamps(Cursor& cursor);
[[nodiscard]] Result<std::vector<std::byte>> encodeLamps(const std::vector<AddedLamp>& lamps);
[[nodiscard]] Result<void> validateLamps(const Bundle& bundle, ErrorCode code);

// SUN -- SunSection.cpp, UTA-0338 SS 4.2. LPRB's sun visibility is counted
// against it and its SMSK pairs checked, so validateSun runs once every
// section is decoded.
[[nodiscard]] Result<Sun> readSun(Cursor& cursor);
[[nodiscard]] Result<std::vector<std::byte>> encodeSun(const Sun& sun);
[[nodiscard]] Result<void> validateSun(const Bundle& bundle, ErrorCode code);

// PSKY -- PaintedSkySection.cpp, UTA-0350 SS 4.3.
[[nodiscard]] Result<PaintedSky> readPaintedSky(Cursor& cursor);
[[nodiscard]] Result<void> validatePaintedSky(const PaintedSky& sky, ErrorCode code);
[[nodiscard]] Result<std::vector<std::byte>> encodePaintedSky(const PaintedSky& sky);

// GRAD -- GradeSection.cpp, UTA-0053.
[[nodiscard]] Result<Grade> readGrade(Cursor& cursor);
[[nodiscard]] Result<void> validateGrade(const Grade& grade, ErrorCode code);
[[nodiscard]] Result<std::vector<std::byte>> encodeGrade(const Grade& grade);

// MIST -- MistSection.cpp, UTA-0313.
[[nodiscard]] Result<Mist> readMist(Cursor& cursor);
[[nodiscard]] Result<void> validateMist(const Mist& mist, ErrorCode code);
[[nodiscard]] Result<std::vector<std::byte>> encodeMist(const Mist& mist);

// VEGE -- GrassSection.cpp, UTA-0293 SS 4.3. A clump names MATS and SMSK, so
// validateGrass is a rule across sections and runs once every section is
// decoded.
[[nodiscard]] Result<Grass> readGrass(Cursor& cursor);
[[nodiscard]] Result<std::vector<std::byte>> encodeGrass(const Grass& grass);
[[nodiscard]] Result<void> validateGrass(const Bundle& bundle, ErrorCode code);

// PROP -- PropSection.cpp, UTA-0341 SS 4.5: GEOM's codec and rules, its
// refusals named PROP. Its zones are checked with GEOM's (validateVertexZones).
[[nodiscard]] Result<void> validateProps(const Geometry& props, ErrorCode code);

// SNDS -- SoundSection.cpp, UTA-0478 SS 4.1. Every rule is the validator's, on
// both paths; a byte count past the section is readBytes' refusal.
[[nodiscard]] Result<std::vector<BakedSound>> readSounds(Cursor& cursor);
[[nodiscard]] Result<std::vector<std::byte>> encodeSounds(const std::vector<BakedSound>& sounds);
[[nodiscard]] Result<void> validateSounds(const std::vector<BakedSound>& sounds, ErrorCode code);

// BAKR -- BakerSection.cpp, UTA-0349.
[[nodiscard]] Result<std::string> readBakerSection(Cursor& cursor);
[[nodiscard]] Result<void> validateBaker(const std::string& baker, ErrorCode code);
[[nodiscard]] Result<std::vector<std::byte>> encodeBaker(const std::string& baker);

} // namespace uta::ubundle::detail
