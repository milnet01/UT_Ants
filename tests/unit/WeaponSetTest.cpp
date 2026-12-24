// Locks docs/specs/UTA-0019-weapon-set.md INV-1 (a set file is strict),
// INV-2 (write reads back) and INV-3 (the shipped stock set parses and names
// each stock class once), and docs/specs/UTA-0467-weapon-sounds.md INV-1 (the
// sound keys read back, and a path the bank could never hold is refused).

#include "ugame/WeaponSet.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <format>
#include <string>
#include <vector>

namespace {

/// A small set using every archetype, strike, charge and optional key.
constexpr std::string_view SMALL = R"(ut-ants weapons 2
[set]
name = "Small # set"
self-damage = 0.5
head-height = 0.62
damage-scale = 1.5

[weapon gun]
class = Botpack.ShockRifle
slot = 4
ammo-max = 50
ammo-start = 20
put-down = 0.2
bring-up = 0.3
post-select = 0.1
select-sound = unrealshare.asmd.tazerselect

[fire gun primary]
archetype = instant-hit
refire = 0.7
wind-up = 0.25
ammo = 1
spread = 100
spread-grow = 260
spread-max = 1756
offset = 4.4 6.7 -9.6
damage = 40
momentum = 60000
range = 10000
pellets = 3
head-damage = 100
head-momentum = 35000
damage-random = 5
push-chance = 0.2
push-scale = 5
sound = unrealshare.asmd.tazerfire

[fire gun alt]
archetype = projectile
refire = 0.6
ammo = 2
charge-time = 4
charge-min = 0.25
charge-max = 1
charge-step = 0.5
charge-step-last = 0.4
charge-scales = count
rule = rocket-fan
projectile = ball
count = 4
spiral-radius = 4
spiral-turn = 18775

[weapon hammer]
class = botpack.impacthammer
slot = 1
ammo-max = 0
ammo-start = 0
put-down = 0
bring-up = 0

[fire hammer primary]
archetype = melee
refire = 0.75
ammo = 0
charge-time = 1.5
charge-min = 0.2
charge-max = 1
charge-scales = damage
damage = 60
momentum = 66000
range = 60
self-momentum = 66000
momentum-side = -10000
range-from = body

[fire hammer alt]
archetype = beam
refire = 0.1
refire-lead = 0.05
ammo = 10
press-ammo = 2
repress = 0.8
spin-up = 0.5
spin-refire = 0.2
damage = 72
momentum = 8500
range = 1100
hit-every = 0.22
ammo-every = 0.24
extend = 6259
first-hit = 0.1
loop-sound = botpack.pulsegun.pulsebolt
end-sound = botpack.pulsegun.pulsedown

[projectile ball]
speed = 1000
radius = 12
lifetime = 10
acceleration = 50
max-speed = 1600
damage = 55
momentum = 70000
splash-radius = 70
splash-from = moved
body-hit = direct
splash-up-max = 0.45
splash-radius-max = 140
blast = shock
strike = explode
combo = boom
sound = unrealshare.general.expl04

[projectile shell]
speed = 1200
radius = 0
gravity = 1
gravity-after = 0.25
lifetime = 6
damage = 70
momentum = 75000
strike = split
split-into = chunk
split-count = 5
split-spread = 6000

[projectile chunk]
speed = 2500
speed-random = 100
turn-random = 1000
radius = 0
lifetime = 2.9
lifetime-random = 0.5
damage = 16
momentum = 10000
strike = bounce
bounces = 2
bounce-keep = 0.6
bounce-off = 0.3
bounce-off-random = 0.2
bounce-gravity = 0.5

[projectile gel]
speed = 840
radius = 2
gravity = 1
lifetime = 12
lift = 120
inherit = 0.4
expire = explode
expire-up = 16
damage = 20
momentum = 20000
strike = stick
fuse = 3

[combo boom]
damage = 165
momentum = 120000
splash-radius = 250
sound = botpack.boom
)";

/// `SMALL` with `from` replaced by `to`, once; `from` must be in it.
std::string edited(std::string_view from, std::string_view to) {
    std::string text(SMALL);
    const std::size_t at = text.find(from);
    REQUIRE(at != std::string::npos);
    text.replace(at, from.size(), to);
    return text;
}

/// The line `needle` starts on in `text`, counting from 1.
std::size_t lineOf(std::string_view text, std::string_view needle) {
    const std::size_t at = text.find(needle);
    REQUIRE(at != std::string_view::npos);
    return static_cast<std::size_t>(std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(at), '\n')) + 1;
}

} // namespace

