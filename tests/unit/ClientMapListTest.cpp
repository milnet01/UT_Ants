// UTA-0170: the map launcher's parts that need no window.
// apps/ut-ants/MapList.cpp is compiled into this binary.
//
// NO TEST NAME CONTAINS A COMMA -- BakeCliTest.cpp says why.

#include "ut-ants/MapList.h"
#include "core/FileSystem.h"
#include "ubundle/Bundle.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <vector>

using namespace uta::client;
namespace stdfs = std::filesystem;

namespace {

class TempDir {
public:
    TempDir() {
        // A random salt, not a clock: ctest -j runs test processes side by side
        // (UTA-0242), and two sharing a directory would delete each other's files.
        static const unsigned long long salt = std::random_device{}();
        static std::atomic<int> counter{0};
        path_ = stdfs::temp_directory_path() /
                ("uta-maplist-" + std::to_string(salt) + "-" +
                 std::to_string(counter++));
        stdfs::create_directories(path_);
    }
    ~TempDir() {
        std::error_code ec;
        stdfs::remove_all(path_, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    [[nodiscard]] const stdfs::path& path() const { return path_; }

private:
    stdfs::path path_;
};

void touch(const stdfs::path& path) {
    stdfs::create_directories(path.parent_path());
    std::ofstream(path) << "x";
}

std::vector<std::string> namesOf(const std::vector<MapFile>& maps) {
    std::vector<std::string> names;
    for (const MapFile& map : maps) names.push_back(map.name);
    return names;
}

} // namespace

TEST_CASE("UTA-0170: every .unr in Maps is listed and sorted ignoring case", "[client]") {
    const TempDir install;
    touch(install.path() / "maps" / "MH-Zeta.unr");
    touch(install.path() / "maps" / "dm-alpha.UNR");
    touch(install.path() / "maps" / "CTF-Beta.unr");
    touch(install.path() / "maps" / "notes.txt");
    touch(install.path() / "maps" / "Leftover.unr.tmp");
    stdfs::create_directories(install.path() / "maps" / "Folder.unr");

    const std::vector<MapFile> maps = listMaps(install.path());
    CHECK(namesOf(maps) == std::vector<std::string>{"CTF-Beta", "dm-alpha", "MH-Zeta"});
    REQUIRE(maps.size() == 3);
    CHECK(maps[1].path.filename() == "dm-alpha.UNR");
}

TEST_CASE("UTA-0170: an install with no Maps directory lists nothing", "[client]") {
    const TempDir install;
    CHECK(listMaps(install.path()).empty());
    CHECK(listMaps(install.path() / "absent").empty());
}

TEST_CASE("UTA-0170: the filter keeps names containing it ignoring case", "[client]") {
    const std::vector<MapFile> maps{{"MH-NivenSB", {}}, {"DM-Deck16", {}}, {"mh-ancient", {}}};
    CHECK(filterMaps(maps, "") == std::vector<std::size_t>{0, 1, 2});
    CHECK(filterMaps(maps, "mh-") == std::vector<std::size_t>{0, 2});
    CHECK(filterMaps(maps, "DECK") == std::vector<std::size_t>{1});
    CHECK(filterMaps(maps, "ctf").empty());
}

TEST_CASE("UTA-0179: game-type prefixes are read from ut-bake's top-level array", "[client]") {
    const auto prefixes = readMapPrefixes(
        R"({"schema": 1, "install": "/ut", "gameTypes": [{"name": "Botpack.CTFGame", "mapPrefix": "no"}], )"
        R"("unresolved": [], "mapPrefixes": ["CTF", "D\u004d", ""]})" "\n",
        0);
    REQUIRE(prefixes.has_value());
    CHECK(*prefixes == std::vector<std::string>{"CTF", "DM", ""});
}

TEST_CASE("UTA-0179: a failed or silent game-type run gives no prefixes", "[client]") {
    CHECK_FALSE(readMapPrefixes("", 1).has_value());
    CHECK_FALSE(readMapPrefixes(R"({"schema": 1, "error": "gone"})", 1).has_value());
    CHECK_FALSE(readMapPrefixes(R"({"mapPrefixes": ["DM"]})", 1).has_value());
    CHECK_FALSE(readMapPrefixes(R"({"mapPrefixes": "DM"})", 0).has_value());
    CHECK_FALSE(readMapPrefixes(R"({"gameTypes": [{"mapPrefixes": ["DM"]}]})", 0).has_value());
}

TEST_CASE("UTA-0179: only maps a game type's prefix names are playable", "[client]") {
    const std::vector<MapFile> maps = {{"CityIntro", {}}, {"ctf-Face", {}}, {"DM-Deck16][", {}},
                                       {"EOL_Assault", {}}, {"MH_Backhome-[WEO]", {}}, {"UT-Logo-Map", {}}};
    std::vector<std::string> kept;
    for (const MapFile& map : playableMaps(maps, {"DM", "CTF", "MH"})) kept.push_back(map.name);
    CHECK(kept == std::vector<std::string>{"ctf-Face", "DM-Deck16][", "MH_Backhome-[WEO]"});
    CHECK(playableMaps(maps, {}).empty());
    CHECK(playableMaps(maps, {"DM", ""}).size() == maps.size());
}

TEST_CASE("UTA-0170: a written or cached bake gives its path", "[client]") {
    const BakeAnswer written = readBakeAnswer(
        R"({"schema": 1, "map": "/i/Maps/A.unr", "bakerVersion": "18", "verdict": "written", "name": "ab",)"
        R"( "path": "/c/bakes/ab.utab", "rooms": {"withoutFootprint": [1, 2]}, "skipped": []})",
        0);
    CHECK(written.baked);
    CHECK(written.path == stdfs::path("/c/bakes/ab.utab"));
    CHECK(written.failure.empty());

    const BakeAnswer cached =
        readBakeAnswer(R"({"schema": 1, "verdict": "cached", "name": "ab", "path": "C:\\c\\ab.utab"})" "\n", 0);
    CHECK(cached.baked);
    CHECK(cached.path == stdfs::path("C:\\c\\ab.utab"));
}

TEST_CASE("UTA-0372: a surrogate pair in a path is one character; a lone one is refused", "[client]") {
    // U+1F600 as JSON writes it outside the Basic Multilingual Plane: two
    // escapes that make one 4-byte character, not two 3-byte ones (CESU-8).
    const BakeAnswer pair = readBakeAnswer(
        R"({"schema": 1, "verdict": "cached", "name": "ab", "path": "/c/\ud83d\ude00.utab"})" "\n", 0);
    REQUIRE(pair.baked);
    CHECK(uta::fs::utf8(pair.path) == "/c/\xF0\x9F\x98\x80.utab");
    const BakeAnswer lone = readBakeAnswer(
        R"({"schema": 1, "verdict": "cached", "name": "ab", "path": "/c/\ud83d.utab"})" "\n", 0);
    CHECK_FALSE(lone.baked);
}

TEST_CASE("UTA-0170: only a top-level path counts", "[client]") {
    // A nested member of the same name, and one inside a string, are not it.
    const BakeAnswer answer = readBakeAnswer(
        R"({"map": "x \"path\": \"/wrong\"", "budget": {"path": "/nested", "list": [{"path": "/deeper"}]},)"
        R"( "verdict": "written", "path": "/right.utab"})",
        0);
    CHECK(answer.baked);
    CHECK(answer.path == stdfs::path("/right.utab"));
}

TEST_CASE("UTA-0170: a refused bake gives ut-bake's reason", "[client]") {
    const BakeAnswer answer = readBakeAnswer(
        R"({"schema": 1, "map": "m", "bakerVersion": "18", "verdict": "refused", "error": "no \"Level\"\u0021"})", 1);
    CHECK_FALSE(answer.baked);
    CHECK(answer.failure == "no \"Level\"!");
}

