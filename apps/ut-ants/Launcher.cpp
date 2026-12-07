// The map launcher -- UTA-0170.
//
// One window drawn with SDL's own renderer and its built-in text, since menus
// proper are uui's and later. A picked map is baked by ut-bake, which reuses a
// bake it already made, and flown by a second ut-ants: the viewer is the same
// program given the bundle, and a crash in it leaves the launcher standing to
// record it. Both run on a worker thread, so the window keeps answering while
// a first bake takes its time.

#include "Launcher.h"

#include "MapList.h"
#include "core/FileSystem.h"
#include "core/Log.h"
#include "ugame/WeaponSet.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <functional>
#include <future>
#include <iostream>
#include <iterator>
#include <mutex>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

namespace uta::client {

std::string besideThisProgram(const char* name) {
    const char* const base = SDL_GetBasePath();
    // SDL's strings are UTF-8 both ways (UTA-0221).
    std::filesystem::path path = fs::pathFromUtf8(base != nullptr ? base : "") / name;
#ifdef _WIN32
    path += ".exe";
#endif
    return fs::utf8(path);
}

std::expected<ProgramAnswer, ProgramFailure> runToEnd(const char* const* argv) {
    SDL_Process* const process = SDL_CreateProcess(argv, true);
    if (process == nullptr) return std::unexpected(ProgramFailure{.reason = SDL_GetError()});
    std::size_t size = 0;
    int exitCode = -1;
    void* const bytes = SDL_ReadProcess(process, &size, &exitCode);
    std::optional<ProgramAnswer> answer;
    if (bytes != nullptr) answer = ProgramAnswer{std::string(static_cast<const char*>(bytes), size), exitCode};
    SDL_free(bytes);
    SDL_DestroyProcess(process);
    if (!answer) return std::unexpected(ProgramFailure{.started = true, .reason = SDL_GetError()});
    return std::move(*answer);
}

std::optional<WindowShape> startVideo(const Options& options) {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::cerr << "ut-ants: SDL did not start: " << SDL_GetError() << "\n";
        return std::nullopt;
    }
    if (options.gamepads && !SDL_InitSubSystem(SDL_INIT_GAMEPAD))
        std::cerr << "ut-ants: gamepads are off: " << SDL_GetError() << "\n";
    WindowShape shape;
    if (!options.windowed) {
        shape.flags |= SDL_WINDOW_FULLSCREEN;
        if (const SDL_DisplayMode* const desktop = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay())) {
            shape.width = desktop->w;
            shape.height = desktop->h;
        }
    }
    return shape;
}

namespace {

constexpr float GLYPH = static_cast<float>(SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE);
constexpr float ROW = GLYPH + 3.0f; ///< a text row, in unscaled pixels

/// The text scale's range for Ctrl and + or -. The starting scale, picked
/// from the window's height, is never below MIN_STARTING_SCALE, though a
/// player may still choose MIN_SCALE.
constexpr int MIN_SCALE = 1;
constexpr int MAX_SCALE = 12;
constexpr int MIN_STARTING_SCALE = 2;

/// `path` for a status line: the home directory as ~, so the part that says
/// where survives the line's width.
std::string shown(const std::filesystem::path& path) {
    std::string text = fs::utf8(path);
    for (const char* const variable : {"HOME", "USERPROFILE"}) {
        const char* const home = SDL_getenv(variable);
        if (home == nullptr || *home == '\0') continue;
        const std::string_view prefix(home);
        if (text.starts_with(prefix)) return "~" + text.substr(prefix.size());
    }
    return text;
}

/// One child process run to its end on a worker thread.
class Child {
public:
    Child() = default;
    Child(const Child&) = delete;
    Child& operator=(const Child&) = delete;
    ~Child() { stop(); }

    /// Start `args`. With `readOutput`, standard output is collected; without,
    /// the child shares this process's.
    void start(std::vector<std::string> args, bool readOutput) {
        stop();
        done_ = false;
        stopping_ = false;
        output_.clear();
        exitCode_ = -1;
        startError_.clear();
        worker_ = std::jthread([this, args = std::move(args), readOutput] {
            std::vector<const char*> argv;
            for (const std::string& arg : args) argv.push_back(arg.c_str());
            argv.push_back(nullptr);
            SDL_Process* const process = SDL_CreateProcess(argv.data(), readOutput);
            if (process == nullptr) {
                const std::scoped_lock lock(mutex_);
                startError_ = "could not run " + args.front() + ": " + SDL_GetError();
                std::cerr << "ut-ants: " << uta::sanitised(startError_) << "\n";
                done_ = true;
                return;
            }
            {
                // A stop() that came before this saw no process to kill, so
                // the kill is done here rather than waiting the child out.
                const std::scoped_lock lock(mutex_);
                process_ = process;
                if (stopping_) SDL_KillProcess(process, true);
            }
            int exitCode = -1;
            std::string output;
            if (readOutput) {
                std::size_t size = 0;
                if (void* const bytes = SDL_ReadProcess(process, &size, &exitCode)) {
                    output.assign(static_cast<const char*>(bytes), size);
                    SDL_free(bytes);
                }
            } else {
                SDL_WaitProcess(process, true, &exitCode);
            }
            {
                const std::scoped_lock lock(mutex_);
                process_ = nullptr;
                SDL_DestroyProcess(process);
                output_ = std::move(output);
                exitCode_ = exitCode;
            }
            done_ = true;
        });
    }

