// The map launcher -- UTA-0170.
//
// One window drawn with SDL's own renderer (Painter.h), since menus proper are
// uui's and later. A picked map is baked by ut-bake, which reuses a
// bake it already made, and flown by a second ut-ants: the viewer is the same
// program given the bundle, and a crash in it leaves the launcher standing to
// record it. Both run on a worker thread, so the window keeps answering while
// a first bake takes its time.

#include "Launcher.h"

#include "Font.h"
#include "MapList.h"
#include "Painter.h"
#include "core/FileSystem.h"
#include "core/Log.h"
#include "ugame/WeaponSet.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <iostream>
#include <iterator>
#include <mutex>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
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

// UTA-0184: the drawing's lengths are in units, of which one is as many of the
// output's pixels as the text scale. The launcher's first text was 7 units tall,
// wide and heavy, and the user reads that size. TEXT's capitals are 8, to be no
// harder to read for being narrower, and nothing is drawn smaller.
constexpr float TEXT = 12.0f;
constexpr float TITLE = 17.0f;
constexpr float LINE = 15.0f;         ///< one line of running text
constexpr float LIST_ROW = 17.0f;     ///< one map
constexpr float FIELD_HEIGHT = 19.0f; ///< the search box, a mark's box and the button
constexpr float MARGIN = 8.0f;        ///< round the window, between its parts and inside the card
constexpr float GAP = 5.0f;           ///< between things that belong together
constexpr float ROUND = 5.0f;         ///< a corner's radius
constexpr float LABEL = LINE + 2.0f;  ///< a label's line, clear of the ring round the box below it

constexpr SDL_Color BACKDROP{14, 17, 23, SDL_ALPHA_OPAQUE};
constexpr SDL_Color CARD{24, 29, 38, SDL_ALPHA_OPAQUE};
constexpr SDL_Color FIELD{37, 44, 57, SDL_ALPHA_OPAQUE};
constexpr SDL_Color PICKED{35, 70, 143, SDL_ALPHA_OPAQUE};     ///< the picked map, when keys move it
constexpr SDL_Color PICKED_IDLE{46, 55, 72, SDL_ALPHA_OPAQUE}; ///< and when they type in a field
constexpr SDL_Color ACCENT{122, 176, 255, SDL_ALPHA_OPAQUE};   ///< where the keys go, and the button
constexpr SDL_Color INK{240, 243, 248, SDL_ALPHA_OPAQUE};
constexpr SDL_Color QUIET{180, 190, 206, SDL_ALPHA_OPAQUE};
constexpr SDL_Color GOOD{140, 226, 156, SDL_ALPHA_OPAQUE};
constexpr SDL_Color BAD{255, 150, 140, SDL_ALPHA_OPAQUE};
constexpr SDL_Color DOUBT{245, 196, 98, SDL_ALPHA_OPAQUE}; ///< a possible duplicate

/// The text scale's range for Ctrl and + or -. The starting scale, picked
/// from the window's height, is never below MIN_STARTING_SCALE, though a
/// player may still choose MIN_SCALE.
constexpr int MIN_SCALE = 1;
constexpr int MAX_SCALE = 12;
constexpr int MIN_STARTING_SCALE = 2;

/// How long the typing pauses before it is saved.
constexpr Uint64 SAVE_PAUSE_MS = 500;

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

/// UTA-0478 SS 4.6 item 4: the ut-bake run for the weapon set's sound bundle,
/// baked into `bakes` or found already there, for the viewer's --sounds.
std::vector<std::string> weaponSoundsRun(const Options& options, const std::filesystem::path& bakes) {
    const std::filesystem::path set =
        options.weapons.empty() ? uta::ugame::shippedDirectory() / "stock.weapons" : options.weapons;
    return {besideThisProgram("ut-bake"), "--install", fs::utf8(options.install), "--out", fs::utf8(bakes),
            "--weapon-sounds", fs::utf8(set)};
}