TEST_CASE("INV-2: the small set parses and reads back from write", "[ugame][weapons]") {
    const auto set = uta::ugame::parse(SMALL);
    REQUIRE(set.has_value());
    CHECK(set->name == "Small # set");
    REQUIRE(set->weapons.size() == 2);
    CHECK(set->weapons[0].className == "botpack.shockrifle");
    CHECK(set->weapons[0].primary.pellets == 3);
    CHECK(set->damageScale == 1.5);
    CHECK(set->weapons[0].primary.offset == std::array<double, 3>{4.4, 6.7, -9.6});
    CHECK(set->weapons[0].primary.headDamage == 100);
    CHECK(set->weapons[0].primary.headMomentum == 35000);
    CHECK(set->weapons[0].primary.damageRandom == 5);
    CHECK(set->weapons[0].primary.spreadGrow == 260);
    CHECK(set->weapons[0].primary.spreadMax == 1756);
    CHECK(set->weapons[0].primary.pushChance == 0.2);
    CHECK(set->weapons[1].alt->hitEvery == 0.22);
    CHECK(set->weapons[1].primary.momentumSide == -10000);
    CHECK(set->weapons[1].primary.rangeFromBody);
    CHECK_FALSE(set->weapons[0].primary.rangeFromBody);
    CHECK(set->weapons[1].alt->refireLead == 0.05);
    CHECK(set->weapons[0].primary.windUp == 0.25);
    CHECK(set->weapons[1].alt->pressAmmo == 2);
    CHECK(set->weapons[1].alt->repress == 0.8);
    CHECK(set->weapons[1].alt->spinUp == 0.5);
    CHECK(set->weapons[1].alt->spinRefire == 0.2);
    CHECK(set->projectile("ball")->acceleration == 50);
    CHECK(set->projectile("chunk")->turnRandom == 1000);
    CHECK(set->projectile("chunk")->bounceOff == 0.3);
    CHECK(set->projectile("chunk")->bounceOffRandom == 0.2);
    CHECK(set->projectile("chunk")->bounceGravity == 0.5);
    CHECK(set->projectile("gel")->lift == 120);
    REQUIRE(set->weapons[0].alt);
    REQUIRE(set->weapons[0].alt->charge);
    CHECK(set->weapons[0].alt->charge->scales == uta::ugame::ChargeScales::Count);
    CHECK(set->weapons[0].alt->charge->step == 0.5);
    CHECK(set->weapons[0].alt->charge->stepLast == 0.4);
    CHECK(set->weapons[0].alt->spiralRadius == 4);
    CHECK(set->weapons[0].alt->spiralTurn == 18775);
    CHECK(set->weapons[0].primary.spiralRadius == 0);
    CHECK(set->weapons[0].alt->rule == uta::ugame::FireRule::RocketFan);
    CHECK(set->weapons[0].primary.rule == uta::ugame::FireRule::None);
    CHECK(set->weapons[1].alt->archetype == uta::ugame::Archetype::Beam);
    CHECK(set->projectile("gel")->expireExplodes);
    CHECK_FALSE(set->projectile("chunk")->expireExplodes);
    CHECK(set->projectile("gel")->expireUp == 16);
    CHECK(set->projectile("chunk")->expireUp == 0);
    CHECK(set->projectile("shell")->splitInto == "chunk");
    CHECK(set->projectile("shell")->gravityAfter == 0.25);
    CHECK(set->combo("boom")->splashRadius == 250);
    CHECK(set->projectile("ball")->splashFromMoved);
    CHECK(set->projectile("ball")->bodyDirect);
    CHECK(set->projectile("ball")->splashUpMax == 0.45);
    CHECK_FALSE(set->projectile("gel")->splashFromMoved);
    CHECK_FALSE(set->projectile("gel")->bodyDirect);
    CHECK(set->projectile("gel")->splashUpMax == 1);
    CHECK(set->projectile("ball")->splashRadiusMax == 140);
    CHECK(set->projectile("gel")->splashRadiusMax == 0);
    CHECK(set->projectile("ball")->look == uta::ugame::BlastLook::Shock); // UTA-0470
    CHECK(set->projectile("gel")->look == uta::ugame::BlastLook::Fire);

    const std::string written = uta::ugame::write(*set);
    const auto again = uta::ugame::parse(written);
    REQUIRE(again.has_value());
    CHECK(*again == *set);
    CHECK(uta::ugame::write(*again) == written);
}

TEST_CASE("UTA-0563 INV-2: repress and spin-up read back without a wind-up", "[ugame][weapons]") {
    // Each is read whether or not the mode winds up; one alone, then the other.
    for (const std::string& text : {std::string(SMALL), edited("spin-up = 0.5\nspin-refire = 0.2\n", "")}) {
        const auto set = uta::ugame::parse(text);
        REQUIRE(set.has_value());
        REQUIRE(set->weapons[1].alt->windUp == 0);
        CHECK(set->weapons[1].alt->repress == 0.8);
        const auto again = uta::ugame::parse(uta::ugame::write(*set));
        REQUIRE(again.has_value());
        CHECK(*again == *set);
    }
}

TEST_CASE("UTA-0563: a double-spread-max left out is never below double-spread", "[ugame][weapons]") {
    // spread-max 1756 is below this double-spread; a default cutting the base cone would be 1756.
    const auto set = uta::ugame::parse(edited("spread-max = 1756", "spread-max = 1756\ndouble-spread = 2000"));
    REQUIRE(set.has_value());
    CHECK(set->weapons[0].primary.doubleSpread == 2000);
    CHECK(set->weapons[0].primary.doubleSpreadMax == 2000);
    CHECK(uta::ugame::parse(SMALL)->weapons[0].primary.doubleSpreadMax == 1756); // the default otherwise
}

