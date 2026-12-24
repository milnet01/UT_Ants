// The map launcher's parts that need no window -- UTA-0170.

#include "MapList.h"

#include "core/Ascii.h"
#include "core/FileSystem.h"
#include "ubundle/Bundle.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <set>
#include <span>
#include <system_error>

namespace uta::client {
namespace {

/// The baker version a bundle's BAKR names -- UTA-0349 -- or nothing when the
/// file cannot be read or carries none.
std::optional<std::string> bakerOf(const std::filesystem::path& bundle) {
    std::ifstream file(bundle, std::ios::binary);
    if (!file) return std::nullopt;
    std::vector<char> prefix(ubundle::BAKER_PREFIX_SIZE);
    file.read(prefix.data(), static_cast<std::streamsize>(prefix.size()));
    prefix.resize(static_cast<std::size_t>(file.gcount()));
    const Result<std::optional<std::string>> baker =
        ubundle::readBaker(std::as_bytes(std::span<const char>(prefix)));
    return baker ? *baker : std::nullopt;
}

/// The entry of `directory` whose name folds to `name`, or `directory / name`
/// when none does -- an install's directories are matched ignoring case.
std::filesystem::path childIgnoringCase(const std::filesystem::path& directory, std::string_view name) {
    std::error_code ec;
    for (std::filesystem::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
        if (uta::asciiFolded(fs::utf8(it->path().filename())) == name) return it->path();
    }
    return directory / name;
}

// A small reader for ut-bake's one JSON object: enough to walk it and keep the
// top level's string values, which are all SS 4.8 gives a caller to bind to.
class JsonScanner {
public:
    explicit JsonScanner(std::string_view text) : text_(text) {}

    /// The top-level string member named `key`, or nothing.
    std::optional<std::string> topLevelString(std::string_view key) {
        std::optional<std::string> found;
        atTopLevel(key, [&] {
            if (peek() == '"') found = string();
            return found.has_value();
        });
        return found;
    }

    /// UTA-0179: the top-level member named `key` when it is an array of
    /// strings, or nothing.
    std::optional<std::vector<std::string>> topLevelStringArray(std::string_view key) {
        std::optional<std::vector<std::string>> found;
        atTopLevel(key, [&] {
            if (!take('[')) return false;
            std::vector<std::string> values;
            skipSpace();
            if (!take(']')) {
                do {
                    skipSpace();
                    std::optional<std::string> value = string();
                    if (!value) return false;
                    values.push_back(std::move(*value));
                    skipSpace();
                } while (take(','));
                if (!take(']')) return false;
            }
            found = std::move(values);
            return true;
        });
        return found;
    }

private:
    /// Walk the top-level object to the member named `key` and hand its value
    /// to `read`, which says whether it read one. False when the text is not an
    /// object or has no such member.
    template <class Read>
    bool atTopLevel(std::string_view key, Read read) {
        at_ = 0;
        skipSpace();
        if (!take('{')) return false;
        while (true) {
            skipSpace();
            if (take('}')) return false;
            const std::optional<std::string> name = string();
            if (!name) return false;
            skipSpace();
            if (!take(':')) return false;
            skipSpace();
            if (*name == key) return read();
            if (peek() == '"' ? !string() : !skipValue()) return false;
            skipSpace();
            if (!take(',')) return false; // a '}' here ends the object without the key
        }
    }

    char peek() const { return at_ < text_.size() ? text_[at_] : '\0'; }
    bool take(char ch) {
        if (peek() != ch) return false;
        ++at_;
        return true;
    }
    void skipSpace() {
        while (at_ < text_.size() && std::isspace(static_cast<unsigned char>(text_[at_]))) ++at_;
    }

    static void appendUtf8(std::string& out, std::uint32_t code) {
        if (code < 0x80) {
            out += static_cast<char>(code);
        } else if (code < 0x800) {
            out += static_cast<char>(0xC0 | (code >> 6));
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else if (code < 0x10000) {
            out += static_cast<char>(0xE0 | (code >> 12));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (code >> 18));
            out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        }
    }