TEST_CASE("UTA-0170: an over-budget bake says so", "[client]") {
    const BakeAnswer answer =
        readBakeAnswer(R"({"verdict": "over-budget", "name": "ab", "path": "/c/ab.utab", "budget": {}})", 1);
    CHECK_FALSE(answer.baked);
    CHECK(answer.failure.find("budget") != std::string::npos);
    // UTA-0245: what lets the launcher offer to fit it.
    CHECK(answer.overBudget);
    CHECK_FALSE(readBakeAnswer(R"({"verdict": "refused", "error": "x"})", 1).overBudget);
}

TEST_CASE("UTA-0170: no JSON or a bad exit is a failure naming the exit code", "[client]") {
    const BakeAnswer silent = readBakeAnswer("", 3);
    CHECK_FALSE(silent.baked);
    CHECK(silent.failure.find('3') != std::string::npos);

    CHECK_FALSE(readBakeAnswer(R"({"verdict": "written"})", 0).baked);
    CHECK_FALSE(readBakeAnswer(R"({"verdict": "written", "path": "/a.utab"})", 1).baked);
    CHECK_FALSE(readBakeAnswer(R"({"verdict": "sideways", "path": "/a.utab"})", 0).baked);
}

TEST_CASE("UTA-0170: a result round-trips and an absent one is nothing", "[client]") {
    const TempDir data;
    const stdfs::path results = data.path() / "results";
    CHECK_FALSE(readResult(results, "MH-A").has_value());

    REQUIRE(writeResult(results, "MH-A", {.failed = true, .failure = "package X is not in the install"}));
    const auto failed = readResult(results, "MH-A");
    REQUIRE(failed.has_value());
    CHECK(failed->failed);
    CHECK(failed->failure == "package X is not in the install");

    REQUIRE(writeResult(results, "MH-A", {}));
    const auto baked = readResult(results, "MH-A");
    REQUIRE(baked.has_value());
    CHECK_FALSE(baked->failed);
}

