// ut-bench's frame workload -- docs/specs/UTA-0129-benchmark-tool.md SS 4.4.

#include "Frame.h"
#include "core/Log.h"

#include "common/Camera.h"
#include "common/Json.h"
#include "common/Options.h"
#include "core/FileSystem.h"
#include "ubundle/Bundle.h"
#include "ubundle/TileAnswers.h"
#include "urender/Renderer.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <string>

namespace uta::bench {
namespace {

using detail::EXIT_FAILED;
using detail::EXIT_OK;
using detail::EXIT_USAGE;
using detail::FRAME_SCHEMA;

/// Frames drawn at a view before any is timed: the first ones draw its shadow tiles.
constexpr int SETTLING_FRAMES = 4;

using uta::tools::writeJsonString;

struct Arguments {
    urender::Tier tier = urender::Tier::High;
    std::uint32_t width = 1920, height = 1080;
    double renderScale = 1; ///< asked for; the renderer raises it to the tier's floor
    unsigned still = 60;
    unsigned steps = 120;
    unsigned framesInFlight = urender::FRAMES_IN_FLIGHT; ///< UTA-0653's A/B
    bool eyeAdaptation = false; ///< UTA-0300: off unless asked, so figures compare with older ones
    std::vector<urender::Blast> blasts; ///< UTA-0470: drawn in every frame, never ageing
    std::optional<std::string_view> cameras;
    std::optional<std::string_view> bundle;
};

std::optional<Arguments> parse(std::span<const std::string_view> args, std::ostream& err) {
    Arguments parsed;
    tools::OptionValues values("ut-bench", args, err);
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string_view arg = args[i];
        if (arg == "--tier") {
            const std::optional<std::string_view> name = values.take(i);
            if (!name) return std::nullopt;
            const std::optional<urender::Tier> tier = urender::tierNamed(*name);
            if (!tier) {
                err << "ut-bench: --tier takes low, medium, high or ultra\n";
                return std::nullopt;
            }
            parsed.tier = *tier;
        } else if (arg == "--size") {
            const std::optional<std::string_view> size = values.take(i);
            if (!size) return std::nullopt;
            const std::size_t by = size->find('x');
            // UTA-0409: past MAX_DIMENSION the device cannot make the frame,
            // and an unchecked size draws through invalid Vulkan calls.
            if (by == std::string_view::npos || !tools::readNumber(size->substr(0, by), parsed.width)
                || !tools::readNumber(size->substr(by + 1), parsed.height)
                || !tools::usableSize(parsed.width, parsed.height)) {
                err << "ut-bench: --size takes <width>x<height>, each from 1 to " << tools::MAX_DIMENSION << "\n";
                return std::nullopt;
            }
        } else if (arg == "--render-scale") {
            const std::optional<std::string_view> text = values.take(i);
            if (!text) return std::nullopt;
            if (!tools::readNumber(*text, parsed.renderScale) || !(parsed.renderScale > 0)
                || parsed.renderScale > 1) {
                err << "ut-bench: --render-scale takes a number above 0 and at most 1\n";
                return std::nullopt;
            }
        } else if (arg == "--still") {
            if (!values.takeWhole(i, parsed.still, 1)) return std::nullopt;
        } else if (arg == "--steps") {
            if (!values.takeWhole(i, parsed.steps, 1)) return std::nullopt;
        } else if (arg == "--frames-in-flight") {
            if (!values.takeWhole(i, parsed.framesInFlight, 1)) return std::nullopt;
            if (parsed.framesInFlight > urender::FRAMES_IN_FLIGHT) {
                err << "ut-bench: --frames-in-flight takes 1 or " << urender::FRAMES_IN_FLIGHT << "\n";
                return std::nullopt;
            }
        } else if (arg == "--eye-adaptation") {
            parsed.eyeAdaptation = true;
        } else if (arg == "--blast") {
            const auto text = values.take(i, true);
            if (!text) return std::nullopt;
            const std::optional<urender::Blast> blast = tools::readBlast(std::string(*text));
            if (!blast) {
                err << "ut-bench: --blast wants x,y,z,radius,age[,fire|shock|slime], given " << *text << "\n";
                return std::nullopt;
            }
            parsed.blasts.push_back(*blast);
        } else if (arg == "--cameras") {
            if (!(parsed.cameras = values.take(i))) return std::nullopt;
        } else if (arg.starts_with("-")) {
            err << "ut-bench: unknown option " << arg << "\n";
            return std::nullopt;
        } else if (parsed.bundle) {
            err << "ut-bench: one bundle at a time; " << arg << " is a second\n";
            return std::nullopt;
        } else {
            parsed.bundle = arg;
        }
    }
    if (!parsed.cameras || !parsed.bundle) {
        err << "ut-bench: frame needs --cameras and a bundle\n";
        return std::nullopt;
    }
    return parsed;
}

struct View {
    std::string line; ///< as the file gave it
    urender::Camera camera;
};

/// One camera a line, read by the tools' shared reader (common/Camera.h).
/// Blank lines are skipped; a line that does not read is named on `err` and
/// ends the read with nothing.
std::optional<std::vector<View>> readCameras(const std::filesystem::path& file, double aspect, std::ostream& err) {
    std::ifstream in(file);
    if (!in) {
        err << "ut-bench: " << fs::utf8(file) << " does not open\n";
        return std::nullopt;
    }
    std::vector<View> views;
    for (std::string line; std::getline(in, line);) {
        if (tools::isBlankCameraLine(line)) continue;
        const std::optional<tools::CameraLine> read = tools::readCameraLine(line);
        if (!read || !tools::usableHorizontalFov(read->horizontalFovDegrees)) {
            err << "ut-bench: a camera line does not read: " << line << "\n";
            return std::nullopt;
        }
        View view;
        view.camera = read->camera;
        view.camera.verticalFovDegrees = tools::verticalFovDegrees(read->horizontalFovDegrees, aspect);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        view.line = std::move(line);
        views.push_back(std::move(view));
    }
    if (views.empty()) {
        err << "ut-bench: " << fs::utf8(file) << " holds no camera\n";
        return std::nullopt;
    }
    return views;
}

/// The camera `t` of the way from `from` to `to`: a straight move, and the
/// short way round each 65536-unit turn.
urender::Camera between(const urender::Camera& from, const urender::Camera& to, double t) {
    urender::Camera camera = from;
    for (std::size_t axis = 0; axis < 3; ++axis) {
        camera.location[axis] =
            static_cast<float>(from.location[axis] + t * (static_cast<double>(to.location[axis]) - from.location[axis]));
        double turn = std::fmod(static_cast<double>(to.rotation[axis]) - from.rotation[axis], 65536.0);
        if (turn > 32768) turn -= 65536;
        if (turn < -32768) turn += 65536;
        camera.rotation[axis] = static_cast<std::int32_t>(std::lround(from.rotation[axis] + t * turn));
    }
    camera.verticalFovDegrees =
        static_cast<float>(from.verticalFovDegrees + t * (static_cast<double>(to.verticalFovDegrees) - from.verticalFovDegrees));
    return camera;
}

struct Timed {
    std::vector<double> milliseconds;
    std::uint64_t shadowTiles = 0;
    /// UTA-0351: each step's GPU time a frame, empty where the queue kept none.
    std::array<std::vector<double>, urender::GPU_PASS_COUNT> passes;
    /// UTA-0352: the host's steps a frame. UTA-0653: `wait` is the time a draw
    /// waited for the frame its slot last held.
    std::vector<double> prepare, record, wait;