    [[nodiscard]] bool finished() const { return worker_.joinable() && done_; }

    /// The output and exit code, once finished; the child is then forgotten.
    std::pair<std::string, int> collect() {
        worker_.join();
        const std::scoped_lock lock(mutex_);
        return {std::move(output_), exitCode_};
    }

    /// Why the child never started, once finished; empty when it did. Its exit
    /// code is then -1, which a child that ran can also return.
    [[nodiscard]] std::string startError() {
        const std::scoped_lock lock(mutex_);
        return startError_;
    }

    /// Kill a running child and wait for its thread.
    void stop() {
        if (!worker_.joinable()) return;
        {
            const std::scoped_lock lock(mutex_);
            stopping_ = true;
            if (process_ != nullptr) SDL_KillProcess(process_, true);
        }
        worker_.join();
    }

private:
    std::jthread worker_;
    std::mutex mutex_;
    SDL_Process* process_ = nullptr;
    bool stopping_ = false; ///< under mutex_
    std::atomic<bool> done_ = false;
    std::string output_;
    int exitCode_ = -1;
    std::string startError_;
};

/// UTA-0179: the maps UT99's own lists offer, by the game types ut-bake reads
/// from the install. When ut-bake gives no answer every map is listed, and
/// `note` says so, since a movie such as CityIntro then opens to black.
/// UTA-0208: the same run names today's baker, kept in `bakerVersion`.
std::vector<MapFile> offeredMaps(const std::filesystem::path& install, std::string& note,
                                 std::string& bakerVersion) {
    std::vector<MapFile> maps = listMaps(install);
    const std::string baker = besideThisProgram("ut-bake");
    const std::string installText = fs::utf8(install);
    const char* const argv[] = {baker.c_str(), "--game-types", installText.c_str(), nullptr};
    std::optional<std::vector<std::string>> prefixes;
    if (const auto answer = runToEnd(argv)) {
        prefixes = readMapPrefixes(answer->output, answer->exitCode);
        bakerVersion = readBakerVersion(answer->output);
    }
    if (!prefixes) {
        note = "ut-bake could not list the game types, so every file in Maps is shown. ";
        return maps;
    }
    return playableMaps(std::move(maps), *prefixes);
}

/// UTA-0478 SS 4.6 item 4: runs ut-bake to the end for the weapon set's sound
/// bundle, baked into `bakes` or found already there, for the viewer's
/// --sounds. Blocks for the whole run, so call it off the UI thread. Empty,
/// having said why on standard error, when ut-bake gives none: a map then
/// opens with its own sounds alone.
std::filesystem::path bakeWeaponSounds(const std::filesystem::path& install, const std::filesystem::path& bakes) {
    const std::string baker = besideThisProgram("ut-bake");
    const std::string installText = fs::utf8(install);
    const std::string bakesText = fs::utf8(bakes);
    const std::string weapons = fs::utf8(uta::ugame::shippedDirectory() / "stock.weapons");
    const char* const argv[] = {baker.c_str(), "--install", installText.c_str(), "--out", bakesText.c_str(),
                                "--weapon-sounds", weapons.c_str(), nullptr};
    BakeAnswer answer;
    answer.failure = "could not run ut-bake";
    if (const auto ran = runToEnd(argv)) answer = readBakeAnswer(ran->output, ran->exitCode);
    if (answer.baked) return answer.path;
    std::cerr << "ut-ants: the weapon sounds did not bake: " << uta::sanitised(answer.failure) << "\n";
    return {};
}

enum class Focus { List, Name, Duplicate, Notes }; // Tab's order; UTA-0386 added the middle two
/// How many stops Tab cycles through: Notes is the last. Shift+Tab steps
/// FOCUS_STOPS - 1 forward, which is one back.
constexpr int FOCUS_STOPS = static_cast<int>(Focus::Notes) + 1;
enum class Busy { No, Baking, Viewing };

class Launcher {
public:
    Launcher(const Options& options, LauncherPaths paths, SDL_Window* window, SDL_Renderer* renderer)
        : options_(options), paths_(std::move(paths)), window_(window), renderer_(renderer) {
        std::string note;
        maps_ = offeredMaps(options.install, note, bakerVersion_);
        // UTA-0251: a bake today's baker will never look for only fills the disk.
        std::size_t removed = 0;
        for (const std::filesystem::path& bake : unreachableBakes(paths_.bakes, paths_.results, bakerVersion_)) {
            std::error_code ec;
            if (std::filesystem::remove(bake, ec)) ++removed;
        }
        if (removed != 0) note += "Baked maps from an older baker removed: " + std::to_string(removed) + ". ";
        // UTA-0590: on a worker, so the list draws while it runs. Started
        // after the removals above, which work in the same directory.
        soundsBaking_ = std::async(std::launch::async, bakeWeaponSounds, options.install, paths_.bakes);
        results_.reserve(maps_.size());
        for (const MapFile& map : maps_) results_.push_back(readResult(paths_.results, map.name));
        // UTA-0386: every map's marks, so the list can show them. One that
        // cannot be read shows none, and is not editable (loadSelectedMap).
        marks_.reserve(maps_.size());
        for (const MapFile& map : maps_) marks_.push_back(readMarks(paths_.marks, map.name).value_or(MapMarks{}));
        refilter();
        int height = 0;
        SDL_GetWindowSizeInPixels(window_, nullptr, &height);
        // Readable at any desktop size.
        scale_ = std::clamp(static_cast<int>(height / 360.0 + 0.5), MIN_STARTING_SCALE, MAX_SCALE);
        status_ = note + "Notes are saved in " + shown(paths_.notes) + ", marks in " + shown(paths_.marks);
    }