    /// Four hex digits, as a `\u` escape carries.
    std::optional<std::uint32_t> hex4() {
        if (at_ + 4 > text_.size()) return std::nullopt;
        std::uint32_t code = 0;
        for (int i = 0; i < 4; ++i) {
            const auto digit = static_cast<unsigned char>(text_[at_++]);
            code <<= 4;
            if (digit >= '0' && digit <= '9') code |= digit - '0';
            else if (digit >= 'a' && digit <= 'f') code |= digit - 'a' + 10;
            else if (digit >= 'A' && digit <= 'F') code |= digit - 'A' + 10;
            else return std::nullopt;
        }
        return code;
    }

    std::optional<std::string> string() {
        if (!take('"')) return std::nullopt;
        std::string out;
        while (at_ < text_.size()) {
            const char ch = text_[at_++];
            if (ch == '"') return out;
            if (ch != '\\') {
                out += ch;
                continue;
            }
            if (at_ >= text_.size()) return std::nullopt;
            const char escape = text_[at_++];
            switch (escape) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                // A character past U+FFFF is a surrogate pair, two escapes
                // making one character; a lone surrogate is no character
                // (UTA-0372).
                const auto code = hex4();
                if (!code) return std::nullopt;
                if (*code >= 0xDC00 && *code <= 0xDFFF) return std::nullopt;
                if (*code >= 0xD800 && *code <= 0xDBFF) {
                    if (at_ + 2 > text_.size() || text_[at_] != '\\' || text_[at_ + 1] != 'u') return std::nullopt;
                    at_ += 2;
                    const auto low = hex4();
                    if (!low || *low < 0xDC00 || *low > 0xDFFF) return std::nullopt;
                    appendUtf8(out, 0x10000 + ((*code - 0xD800) << 10) + (*low - 0xDC00));
                } else {
                    appendUtf8(out, *code);
                }
                break;
            }
            default: return std::nullopt;
            }
        }
        return std::nullopt;
    }

    /// Past one value that is not a string: an object, an array, or a bare word
    /// or number. Strings inside are walked, so a bracket in one is not counted.
    bool skipValue() {
        if (peek() != '{' && peek() != '[') {
            const std::size_t start = at_;
            while (at_ < text_.size() && text_[at_] != ',' && text_[at_] != '}' && text_[at_] != ']' &&
                   !std::isspace(static_cast<unsigned char>(text_[at_])))
                ++at_;
            return at_ > start;
        }
        int depth = 0;
        while (at_ < text_.size()) {
            const char ch = peek();
            if (ch == '"') {
                if (!string()) return false;
                continue;
            }
            ++at_;
            if (ch == '{' || ch == '[') ++depth;
            if (ch == '}' || ch == ']') {
                if (--depth == 0) return true;
            }
        }
        return false;
    }

    std::string_view text_;
    std::size_t at_ = 0;
};

std::filesystem::path fileFor(const std::filesystem::path& directory, std::string_view map) {
    return directory / (std::string(map) + ".txt");
}

Result<void> writeText(const std::filesystem::path& path, std::string_view text) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (ec)
        return std::unexpected(Error(ErrorCode::IoFailure,
                                     "cannot make " + fs::utf8(path.parent_path()) + ": " + ec.message()));
    return fs::writeFileAtomically(path, std::as_bytes(std::span(text.data(), text.size())));
}

/// A file's text, or empty where there is no file. Any other failure is an
/// error, so a caller that writes the file back never replaces text it could
/// not read (review-code 2026-09-26).
Result<std::string> readText(const std::filesystem::path& path) {
    const auto bytes = fs::readFile(path);
    if (!bytes) {
        if (bytes.error().code() == ErrorCode::NotFound) return std::string();
        return std::unexpected(bytes.error());
    }
    return std::string(reinterpret_cast<const char*>(bytes->data()), bytes->size());
}

} // namespace

std::vector<MapFile> listMaps(const std::filesystem::path& install) {
    std::vector<MapFile> maps;
    const std::filesystem::path directory = childIgnoringCase(install, "maps");
    std::error_code ec;
    for (std::filesystem::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        const std::filesystem::path& path = it->path();
        if (uta::asciiFolded(fs::utf8(path.extension())) != ".unr") continue;
        maps.push_back({fs::utf8(path.stem()), path});
    }
    std::ranges::sort(maps, [](const MapFile& a, const MapFile& b) {
        const std::string left = uta::asciiFolded(a.name), right = uta::asciiFolded(b.name);
        return left != right ? left < right : a.name < b.name;
    });
    return maps;
}