TEST_CASE("UTA-0208: the baker version is read from ut-bake's game-type run", "[client]") {
    CHECK(readBakerVersion(R"({"schema": 1, "gameTypes": [{"bakerVersion": "no"}], "bakerVersion": "r21-f14-l0a"})"
                           "\n") == "r21-f14-l0a");
    CHECK(readBakerVersion(R"({"schema": 1, "mapPrefixes": []})").empty());
    CHECK(readBakerVersion("").empty());
}

TEST_CASE("UTA-0208: a bake is current only when today's baker made it", "[client]") {
    const TempDir data;
    const stdfs::path results = data.path() / "results";
    const stdfs::path map = data.path() / "MH-A.unr";
    const stdfs::path bundle = data.path() / "MH-A.utab";
    std::ofstream(map) << "map";
    std::ofstream(bundle) << "bundle";
    REQUIRE(writeResult(results, "MH-A",
                        {.bakerVersion = "r21-f14-l0a", .bundle = bundle, .mapStamp = mapStampOf(map)}));
    const auto baked = readResult(results, "MH-A");
    REQUIRE(baked.has_value());
    CHECK(baked->bakerVersion == "r21-f14-l0a");
    CHECK(baked->bundle == bundle);

    CHECK(isCurrentBake(*baked, "r21-f14-l0a", map));
    CHECK_FALSE(isCurrentBake(*baked, "r22-f14-l0a", map)); // the baker moved
    CHECK_FALSE(isCurrentBake(*baked, "r21-f15-l0a", map)); // the format moved
    CHECK_FALSE(isCurrentBake(*baked, "", map));            // ut-bake gave no answer
    CHECK(bakeState(*baked, "r22-f14-l0a", map) == BakeState::OlderBaker);
    // UTA-0408: no answer is not an older baker, and the details pane says which.
    CHECK(bakeState(*baked, "", map) == BakeState::BakerUnknown);
    CHECK_FALSE(isCurrentBake({.failed = true, .bakerVersion = "r21-f14-l0a"}, "r21-f14-l0a", map));

    // A result written before UTA-0208 names no baker, so nothing says it is current.
    std::ofstream(results / "MH-B.txt") << "baked\n";
    const auto old = readResult(results, "MH-B");
    REQUIRE(old.has_value());
    CHECK_FALSE(old->failed);
    CHECK_FALSE(isCurrentBake(*old, "r21-f14-l0a", map));
}

TEST_CASE("UTA-0220: a bake whose bundle is gone or whose map changed is not current", "[client]") {
    const TempDir data;
    const stdfs::path results = data.path() / "results";
    const stdfs::path map = data.path() / "MH-A.unr";
    const stdfs::path bundle = data.path() / "MH-A.utab";
    std::ofstream(map) << "map";
    std::ofstream(bundle) << "bundle";
    const MapResult result{.bakerVersion = "r21-f14-l0a", .bundle = bundle, .mapStamp = mapStampOf(map)};
    REQUIRE(bakeState(result, "r21-f14-l0a", map) == BakeState::Current);

    // A result written before UTA-0220 names no bundle, so nothing says one exists.
    stdfs::create_directories(results);
    std::ofstream(results / "MH-C.txt") << "baked\nr21-f14-l0a\n";
    const auto old = readResult(results, "MH-C");
    REQUIRE(old.has_value());
    CHECK(bakeState(*old, "r21-f14-l0a", map) == BakeState::BundleGone);

    // The map edited since the bake: its size moves.
    std::ofstream(map, std::ios::app) << "edited";
    CHECK(bakeState(result, "r21-f14-l0a", map) == BakeState::MapChanged);

    // The cache cleared: the bundle is gone, whatever the map did.
    stdfs::remove(bundle);
    CHECK(bakeState(result, "r21-f14-l0a", map) == BakeState::BundleGone);
    CHECK_FALSE(isCurrentBake(result, "r21-f14-l0a", map));
}