    int run() {
        while (!quit_) {
            SDL_Event event;
            if (SDL_WaitEventTimeout(&event, busy_ == Busy::No ? 250 : 50)) {
                handle(event);
                while (SDL_PollEvent(&event)) handle(event);
            }
            if (busy_ != Busy::No && child_.finished()) finishChild();
            if (busy_ != Busy::Viewing) draw();
        }
        child_.stop();
        return EXIT_OK;
    }

private:
    // --- state ---

    [[nodiscard]] const MapFile* selected() const {
        return shown_.empty() ? nullptr : &maps_[shown_[selection_]];
    }

    void refilter() {
        const std::string previous = selected() != nullptr ? selected()->name : std::string();
        shown_ = filterMaps(maps_, filter_);
        selection_ = 0;
        for (std::size_t i = 0; i < shown_.size(); ++i) {
            if (maps_[shown_[i]].name == previous) selection_ = i;
        }
        loadSelectedMap();
    }

    /// The selected map's notes and marks, read when the selection moves to
    /// another map.
    void loadSelectedMap() {
        const MapFile* const map = selected();
        const std::string name = map != nullptr ? map->name : std::string();
        if (name == loadedMap_) return;
        loadedMap_ = name;
        notes_.clear();
        notesOnDisk_.clear();
        notesReadable_ = true;
        marksReadable_ = true;
        if (map == nullptr) return;
        std::string unread; // both failures are shown, not just the last
        if (auto read = readMarks(paths_.marks, name)) {
            marks_[shown_[selection_]] = std::move(*read);
        } else {
            marksReadable_ = false; // editing would write over marks this could not see
            unread = "The marks could not be read, so they are not editable: " +
                     std::string(read.error().message());
        }
        if (auto read = readNotes(paths_.notes, name)) {
            notes_ = std::move(*read);
            notesOnDisk_ = notes_;
        } else {
            // Editing would write empty notes over the ones that are there.
            notesReadable_ = false;
            if (!unread.empty()) unread += " ";
            unread += "The notes could not be read, so they are not editable: " +
                      std::string(read.error().message());
        }
        if (!unread.empty()) status_ = std::move(unread);
    }

    void move(long by) {
        if (shown_.empty()) return;
        const long last = static_cast<long>(shown_.size()) - 1;
        selection_ = static_cast<std::size_t>(std::clamp(static_cast<long>(selection_) + by, 0L, last));
        loadSelectedMap();
    }

    void editNotes(std::string text) {
        if (loadedMap_.empty() || !notesReadable_) return;
        // Every keystroke writes the whole text, so a second launcher -- or the
        // viewer's P -- writing the same file would be saved over unseen.
        // Read it again instead, and drop this keystroke.
        auto disk = readNotes(paths_.notes, loadedMap_);
        if (!disk) {
            // Unreadable is not empty: writing now would replace notes this
            // could not see (MapList.h, readNotes; UTA-0372).
            status_ = "The notes could not be read again, so this keystroke was not saved: "
                      + uta::sanitised(disk.error().message());
            return;
        }
        if (*disk != notesOnDisk_) {
            notes_ = std::move(*disk);
            notesOnDisk_ = notes_;
            status_ = "The notes were changed elsewhere, so they were read again.";
            return;
        }
        notes_ = std::move(text);
        if (const auto saved = writeNotes(paths_.notes, loadedMap_, notes_); !saved)
            status_ = "The notes did not save: " + std::string(saved.error().message());
        else
            notesOnDisk_ = notes_;
    }