/// The bundle a finished weaponSoundsRun gave. Empty, having said why on
/// standard error, when it gave none: a map then opens with its own sounds
/// alone.
std::filesystem::path weaponSoundsOf(Child& ran) {
    const auto [output, exitCode] = ran.collect();
    BakeAnswer answer = readBakeAnswer(output, exitCode);
    if (const std::string error = ran.startError(); !error.empty()) answer.failure = error;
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
        : options_(options), paths_(std::move(paths)), window_(window), renderer_(renderer), painter_(renderer) {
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
        sounds_.start(weaponSoundsRun(options, paths_.bakes), true);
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
            if (saveAt_ != 0 && SDL_GetTicks() >= saveAt_) saveEdits();
            if (sounds_.finished()) {
                soundsBundle_ = weaponSoundsOf(sounds_);
                soundsBaking_ = false;
            }
            if (bakeWaits_) {
                if (!soundsBaking_) startBake();
            } else if (busy_ != Busy::No && child_.finished()) {
                finishChild();
            }
            if (quit_ && !saveEdits() && !quitWarned_) {
                // The first try to leave shows why; a second one leaves.
                std::cerr << "ut-ants: " << uta::sanitised(status_) << "\n";
                status_ += " Quit again to leave without saving.";
                quitWarned_ = true;
                quit_ = false;
            }
            if (busy_ != Busy::Viewing) draw();
        }
        sounds_.stop();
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
        if (!saveEdits()) { // the map being left: stay, with what was typed
            keepLoadedMap();
            return;
        }
        loadedMap_ = name;
        notes_.clear();
        notesOnDisk_.clear();
        notesReadable_ = true;
        marksReadable_ = true;
        if (map == nullptr) return;
        loadedIndex_ = shown_[selection_];
        std::string unread; // both failures are shown, not just the last
        if (auto read = readMarks(paths_.marks, name)) {
            marks_[loadedIndex_] = std::move(*read);
            marksOnDisk_ = marks_[loadedIndex_];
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

    /// Selects the loaded map again, dropping a filter that hides it.
    void keepLoadedMap() {
        if (std::ranges::find(shown_, loadedIndex_) == shown_.end()) {
            filter_.clear();
            shown_ = filterMaps(maps_, filter_);
        }
        selection_ = static_cast<std::size_t>(std::ranges::find(shown_, loadedIndex_) - shown_.begin());
    }

    void move(long by) {
        if (shown_.empty()) return;
        const long last = static_cast<long>(shown_.size()) - 1;
        selection_ = static_cast<std::size_t>(std::clamp(static_cast<long>(selection_) + by, 0L, last));
        loadSelectedMap();
    }

    // Every edit is checked against the file, and a pause in the typing saves
    // it: a save waits for the disk, which on a busy one took half a second,
    // and at one per letter the window stood still while a word was typed.

    /// Whether the notes file still holds what this window last knew of it. If
    /// not, a second launcher or the viewer's P wrote it, so it is read again
    /// here, over what was typed since the last save, rather than written over.
    bool notesAreOurs() {
        auto disk = readNotes(paths_.notes, loadedMap_);
        if (!disk) {
            // Unreadable is not empty: writing now would replace notes this
            // could not see (MapList.h, readNotes; UTA-0372).
            status_ = "The notes could not be read again, so nothing was saved: "
                      + uta::sanitised(disk.error().message());
            return false;
        }
        if (*disk == notesOnDisk_) return true;
        notes_ = std::move(*disk);
        notesOnDisk_ = notes_;
        status_ = "The notes were changed elsewhere, so they were read again.";
        return false;
    }

    /// UTA-0386: notesAreOurs for the marks.
    bool marksAreOurs() {
        auto disk = readMarks(paths_.marks, loadedMap_);
        if (!disk) {
            status_ = "The marks could not be read again, so nothing was saved: "
                      + uta::sanitised(disk.error().message());
            return false;
        }
        if (*disk == marksOnDisk_) return true;
        marks_[loadedIndex_] = std::move(*disk);
        marksOnDisk_ = marks_[loadedIndex_];
        status_ = "The marks were changed elsewhere, so they were read again.";
        return false;
    }

    void editNotes(std::string text) {
        if (loadedMap_.empty() || !notesReadable_ || !notesAreOurs()) return;
        notes_ = std::move(text);
        saveAt_ = SDL_GetTicks() + SAVE_PAUSE_MS;
    }

    void editMarks(const MapMarks& next) {
        if (loadedMap_.empty() || !marksReadable_ || !marksAreOurs()) return;
        marks_[loadedIndex_] = next;
        saveAt_ = SDL_GetTicks() + SAVE_PAUSE_MS;
    }

    /// Writes what was typed about the loaded map, if anything was. Called
    /// once the typing pauses, and before anything that leaves the map. False,
    /// with `status_` saying why, while something typed is not on the disk.
    bool saveEdits() {
        saveAt_ = 0;
        if (loadedMap_.empty()) return true;
        if (notesReadable_ && notes_ != notesOnDisk_ && notesAreOurs()) {
            if (const auto saved = writeNotes(paths_.notes, loadedMap_, notes_); !saved)
                status_ = "The notes did not save: " + std::string(saved.error().message());
            else
                notesOnDisk_ = notes_;
        }
        if (marksReadable_ && marks_[loadedIndex_] != marksOnDisk_ && marksAreOurs()) {
            if (const auto saved = writeMarks(paths_.marks, loadedMap_, marks_[loadedIndex_]); !saved)
                status_ = "The marks did not save: " + std::string(saved.error().message());
            else
                marksOnDisk_ = marks_[loadedIndex_];
        }
        const bool saved = (!notesReadable_ || notes_ == notesOnDisk_) &&
                           (!marksReadable_ || marks_[loadedIndex_] == marksOnDisk_);
        if (saved) quitWarned_ = false;
        return saved;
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

    /// `fit`: UTA-0245's --fit-budget, only ever on the player's request, which
    /// a map opened that way keeps for its next opening.
    void open(bool fit = false) {
        const MapFile* const map = selected();
        if (map == nullptr || busy_ != Busy::No) return;
        if (!saveEdits()) return; // the viewer writes to the same notes
        const std::optional<MapResult>& before = results_[shown_[selection_]];
        opening_ = map->name;
        openingPath_ = map->path;
        openingFit_ = fit || (before && before->fitted);
        busy_ = Busy::Baking;
        started_ = SDL_GetTicks();
        bakeWaits_ = true; // run() starts it: one ut-bake at a time, and the sounds' may be running
    }

    /// The bake open() asked for.
    void startBake() {
        bakeWaits_ = false;
        // UTA-0220: the map as the baker is about to read it.
        openingStamp_ = mapStampOf(openingPath_);
        openingRecipeStamp_ = recipeStampOf(openingPath_); // UTA-0287: what ut-bake will take
        std::vector<std::string> args{besideThisProgram("ut-bake"), "--install", fs::utf8(options_.install), "--out",
                                      fs::utf8(paths_.bakes)};
        if (openingFit_) args.emplace_back("--fit-budget");
        args.push_back(fs::utf8(openingPath_));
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
                              .recipeStamp = openingRecipeStamp_,
                              .fitted = openingFit_});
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
            if (!soundsBundle_.empty()) {
                args.emplace_back("--sounds"); // UTA-0478
                args.push_back(fs::utf8(soundsBundle_));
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
        if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) padOpens_ = openButton(event.gbutton.which);
        else if (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) padOpens_.clear();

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
        case SDL_EVENT_MOUSE_BUTTON_DOWN: click(event); break;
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

    /// What the pad calls the button that opens a map.
    static std::string openButton(SDL_JoystickID pad) {
        switch (SDL_GetGamepadButtonLabel(SDL_GetGamepadFromID(pad), SDL_GAMEPAD_BUTTON_SOUTH)) {
        case SDL_GAMEPAD_BUTTON_LABEL_CROSS: return "Cross";
        case SDL_GAMEPAD_BUTTON_LABEL_B: return "B";
        default: return "A";
        }
    }

    /// UTA-0184: a click on what draw() last put there. A map takes a second
    /// click to open, so the first can only pick.
    void click(SDL_Event event) {
        SDL_ConvertEventToRenderCoordinates(renderer_, &event); // a scaled desktop's mouse is not in pixels
        if (event.button.button != SDL_BUTTON_LEFT) return;
        const SDL_FPoint at{event.button.x, event.button.y};
        const auto on = [&](const SDL_FRect& area) { return SDL_PointInRectFloat(&at, &area); };
        if (on(places_.rows)) {
            const std::size_t clicked = listTop_ + static_cast<std::size_t>((at.y - places_.rows.y) / units(LIST_ROW));
            if (clicked >= shown_.size()) return;
            focus_ = Focus::List;
            const bool again = clicked == selection_ && event.button.clicks > 1;
            move(static_cast<long>(clicked) - static_cast<long>(selection_));
            if (again) open();
        } else if (on(places_.button)) {
            open();
        } else if (on(places_.search)) {
            focus_ = Focus::List;
        } else if (on(places_.name)) {
            focus_ = Focus::Name;
        } else if (on(places_.duplicate)) {
            focus_ = Focus::Duplicate;
        } else if (on(places_.notes)) {
            focus_ = Focus::Notes;
        }
    }

    void setScale(int scale) {
        scale_ = std::clamp(scale, MIN_SCALE, MAX_SCALE);
        painter_.forget();
    }

    void key(const SDL_KeyboardEvent& key) {
        if ((key.mod & SDL_KMOD_CTRL) != 0) {
            if (key.key == SDLK_EQUALS || key.key == SDLK_PLUS || key.key == SDLK_KP_PLUS) setScale(scale_ + 1);
            if (key.key == SDLK_MINUS || key.key == SDLK_KP_MINUS) setScale(scale_ - 1);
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

    /// Where draw() last put what a click can land on. A part it had no room
    /// for is empty, and nothing lands on it.
    struct Places {
        SDL_FRect search{}, rows{}, button{}, name{}, duplicate{}, notes{};
    };

    [[nodiscard]] float units(float length) const { return length * static_cast<float>(scale_); }

    /// The window's parts, from its size alone.
    struct Layout {
        SDL_FRect header{}, list{}, card{};
        float footer = 0.0f;                 ///< the top of the lines below both
        std::vector<std::string> disclaimer; ///< UTA-0378: wrapped, never clipped
    };

    [[nodiscard]] Layout layout() const {
        int width = 0, height = 0;
        SDL_GetRenderOutputSize(renderer_, &width, &height);
        const float margin = units(MARGIN), gap = units(GAP);
        const float inner = std::max(static_cast<float>(width) - margin * 2.0f, 1.0f);
        Layout parts;
        parts.disclaimer = Font::regular().wrapped(DISCLAIMER, inner, units(TEXT));
        // The status, the keys, and the disclaimer.
        const float below = units(LINE) + units(FIELD_HEIGHT) + units(LINE) * static_cast<float>(parts.disclaimer.size());
        parts.footer = static_cast<float>(height) - below - gap;
        const float column = std::floor(std::min((inner - margin) / 2.0f, units(330.0f)));
        parts.header = {margin, margin, column, units(FIELD_HEIGHT)};
        const float top = margin + parts.header.h + gap;
        parts.list = {margin, top, column, std::max(parts.footer - gap - top, units(LIST_ROW) + gap * 2.0f)};
        const float cardLeft = margin * 2.0f + column;
        parts.card = {cardLeft, margin, margin + inner - cardLeft, parts.list.y + parts.list.h - margin};
        return parts;
    }

    /// How many maps the list has room for.
    [[nodiscard]] int listRows(const Layout& parts) const {
        return std::max(1, static_cast<int>((parts.list.h - units(GAP) * 2.0f) / units(LIST_ROW)));
    }

    /// PageUp and PageDown's step: one row short of the list, so the row at
    /// the edge stays in view as context.
    [[nodiscard]] long pageRows() const { return std::max(1, listRows(layout()) - 1); }

    /// Running text, its line's top at `top`. Returns where it ends.
    float text(SDL_Color colour, float x, float top, std::string_view line) {
        return painter_.text(Font::regular(), units(TEXT), colour, x, top + units(LINE) / 2.0f, line);
    }

    [[nodiscard]] std::string clipped(std::string_view line, float room) const {
        return Font::regular().clipped(line, room, units(TEXT));
    }

    [[nodiscard]] float widthOf(std::string_view line) const { return Font::regular().width(line, units(TEXT)); }

    /// A box to type in, ringed when the keys go there.
    void box(const SDL_FRect& area, bool focused) {
        if (focused) {
            const float ring = units(1.5f);
            painter_.panel({area.x - ring, area.y - ring, area.w + ring * 2.0f, area.h + ring * 2.0f}, units(ROUND) + ring,
                           ACCENT);
        }
        painter_.panel(area, units(ROUND), FIELD);
    }

    void caret(float x, float top) {
        painter_.panel({x + units(0.5f), top + units(1.5f), units(1.5f), units(LINE - 3.0f)}, 0.0f, ACCENT);
    }

    /// One line of `value` in `area`: its end, where the typing is.
    void value(const SDL_FRect& area, SDL_Color colour, std::string_view words, float room, bool focused) {
        const float inset = units(GAP), caretRoom = units(3.0f);
        const float top = area.y + (area.h - units(LINE)) / 2.0f;
        const std::string_view end = Font::regular().ending(words, room - inset - caretRoom, units(TEXT));
        const float x = text(colour, area.x + inset, top, end);
        if (focused) caret(x, top);
    }

    void draw() {
        SDL_SetRenderDrawColor(renderer_, BACKDROP.r, BACKDROP.g, BACKDROP.b, SDL_ALPHA_OPAQUE);
        SDL_RenderClear(renderer_);
        places_ = {};
        const Layout parts = layout();
        drawHeader(parts.header);
        drawList(parts.list, listRows(parts));
        drawDetails(parts.card);
        drawFooter(parts);
        SDL_RenderPresent(renderer_);
    }

    /// The program's name, and the search box with how many maps it leaves.
    void drawHeader(const SDL_FRect& area) {
        constexpr std::string_view NAME = "UT Ants";
        SDL_FRect search = area;
        const float nameRoom = Font::bold().width(NAME, units(TITLE)) + units(MARGIN);
        if (area.w > nameRoom * 3.0f) {
            painter_.text(Font::bold(), units(TITLE), INK, area.x, area.y + area.h / 2.0f, NAME);
            search.x += nameRoom;
            search.w -= nameRoom;
        }
        places_.search = search;
        const bool focused = focus_ == Focus::List;
        box(search, focused);
        const std::string count = shown_.size() == maps_.size()
                                      ? std::to_string(maps_.size()) + " maps"
                                      : std::to_string(shown_.size()) + " of " + std::to_string(maps_.size());
        const float countLeft = search.x + search.w - units(GAP) - widthOf(count);
        const float room = countLeft - units(GAP) - search.x;
        text(QUIET, countLeft, search.y + (search.h - units(LINE)) / 2.0f, count);
        if (filter_.empty()) value(search, QUIET, clipped("Type to search", room - units(MARGIN)), room, false);
        else value(search, INK, filter_, room, focused);
    }

    void drawList(const SDL_FRect& area, int rows) {
        painter_.panel(area, units(ROUND), CARD);
        const float inset = units(GAP);
        const SDL_FRect inside{area.x + inset, area.y + inset, area.w - inset * 2.0f, area.h - inset * 2.0f};
        if (shown_.empty()) {
            text(QUIET, inside.x, inside.y,
                 clipped(maps_.empty() ? "No maps in this install." : "No map matches the search.", inside.w));
            return;
        }
        const std::size_t visible = static_cast<std::size_t>(rows);
        if (selection_ < listTop_) listTop_ = selection_;
        if (selection_ >= listTop_ + visible) listTop_ = selection_ + 1 - visible;
        listTop_ = std::min(listTop_, shown_.size() > visible ? shown_.size() - visible : 0);

        const float barRoom = units(6.0f); // the scroll bar's, drawn or not, so rows never change width
        places_.rows = {inside.x, inside.y, inside.w - barRoom, units(LIST_ROW) * static_cast<float>(rows)};
        for (std::size_t i = 0; i < visible && listTop_ + i < shown_.size(); ++i) {
            drawRow({places_.rows.x, inside.y + units(LIST_ROW) * static_cast<float>(i), places_.rows.w, units(LIST_ROW)},
                    shown_[listTop_ + i], listTop_ + i == selection_);
        }
        if (shown_.size() <= visible) return;
        const float all = static_cast<float>(shown_.size());
        const float length = std::max(inside.h * static_cast<float>(rows) / all, units(LIST_ROW));
        const float along = static_cast<float>(listTop_) / static_cast<float>(shown_.size() - visible);
        const float bar = units(3.0f);
        painter_.panel({inside.x + inside.w - bar, inside.y + (inside.h - length) * along, bar, length}, bar / 2.0f, QUIET);
    }

    /// One map: its name, its visual name, and what happened to it last.
    void drawRow(const SDL_FRect& area, std::size_t index, bool isPicked) {
        if (isPicked) painter_.panel(area, units(ROUND), focus_ == Focus::List ? PICKED : PICKED_IDLE);
        const std::optional<MapResult>& result = results_[index];
        // UTA-0208: a stale bake is not called ready. It bakes again when picked.
        std::string_view tag;
        if (result)
            tag = result->failed                                            ? "Failed"
                  : isCurrentBake(*result, bakerVersion_, maps_[index].path) ? "Ready"
                                                                            : "";
        const float inset = units(GAP), top = area.y + (area.h - units(LINE)) / 2.0f;
        const float left = area.x + inset, right = area.x + area.w - inset;
        // Room for the longest tag in every row, so the names line up when cut.
        const float room = right - left - widthOf("Failed") - inset;
        // UTA-0386: the visual name beside the file's, and amber for a possible
        // duplicate.
        const MapMarks& marked = marks_[index];
        const float end = text(marked.duplicateOf.empty() ? INK : DOUBT, left, top, clipped(maps_[index].name, room));
        if (!marked.visualName.empty()) {
            const float from = end + units(MARGIN);
            text(isPicked ? INK : QUIET, from, top, clipped(marked.visualName, left + room - from));
        }
        if (!tag.empty()) text(result->failed ? BAD : GOOD, right - widthOf(tag), top, tag);
    }

    /// The button that opens the picked map, or while it bakes a bar that
    /// moves to say so: ut-bake does not say how far it has got.
    void drawButton(float x, float top, float room) {
        if (busy_ == Busy::Baking) {
            constexpr Uint64 SWEEP_MS = 1600; ///< end to end
            const float height = units(6.0f), y = top + units(FIELD_HEIGHT) / 2.0f - height / 2.0f, length = room / 4.0f;
            const float phase = static_cast<float>((SDL_GetTicks() - started_) % (SWEEP_MS * 2)) / static_cast<float>(SWEEP_MS);
            const float along = phase < 1.0f ? phase : 2.0f - phase;
            painter_.panel({x, y, room, height}, height / 2.0f, FIELD);
            painter_.panel({x + (room - length) * along, y, length, height}, height / 2.0f, ACCENT);
            return;
        }
        constexpr std::string_view OPEN = "Open map";
        const float inset = units(MARGIN) * 1.5f;
        const float width = Font::bold().width(OPEN, units(TEXT)) + inset * 2.0f;
        if (width > room) return;
        places_.button = {x, top, width, units(FIELD_HEIGHT)};
        painter_.panel(places_.button, units(ROUND), ACCENT);
        painter_.text(Font::bold(), units(TEXT), BACKDROP, x + inset, top + units(FIELD_HEIGHT) / 2.0f, OPEN);
    }

    /// What is known of the picked map, in words, and their colour.
    [[nodiscard]] std::pair<SDL_Color, std::string> standing(const MapFile& map, const std::optional<MapResult>& result) const {
        if (busy_ == Busy::Baking) return {QUIET, "Baking now. It opens by itself when it is done."};
        if (!result) return {QUIET, "Not baked yet. The first bake can take a minute."};
        if (result->failed) return {BAD, "Failed: " + result->failure};
        const BakeState state = bakeState(*result, bakerVersion_, map.path);
        if (state == BakeState::Current) return {GOOD, "Ready to play."};
        // UTA-0220: say why it must be baked again, not only that it must.
        const char* const why = state == BakeState::BakerUnknown ? "ut-bake did not say its version"
                                : state == BakeState::OlderBaker ? "Baked by an older ut-bake"
                                : state == BakeState::BundleGone ? "Its baked copy is gone (a cleared cache?)"
                                : state == BakeState::RecipeChanged
                                    ? "Its recipe changed since it was baked"
                                    : "The map changed since it was baked";
        return {QUIET, std::string(why) + ", so it is baked again first, which can take a minute."};
    }

    void drawDetails(const SDL_FRect& area) {
        painter_.panel(area, units(ROUND), CARD);
        const MapFile* const map = selected();
        const float left = area.x + units(MARGIN), width = area.w - units(MARGIN) * 2.0f;
        const float bottom = area.y + area.h - units(MARGIN);
        if (map == nullptr || width < units(60.0f)) return;

        float top = area.y + units(MARGIN);
        painter_.text(Font::bold(), units(TITLE), INK, left, top + units(FIELD_HEIGHT) / 2.0f,
                      Font::bold().clipped(map->name, width, units(TITLE)));
        top += units(FIELD_HEIGHT) + units(GAP);
        if (top + units(FIELD_HEIGHT) > bottom) return;
        drawButton(left, top, width);
        top += units(FIELD_HEIGHT) + units(GAP);

        const auto [colour, words] = standing(*map, results_[shown_[selection_]]);
        for (const std::string& line : Font::regular().wrapped(words, width, units(TEXT))) {
            if (top + units(LINE) > bottom) return;
            text(colour, left, top, line);
            top += units(LINE);
        }
        top += units(GAP);

        // UTA-0386: the two marks, a labelled box each.
        const MapMarks& marked = marks_[shown_[selection_]];
        const auto mark = [&](const char* label, const std::string& words, SDL_Color ink, Focus on, SDL_FRect& place) {
            if (top + units(LABEL) + units(FIELD_HEIGHT) > bottom) return;
            text(QUIET, left, top, clipped(label, width));
            place = {left, top + units(LABEL), width, units(FIELD_HEIGHT)};
            box(place, focus_ == on);
            value(place, ink, words, width, focus_ == on);
            top = place.y + place.h + units(GAP);
        };
        mark("Visual name", marked.visualName, INK, Focus::Name, places_.name);
        mark("Possible duplicate of", marked.duplicateOf, DOUBT, Focus::Duplicate, places_.duplicate);
        drawNotes({left, top, width, bottom - top});
    }

    void drawNotes(const SDL_FRect& area) {
        const float inset = units(GAP);
        const SDL_FRect place{area.x, area.y + units(LABEL), area.w, area.h - units(LABEL)};
        const int rows = static_cast<int>((place.h - units(4.0f)) / units(LINE));
        if (rows < 1) return;
        text(QUIET, area.x, area.y, clipped("Notes, saved as you type", area.w));
        places_.notes = place;
        const bool focused = focus_ == Focus::Notes;
        box(place, focused);
        const std::vector<std::string> lines =
            Font::regular().wrapped(notes_, place.w - inset * 2.0f - units(3.0f), units(TEXT)); // and the caret's room
        const std::size_t visible = static_cast<std::size_t>(rows);
        float top = place.y + units(2.0f), end = place.x + inset;
        for (std::size_t i = lines.size() > visible ? lines.size() - visible : 0; i < lines.size(); ++i) {
            end = text(INK, place.x + inset, top, lines[i]);
            top += units(LINE);
        }
        if (focused) caret(end, top - units(LINE));
    }

    /// The status line, what the keys do, and the disclaimer.
    void drawFooter(const Layout& parts) {
        const float left = parts.header.x, right = parts.card.x + parts.card.w;
        float top = parts.footer;
        std::string status = status_;
        if (busy_ == Busy::Baking) {
            status = "Baking " + opening_ + ": " + std::to_string((SDL_GetTicks() - started_) / 1000) +
                     " s. A first bake can take a minute.";
        }
        text(INK, left, top, clipped(status, right - left));
        top += units(LINE);
        if (busy_ == Busy::No) drawKeys(left, right, top);
        top += units(FIELD_HEIGHT);
        for (const std::string& line : parts.disclaimer) {
            text(QUIET, left, top, line);
            top += units(LINE);
        }
    }

    /// Each key's name on a keycap, and what it does beside it. A pad's
    /// buttons once one has been pressed, until a key is.
    void drawKeys(float left, float right, float top) {
        struct Hint {
            std::vector<std::string> keys;
            std::string_view does;
        };
        const std::vector<Hint> hints =
            !padOpens_.empty()       ? std::vector<Hint>{{{"D-pad"}, "Choose"}, {{padOpens_}, "Open"}}
            : focus_ == Focus::List  ? std::vector<Hint>{{{"Up", "Down"}, "Choose"}, {{"Enter"}, "Open"}, {{"Tab"}, "Fields"},
                                                         {{"Esc"}, "Quit"}, {{"Ctrl", "+", "-"}, "Text size"}}
            : focus_ == Focus::Notes ? std::vector<Hint>{{{"Tab", "Esc"}, "Back to the list"}}
                                     : std::vector<Hint>{{{"Enter"}, "Next field"}, {{"Esc"}, "Back to the list"}};
        const float inset = units(4.0f), height = units(LINE), y = top + (units(FIELD_HEIGHT) - height) / 2.0f;
        const auto capWidth = [&](const std::string& key) { return std::max(widthOf(key) + inset * 2.0f, height); };
        for (const Hint& hint : hints) {
            float length = widthOf(hint.does);
            for (const std::string& key : hint.keys) length += capWidth(key) + inset;
            if (left + length > right) return; // whole or not at all
            for (const std::string& key : hint.keys) {
                const float width = capWidth(key);
                painter_.panel({left, y, width, height}, units(3.0f), FIELD);
                text(INK, left + (width - widthOf(key)) / 2.0f, y, key);
                left += width + inset;
            }
            left = text(QUIET, left, y, hint.does) + units(MARGIN) * 1.5f;
        }
    }

    const Options& options_;
    const LauncherPaths paths_;
    SDL_Window* const window_;
    SDL_Renderer* const renderer_;
    Painter painter_;
    Places places_;
    std::string padOpens_; ///< the pad's name for its open button while a pad is in use, else empty

    std::vector<MapFile> maps_; // set once, by the constructor
    std::vector<std::optional<MapResult>> results_;
    Child sounds_;                 ///< UTA-0590: the bake of soundsBundle_
    bool soundsBaking_ = true;     ///< until sounds_ ends and soundsBundle_ is read
    bool bakeWaits_ = false;       ///< open() asked for a bake not yet started
    bool quitWarned_ = false;      ///< a quit was held back once for unsaved edits
    std::filesystem::path soundsBundle_; ///< UTA-0478: the viewer's --sounds; empty when it did not bake
    std::string bakerVersion_; ///< UTA-0208: today's baker; empty when ut-bake gave none
    std::vector<std::size_t> shown_;
    std::size_t selection_ = 0;
    std::size_t listTop_ = 0;
    std::string filter_;
    std::string loadedMap_; ///< whose notes and marks are loaded, and are saved under
    std::size_t loadedIndex_ = 0; ///< that map in maps_; it may since be filtered out of shown_
    std::string notes_;
    std::string notesOnDisk_; ///< what this window last read from or wrote to the notes file
    bool notesReadable_ = true; ///< false when the file is there and could not be read
    std::vector<MapMarks> marks_; ///< UTA-0386: one per map in maps_
    MapMarks marksOnDisk_;        ///< the loaded map's, as notesOnDisk_ is
    Uint64 saveAt_ = 0;           ///< when saveEdits is due; 0 when nothing is
    bool marksReadable_ = true;   ///< false when the selected map's marks file could not be read
    Focus focus_ = Focus::List;
    int scale_ = 2;
    std::string status_;
    bool quit_ = false;

    Busy busy_ = Busy::No;
    std::string opening_;
    std::filesystem::path openingPath_;
    bool openingFit_ = false;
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
