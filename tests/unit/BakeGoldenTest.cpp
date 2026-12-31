// UTA-0011 INV-5: the golden bake keeps BAKER_REVISION honest.
//
// docs/specs/UTA-0011-map-baker.md SS 4.3. A synthetic map is baked, and the
// SHA-256 of the written bundle is compared with a value recorded beside the
// revision it was recorded under. A change to what the baker writes with no
// bump fails it; so does a bump with no re-recording. It runs on every CI leg,
// so a compiler that bakes different bytes fails it too.
//
// WHAT IT CANNOT SEE (SS 10): it reaches umat, umap and unav only as far as
// the fixture exercises them, so a change that only real content reaches
// passes.
//
// TO RE-RECORD: bump BAKER_REVISION in src/ubake/Name.h, run this case, copy
// the digest its failure prints into GOLDEN, and set RECORDED_UNDER to the new
// revision -- in the same commit as the change that moved the bytes.

#include "BakeFixture.h"

#include "core/Jobs.h"
#include "core/Sha256.h"
#include "support/UnrealPackageBuilder.h"
#include "ubake/Bake.h"
#include "ubake/Name.h"
#include "ubundle/Bundle.h"
#include "umat/Library.h"
#include "umat/Material.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <string>
#include <string_view>

using namespace uta::test::bake;