    /// UTA-0386: save the selected map's marks as `next`, as editNotes saves
    /// notes: read again first, and drop the keystroke if they changed elsewhere.
    void editMarks(const MapMarks& next) {
        if (loadedMap_.empty() || !marksReadable_) return;
        MapMarks& shownMarks = marks_[shown_[selection_]];
        auto disk = readMarks(paths_.marks, loadedMap_);
        if (!disk) {
            status_ = "The marks could not be read again, so this keystroke was not saved: "
                      + uta::sanitised(disk.error().message());
            return;
        }
        if (*disk != shownMarks) {
            shownMarks = std::move(*disk);
            status_ = "The marks were changed elsewhere, so they were read again.";
            return;
        }
        if (const auto saved = writeMarks(paths_.marks, loadedMap_, next); !saved)
            status_ = "The marks did not save: " + std::string(saved.error().message());
        else
            shownMarks = next;
    }

    /// UTA-0386: the mark the focus is on, or none.
    [[nodiscard]] std::string MapMarks::* focusedMark() const {
        if (focus_ == Focus::Name) return &MapMarks::visualName;
        if (focus_ == Focus::Duplicate) return &MapMarks::duplicateOf;
        return nullptr;
    }

    void editFocusedMark(const std::function<std::string(const std::string&)>& change) {
        const auto mark = focusedMark();
        if (mark == nullptr || selected() == nullptr) return;
        MapMarks next = marks_[shown_[selection_]];
        next.*mark = change(next.*mark);
        editMarks(next);
    }

    void record(const std::string& map, const MapResult& result) {
        for (std::size_t i = 0; i < maps_.size(); ++i) {
            if (maps_[i].name == map) results_[i] = result;
        }
        if (const auto written = writeResult(paths_.results, map, result); !written)
            std::cerr << "ut-ants: " << uta::sanitised(written.error().message()) << "\n";
    }

    // --- opening a map ---

    /// UTA-0478's --sounds, once the constructor's bake has ended.
    const std::filesystem::path& soundsBundle() {
        if (soundsBaking_.valid()) soundsBundle_ = soundsBaking_.get();
        return soundsBundle_;
    }

    /// `fit`: UTA-0245's --fit-budget, only ever on the player's request.
    void open(bool fit = false) {
        const MapFile* const map = selected();
        if (map == nullptr || busy_ != Busy::No) return;
        opening_ = map->name;
        // UTA-0220: the map as the baker is about to read it.
        openingStamp_ = mapStampOf(map->path);
        openingRecipeStamp_ = recipeStampOf(map->path); // UTA-0287: what ut-bake will take
        (void)soundsBundle(); // one ut-bake at a time, as before UTA-0590
        busy_ = Busy::Baking;
        started_ = SDL_GetTicks();
        std::vector<std::string> args{besideThisProgram("ut-bake"), "--install", fs::utf8(options_.install), "--out",
                                      fs::utf8(paths_.bakes)};
        if (fit) args.emplace_back("--fit-budget");
        args.push_back(fs::utf8(map->path));
        child_.start(std::move(args), true);
    }