std::vector<std::size_t> filterMaps(const std::vector<MapFile>& maps, std::string_view filter) {
    const std::string needle = uta::asciiFolded(filter);
    std::vector<std::size_t> kept;
    for (std::size_t i = 0; i < maps.size(); ++i) {
        if (uta::asciiFolded(maps[i].name).find(needle) != std::string::npos) kept.push_back(i);
    }
    return kept;
}

std::optional<std::vector<std::string>> readMapPrefixes(std::string_view output, int exitCode) {
    if (exitCode != 0) return std::nullopt;
    return JsonScanner(output).topLevelStringArray("mapPrefixes");
}

std::string readBakerVersion(std::string_view output) {
    return JsonScanner(output).topLevelString("bakerVersion").value_or("");
}

std::vector<MapFile> playableMaps(std::vector<MapFile> maps, const std::vector<std::string>& prefixes) {
    std::vector<std::string> folded;
    for (const std::string& prefix : prefixes) folded.push_back(uta::asciiFolded(prefix));
    std::erase_if(maps, [&folded](const MapFile& map) {
        const std::string name = uta::asciiFolded(map.name);
        return std::ranges::none_of(folded, [&name](const std::string& prefix) { return name.starts_with(prefix); });
    });
    return maps;
}

BakeAnswer readBakeAnswer(std::string_view output, int exitCode) {
    JsonScanner json(output);
    const std::optional<std::string> verdict = json.topLevelString("verdict");
    BakeAnswer answer;
    if (!verdict) {
        answer.failure = "ut-bake gave no answer (exit code " + std::to_string(exitCode) + ")";
        return answer;
    }
    if (*verdict == "written" || *verdict == "cached") {
        const std::optional<std::string> path = json.topLevelString("path");
        // UTA-0191. Read on the success branch only: a refused bake has no
        // bundle for a capture to describe.
        if (const std::optional<std::string> baker = json.topLevelString("bakerVersion"); baker)
            answer.bakerVersion = *baker;
        if (exitCode == 0 && path && !path->empty()) {
            answer.baked = true;
            answer.path = std::filesystem::path(std::u8string(path->begin(), path->end()));
            return answer;
        }
        answer.failure = "ut-bake said " + *verdict + " but gave no bundle (exit code " +
                         std::to_string(exitCode) + ")";
        return answer;
    }
    if (*verdict == "refused") {
        const std::optional<std::string> error = json.topLevelString("error");
        answer.failure = error && !error->empty() ? *error : "refused";
        return answer;
    }
    if (*verdict == "over-budget") {
        answer.failure = "its textures are over the memory budget";
        answer.overBudget = true;
        return answer;
    }
    answer.failure = "ut-bake gave an unknown verdict: " + *verdict;
    return answer;
}

Result<LauncherPaths> launcherPaths() {
    const auto cache = fs::cacheDirectory();
    if (!cache) return std::unexpected(cache.error());
    const auto state = fs::logDirectory();
    if (!state) return std::unexpected(state.error());
    return LauncherPaths{
        .bakes = *cache / "content" / "bakes",
        .notes = *state / "map-notes",
        .results = *state / "map-results",
        .captures = *state / "map-captures",
        .marks = *state / "map-marks",
    };
}