TEST_CASE("INV-2: a decimal is written so it reads back exactly", "[ugame][weapons]") {
    auto set = uta::ugame::parse(SMALL).value();
    set.weapons[0].primary.refire = 1.0 / 3.0;
    set.projectiles[0].speed = 1234.5678901234567;
    const auto again = uta::ugame::parse(uta::ugame::write(set));
    REQUIRE(again.has_value());
    CHECK(*again == set);
}

TEST_CASE("INV-1: each refusal names its line", "[ugame][weapons]") {
    struct Refusal {
        std::string_view what;
        std::string text;
        std::string_view at; ///< the text the refused line starts with
        std::string_view says;
    };
    const std::vector<Refusal> refusals{
        {"an unknown section", edited("[combo boom]", "[bomb boom]"), "[bomb boom]", "there is no [bomb boom] section"},
        {"an unknown key", edited("pellets = 3", "pelets = 3"), "pelets", "has no key 'pelets'"},
        {"a repeated key", edited("pellets = 3", "pellets = 3\npellets = 4"), "pellets = 4", "given twice"},
        {"a repeated section", edited("[combo boom]", "[projectile gel]"), "[projectile gel]\ndamage = 165",
         "is given twice"},
        {"a repeated fire mode", edited("[weapon hammer]", "[fire gun alt]\n[weapon hammer]"),
         "[fire gun alt]\n[weapon hammer]", "is given twice"},
        {"a missing required key", edited("refire = 0.7\n", ""), "[fire gun primary]", "has no `refire`"},
        {"a missing [set] key", edited("head-height = 0.62\n", ""), "[set]", "has no `head-height`"},
        {"an out-of-range decimal", edited("bounce-keep = 0.6", "bounce-keep = 1.5"), "bounce-keep",
         "is not a number from 0 to 1"},
        {"an out-of-range number", edited("slot = 4", "slot = 10"), "slot = 10", "from 0 to 9"},
        {"a count of zero", edited("count = 4", "count = 0"), "count = 0", "count is from 1 to 64"},
        {"start ammo above the most", edited("ammo-start = 20", "ammo-start = 51"), "ammo-start",
         "from 0 to 50"},
        {"another archetype's key", edited("pellets = 3", "projectile = ball"), "projectile = ball\nhead-damage",
         "an instant-hit fire has no key 'projectile'"},
        {"another strike's key", edited("fuse = 3", "fuse = 3\nbounces = 2"), "bounces = 2\n\n[combo",
         "a projectile that strikes to stick has no key 'bounces'"},
        {"a charge on a beam", edited("ammo = 10", "ammo = 10\ncharge-time = 1"), "charge-time = 1\n",
         "a beam fire has no key 'charge-time'"},
        // UTA-0703: the tick has no rule for a beam that winds up.
        {"a wind-up on a beam", edited("refire-lead = 0.05", "refire-lead = 0.05\nwind-up = 0.25"), "archetype = beam",
         "wind-up is for a shot or a melee"},
        {"a part of a charge", edited("charge-min = 0.2\n", ""), "[fire hammer primary]", "has no `charge-min`"},
        {"a count charge on a melee", edited("charge-scales = damage", "charge-scales = count"),
         "charge-scales = count\ndamage", "only a projectile fire charges its count"},
        {"an unknown archetype", edited("archetype = melee", "archetype = laser"), "archetype = laser",
         "'laser' is not one of: instant-hit, projectile, beam, melee"},
        {"a missing projectile", edited("projectile = ball", "projectile = bal"), "[fire gun alt]",
         "there is no [projectile bal]"},
        {"a missing split kind", edited("split-into = chunk", "split-into = chunks"), "[projectile shell]",
         "there is no [projectile chunks]"},
        // UTA-0563: a split chain that comes back round splits without end in one tick.
        {"a kind that splits into itself", edited("split-into = chunk", "split-into = shell"), "[projectile shell]",
         "splits into a chain that comes back round"},
        {"two kinds that split into each other",
         edited("strike = bounce\nbounces = 2\nbounce-keep = 0.6\nbounce-off = 0.3\nbounce-off-random = 0.2\n"
                "bounce-gravity = 0.5",
                "strike = split\nsplit-into = shell\nsplit-count = 2"),
         "[projectile shell]", "splits into a chain that comes back round"},
        // UTA-0718: every piece may be made in one tick.
        {"a chain of splits past the most pieces",
         edited("strike = bounce\nbounces = 2\nbounce-keep = 0.6\nbounce-off = 0.3\nbounce-off-random = 0.2\n"
                "bounce-gravity = 0.5",
                "strike = split\nsplit-into = piece\nsplit-count = 64")
             + "\n[projectile piece]\nspeed = 1\nradius = 0\nlifetime = 1\ndamage = 1\nmomentum = 1\nstrike = split\n"
               "split-into = gel\nsplit-count = 64\nsplit-spread = 1\n",
         "[projectile shell]", "splits into more than 4096 pieces"},
        {"a missing combo", edited("combo = boom", "combo = bom"), "[projectile ball]", "there is no [combo bom]"},
        {"a shot-down kind with a combo", edited("combo = boom", "combo = boom\nshot-down = 5\nshot-down-radius = 10"),
         "[projectile ball]", "both shot-down-radius and a combo"},
        {"a fire before its weapon", edited("[fire gun primary]", "[fire gnu primary]"), "[fire gnu primary]",
         "there is no [weapon gnu] above this line"},
        {"a bad name", edited("[weapon hammer]", "[weapon Hammer]"), "[weapon Hammer]", "is not a [weapon] name"},
        {"a bad class", edited("class = Botpack.ShockRifle", "class = ShockRifle"), "class = ShockRifle",
         "is not a class"},
        {"an offset of two numbers", edited("offset = 4.4 6.7 -9.6", "offset = 4.4 6.7"), "offset",
         "offset is three numbers"},
        {"a head damage with no head momentum", edited("head-momentum = 35000\n", ""), "[fire gun primary]",
         "has no `head-momentum`"},
        {"a speed draw past the speed", edited("speed-random = 100", "speed-random = 2501"), "[projectile chunk]",
         "speed-random is more than speed"},
        {"a bounce draw below nothing", edited("bounce-off-random = 0.2", "bounce-off-random = 0.4"),
         "[projectile chunk]", "bounce-off-random is more than bounce-off"},
        {"a spin-up with no spin-refire", edited("spin-refire = 0.2\n", ""), "[fire hammer alt]", "has no `spin-refire`"},
        {"a spread-grow with no spread-max", edited("spread-max = 1756\n", ""), "[fire gun primary]",
         "has no `spread-max`"},
        {"a spread-max with no spread-grow", edited("spread-grow = 260\n", ""), "spread-max = 1756",
         "has no key 'spread-max'"},
        {"a spread-max under the spread", edited("spread-max = 1756", "spread-max = 99"), "spread-max",
         "spread-max is from 100 to"},
        {"a spin-refire with no spin-up", edited("spin-up = 0.5\n", ""), "spin-refire = 0.2", "has no key 'spin-refire'"},
        {"a lifetime draw to zero", edited("lifetime-random = 0.5", "lifetime-random = 2.9"), "[projectile chunk]",
         "lifetime-random is not less than lifetime"},
        {"an unknown rule", edited("rule = rocket-fan", "rule = spiral"), "rule = spiral",
         "'spiral' is not one of: none, rocket-fan, grenade-cluster"},
        {"another archetype's rule", edited("pellets = 3", "pellets = 3\nrule = rocket-fan"),
         "rule = rocket-fan\nhead", "'rocket-fan' is not a rule of an instant-hit fire"},
        {"a rule of none", edited("rule = rocket-fan", "rule = none"), "rule = none",
         "'none' is not a rule of a projectile fire"},
        {"a refire-lead that leaves no interval", edited("refire-lead = 0.05", "refire-lead = -0.1"), "refire-lead",
         "refire-lead takes all of refire"},
        {"an unknown splash centre", edited("splash-from = moved", "splash-from = middle"), "splash-from",
         "'middle' is not one of: contact, moved"},
        {"an unknown body hit", edited("body-hit = direct", "body-hit = glancing"), "body-hit",
         "'glancing' is not one of: splash, direct"},
        {"an unknown blast", edited("blast = shock", "blast = confetti"), "blast",
         "'confetti' is not one of: fire, shock, slime"},
        {"an upward cap past 1", edited("splash-up-max = 0.45", "splash-up-max = 1.5"), "splash-up-max",
         "is not a number from 0 to 1"},
        {"a second [set]", edited("[weapon gun]", "[set]\n[weapon gun]"), "[set]\n[weapon gun]", "a second [set]"},
        // UTA-0468
        {"a lock key with no lock", edited("count = 4", "count = 4\nlock-every = 1"), "lock-every",
         "has no key 'lock-every'"},
        {"a lock with no lock-aim", edited("count = 4", "count = 4\nlock-projectile = ball\nlock-every = 1\nlock-range = 9"),
         "[fire gun alt]", "has no `lock-aim`"},
        {"a missing lock projectile",
         edited("count = 4", "count = 4\nlock-projectile = bal\nlock-every = 1\nlock-aim = 0.9\nlock-range = 9"),
         "[fire gun alt]", "there is no [projectile bal]"},
        {"a lock on an instant hit", edited("pellets = 3", "pellets = 3\nlock-projectile = ball"), "lock-projectile",
         "an instant-hit fire has no key 'lock-projectile'"},
        {"a seek with no acceleration", edited("max-speed = 1600", "max-speed = 1600\nseek-every = 0.1"),
         "[projectile ball]", "has no `seek-acceleration`"},
        {"a deflection with no cone", edited("range-from = body", "range-from = body\ndeflect-radius = 550\ndeflect-push = 750"),
         "[fire hammer primary]", "has no `deflect-cone`"},
        {"a deflect key with no radius", edited("range-from = body", "range-from = body\ndeflect-push = 750"),
         "deflect-push", "has no key 'deflect-push'"},
        {"a deflection on a beam", edited("first-hit = 0.1", "first-hit = 0.1\ndeflect-radius = 550"), "deflect-radius",
         "a beam fire has no key 'deflect-radius'"},
        {"a doubled weapon that charges", edited("bring-up = 0\n", "bring-up = 0\ndouble-delay = 0.2\n"),
         "[weapon hammer]", "doubles, but a fire of it charges or is a beam"},
        {"a double spread-max under its spread", edited("spread-max = 1756", "spread-max = 1756\ndouble-spread = 500\ndouble-spread-max = 400"),
         "double-spread-max", "double-spread-max is from 500 to"},
    };
    for (const Refusal& refusal : refusals) {
        CAPTURE(refusal.what);
        const auto set = uta::ugame::parse(refusal.text);
        REQUIRE_FALSE(set.has_value());
        CHECK(set.error().code() == uta::ErrorCode::MalformedData);
        const std::string message(set.error().message());
        CAPTURE(message);
        CHECK(message.starts_with(std::format("weapon set line {}: ", lineOf(refusal.text, refusal.at))));
        CHECK(message.find(refusal.says) != std::string::npos);
    }
}