    void finishChild() {
        auto [output, exitCode] = child_.collect();
        const std::string startError = child_.startError();
        if (busy_ == Busy::Baking) {
            const BakeAnswer answer = readBakeAnswer(output, exitCode);
            if (!answer.baked) {
                record(opening_, {.failed = true, .failure = startError.empty() ? answer.failure : startError});
                status_ = answer.overBudget && startError.empty()
                              ? opening_ + " needs more texture memory than the budget. "
                                           "Ctrl+F opens it with smaller textures."
                              : opening_ + " did not bake.";
                busy_ = Busy::No;
                return;
            }
            record(opening_, {.bakerVersion = answer.bakerVersion,
                              .bundle = answer.path,
                              .mapStamp = openingStamp_,
                              .recipeStamp = openingRecipeStamp_});
            std::vector<std::string> args{besideThisProgram("ut-ants")};
            std::ranges::move(inheritedArguments(options_), std::back_inserter(args)); // UTA-0422, Cli.h
            args.emplace_back("--notes"); // UTA-0190: P writes the camera there
            args.push_back(fs::utf8(notesFile(paths_.notes, opening_)));
            // UTA-0191: the report is the only place the baker version appears,
            // and it is gone once this answer is dropped. A cached verdict
            // carries it too, so a map opened a second time is described as
            // fully as the first.
            if (!answer.bakerVersion.empty()) {
                args.emplace_back("--baker-version");
                args.push_back(answer.bakerVersion);
            }
            if (!soundsBundle().empty()) {
                args.emplace_back("--sounds"); // UTA-0478
                args.push_back(fs::utf8(soundsBundle()));
            }
            args.push_back(fs::utf8(options_.install));
            args.push_back(fs::utf8(answer.path));
            busy_ = Busy::Viewing;
            SDL_HideWindow(window_);
            child_.start(std::move(args), false);
            return;
        }

        // Back from the viewer: straight to the notes, which is what it was for.
        if (!startError.empty()) {
            record(opening_, {.failed = true, .failure = "it baked, but the viewer " + startError});
        } else if (exitCode != 0) {
            record(opening_, {.failed = true,
                              .failure = "it baked, but the viewer stopped with exit code " +
                                         std::to_string(exitCode)});
        }
        busy_ = Busy::No;
        // UTA-0190: the viewer may have added to the notes, so read them again
        // rather than keep the copy a later keystroke would save over them.
        loadedMap_.clear();
        loadSelectedMap();
        focus_ = Focus::Notes;
        status_ = "Back from " + opening_ + ". Notes are saved in " + shown(paths_.notes);
        SDL_ShowWindow(window_);
        SDL_RaiseWindow(window_);
    }

    // --- input ---

    void handle(const SDL_Event& event) {
        if (event.type == SDL_EVENT_QUIT) {
            quit_ = true;
            return;
        }
        if (event.type == SDL_EVENT_GAMEPAD_ADDED) {
            // SDL keeps the handle: REMOVED below finds it again by its ID, and
            // SDL_Quit closes any still open. The viewer reports a pad that
            // did not open (main.cpp's Gamepads), and so does this.
            if (SDL_GetGamepadFromID(event.gdevice.which) == nullptr && SDL_OpenGamepad(event.gdevice.which) == nullptr)
                std::cerr << "ut-ants: a gamepad did not open: " << SDL_GetError() << "\n";
            return;
        }
        if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
            if (SDL_Gamepad* const pad = SDL_GetGamepadFromID(event.gdevice.which)) SDL_CloseGamepad(pad);
            return;
        }
        if (busy_ != Busy::No) return; // nothing is picked while a map is baking or open

        switch (event.type) {
        case SDL_EVENT_KEY_DOWN: key(event.key); break;
        case SDL_EVENT_TEXT_INPUT:
            // Ctrl's keys are commands (key() above): Ctrl and + must not also type a +.
            if ((SDL_GetModState() & SDL_KMOD_CTRL) != 0) break;
            if (focus_ == Focus::Notes) {
                editNotes(notes_ + event.text.text);
            } else if (focusedMark() != nullptr) {
                editFocusedMark([&](const std::string& mark) { return mark + event.text.text; });
            } else {
                filter_ += event.text.text;
                refilter();
            }
            break;
        case SDL_EVENT_MOUSE_WHEEL:
            if (event.wheel.y != 0) move(event.wheel.y > 0 ? -3 : 3); // a sideways scroll moves nothing
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            focus_ = Focus::List; // a pad cannot type, so it only ever drives the list
            if (event.gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_UP) move(-1);
            if (event.gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_DOWN) move(1);
            if (event.gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_LEFT) move(-pageRows());
            if (event.gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_RIGHT) move(pageRows());
            if (event.gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH) open();
            break;
        default: break;
        }
    }