namespace {

// 8 and 9: UTA-0155 made textures whose palette lives in another package, then
// procedural textures from their SourceTexture. The fixture holds neither, so
// the digest is the one revision 7 recorded.
// 10: UTA-0156 gave lights UE1's falloff and effect shapes. The digest did not
// move, so the fixture does not reach that change -- the SS 10 case above.
// 11: UTA-0156 bounded cylinder light by its sphere again. Same digest, same reason.
// 12: UTA-0162 gave every LITE record its strip fields and bumped the format to
// 10, so the digest moved whether or not the fixture holds a row.
// 13: UTA-0156 faded cylinder light over its last tenth. Same digest as 12: the
// fixture holds no cylinder light.
// 14: UTA-0156 wrote ZONE and gave each vertex its zone, and bumped the format
// to 11, so the digest moved.
// 15: UTA-0015 gave each ZONE entry its fog flag and bumped the format to 12, so
// the digest moved.
// 16: UTA-0165 took UT99's FGetHSV colour and brightness. Same digest as 15: the
// fixture's light is white at brightness 255, where both curves give 1.
// 17: UTA-0165 gave every LITE record the level's brightness (UTA-0156 SS 4.5)
// and bumped the format to 13, so the digest moved.
// 18: UTA-0168 let probe rays through PF_NotSolid surfaces. The fixture holds
// none, so the digest is 17's.
// 19: UTA-0176 matched an import by class and made fire stills.
// 20: UTA-0164 wrote AOCC and bumped the format to 14, so the digest moved.
// 21: UTA-0187 took UT99's own falloff. Same digest as 20: as at 10, the
// fixture does not reach the falloff's shape.
// 22: UTA-0206 found a class UnrealI lacks in UnrealShare. Same digest as 21: the
// fixture imports nothing from UnrealI.
// 23: UTA-0212 kept probes within PROBE_REACH_MARGIN of the navigation points.
// Same digest as 22: the fixture places no navigation point, so no reach applies;
// BakeLightProbesTest grades the reach.
// 25: UTA-0226 gave a zero-area occlusion chart no inside. Same digest as 24:
// the fixture has no zero-area chart.
// 26: UTA-0246 stretched textures not a power of two a side. Same digest as
// 25: the fixture's pictures are all 4x4.
// 27: UTA-0247 read an Int tag declaring under four bytes as four. Same digest
// as 26: the fixture writes every tag's true size.
// 29, format 15: UTA-0263 gave each MATS record a flame byte. A new digest
// under the same revision: the bytes moved, the baker did not.
// 30: UTA-0263 baked flame looks and FLAM. The fixture holds no flame, but
// every bake now writes FLAM, empty where the level has none, so the digest moved.
// 31, format 16: UTA-0105 gave each MATS record a liquid byte and baked liquid
// looks. The fixture holds no liquid, so only the byte moved the digest.
// 32, format 17: UTA-0269 gave each GEOM and MOVR batch a pan rate. The
// fixture pans nothing, so only the rate's zero bytes moved the digest.
// 33: UTA-0161 sends a glowing or unlit surface's own light into the probes.
// The fixture has neither, so the digest is 32's.
// 34, format 18: UTA-0276 gave each ZONE entry its pan speeds and moved the
// pan constant to 35. The fixture pans nothing, so the zone bytes moved it.
// 35, format 19: UTA-0215 gave each ZONE entry its water flag and view tint.
// The fixture has no water, so the zone's zero bytes moved it.
// 36, format 20: UTA-0270 gave each Ice look its MoveIce and bakes its glass.
// The fixture has no Ice, so the format bump alone moved it.
// 37, format 20: UTA-0275 bakes each texture's DetailTexture as <id>:detail.
// The fixture names no detail, so the digest did not move.
// 38, format 20: UTA-0284 takes each occlusion chart's plane from its corners.
// The fixture's stored normals are exact, so the digest did not move.
// 39, format 21: UTA-0286 gives a non-flame FireTexture its fire look. The
// fixture has no FireTexture, so the format bump and the fire byte moved it.
// 39, format 22: UTA-0277 gives each MATS record its tile kind byte, every
// one Fixed until the judgement lands, so the format bump and the byte moved it.
// 40, format 22: UTA-0277 judges each material's tile kind and stores its
// picture hash.
// 41, format 22: UTA-0310 stops drawing a sheet an invisible zone portal
// covers. The fixture has no portal, so the digest did not move.
// 42, format 22: UTA-0314 masks every surface whose texture is bMasked. No
// fixture texture is, so the digest did not move.
// 42, format 23: UTA-0326 adds SMSK. Nothing bakes one yet, so the format
// bump alone moved it.
// 43, format 23: UTA-0326 bakes SMSK for the fixture's lamp.
// 44, format 23: UTA-0326 bakes a two-sided surface from both sides. The
// fixture has none, so the digest did not move.
// 45, format 23: UTA-0292 sends on four times a surface's albedo and takes sky
// light. The fixture's lamp sets no bStatic, so no light bakes into its probes,
// and it has no sky view: the digest did not move.
// 46: UTA-0292 lets an unlit surface seen through the sky view give light;
// the fixture has no sky view, so the digest did not move.
// 46, format 24: UTA-0256 adds LAMP and LPRB's added-lamp cube count. The
// fixture has no recipe, so only the format bump and the empty count moved it.
// 47: UTA-0256 bakes a recipe's lamps. The fixture has no recipe, so the
// digest did not move.
// 48, format 25: UTA-0338 adds SUN and LPRB's sun visibility count, and bakes
// a recipe's sun. The fixture has no recipe, so only the format bump and the
// empty count moved it.
// 49: UTA-0318 dresses a mover surface that wears no texture in its brush
// polygon's. The fixture's mover wears its own, so the digest did not move.
// 50, format 26: UTA-0308 gives LAMP its restores flag and LPRB its switched
// cubes, and bakes a recipe's switched-off lights. The fixture has no recipe,
// so only the format bump and the empty count moved it.
// 50, format 27: UTA-0350 adds PSKY. Nothing bakes one yet, so the format
// bump alone moved it.
// 51: UTA-0350 opens a recipe's painted sky. The fixture has no recipe, so the
// digest did not move.
// 52, format 28: UTA-0349 writes BAKR, naming the baker.
// 53: UTA-0258 makes strips of LE_Cylinder rows only. The fixture has one
// light, so only BAKR's revision moved it.
// 54: UTA-0364 drops the platform maths library and counts overlapping
// portals' area once. Under 53 the fixture hashed as before, so only BAKR's
// revision moved it.
// 55: UTA-0375 places a level's probes inside its Model's box when it has
// no navigation point. Under 54 the fixture hashed as before, so only BAKR's
// revision moved it.
// 56: UTA-0055 gives each GEOM vertex its sway kind, weight and cell (format 29).
// The fixture wears no cloth and no water, so both are zero on every vertex
// and its geometry is otherwise as before (INV-3).
// 57: UTA-0055 moves a fold's corners along one direction. The fixture wears
// no cloth and no water, so only BAKR's revision moved it.
// 58: UTA-0381 shadows a strip leader by the share of its segment a texel
// sees. The fixture has one light and no strip, so only BAKR's revision
// moved it.
// 59: UTA-0322 lets the shadow mask grow to 8192 texels a side before it
// coarsens. The fixture's mask is far smaller, so only BAKR's revision moved
// it.
// 60: UTA-0254 bakes later bounces into the probes, so the fixture's probes
// and BAKR's revision both moved it.
// 61: UTA-0343 reads a chart's inside off its fan. The fixture's polygons are
// convex, where the old test agreed, so BAKR's revision is expected to be all
// that moved it.
// 62, format 30: UTA-0387 adds LPRB's sky visibility count. The fixture has
// no sky, so its list is empty; the count, the format and BAKR's revision
// moved it.
// 63: UTA-0390 zones an unzoned node from the room in front of it. Unchecked
// whether the fixture has one; BAKR's revision moved it either way.
// 64, format 31: UTA-0391 gives PSKY its haze start. The fixture has no
// painted sky, so the format and BAKR's revision moved it.
// 65: UTA-0383 stores PSKY dimmed by the screen's exposure. The fixture has
// no painted sky, so BAKR's revision moved it.
// 66: UTA-0389 puts a sea below a painted sky's horizon. The fixture has no
// painted sky, so BAKR's revision moved it.
// 67, format 32: UTA-0397 gives each probe its reach, which LPRB carries and
// the bounces read.
// 68: UTA-0400 makes the bounces read it; until then they did not.
// 69: UTA-0352 charts the zone portals the level draws. Unchecked whether the
// fixture has one; BAKR's revision moved it either way.
// 70: UTA-0438 pairs PF_SpecialLit charts with special-lit lights only. The
// fixture has neither, so BAKR's revision moved it.
// 71: UTA-0439 turns a mover's reach by UTA-0119 SS 4.5's roll, not its
// reverse. The fixture's mover has no roll, so BAKR's revision moved it.
// 72, format 33: UTA-0439 charts the movers a map can never move. The
// fixture's mover has no InitialState, so it is not still; MOVR's still byte
// and BAKR's revision moved it.
// 74, format 34: UTA-0272 marks glass panes. The fixture has no glass, so
// MATS's pane byte and BAKR's revision moved it.
// 75, format 35: UTA-0293 plants grass. The fixture has no ground-cover
// name, so it writes no VEGE; the header's format and BAKR's revision moved it.
// 76: UTA-0293 plants grass by density against the picture's mean. The fixture
// still has no grass name; BAKR's revision moved it.
// 77, format 36: UTA-0341 bakes props. The fixture places no decoration, so
// it writes no PROP; the header's format and BAKR's revision moved it.
// 78: UTA-0450 bakes props of the older Mesh class. The fixture places no
// decoration; BAKR's revision moved it.
// 79, format 37: UTA-0478 bakes each map's sounds. The fixture names none,
// so it writes an empty SNDS; that, the header's format and BAKR's revision
// moved it.
// 80, format 38: UTA-0493 gives each ZONE entry its pain flag and damage. The
// fixture's zones hurt nobody, so they write zeros; those bytes, the header's
// format and BAKR's revision moved it.
// 81: UTA-0510 makes each corona light's Skin a material. The fixture has no
// corona light, so BAKR's revision alone moved it.
// 82: UTA-0512 stores each texture level with its own codec, LZ4 where that
// saves 5%, and bumped the format to 39, so the digest moved.
// 83: UTA-0053 added GRAD and bumped the format to 40, so the digest moved.
// 84: UTA-0181 bakes replacement pictures. The fixture has none, so only
// BAKR, which names the revision, moved the digest.
// 85: UTA-0527 records each class's functions in PLAC and bumped the format
// to 41, so the digest moved.
// 86: UTA-0542 leaves a mover's surfaces unswayed, counts every face in a
// prop's normals and reads a non-finite actor vector part as 0; the digest
// moved.
// 87: UTA-0543 keeps a mover's own location in its reach whatever key 0
// holds, and asks tile questions of drawn surfaces alone. The fixture has
// neither case, so only BAKR, which names the revision, moved the digest.
// 89: UTA-0661 judges a liquid or fire whose look was not made as any texture.
// The fixture has neither, so only BAKR moved the digest.
// 90: UTA-0662 finds a prop's mesh only by a whole outer chain; only BAKR moved.
// 91: UTA-0663 takes no invisible surface as a cover; only BAKR moved.
// 92: UTA-0664 reads the last of repeated object properties; only BAKR moved.
// 93: UTA-0667 reads a LodMesh with remap anchors. The fixture's meshes have
// none and read as before, so only BAKR moved.
// 94: UTA-0644 asks tile questions of a recipe's covers; the fixture has no
// recipe, so only BAKR moved.
// 95: UTA-0684 gave each ZONE entry its gravity, current, frictions and top
// falling speed, format 42, so ZONE and BAKR moved.
// 96: UTA-0296 bakes each lamp as a ball and the sun as a disc, so a shadow's
// edge in the mask softens with distance. Then UTA-0313's MIST bumped the
// format to 43 under the same revision, before either was on main; the
// fixture has no mist, so only the header moved.
// 97: UTA-0688 gave COLL a recipe's built solids and bumped the format to 44.
// The fixture has no recipe: the header, COLL's empty count and BAKR moved.
// 98: UTA-0720 marks steel and polished stone in the curated library, and
// UTA-0719 fixes six small readings. The fixture has none of either, so only
// BAKR, which names the revision and the library's digest, moved.
// 99: UTA-0685 lets a dark pool that hurts glow. The fixture has no such
// pool, so only BAKR moved.
// 100: UTA-0157 gives painted lamps housings. The fixture has none, so only
// BAKR moved.
constexpr std::uint32_t RECORDED_UNDER = 100;
constexpr std::string_view GOLDEN =
    "6fe12aa5267623542fa720bd38ceff266812c1342b15a0fa3e531bc330e95e48";

} // namespace