TEST_CASE("UTA-0468: the stock lock - seek - deflection and double keys parse and read back", "[ugame][weapons]") {
    const auto set = uta::ugame::load(uta::ugame::shippedDirectory() / "stock.weapons");
    REQUIRE(set.has_value());
    const auto weapon = [&set](std::string_view name) -> const uta::ugame::Weapon& {
        const auto at = std::ranges::find(set->weapons, name, &uta::ugame::Weapon::name);
        REQUIRE(at != set->weapons.end());
        return *at;
    };
    const auto& rockets = weapon("rocket-launcher").primary;
    CHECK(rockets.lockProjectile == "seeking-rocket");
    CHECK(rockets.lockEvery == 1.25);
    CHECK(rockets.lockAim == 0.93);
    CHECK(rockets.lockRange == 2000);
    CHECK(weapon("rocket-launcher").alt->lockProjectile.empty());
    REQUIRE(set->projectile("seeking-rocket") != nullptr);
    CHECK(set->projectile("seeking-rocket")->seekEvery == 0.1);
    CHECK(set->projectile("seeking-rocket")->seekAcceleration == 25);
    CHECK(set->projectile("rocket")->seekEvery == 0);
    CHECK(weapon("impact-hammer").alt->deflectRadius == 550);
    CHECK(weapon("impact-hammer").alt->deflectCone == 0.9);
    CHECK(weapon("impact-hammer").alt->deflectPush == 750);
    CHECK(weapon("impact-hammer").primary.deflectRadius == 0);
    CHECK(weapon("enforcer").doubleDelay == 0.2);
    CHECK(weapon("enforcer").primary.doubleSpread == 390);
    CHECK(weapon("enforcer").primary.doubleSpreadGrow == 0);
    CHECK(weapon("enforcer").alt->doubleSpread == 624);
    CHECK(weapon("enforcer").alt->doubleSpreadGrow == 780);
    CHECK(weapon("enforcer").alt->doubleSpreadMax == 1553);
    // A mode with no double keys gives its second gun its own spread.
    CHECK(weapon("minigun").primary.doubleSpread == weapon("minigun").primary.spread);
    CHECK(weapon("minigun").doubleDelay == 0);
    // UTA-0502: each weapon's select rate, as recorded.
    CHECK(weapon("shock-rifle").selectRate == 2);
    CHECK(weapon("enforcer").selectRate == 1.2857);

    const std::string written = uta::ugame::write(*set);
    const auto again = uta::ugame::parse(written);
    REQUIRE(again.has_value());
    CHECK(*again == *set);
}