std::optional<MapResult> readResult(const std::filesystem::path& results, std::string_view map) {
    const std::string text = readText(fileFor(results, map)).value_or(std::string());
    if (text.starts_with("baked")) {
        // Line 2 names the baker (UTA-0208), line 3 the bundle and line 4 the
        // map's stamp (UTA-0220), line 5 the recipe's (UTA-0287) and line 6 "fitted" where it was. A file
        // written before any of them lacks it; with no line 5 the bake had no
        // recipe, as every bake before UTA-0113 did.
        std::vector<std::string> lines;
        std::size_t start = 0;
        while (start <= text.size()) {
            std::size_t end = text.find('\n', start);
            if (end == std::string::npos) end = text.size();
            std::string line = text.substr(start, end - start);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            lines.push_back(std::move(line));
            start = end + 1;
        }
        const auto at = [&](std::size_t i) { return i < lines.size() ? lines[i] : std::string(); };
        const std::string bundle = at(2); // written as UTF-8, whatever the platform's narrow encoding
        return MapResult{.bakerVersion = at(1),
                         .bundle = std::filesystem::path(std::u8string(bundle.begin(), bundle.end())),
                         .mapStamp = at(3),
                         .recipeStamp = at(4),
                         .fitted = at(5) == "fitted"};
    }
    if (!text.starts_with("failed")) return std::nullopt;
    std::string why = text.substr(std::min(text.size(), std::string_view("failed\n").size()));
    while (!why.empty() && (why.back() == '\n' || why.back() == '\r')) why.pop_back();
    return MapResult{.failed = true, .failure = std::move(why)};
}

Result<void> writeResult(const std::filesystem::path& results, std::string_view map, const MapResult& result) {
    if (result.failed) return writeText(fileFor(results, map), "failed\n" + result.failure + "\n");
    const std::u8string bundle = result.bundle.u8string();
    return writeText(fileFor(results, map), "baked\n" + result.bakerVersion + "\n" +
                                                std::string(bundle.begin(), bundle.end()) + "\n" +
                                                result.mapStamp + "\n" + result.recipeStamp + "\n" +
                                                (result.fitted ? "fitted\n" : ""));
}

std::string mapStampOf(const std::filesystem::path& map) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(map, ec);
    if (ec) return {};
    const auto time = std::filesystem::last_write_time(map, ec);
    if (ec) return {};
    return std::to_string(size) + ":" + std::to_string(time.time_since_epoch().count());
}

std::string recipeStampOf(const std::filesystem::path& map, const urecipe::Sources& recipes) {
    const std::optional<std::filesystem::path> recipe = urecipe::located(recipes, urecipe::mapNameOf(map));
    if (!recipe) return {};
    // The path as well as the stamp: a player's recipe replacing the shipped
    // one can match it in size and time.
    return fs::utf8(*recipe) + "|" + mapStampOf(*recipe);
}

BakeState bakeState(const MapResult& result, std::string_view currentBaker, const std::filesystem::path& map,
                    const urecipe::Sources& recipes) {
    if (currentBaker.empty()) return BakeState::BakerUnknown;
    if (result.bakerVersion != currentBaker) return BakeState::OlderBaker;
    std::error_code ec;
    if (result.bundle.empty() || !std::filesystem::is_regular_file(result.bundle, ec)) return BakeState::BundleGone;
    const std::string stamp = mapStampOf(map);
    if (stamp.empty() || stamp != result.mapStamp) return BakeState::MapChanged;
    if (recipeStampOf(map, recipes) != result.recipeStamp) return BakeState::RecipeChanged;
    return BakeState::Current;
}

bool isCurrentBake(const MapResult& result, std::string_view currentBaker, const std::filesystem::path& map,
                   const urecipe::Sources& recipes) {
    return !result.failed && bakeState(result, currentBaker, map, recipes) == BakeState::Current;
}