    void key(const SDL_KeyboardEvent& key) {
        if ((key.mod & SDL_KMOD_CTRL) != 0) {
            if (key.key == SDLK_EQUALS || key.key == SDLK_PLUS || key.key == SDLK_KP_PLUS)
                scale_ = std::min(scale_ + 1, MAX_SCALE);
            if (key.key == SDLK_MINUS || key.key == SDLK_KP_MINUS) scale_ = std::max(scale_ - 1, MIN_SCALE);
            // UTA-0245. From the list only, as Enter opens only from there:
            // in a text field the player is typing, not picking.
            if (key.key == SDLK_F && focus_ == Focus::List) open(true);
            return;
        }
        if (key.key == SDLK_TAB) {
            // UTA-0386: list, name, duplicate, notes, and round; Shift goes back.
            const int step = (key.mod & SDL_KMOD_SHIFT) != 0 ? FOCUS_STOPS - 1 : 1;
            focus_ = static_cast<Focus>((static_cast<int>(focus_) + step) % FOCUS_STOPS);
            return;
        }
        if (focusedMark() != nullptr) {
            if (key.key == SDLK_ESCAPE) focus_ = Focus::List;
            if (key.key == SDLK_BACKSPACE) editFocusedMark([](const std::string& mark) { return withoutLastCharacter(mark); });
            if (key.key == SDLK_RETURN || key.key == SDLK_KP_ENTER)
                focus_ = focus_ == Focus::Name ? Focus::Duplicate : Focus::Notes;
            return;
        }
        if (focus_ == Focus::Notes) {
            if (key.key == SDLK_ESCAPE) focus_ = Focus::List;
            if (key.key == SDLK_BACKSPACE) editNotes(withoutLastCharacter(notes_));
            if (key.key == SDLK_RETURN || key.key == SDLK_KP_ENTER) editNotes(notes_ + "\n");
            return;
        }
        switch (key.key) {
        case SDLK_ESCAPE: quit_ = true; break;
        case SDLK_UP: move(-1); break;
        case SDLK_DOWN: move(1); break;
        case SDLK_PAGEUP: move(-pageRows()); break;
        case SDLK_PAGEDOWN: move(pageRows()); break;
        case SDLK_HOME: move(-static_cast<long>(shown_.size())); break;
        case SDLK_END: move(static_cast<long>(shown_.size())); break;
        case SDLK_BACKSPACE:
            if (!filter_.empty()) {
                filter_ = withoutLastCharacter(filter_);
                refilter();
            }
            break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER: open(); break;
        default: break;
        }
    }

    // --- drawing ---

    struct Grid {
        int columns = 0;
        int rows = 0;
    };

    [[nodiscard]] Grid grid() const {
        int width = 0, height = 0;
        SDL_GetRenderOutputSize(renderer_, &width, &height);
        return {static_cast<int>(width / (GLYPH * static_cast<float>(scale_))),
                static_cast<int>(height / (ROW * static_cast<float>(scale_)))};
    }

    /// UTA-0378: the disclaimer as drawn above the status line, wrapped, never clipped.
    [[nodiscard]] static std::vector<std::string> disclaimer(const Grid& g) {
        return wrapText(DISCLAIMER, static_cast<std::size_t>(std::max(g.columns - 2, 20)));
    }

    static constexpr int LIST_TOP = 3; ///< the title, the hint, and a blank row

    /// The rows the list box shows: below LIST_TOP, above the disclaimer, the
    /// status line and a blank row.
    [[nodiscard]] static int listRows(const Grid& g) {
        return std::max(1, g.rows - LIST_TOP - 2 - static_cast<int>(disclaimer(g).size()));
    }

    /// PageUp and PageDown's step: one row short of the list, so the row at
    /// the edge stays in view as context.
    [[nodiscard]] long pageRows() const { return std::max(1, listRows(grid()) - 1); }

    void colour(Uint8 r, Uint8 g, Uint8 b) { SDL_SetRenderDrawColor(renderer_, r, g, b, SDL_ALPHA_OPAQUE); }

    void text(int column, int row, std::string_view line) {
        const std::string owned(line);
        SDL_RenderDebugText(renderer_, static_cast<float>(column) * GLYPH, static_cast<float>(row) * ROW + 1.0f,
                            owned.c_str());
    }

    void box(int column, int row, int columns, int rows) {
        const SDL_FRect rect{static_cast<float>(column) * GLYPH - 3.0f, static_cast<float>(row) * ROW - 2.0f,
                             static_cast<float>(columns) * GLYPH + 6.0f, static_cast<float>(rows) * ROW + 3.0f};
        SDL_RenderRect(renderer_, &rect);
    }

    static std::string clipped(std::string_view line, int width) {
        if (width <= 0) return {};
        if (line.size() <= static_cast<std::size_t>(width)) return std::string(line);
        return std::string(line.substr(0, static_cast<std::size_t>(std::max(width - 3, 0)))) + "...";
    }