TEST_CASE("INV-1: a weapon with no primary fire is refused at its heading", "[ugame][weapons]") {
    std::string onlyAlt(SMALL);
    const std::size_t from = onlyAlt.find("[fire hammer primary]");
    const std::size_t to = onlyAlt.find("[fire hammer alt]");
    onlyAlt.erase(from, to - from);
    const auto set = uta::ugame::parse(onlyAlt);
    REQUIRE_FALSE(set.has_value());
    const std::string message(set.error().message());
    CHECK(message.starts_with(std::format("weapon set line {}: ", lineOf(onlyAlt, "[weapon hammer]"))));
    CHECK(message.find("has no [fire hammer primary]") != std::string::npos);
}

TEST_CASE("INV-1: a newer set is unsupported - and no [set] is refused", "[ugame][weapons]") {
    const auto newer = uta::ugame::parse(edited("ut-ants weapons 2", "ut-ants weapons 3"));
    REQUIRE_FALSE(newer.has_value());
    CHECK(newer.error().code() == uta::ErrorCode::UnsupportedVersion);
    const auto noSet = uta::ugame::parse("ut-ants weapons 2\n");
    REQUIRE_FALSE(noSet.has_value());
    CHECK(noSet.error().message() == "weapon set line 1: the weapon set has no [set] section");
}

TEST_CASE("INV-3: the stock set parses and maps each stock class to one weapon", "[ugame][weapons]") {
    const auto set = uta::ugame::load(uta::ugame::shippedDirectory() / "stock.weapons");
    REQUIRE(set.has_value());
    for (const std::string_view stockClass :
         {"botpack.impacthammer", "botpack.chainsaw", "botpack.enforcer", "botpack.ut_biorifle", "botpack.shockrifle",
          "botpack.pulsegun", "botpack.ripper", "botpack.minigun2", "botpack.ut_flakcannon", "botpack.ut_eightball",
          "botpack.sniperrifle"}) {
        CAPTURE(stockClass);
        CHECK(std::ranges::count(set->weapons, stockClass, &uta::ugame::Weapon::className) == 1);
    }
    CHECK(std::ranges::count(set->weapons, "botpack.translocator", &uta::ugame::Weapon::className) == 1);
    CHECK(std::ranges::count(set->weapons, "botpack.warheadlauncher", &uta::ugame::Weapon::className) == 1);
    // SS 3 item 2's eleven, the Translocator (SS 4.10) and the Redeemer (SS 4.11)
    CHECK(set->weapons.size() == 13);
    // INV-2 holds for it too.
    const auto again = uta::ugame::parse(uta::ugame::write(*set));
    REQUIRE(again.has_value());
    CHECK(*again == *set);
}