    void add(const Timed& other) {
        const auto append = [](std::vector<double>& to, const std::vector<double>& from) {
            to.insert(to.end(), from.begin(), from.end());
        };
        append(milliseconds, other.milliseconds);
        shadowTiles += other.shadowTiles;
        for (std::size_t pass = 0; pass < passes.size(); ++pass) append(passes[pass], other.passes[pass]);
        append(prepare, other.prepare);
        append(record, other.record);
        append(wait, other.wait);
    }
};

double medianOf(const std::vector<double>& values) { return detail::frameSpreadOf(values).median; }

std::string threePlaces(double value) { return std::format("{:.3f}", value); }

void writeSpread(std::ostream& out, const detail::FrameSpread& spread) {
    out << "{\"min\": " << threePlaces(spread.min) << ", \"p25\": " << threePlaces(spread.p25) << ", \"median\": "
        << threePlaces(spread.median) << ", \"p75\": " << threePlaces(spread.p75) << ", \"p99\": "
        << threePlaces(spread.p99) << ", \"max\": " << threePlaces(spread.max) << '}';
}

/// The share of `frames` that `disturbed` is; 0 of none.
double shareOf(std::size_t disturbed, std::size_t frames) {
    return frames == 0 ? 0 : static_cast<double>(disturbed) / static_cast<double>(frames);
}

void writeTimed(std::ostream& out, const Timed& timed) {
    const double tiles =
        timed.milliseconds.empty() ? 0 : static_cast<double>(timed.shadowTiles) / static_cast<double>(timed.milliseconds.size());
    out << "\"milliseconds\": ";
    writeSpread(out, detail::frameSpreadOf(timed.milliseconds));
    out << ", \"shadowTiles\": " << threePlaces(tiles) << ", \"host\": {\"prepare\": " << threePlaces(medianOf(timed.prepare))
        << ", \"record\": " << threePlaces(medianOf(timed.record)) << ", \"wait\": " << threePlaces(medianOf(timed.wait))
        << "}, \"passes\": ";
    if (timed.passes[0].empty()) {
        out << "null";
        return;
    }
    out << '{';
    for (std::size_t pass = 0; pass < urender::GPU_PASS_COUNT; ++pass)
        out << (pass == 0 ? "" : ", ") << '"' << urender::GPU_PASS_NAMES[pass]
            << "\": " << threePlaces(medianOf(timed.passes[pass]));
    out << '}';
}

void tableRow(std::ostream& err, std::string_view what, const Timed& timed) {
    const detail::FrameSpread spread = detail::frameSpreadOf(timed.milliseconds);
    err << std::format("  {:<28} median {:8.3f} ms   99th {:8.3f}   slowest {:8.3f}   over {} frame(s)\n", what,
                       spread.median, spread.p99, spread.max, timed.milliseconds.size());
    err << std::format("    host: prepare {:.3f}  record {:.3f}  wait {:.3f} ms\n", medianOf(timed.prepare),
                       medianOf(timed.record), medianOf(timed.wait));
    if (timed.passes[0].empty()) return;
    err << "    median by step:";
    for (std::size_t pass = 0; pass < urender::GPU_PASS_COUNT; ++pass)
        err << std::format("  {} {:.3f}", urender::GPU_PASS_NAMES[pass], medianOf(timed.passes[pass]));
    err << " ms\n";
}

/// UTA-0352: every stage's statistics, as the driver names them; null where
/// the device reports none.
void writeShaders(std::ostream& out, const std::vector<urender::ShaderStatistics>& shaders) {
    if (shaders.empty()) {
        out << "null";
        return;
    }
    out << '[';
    for (std::size_t s = 0; s < shaders.size(); ++s) {
        out << (s == 0 ? "{\"pipeline\": " : ", {\"pipeline\": ");
        writeJsonString(out, shaders[s].pipeline);
        out << ", \"stage\": ";
        writeJsonString(out, shaders[s].stage);
        out << ", \"statistics\": {";
        for (std::size_t v = 0; v < shaders[s].values.size(); ++v) {
            if (v != 0) out << ", ";
            writeJsonString(out, shaders[s].values[v].first);
            out << ": " << shaders[s].values[v].second;
        }
        out << "}}";
    }
    out << ']';
}

/// The table's lines for the statistics that decide a stage's occupancy. The
/// names are RADV's; another driver's are in the JSON only.
void shaderRows(std::ostream& err, const std::vector<urender::ShaderStatistics>& shaders) {
    if (shaders.empty()) {
        err << "  shader statistics: the device reports none\n";
        return;
    }
    err << "  shader registers, by pipeline and stage:\n";
    for (const urender::ShaderStatistics& shader : shaders) {
        std::string line;
        for (const auto& [name, value] : shader.values)
            if (name == "VGPRs" || name == "Subgroups per SIMD" || name == "Spilled VGPRs")
                line += std::format("  {} {}", name, value);
        if (!line.empty()) err << std::format("    {:<28} {:<20}{}\n", shader.pipeline, shader.stage, line);
    }
}

} // namespace