TEST_CASE("UTA-0287: a bake whose recipe was added or edited or removed is not current", "[client]") {
    const TempDir data;
    const stdfs::path results = data.path() / "results";
    const stdfs::path map = data.path() / "MH-A.unr";
    const stdfs::path bundle = data.path() / "MH-A.utab";
    std::ofstream(map) << "map";
    std::ofstream(bundle) << "bundle";
    uta::urecipe::Sources recipes;
    recipes.player = data.path() / "player";
    recipes.shipped = data.path() / "shipped";
    const auto baked = [&] {
        return MapResult{.bakerVersion = "r21-f14-l0a", .bundle = bundle, .mapStamp = mapStampOf(map),
                         .recipeStamp = recipeStampOf(map, recipes)};
    };

    // No recipe anywhere: nothing to stamp, and the bake is current.
    MapResult result = baked();
    CHECK(result.recipeStamp.empty());
    CHECK(bakeState(result, "r21-f14-l0a", map, recipes) == BakeState::Current);

    // A recipe added for the map -- found by its lower-cased stem.
    touch(recipes.shipped / "mh-a.recipe");
    CHECK(bakeState(result, "r21-f14-l0a", map, recipes) == BakeState::RecipeChanged);
    CHECK_FALSE(isCurrentBake(result, "r21-f14-l0a", map, recipes));
    result = baked();
    CHECK(bakeState(result, "r21-f14-l0a", map, recipes) == BakeState::Current);

    // Edited: its size moves.
    std::ofstream(recipes.shipped / "mh-a.recipe", std::ios::app) << "edited";
    CHECK(bakeState(result, "r21-f14-l0a", map, recipes) == BakeState::RecipeChanged);
    result = baked();

    // The player's own now wins over the shipped one, same bytes or not.
    stdfs::create_directories(recipes.player);
    std::ofstream(recipes.player / "mh-a.recipe") << "xedited";
    CHECK(bakeState(result, "r21-f14-l0a", map, recipes) == BakeState::RecipeChanged);
    result = baked();

    // Removed: no recipe is a change too.
    stdfs::remove(recipes.player / "mh-a.recipe");
    stdfs::remove(recipes.shipped / "mh-a.recipe");
    CHECK(bakeState(result, "r21-f14-l0a", map, recipes) == BakeState::RecipeChanged);

    // The stamp survives the record, and a record written before UTA-0287,
    // when no bake had a recipe, is current while there is still none.
    touch(recipes.shipped / "mh-a.recipe");
    result = baked();
    REQUIRE(writeResult(results, "MH-A", result));
    const auto read = readResult(results, "MH-A");
    REQUIRE(read.has_value());
    CHECK(read->recipeStamp == result.recipeStamp);
    CHECK_FALSE(read->fitted);
    MapResult shrunk = result; // UTA-0709: so the next Enter asks for the same bake
    shrunk.fitted = true;
    REQUIRE(writeResult(results, "DM-Shrunk", shrunk).has_value());
    CHECK(readResult(results, "DM-Shrunk")->fitted);
    stdfs::remove(recipes.shipped / "mh-a.recipe");
    std::ofstream(results / "MH-B.txt") << "baked\nr21-f14-l0a\n" << bundle.string() << "\n" << mapStampOf(map) << "\n";
    const auto old = readResult(results, "MH-B");
    REQUIRE(old.has_value());
    CHECK(bakeState(*old, "r21-f14-l0a", map, recipes) == BakeState::Current);
}