TEST_CASE("UTA-0467 INV-1: the sound keys parse - read back and are listed", "[ugame][weapons][sounds]") {
    const auto set = uta::ugame::parse(SMALL);
    REQUIRE(set.has_value());
    CHECK(set->weapons[0].selectSound == "unrealshare.asmd.tazerselect");
    CHECK(set->weapons[0].primary.sound == "unrealshare.asmd.tazerfire");
    CHECK(set->weapons[0].primary.loopSound.empty());
    REQUIRE(set->weapons[1].alt.has_value());
    CHECK(set->weapons[1].alt->loopSound == "botpack.pulsegun.pulsebolt");
    CHECK(set->weapons[1].alt->endSound == "botpack.pulsegun.pulsedown");
    CHECK(set->weapons[1].selectSound.empty());
    REQUIRE(set->projectile("ball") != nullptr);
    CHECK(set->projectile("ball")->sound == "unrealshare.general.expl04");
    REQUIRE(set->combo("boom") != nullptr);
    CHECK(set->combo("boom")->sound == "botpack.boom");

    // write keeps every one of them: the round trip isolates write.
    const auto again = uta::ugame::parse(uta::ugame::write(*set));
    REQUIRE(again.has_value());
    CHECK(*again == *set);

    CHECK(uta::ugame::soundPaths(*set) ==
          std::vector<std::string>{"botpack.boom", "botpack.pulsegun.pulsebolt", "botpack.pulsegun.pulsedown",
                                   "unrealshare.asmd.tazerfire", "unrealshare.asmd.tazerselect",
                                   "unrealshare.general.expl04"});
}

TEST_CASE("UTA-0467 INV-1: soundPaths lists a path two keys share once", "[ugame][weapons][sounds]") {
    const auto set = uta::ugame::parse(edited("sound = botpack.boom", "sound = unrealshare.asmd.tazerfire"));
    REQUIRE(set.has_value());
    const std::vector<std::string> paths = uta::ugame::soundPaths(*set);
    CHECK(std::ranges::count(paths, "unrealshare.asmd.tazerfire") == 1);
    CHECK(paths.size() == 5);
}

TEST_CASE("UTA-0467 INV-1: a sound path the bank could never hold is refused", "[ugame][weapons][sounds]") {
    struct Refusal {
        std::string_view what;
        std::string text;
        std::string_view at;
        std::string_view says;
    };
    // Each is SMALL with one fault: mend it and the file parses (the case above).
    const std::vector<Refusal> refusals{
        {"an upper-case letter", edited("sound = unrealshare.asmd.tazerfire", "sound = UnrealShare.asmd.tazerfire"),
         "sound = UnrealShare", "is not a sound"},
        {"four parts", edited("sound = unrealshare.asmd.tazerfire", "sound = unrealshare.asmd.tazer.fire"),
         "sound = unrealshare.asmd.tazer.fire", "is not a sound"},
        {"one part", edited("select-sound = unrealshare.asmd.tazerselect", "select-sound = tazerselect"),
         "select-sound", "is not a sound"},
        {"an empty part", edited("sound = botpack.boom", "sound = botpack..boom"), "sound = botpack..boom",
         "is not a sound"},
        {"a space inside", edited("sound = unrealshare.general.expl04", "sound = unrealshare.general.expl 04"),
         "sound = unrealshare.general.expl 04", "is not a sound"},
        {"an end with no loop", edited("loop-sound = botpack.pulsegun.pulsebolt\n", ""), "end-sound",
         "end-sound needs a loop-sound"},
    };
    for (const Refusal& refusal : refusals) {
        CAPTURE(refusal.what);
        const auto set = uta::ugame::parse(refusal.text);
        REQUIRE_FALSE(set.has_value());
        CHECK(set.error().code() == uta::ErrorCode::MalformedData);
        CHECK(set.error().message().contains(refusal.says));
        CHECK(set.error().message().contains(std::format("line {}", lineOf(refusal.text, refusal.at))));
    }
}

TEST_CASE("UTA-0467 INV-11: every stock fire mode and weapon names a sound", "[ugame][weapons][sounds]") {
    const auto set = uta::ugame::load(uta::ugame::shippedDirectory() / "stock.weapons");
    REQUIRE(set.has_value());
    for (const uta::ugame::Weapon& weapon : set->weapons) {
        CAPTURE(weapon.name);
        // The Translocator's original has none: Weapon.SelectSound's default.
        if (weapon.className != "botpack.translocator") CHECK_FALSE(weapon.selectSound.empty());
        CHECK((!weapon.primary.sound.empty() || !weapon.primary.loopSound.empty()));
        if (weapon.alt) CHECK((!weapon.alt->sound.empty() || !weapon.alt->loopSound.empty()));
    }
}