std::vector<std::filesystem::path> unreachableBakes(const std::filesystem::path& bakes,
                                                    const std::filesystem::path& results,
                                                    std::string_view currentBaker) {
    if (currentBaker.empty()) return {};
    // No results directory is no records. One that is there and cannot be
    // walked to its end leaves the records unknown, so nothing is listed.
    std::set<std::filesystem::path> named;
    std::error_code ec;
    if (std::filesystem::status(results, ec).type() != std::filesystem::file_type::not_found) {
        std::error_code walk;
        for (std::filesystem::directory_iterator it(results, walk), end; !walk && it != end; it.increment(walk)) {
            const std::optional<MapResult> result = readResult(results, fs::utf8(it->path().stem()));
            if (result && result->bakerVersion == currentBaker) named.insert(result->bundle.filename());
        }
        if (walk) return {};
    }
    std::vector<std::filesystem::path> unreachable;
    for (std::filesystem::directory_iterator it(bakes, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code unread;
        if (it->symlink_status(unread).type() != std::filesystem::file_type::regular) continue;
        if (it->path().extension() != ".utab" || named.contains(it->path().filename())) continue;
        // UTA-0349: a bundle today's baker wrote is one it would reuse, record
        // or not.
        if (bakerOf(it->path()) == currentBaker) continue;
        unreachable.push_back(it->path());
    }
    std::ranges::sort(unreachable);
    return unreachable;
}

Result<std::string> readNotes(const std::filesystem::path& notes, std::string_view map) {
    return readText(fileFor(notes, map));
}

namespace {

/// A map's notes or marks file: `text`, or no file at all when `text` is
/// empty. Both writeNotes and writeMarks save through this.
Result<void> writeOrRemove(const std::filesystem::path& path, std::string_view text) {
    if (text.empty()) {
        std::error_code ec;
        std::filesystem::remove(path, ec);
        if (ec)
            return std::unexpected(Error(ErrorCode::IoFailure, "cannot remove " + fs::utf8(path) + ": " + ec.message()));
        return {};
    }
    return writeText(path, text);
}

} // namespace

Result<void> writeNotes(const std::filesystem::path& notes, std::string_view map, std::string_view text) {
    return writeOrRemove(fileFor(notes, map), text);
}

namespace {

constexpr std::string_view NAME_MARK = "name: ";
constexpr std::string_view DUPLICATE_MARK = "duplicate of: ";

/// One line of text: a value's line breaks would end its line in the file.
std::string oneLine(std::string_view value) {
    std::string out;
    for (const char c : value)
        if (c != '\n' && c != '\r') out += c;
    return out;
}

} // namespace

Result<MapMarks> readMarks(const std::filesystem::path& marks, std::string_view map) {
    UTA_TRY(const std::string text, readText(fileFor(marks, map)));
    MapMarks marked;
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t end = std::min(text.find('\n', at), text.size());
        std::string_view line = std::string_view(text).substr(at, end - at);
        if (line.ends_with('\r')) line.remove_suffix(1);
        if (line.starts_with(NAME_MARK)) marked.visualName = line.substr(NAME_MARK.size());
        if (line.starts_with(DUPLICATE_MARK)) marked.duplicateOf = line.substr(DUPLICATE_MARK.size());
        at = end + 1;
    }
    return marked;
}

Result<void> writeMarks(const std::filesystem::path& marks, std::string_view map, const MapMarks& marked) {
    std::string text;
    if (const std::string name = oneLine(marked.visualName); !name.empty())
        text += std::string(NAME_MARK) + name + "\n";
    if (const std::string duplicate = oneLine(marked.duplicateOf); !duplicate.empty())
        text += std::string(DUPLICATE_MARK) + duplicate + "\n";
    return writeOrRemove(fileFor(marks, map), text);
}

std::filesystem::path notesFile(const std::filesystem::path& notes, std::string_view map) {
    return fileFor(notes, map);
}

Result<void> appendNote(const std::filesystem::path& file, std::string_view line) {
    UTA_TRY(std::string text, readText(file));
    if (!text.empty() && text.back() != '\n') text += '\n';
    text += line;
    text += '\n';
    return writeText(file, text);
}

std::string withoutLastCharacter(std::string text) {
    if (text.empty()) return text;
    std::size_t end = text.size() - 1;
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) --end;
    text.erase(end);
    return text;
}

std::vector<std::string> wrapText(std::string_view text, std::size_t width) {
    width = std::max<std::size_t>(width, 1);
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (true) {
        const std::size_t newline = text.find('\n', start);
        std::string_view paragraph = text.substr(start, newline == std::string_view::npos ? text.npos : newline - start);
        do {
            if (paragraph.size() <= width) {
                lines.emplace_back(paragraph);
                break;
            }
            std::size_t cut = paragraph.rfind(' ', width);
            std::size_t resume = cut + 1;
            if (cut == std::string_view::npos || cut == 0) cut = resume = width;
            lines.emplace_back(paragraph.substr(0, cut));
            paragraph.remove_prefix(resume);
        } while (!paragraph.empty());
        if (newline == std::string_view::npos) break;
        start = newline + 1;
    }
    return lines;
}

} // namespace uta::client