TEST_CASE("UTA-0251: a bake no record of today's baker names is listed for removal", "[client]") {
    const TempDir data;
    const stdfs::path bakes = data.path() / "bakes";
    const stdfs::path results = data.path() / "results";
    touch(bakes / "current.utab");
    touch(bakes / "linked.utab");
    touch(bakes / "older.utab");
    touch(bakes / "orphan.utab");
    touch(bakes / "failed.utab");
    touch(bakes / "notes.txt");
    touch(bakes / "textures" / "deeper.utab");
    stdfs::create_directories(bakes / "folder.utab");
    // Not every Windows account may make a link; the rule is graded where one can.
    std::error_code noLink;
    stdfs::create_symlink(bakes / "notes.txt", bakes / "pointer.utab", noLink);

    REQUIRE(writeResult(results, "MH-A", {.bakerVersion = "r28", .bundle = bakes / "current.utab"}));
    // The same directory under another spelling, as a cache reached through a link is.
    REQUIRE(writeResult(results, "MH-B", {.bakerVersion = "r28", .bundle = data.path() / "alias" / "linked.utab"}));
    REQUIRE(writeResult(results, "MH-C", {.bakerVersion = "r27", .bundle = bakes / "older.utab"}));
    REQUIRE(writeResult(results, "MH-D", {.failed = true, .failure = "refused", .bundle = bakes / "failed.utab"}));

    const std::vector<stdfs::path> every{bakes / "current.utab", bakes / "failed.utab", bakes / "linked.utab",
                                         bakes / "older.utab", bakes / "orphan.utab"};
    CHECK(unreachableBakes(bakes, results, "r28") ==
          std::vector<stdfs::path>{bakes / "failed.utab", bakes / "older.utab", bakes / "orphan.utab"});
    CHECK(unreachableBakes(bakes, results, "r29") == every); // the baker moved: none can be found
    CHECK(unreachableBakes(bakes, data.path() / "no-results", "r28") == every);

    // Unknown is never a reason to delete: no baker version, or records that cannot be read.
    CHECK(unreachableBakes(bakes, results, "").empty());
    touch(data.path() / "a-file");
    CHECK(unreachableBakes(bakes, data.path() / "a-file", "r28").empty());
    CHECK(unreachableBakes(data.path() / "no-bakes", results, "r28").empty());

    // Listing removes nothing.
    CHECK(stdfs::exists(bakes / "orphan.utab"));
}

TEST_CASE("UTA-0349: a bake whose BAKR names today's baker is kept without a record", "[client]") {
    const TempDir data;
    const stdfs::path bakes = data.path() / "bakes";
    const stdfs::path results = data.path() / "results";
    stdfs::create_directories(bakes);
    const auto bakeBy = [&bakes](const std::string& name, const std::string& baker) {
        uta::ubundle::Bundle bundle;
        bundle.baker = baker;
        const auto bytes = uta::ubundle::write(bundle);
        REQUIRE(bytes.has_value());
        std::ofstream(bakes / name, std::ios::binary)
            .write(reinterpret_cast<const char*>(bytes->data()), static_cast<std::streamsize>(bytes->size()));
    };
    bakeBy("today.utab", "r52-f28-l0a");
    bakeBy("yesterday.utab", "r51-f27-l0a");
    // Same revision and format, another material library: not today's baker.
    bakeBy("library.utab", "r52-f28-l0b");
    touch(bakes / "unstamped.utab");

    // No record names any of them.
    CHECK(unreachableBakes(bakes, results, "r52-f28-l0a") ==
          std::vector<stdfs::path>{bakes / "library.utab", bakes / "unstamped.utab", bakes / "yesterday.utab"});
    CHECK(unreachableBakes(bakes, results, "r51-f27-l0a") ==
          std::vector<stdfs::path>{bakes / "library.utab", bakes / "today.utab", bakes / "unstamped.utab"});
}

TEST_CASE("UTA-0170: notes round-trip and empty notes remove the file", "[client]") {
    const TempDir data;
    const stdfs::path notes = data.path() / "notes";
    CHECK(readNotes(notes, "MH-A") == std::string());

    REQUIRE(writeNotes(notes, "MH-A", "the lift is dark\nsky flickers"));
    CHECK(readNotes(notes, "MH-A") == std::string("the lift is dark\nsky flickers"));
    CHECK(stdfs::exists(notes / "MH-A.txt"));

    REQUIRE(writeNotes(notes, "MH-A", ""));
    CHECK_FALSE(stdfs::exists(notes / "MH-A.txt"));
    REQUIRE(writeNotes(notes, "MH-B", "")); // nothing to remove is not an error
}