namespace {

/// UTA-0466: a set holding just a Translocator.
constexpr std::string_view TRANSLOCATOR = R"(ut-ants weapons 2
[set]
name = "Hop"
self-damage = 0.5
head-height = 0.62

[weapon translocator]
class = botpack.translocator
slot = 1
ammo-max = 0
ammo-start = 0
put-down = 0.24
bring-up = 0.35
both-back = yes

[fire translocator primary]
archetype = throw
offset = 5 -4.2 -7
refire = 0.1
ammo = 0
projectile = disc
lift-share = 0.35
rethrow = 0.5
throw-wait = 0.1
recall-after = 0.8

[fire translocator alt]
archetype = teleport
refire = 0.1
ammo = 0
land-up = 40

[projectile disc]
speed = 830
radius = 10
half-height = 3
gravity = 0.5
damage = 0
momentum = 0
strike = settle
bounce-keep = 0.3
bounce-off = 0.3
mass = 50
disrupt = 65
)";

std::string hop(std::string_view from, std::string_view to) {
    std::string text(TRANSLOCATOR);
    const std::size_t at = text.find(from);
    REQUIRE(at != std::string::npos);
    return text.replace(at, from.size(), to);
}

} // namespace

TEST_CASE("UTA-0466: a Translocator's keys parse and read back; its refusals name their lines", "[ugame][weapons]") {
    const auto set = uta::ugame::parse(TRANSLOCATOR);
    REQUIRE(set.has_value());
    const uta::ugame::Weapon& weapon = set->weapons.at(0);
    CHECK(weapon.bothBack);
    CHECK(weapon.primary.archetype == uta::ugame::Archetype::Throw);
    CHECK(weapon.primary.liftShare == 0.35);
    CHECK(weapon.primary.recallAfter == 0.8);
    CHECK(weapon.alt->archetype == uta::ugame::Archetype::Teleport);
    CHECK(weapon.alt->landUp == 40);
    const uta::ugame::Projectile& disc = set->projectiles.at(0);
    CHECK(disc.strike == uta::ugame::Strike::Settle);
    CHECK(disc.lifetime == 0); // a disc lasts
    CHECK(disc.halfHeight == 3);
    CHECK(disc.disrupt == 65);
    const auto again = uta::ugame::parse(uta::ugame::write(*set)); // INV-2
    REQUIRE(again.has_value());
    CHECK(*again == *set);

    struct Refusal {
        std::string_view what;
        std::string text;
        std::string_view at;
        std::string_view says;
    };
    const std::vector<Refusal> refusals{
        {"a throw of a kind that does not settle",
         hop("strike = settle\nbounce-keep = 0.3\nbounce-off = 0.3\nmass = 50\ndisrupt = 65",
             "lifetime = 3\nstrike = bounce\nbounces = 1\nbounce-keep = 0.3"),
         "[weapon translocator]", "which does not settle"},
        {"a teleport whose primary does not throw",
         hop("archetype = throw\noffset = 5 -4.2 -7\nrefire = 0.1\nammo = 0\nprojectile = disc\nlift-share = 0.35\n"
             "rethrow = 0.5\nthrow-wait = 0.1\nrecall-after = 0.8",
             "archetype = projectile\nrefire = 0.1\nammo = 0\nprojectile = disc"),
         "[weapon translocator]", "its primary does not throw"},
        // UTA-0563: Game.cpp runs a throwing weapon's alt as a teleport.
        {"a throw whose alt does not teleport",
         hop("archetype = teleport\nrefire = 0.1\nammo = 0\nland-up = 40",
             "archetype = projectile\nrefire = 0.1\nammo = 0\nprojectile = disc"),
         "[weapon translocator]", "its alt does not teleport"},
        {"a throw with no recall-after", hop("recall-after = 0.8\n", ""), "[fire translocator primary]",
         "has no `recall-after`"},
        {"a settling kind with no bounce-off", hop("bounce-off = 0.3\n", ""), "[projectile disc]",
         "has no `bounce-off`"},
        {"a kind that does not settle with no lifetime", hop("strike = settle\nbounce-keep = 0.3\nbounce-off = 0.3\nmass = 50\ndisrupt = 65", "strike = explode"),
         "[projectile disc]", "has no `lifetime`"},
        {"a throw that spends ammo", hop("refire = 0.1\nammo = 0\nprojectile = disc", "refire = 0.1\nammo = 1\nprojectile = disc"),
         "archetype = throw", "spends no ammo"},
        {"a throw that winds up",
         hop("refire = 0.1\nammo = 0\nprojectile = disc", "refire = 0.1\nwind-up = 1\nammo = 0\nprojectile = disc"),
         "archetype = throw", "wind-up is for a shot or a melee"},
        {"both-back neither yes nor no", hop("both-back = yes", "both-back = maybe"), "both-back",
         "is not one of: no, yes"},
    };
    for (const Refusal& refusal : refusals) {
        CAPTURE(refusal.what);
        const auto refused = uta::ugame::parse(refusal.text);
        REQUIRE_FALSE(refused.has_value());
        CHECK(refused.error().code() == uta::ErrorCode::MalformedData);
        const std::string message(refused.error().message());
        CAPTURE(message);
        CHECK(message.starts_with(std::format("weapon set line {}: ", lineOf(refusal.text, refusal.at))));
        CHECK(message.find(refusal.says) != std::string::npos);
    }
}