    void draw() {
        SDL_SetRenderScale(renderer_, static_cast<float>(scale_), static_cast<float>(scale_));
        colour(18, 18, 24);
        SDL_RenderClear(renderer_);
        const Grid g = grid();

        colour(235, 235, 235);
        text(1, 0,
             clipped("UT_Ants maps - " + std::to_string(shown_.size()) + " of " + std::to_string(maps_.size()) +
                         " shown.  Filter: " + filter_ + (focus_ == Focus::List ? "_" : ""),
                     g.columns - 2));
        colour(170, 170, 185);
        text(1, 1,
             clipped(busy_ == Busy::Baking ? "Baking - please wait."
                     : focus_ == Focus::List
                         ? "Up/Down: pick  Type: filter  Enter: open  Tab: fields  Ctrl+/-: size  Esc: quit"
                     : focus_ == Focus::Name
                         ? "Type the map's visual name. Enter or Tab: next  Esc: list"
                     : focus_ == Focus::Duplicate
                         ? "Type the map this may copy. Enter or Tab: next  Esc: list"
                         : "Type your notes; they save as you type. Tab or Esc: back to the list.",
                     g.columns - 2));

        const std::vector<std::string> notice = disclaimer(g);
        const int disclaimerRows = static_cast<int>(notice.size());

        const int listWidth = std::clamp(g.columns / 2, 20, 46);
        const int visible = listRows(g);
        drawList(1, LIST_TOP, listWidth, visible);
        drawDetails(listWidth + 3, LIST_TOP, g.columns - listWidth - 4, visible);

        colour(120, 120, 135);
        for (int i = 0; i < disclaimerRows; ++i) text(1, g.rows - 1 - disclaimerRows + i, notice[i]);

        colour(170, 170, 185);
        std::string bottom = status_;
        if (busy_ == Busy::Baking) {
            bottom = "Baking " + opening_ + ": " + std::to_string((SDL_GetTicks() - started_) / 1000) +
                     " s. A first bake can take a minute.";
        }
        text(1, g.rows - 1, clipped(bottom, g.columns - 2));
        SDL_RenderPresent(renderer_);
    }

    void drawList(int column, int row, int width, int rows) {
        if (focus_ == Focus::List) colour(120, 150, 220);
        else colour(70, 70, 85);
        box(column, row, width, rows);
        if (shown_.empty()) {
            colour(170, 170, 185);
            text(column, row, maps_.empty() ? "No maps in this install." : "No map matches the filter.");
            return;
        }
        if (selection_ < listTop_) listTop_ = selection_;
        if (selection_ >= listTop_ + static_cast<std::size_t>(rows)) listTop_ = selection_ + 1 - rows;
        listTop_ = std::min(listTop_, shown_.size() > static_cast<std::size_t>(rows) ? shown_.size() - rows : 0);

        for (int i = 0; i < rows && listTop_ + i < shown_.size(); ++i) {
            const std::size_t index = shown_[listTop_ + i];
            const bool isSelected = listTop_ + i == selection_;
            if (isSelected) {
                colour(50, 80, 140);
                const SDL_FRect bar{static_cast<float>(column) * GLYPH - 2.0f,
                                    static_cast<float>(row + i) * ROW - 1.0f,
                                    static_cast<float>(width) * GLYPH + 4.0f, ROW};
                SDL_RenderFillRect(renderer_, &bar);
            }
            const std::optional<MapResult>& result = results_[index];
            // UTA-0208: a stale bake is not called baked. It bakes again when picked.
            std::string_view tag;
            if (result)
                tag = result->failed                                            ? "FAILED"
                      : isCurrentBake(*result, bakerVersion_, maps_[index].path) ? "baked"
                                                                                : "";
            // UTA-0386: the visual name beside the file's, and amber for a
            // possible duplicate.
            const MapMarks& marked = marks_[index];
            if (marked.duplicateOf.empty()) colour(235, 235, 235);
            else colour(240, 190, 90);
            const std::string label =
                marked.visualName.empty() ? maps_[index].name : maps_[index].name + " - " + marked.visualName;
            // Room for the longest tag, "FAILED", and a space before it.
            constexpr int TAG_ROOM = static_cast<int>(std::string_view("FAILED").size()) + 1;
            text(column, row + i, clipped(label, width - TAG_ROOM));
            if (!tag.empty()) {
                if (result->failed) colour(245, 120, 110);
                else colour(130, 210, 130);
                text(column + width - static_cast<int>(tag.size()), row + i, tag);
            }
        }
    }