TEST_CASE("UTA-0386: marks round-trip and no marks remove the file", "[client]") {
    const TempDir data;
    const stdfs::path marks = data.path() / "marks";
    CHECK(readMarks(marks, "MH-A") == MapMarks{});

    const MapMarks both{.visualName = "Canyon of Doom", .duplicateOf = "MH-CanyonOfDoom][v2"};
    REQUIRE(writeMarks(marks, "MH-A", both));
    CHECK(readMarks(marks, "MH-A") == both);
    // The file a session reads says what each line is.
    CHECK(readNotes(marks, "MH-A") == std::string("name: Canyon of Doom\nduplicate of: MH-CanyonOfDoom][v2\n"));

    const MapMarks nameOnly{.visualName = "Canyon of Doom"};
    REQUIRE(writeMarks(marks, "MH-A", nameOnly));
    CHECK(readMarks(marks, "MH-A") == nameOnly);

    REQUIRE(writeMarks(marks, "MH-A", {}));
    CHECK_FALSE(stdfs::exists(marks / "MH-A.txt"));
}

TEST_CASE("UTA-0386: a line break in a mark is dropped and other lines are ignored", "[client]") {
    const TempDir data;
    const stdfs::path marks = data.path() / "marks";
    REQUIRE(writeMarks(marks, "MH-A", {.visualName = "Two\nLines", .duplicateOf = "MH-B\r\n"}));
    CHECK(readMarks(marks, "MH-A") == MapMarks{.visualName = "TwoLines", .duplicateOf = "MH-B"});

    REQUIRE(writeNotes(marks, "MH-C", "kept by hand\r\nduplicate of: MH-D\r\n"));
    CHECK(readMarks(marks, "MH-C") == MapMarks{.duplicateOf = "MH-D"});
}

TEST_CASE("UTA-0170: backspace removes one whole UTF-8 character", "[client]") {
    CHECK(withoutLastCharacter("") == "");
    CHECK(withoutLastCharacter("ab") == "a");
    CHECK(withoutLastCharacter("a\xC3\xA9") == "a");         // é
    CHECK(withoutLastCharacter("a\xE2\x82\xAC") == "a");     // €
    CHECK(withoutLastCharacter("\xF0\x9F\x98\x80") == "");   // an emoji
}

TEST_CASE("UTA-0170: notes wrap at newlines and between words", "[client]") {
    CHECK(wrapText("", 10) == std::vector<std::string>{""});
    CHECK(wrapText("one two three", 7) == std::vector<std::string>{"one two", "three"});
    CHECK(wrapText("a\n\nb", 10) == std::vector<std::string>{"a", "", "b"});
    CHECK(wrapText("abcdefghij", 4) == std::vector<std::string>{"abcd", "efgh", "ij"});
    CHECK(wrapText("end\n", 10) == std::vector<std::string>{"end", ""});
}

TEST_CASE("UTA-0190: a note is appended on a line of its own", "[client]") {
    const TempDir data;
    const stdfs::path file = notesFile(data.path() / "notes", "MH-A");
    const auto contents = [&file] {
        std::ifstream in(file, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };

    REQUIRE(appendNote(file, "first"));
    CHECK(contents() == "first\n");
    REQUIRE(appendNote(file, "second"));
    CHECK(contents() == "first\nsecond\n");

    // Notes typed in the launcher need not end with a newline.
    std::ofstream(file, std::ios::binary | std::ios::trunc) << "the lift is dark";
    REQUIRE(appendNote(file, "third"));
    CHECK(contents() == "the lift is dark\nthird\n");
    CHECK(readNotes(data.path() / "notes", "MH-A") == std::string("the lift is dark\nthird\n"));
}

TEST_CASE("notes that cannot be read are never written over", "[client]") {
    // review-code 2026-09-26: a read error used to read as "no notes", and the
    // next write replaced the file. A link to itself cannot be read, and an
    // atomic replace would still succeed over it.
    const TempDir data;
    const stdfs::path notes = data.path() / "notes";
    const stdfs::path file = notesFile(notes, "MH-A");
    stdfs::create_directories(notes);
    std::error_code ec;
    stdfs::create_symlink(file.filename(), file, ec);
    if (ec) SKIP("cannot make a symbolic link here (" << ec.message() << ")");
    CHECK_FALSE(readNotes(notes, "MH-A").has_value());
    CHECK_FALSE(appendNote(file, "camera line"));
    CHECK(stdfs::is_symlink(file)); // untouched
}