namespace {

/// UTA-0465: a set holding just a Redeemer.
constexpr std::string_view REDEEMER = R"(ut-ants weapons 2
[set]
name = "Nuke"
self-damage = 1
head-height = 0.62

[weapon redeemer]
class = botpack.warheadlauncher
slot = 0
ammo-max = 2
ammo-start = 1
put-down = 0.25
bring-up = 0.5

[fire redeemer primary]
archetype = projectile
refire = 0.73
ammo = 1
projectile = shell

[fire redeemer alt]
archetype = guide
refire = 0.73
ammo = 1
projectile = guided
arm = 1
recover = 1.3

[projectile shell]
speed = 600
radius = 15
lifetime = 140
damage = 1000
momentum = 100000
splash-radius = 300
strike = explode
shot-down = 5
shot-down-radius = 350
wave = blast
wave-off = 16

[projectile guided]
speed = 600
radius = 15
lifetime = 140
damage = 1000
momentum = 100000
strike = explode
steer = 1500
steer-speed = 550
steer-lead = 16384

[wave blast]
lifetime = 1.5
every = 0.1
grow = 13
start = 3.5
edge = 0.05
scale = 29
damage = 1100
falloff = 1.1
push = 20
momentum = 1000
lift = 0.3
)";

std::string nuke(std::string_view from, std::string_view to) {
    std::string text(REDEEMER);
    const std::size_t at = text.find(from);
    REQUIRE(at != std::string::npos);
    return text.replace(at, from.size(), to);
}

} // namespace

TEST_CASE("UTA-0465: a Redeemer's keys parse and read back; its refusals name their lines", "[ugame][weapons]") {
    const auto set = uta::ugame::parse(REDEEMER);
    REQUIRE(set.has_value());
    const uta::ugame::Weapon& weapon = set->weapons.at(0);
    CHECK(weapon.alt->archetype == uta::ugame::Archetype::Guide);
    CHECK(weapon.alt->arm == 1);
    CHECK(weapon.alt->recover == 1.3);
    const uta::ugame::Projectile& shell = set->projectiles.at(0);
    CHECK(shell.shotDown == 5);
    CHECK(shell.shotDownRadius == 350);
    CHECK(shell.wave == "blast");
    CHECK(shell.waveOff == 16);
    const uta::ugame::Projectile& guided = set->projectiles.at(1);
    CHECK(guided.steer == 1500);
    CHECK(guided.steerSpeed == 550);
    CHECK(guided.steerLead == 16384);
    CHECK(guided.shotDownRadius == 0);
    REQUIRE(set->waves.size() == 1);
    CHECK(set->waves[0].falloff == 1.1);
    CHECK(set->waves[0].lift == 0.3);
    const auto again = uta::ugame::parse(uta::ugame::write(*set)); // INV-2
    REQUIRE(again.has_value());
    CHECK(*again == *set);

    struct Refusal {
        std::string_view what;
        std::string text;
        std::string_view at;
        std::string_view says;
    };
    const std::vector<Refusal> refusals{
        {"a guide of a kind nobody steers", nuke("projectile = guided\n", "projectile = shell\n"), "[weapon redeemer]",
         "which has no steer"},
        {"a guide with no recover", nuke("recover = 1.3\n", ""), "[fire redeemer alt]", "has no `recover`"},
        {"a steer with no steer-speed", nuke("steer-speed = 550\n", ""), "[projectile guided]",
         "has no `steer-speed`"},
        {"a steer-lead with no steer", nuke("steer = 1500\nsteer-speed = 550\n", ""), "steer-lead",
         "has no key 'steer-lead'"},
        {"a shot-down radius with no shot-down", nuke("shot-down = 5\n", ""), "[projectile shell]",
         "has no `shot-down`"},
        {"a shot-down with no radius", nuke("shot-down-radius = 350\n", ""), "shot-down = 5",
         "has no key 'shot-down'"},
        {"a wave that is not there", nuke("wave = blast", "wave = boom"), "[projectile shell]",
         "there is no [wave boom]"},
        {"a wave with no falloff", nuke("falloff = 1.1\n", ""), "[wave blast]", "has no `falloff`"},
        {"a wave given twice", std::string(REDEEMER) + "\n[wave blast]\n", "", "is given twice"},
    };
    for (const Refusal& refusal : refusals) {
        CAPTURE(refusal.what);
        const auto refused = uta::ugame::parse(refusal.text);
        REQUIRE_FALSE(refused.has_value());
        CHECK(refused.error().code() == uta::ErrorCode::MalformedData);
        const std::string message(refused.error().message());
        CAPTURE(message);
        // Empty `at`: the text's last line.
        const std::size_t line = refusal.at.empty()
                                     ? static_cast<std::size_t>(std::ranges::count(refusal.text, '\n'))
                                     : lineOf(refusal.text, refusal.at);
        CHECK(message.starts_with(std::format("weapon set line {}: ", line)));
        CHECK(message.find(refusal.says) != std::string::npos);
    }
}