namespace detail {

FrameSpread frameSpreadOf(std::vector<double> milliseconds) {
    if (milliseconds.empty()) return {};
    std::ranges::sort(milliseconds);
    const std::size_t n = milliseconds.size();
    const double median = n % 2 == 1 ? milliseconds[n / 2] : (milliseconds[n / 2 - 1] + milliseconds[n / 2]) / 2.0;
    const auto nearestRank = [&](double share) {
        const auto rank = static_cast<std::size_t>(std::ceil(share * static_cast<double>(n)));
        return milliseconds[std::clamp<std::size_t>(rank, 1, n) - 1];
    };
    return {milliseconds.front(), nearestRank(0.25), median, nearestRank(0.75), nearestRank(0.99), milliseconds.back()};
}

Calm calmOf(const std::vector<double>& milliseconds) {
    const double limit = DISTURBED_OVER_MEDIAN * frameSpreadOf(milliseconds).median;
    std::vector<double> calm;
    for (const double frame : milliseconds)
        if (frame <= limit) calm.push_back(frame);
    return {milliseconds.size() - calm.size(), frameSpreadOf(std::move(calm))};
}

} // namespace detail

int runFrame(std::span<const std::string_view> args, std::ostream& out, std::ostream& err, const BuildInfo& build) {
    const std::optional<Arguments> parsed = parse(args, err);
    if (!parsed) return EXIT_USAGE;

    auto bytes = fs::readFile(std::filesystem::path(*parsed->bundle));
    if (!bytes) {
        err << "ut-bench: " << uta::sanitised(bytes.error().message()) << "\n";
        return EXIT_FAILED;
    }
    auto bundle = ubundle::read(*bytes);
    if (!bundle) {
        err << "ut-bench: " << *parsed->bundle << " did not read: " << uta::sanitised(bundle.error().message()) << "\n";
        return EXIT_FAILED;
    }
    // UTA-0277 SS 4.5: timed as the viewer draws it, with the player's answers.
    for (const std::string& warning : ubundle::applyTileAnswersFile(*bundle)) err << "ut-bench: " << warning << "\n";
    ubundle::applyAddedLamps(*bundle, true); // UTA-0256 SS 4.4: as the game draws it by default
    ubundle::applySun(*bundle);              // UTA-0338 SS 4.2
    ubundle::applyProps(*bundle); // UTA-0341 SS 4.6
    *bytes = {};
    const std::optional<std::vector<View>> views =
        readCameras(std::filesystem::path(*parsed->cameras), static_cast<double>(parsed->height) / parsed->width, err);
    if (!views) return EXIT_FAILED;

    urender::Config config;
    config.width = parsed->width;
    config.height = parsed->height;
    config.tier = parsed->tier;
    config.fixedRenderScale = parsed->renderScale; // a frame's time at a scale that moves says nothing
    config.shaderStatistics = true; // UTA-0352: what each pipeline costs in registers
    config.framesInFlight = parsed->framesInFlight;
    config.eyeAdaptation = parsed->eyeAdaptation;
    auto created = urender::Renderer::create(config);
    if (!created) {
        err << "ut-bench: the renderer did not start: " << uta::sanitised(created.error().message()) << "\n";
        return EXIT_FAILED;
    }
    urender::Renderer renderer = std::move(*created);
    renderer.setBlasts(parsed->blasts); // UTA-0470
    renderer.pinLightSeconds(0); // a pulsing light must not move a frame's cost between runs

    const std::optional<double> load = detail::conditions(build, err);

    std::string failure;
    // UTA-0653 SS 4.6: a frame's time is the interval from the draw before
    // returning to this one returning, so it holds the host's work and the
    // wait; the GPU's steps arrive once each frame finishes, and are filed
    // under the Timed its draw named. No timed interval spans a finish().
    using Clock = std::chrono::steady_clock;
    std::optional<Clock::time_point> lastReturn;
    std::deque<Timed*> awaiting; // each draw's Timed, or null, oldest first
    const auto collect = [&] {
        for (const urender::FinishedFrame& finished : renderer.takeFinishedFrames()) {
            if (awaiting.empty()) break; // a sky face, drawn by the first draw before its frame
            Timed* const into = awaiting.front();
            awaiting.pop_front();
            if (into == nullptr || !finished.passesTimed) continue;
            for (std::size_t pass = 0; pass < urender::GPU_PASS_COUNT; ++pass)
                into->passes[pass].push_back(finished.passMilliseconds[pass]);
        }
    };
    const auto finish = [&] {
        if (const auto finished = renderer.finish(); !finished) failure = std::string(finished.error().message());
        collect();
        lastReturn.reset();
    };
    const auto draw = [&](const urender::Camera& camera, Timed* into) {
        const Clock::time_point started = Clock::now();
        if (const auto drawn = renderer.draw(*bundle, camera); !drawn) {
            failure = std::string(drawn.error().message());
            return;
        }
        const Clock::time_point returned = Clock::now();
        awaiting.push_back(into);
        if (into != nullptr) {
            const urender::FrameStats stats = renderer.lastFrameStats();
            into->milliseconds.push_back(
                std::chrono::duration<double, std::milli>(returned - lastReturn.value_or(started)).count());
            into->shadowTiles += stats.renderedShadowTiles;
            into->prepare.push_back(stats.prepareMilliseconds);
            into->record.push_back(stats.recordMilliseconds);
            into->wait.push_back(stats.waitMilliseconds);
        }
        lastReturn = returned;
        collect();
    };
    std::vector<Timed> still(views->size()), moving(views->size() - 1);
    for (std::size_t v = 0; v < views->size() && failure.empty(); ++v) {
        const urender::Camera& camera = (*views)[v].camera;
        renderer.cut(); // UTA-0356: each view starts its fog afresh, as ut-shot's do
        for (int frame = 0; frame < SETTLING_FRAMES && failure.empty(); ++frame) {
            draw(camera, nullptr);
            // The first draw loads the map and draws its sky faces: frames
            // ut-bench did not ask for, and none of them timed.
            if (v == 0 && frame == 0) {
                finish();
                awaiting.clear();
            }
        }
        for (unsigned frame = 0; frame < parsed->still && failure.empty(); ++frame) draw(camera, &still[v]);
        if (v + 1 == views->size()) break;
        for (unsigned step = 1; step <= parsed->steps && failure.empty(); ++step)
            draw(between(camera, (*views)[v + 1].camera, static_cast<double>(step) / parsed->steps), &moving[v]);
    }
    if (failure.empty()) finish();
    if (!failure.empty()) {
        err << "ut-bench: a frame did not draw: " << uta::sanitised(failure) << "\n";
        return EXIT_FAILED;
    }

    Timed allStill, allMoving;
    for (const Timed& timed : still) allStill.add(timed);
    // UTA-0491: each view's frames are judged against that view's own median.
    std::vector<detail::Calm> calm;
    std::size_t disturbed = 0;
    for (const Timed& timed : still) disturbed += calm.emplace_back(detail::calmOf(timed.milliseconds)).disturbed;
    const double disturbedShare = shareOf(disturbed, allStill.milliseconds.size());
    for (const Timed& timed : moving) allMoving.add(timed);

    out << "{\"schema\": " << FRAME_SCHEMA << ", \"workload\": \"frame\", ";
    detail::writeMachineAndBuild(out, build, load);
    out << ", \"device\": ";
    writeJsonString(out, renderer.deviceName());
    out << ", \"tier\": ";
    writeJsonString(out, urender::tierName(parsed->tier));
    // As drawn, not as asked: the renderer raises a fixed scale to the tier's floor.
    const double drawnScale = renderer.lastFrameStats().renderScale;
    out << ", \"width\": " << parsed->width << ", \"height\": " << parsed->height
        << ", \"renderScale\": " << drawnScale << ", \"bundle\": ";
    writeJsonString(out, *parsed->bundle);
    out << ", \"stillFrames\": " << parsed->still << ", \"moveFrames\": " << parsed->steps << ", \"views\": [";
    for (std::size_t v = 0; v < views->size(); ++v) {
        if (v != 0) out << ", ";
        out << "{\"camera\": ";
        writeJsonString(out, (*views)[v].line);
        out << ", ";
        writeTimed(out, still[v]);
        out << ", \"disturbed\": " << threePlaces(shareOf(calm[v].disturbed, still[v].milliseconds.size()))
            << ", \"calm\": ";
        writeSpread(out, calm[v].spread);
        out << '}';
    }
    out << "], \"moves\": [";
    for (std::size_t m = 0; m < moving.size(); ++m) {
        if (m != 0) out << ", ";
        out << "{\"from\": " << m << ", \"to\": " << (m + 1) << ", ";
        writeTimed(out, moving[m]);
        out << '}';
    }
    out << "], \"still\": {";
    writeTimed(out, allStill);
    out << ", \"disturbed\": " << threePlaces(disturbedShare) << "}, \"moving\": {";
    writeTimed(out, allMoving);
    out << "}, \"shaders\": ";
    const std::vector<urender::ShaderStatistics> shaders = renderer.shaderStatistics();
    writeShaders(out, shaders);
    out << "}\n";

    err << *parsed->bundle << ", " << urender::tierName(parsed->tier) << ", " << parsed->width << "x" << parsed->height
        << " at scale " << drawnScale << ", on " << renderer.deviceName() << "\n";
    for (std::size_t v = 0; v < views->size(); ++v) {
        tableRow(err, "still at view " + std::to_string(v), still[v]);
        err << std::format("    calm: 99th {:.3f}  slowest {:.3f} ms, leaving out {} disturbed frame(s)\n",
                           calm[v].spread.p99, calm[v].spread.max, calm[v].disturbed);
        if (v + 1 < views->size()) tableRow(err, "moving " + std::to_string(v) + " to " + std::to_string(v + 1), moving[v]);
    }
    tableRow(err, "every still frame", allStill);
    if (!moving.empty()) tableRow(err, "every moving frame", allMoving);
    err << std::format("  disturbed: {:.1f}% of the still frames took over {} times their view's median, held up by "
                       "another program on the GPU or a busy processor; the moving figures include such frames\n",
                       100 * disturbedShare, detail::DISTURBED_OVER_MEDIAN);
    shaderRows(err, shaders);
    return EXIT_OK;
}

} // namespace uta::bench