    void drawDetails(int column, int row, int width, int rows) {
        const MapFile* const map = selected();
        if (map == nullptr || width < 10) return;
        const std::optional<MapResult>& result = results_[shown_[selection_]];

        colour(235, 235, 235);
        text(column, row, clipped(map->name, width));
        int line = row + 1;
        const auto paragraph = [&](const std::string& words) {
            for (const std::string& part : wrapText(words, static_cast<std::size_t>(width))) {
                if (line >= row + rows) return;
                text(column, line++, part);
            }
        };
        if (!result) {
            colour(170, 170, 185);
            paragraph("Not baked yet. Enter bakes it, which can take a minute, then opens it.");
        } else if (result->failed) {
            colour(245, 120, 110);
            paragraph("Failed: " + result->failure);
        } else if (const BakeState state = bakeState(*result, bakerVersion_, map->path); state == BakeState::Current) {
            colour(130, 210, 130);
            paragraph("Baked. Enter opens it.");
        } else {
            // UTA-0220: say why it must be baked again, not only that it must.
            colour(170, 170, 185);
            const char* const why = state == BakeState::BakerUnknown ? "ut-bake did not say its version"
                                    : state == BakeState::OlderBaker ? "Baked by an older ut-bake"
                                    : state == BakeState::BundleGone ? "Its baked copy is gone (a cleared cache?)"
                                    : state == BakeState::RecipeChanged
                                        ? "Its recipe changed since it was baked"
                                        : "The map changed since it was baked";
            paragraph(std::string(why) + ", so it must be baked again. Enter bakes it, which can take a minute, "
                      "then opens it.");
        }
        line += 1;

        // UTA-0386: the two marks, one line each.
        const MapMarks& marked = marks_[shown_[selection_]];
        const auto field = [&](const char* label, const std::string& value, Focus on) {
            if (line + 1 >= row + rows) return;
            colour(235, 235, 235);
            text(column, line++, label);
            if (focus_ == on) colour(120, 150, 220);
            else colour(70, 70, 85);
            box(column, line, width, 1);
            if (on == Focus::Duplicate && !value.empty()) colour(240, 190, 90);
            else colour(235, 235, 235);
            const std::string shownValue = value + (focus_ == on ? "_" : "");
            // The end of a long value, where the typing is.
            text(column, line++,
                 shownValue.size() > static_cast<std::size_t>(width)
                     ? shownValue.substr(shownValue.size() - static_cast<std::size_t>(width))
                     : shownValue);
            line += 1;
        };
        field("Visual name:", marked.visualName, Focus::Name);
        field("Possible duplicate of:", marked.duplicateOf, Focus::Duplicate);

        colour(235, 235, 235);
        text(column, line++, "Notes:");
        const int notesTop = line;
        const int notesRows = row + rows - notesTop;
        if (notesRows < 1) return;
        if (focus_ == Focus::Notes) colour(120, 150, 220);
        else colour(70, 70, 85);
        box(column, notesTop, width, notesRows);

        std::vector<std::string> lines = wrapText(notes_ + (focus_ == Focus::Notes ? "_" : ""),
                                                  static_cast<std::size_t>(width));
        const std::size_t first = lines.size() > static_cast<std::size_t>(notesRows) ? lines.size() - notesRows : 0;
        colour(235, 235, 235);
        for (std::size_t i = first; i < lines.size(); ++i) text(column, notesTop + static_cast<int>(i - first), lines[i]);
    }

    const Options& options_;
    const LauncherPaths paths_;
    SDL_Window* const window_;
    SDL_Renderer* const renderer_;

    std::vector<MapFile> maps_; // set once, by the constructor
    std::vector<std::optional<MapResult>> results_;
    std::future<std::filesystem::path> soundsBaking_; ///< UTA-0590: soundsBundle_, until it is read
    std::filesystem::path soundsBundle_; ///< UTA-0478: the viewer's --sounds; empty when it did not bake
    std::string bakerVersion_; ///< UTA-0208: today's baker; empty when ut-bake gave none
    std::vector<std::size_t> shown_;
    std::size_t selection_ = 0;
    std::size_t listTop_ = 0;
    std::string filter_;
    std::string loadedMap_; ///< whose notes and marks are loaded; editMarks saves under it too
    std::string notes_;
    std::string notesOnDisk_; ///< what this window last read from or wrote to the notes file
    bool notesReadable_ = true; ///< false when the file is there and could not be read
    std::vector<MapMarks> marks_; ///< UTA-0386: one per map in maps_
    bool marksReadable_ = true;   ///< false when the selected map's marks file could not be read
    Focus focus_ = Focus::List;
    int scale_ = 2;
    std::string status_;
    bool quit_ = false;

    Busy busy_ = Busy::No;
    std::string opening_;
    std::string openingStamp_; ///< UTA-0220: mapStampOf the map when its bake began
    std::string openingRecipeStamp_; ///< UTA-0287: recipeStampOf the map when its bake began
    Uint64 started_ = 0;
    Child child_;
};

} // namespace

int runLauncher(const Options& options) {
    const auto paths = launcherPaths();
    if (!paths) {
        std::cerr << "ut-ants: the launcher has nowhere to keep bakes and notes: " << uta::sanitised(paths.error().message()) << "\n";
        return EXIT_FAILED;
    }
    const std::optional<WindowShape> shape = startVideo(options);
    if (!shape) return EXIT_FAILED;
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    if (!SDL_CreateWindowAndRenderer("UT_Ants maps", shape->width, shape->height, shape->flags, &window, &renderer)) {
        std::cerr << "ut-ants: SDL could not open the launcher's window: " << SDL_GetError() << "\n";
        SDL_Quit();
        return EXIT_FAILED;
    }
    SDL_SetRenderVSync(renderer, 1);
    SDL_StartTextInput(window);
    SDL_SyncWindow(window);

    int status = EXIT_FAILED;
    {
        Launcher launcher(options, *paths, window, renderer);
        status = launcher.run();
    }
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return status;
}

} // namespace uta::client