TEST_CASE("the golden bake hashes to the value recorded for BAKER_REVISION",
          "[ubake][golden]") {
    const Fixture fixture = standardFixture();
    MemoryPackages packages = memoryPackagesFor(fixture);
    const std::vector<std::uint8_t> bytes = fixture.map.build();
    const auto map = uta::upkg::Package::open(uta::test::asBytes(bytes));
    REQUIRE(map.has_value());

    uta::JobSystem jobs(2);
    const auto result = uta::ubake::detail::bake(*map, MAP_NAME, packages.resolver(), jobs,
                                                 &uta::umat::curated,
                                                 uta::umat::TEXTURE_BUDGET_BYTES);
    REQUIRE(result.has_value());
    // A golden bake that made no material would pin nothing umat does.
    REQUIRE(result->bundle.materials.has_value());
    REQUIRE(result->bundle.materials->size() == STANDARD_MATERIALS.size());
    // Nor would one that placed no actor, lit none, or shaped no mover pin
    // UTA-0110's sections or UTA-0119's.
    REQUIRE(result->bundle.placements.has_value());
    REQUIRE(result->bundle.placements->actors.size() == 2);
    REQUIRE(result->bundle.lights.has_value());
    REQUIRE(result->bundle.lights->size() == 1);
    REQUIRE(result->bundle.movers.has_value());
    REQUIRE(result->bundle.movers->size() == 1);
    // Nor one that baked no collision UTA-0111's: the level's tree has the
    // fixture Model's five nodes, its floor and a square for each of its four
    // surfaces, and the mover's tree its brush's one.
    REQUIRE(result->bundle.collision.has_value());
    CHECK(result->bundle.collision->level.nodes.size() == 5);
    REQUIRE(result->bundle.collision->movers.size() == 1);
    CHECK(result->bundle.collision->movers[0].tree.nodes.size() == 1);
    // And UTA-0112's LPRB. How many probes it places is the fixture's to
    // decide; the digest below pins their values.
    REQUIRE(result->bundle.lightProbes.has_value());
    INFO("the golden bake's probe count: " << result->bundle.lightProbes->probes.size());
    // And UTA-0326's SMSK, for the fixture's one lamp.
    REQUIRE(result->bundle.shadowMask.has_value());
    // And UTA-0349's BAKR, naming this baker.
    CHECK(result->bundle.baker == uta::ubake::bakerVersion());
    // UTA-0055 INV-3: nothing the fixture wears sways, so nothing is sliced.
    REQUIRE(result->bundle.geometry.has_value());
    for (const auto& vertex : result->bundle.geometry->vertices) {
        CHECK(vertex.sway == uta::ubundle::SwayKind::None);
        CHECK(vertex.swayWeight == 0);
    }

    const auto written = uta::ubundle::write(result->bundle);
    REQUIRE(written.has_value());
    const std::string digest = uta::ubake::detail::hex(uta::sha256(*written));
    INFO("the golden bake's digest: " << digest);
    CHECK(uta::ubake::BAKER_REVISION == RECORDED_UNDER);
    CHECK(digest == GOLDEN);
}
