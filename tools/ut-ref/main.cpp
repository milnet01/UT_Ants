// ut-ref -- docs/specs/UTA-0292-reference-path-tracer.md SS 4.4. Exact light
// in UTA-0112's model, and a score of ut-shot's light terms against it.

#include "Reference.h"
#include "core/Log.h"

#include "common/Camera.h"
#include "common/Options.h"

#include "core/FileSystem.h"
#include "ubake/LightProbes.h"
#include "ubake/MaterialLight.h"
#include "ubake/PoolGlow.h"
#include "ubundle/Bundle.h"
#include "ubundle/Sky.h"

#include <optional>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_set>
#include <utility>
#include <vector>

using namespace uta;

namespace {

void usage() {
    std::cerr
        << "usage: ut-ref trace [--no-added-lamps] <bundle> <material light file> <width> <height> <samples> <depth> <out prefix> < cameras\n"
           "       ut-ref score <ref prefix> <shot prefix> <width> <height> <views>\n"
           "\n"
           "trace: each line of standard input is one camera, as ut-shot reads it:\n"
           "x y z pitch yaw roll horizontalFovDegrees; blank lines are skipped. Writes\n"
           "<out prefix>-<n>.f32 for the n-th camera, from 0,\n"
           "width x height x 5 little-endian floats, row 0 at the top: per pixel the\n"
           "direct light, the first bounce, later bounces to <depth> (1 to 64), sky light, and\n"
           "1 where the pixel is a lit surface -- each a luma, as ut-shot --light-terms\n"
           "writes its own. The material light file is ut-bake --light-materials'.\n"
           "\n"
           "score: reads <ref prefix>-<n>.f32 and <shot prefix>-<n>-light.pfm for each\n"
           "n below <views>, and prints per view and on average the reference's and\n"
           "the renderer's light, their gaps as a share of the reference's, the sky's\n"
           "and later bounces' shares, and the gap in stops. Draw the shots with\n"
           "ut-shot --light-terms --light-time 0 at the same size.\n";
}

std::vector<float> readFloats(const std::string& path, std::size_t count) {
    std::ifstream in(path, std::ios::binary);
    std::vector<float> out(count);
    in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(count * sizeof(float)));
    // A longer file is another size's reference, not this one's (UTA-0555).
    if (!in || in.peek() != std::ifstream::traits_type::eof()) out.clear();
    return out;
}

/// ut-shot's PFM -- three floats a pixel, rows bottom to top -- turned top first.
std::vector<float> readPfm(const std::string& path, std::uint32_t width, std::uint32_t height) {
    std::ifstream in(path, std::ios::binary);
    std::string magic, scale;
    std::uint32_t w = 0, h = 0;
    in >> magic >> w >> h >> scale;
    in.get(); // the one whitespace byte before the data
    if (!in || magic != "PF" || w != width || h != height) return {};
    const std::size_t row = std::size_t{width} * 3;
    std::vector<float> out(row * height);
    for (std::uint32_t y = height; y-- > 0;)
        in.read(reinterpret_cast<char*>(out.data() + y * row), static_cast<std::streamsize>(row * sizeof(float)));
    // Bytes after the pixels are another size's file, as in readFloats (UTA-0650).
    if (!in || in.peek() != std::ifstream::traits_type::eof()) out.clear();
    return out;
}

int trace(std::vector<std::string_view> args) {
    // UTA-0256 SS 4.4: as ut-shot, the recipe's added lamps unless told not.
    bool addedLamps = true;
    if (!args.empty() && args[0] == "--no-added-lamps") {
        addedLamps = false;
        args.erase(args.begin());
    }
    std::uint32_t width = 0, height = 0;
    int samples = 0, depth = 0;
    if (args.size() != 7 || !tools::readNumber(args[2], width) || !tools::readNumber(args[3], height)
        || !tools::readNumber(args[4], samples) || !tools::readNumber(args[5], depth)
        || !tools::usableSize(width, height) || samples < 1 || depth < 1
        || depth > ref::MAX_DEPTH) {
        usage();
        return 2;
    }
    auto bytes = fs::readFile(std::string(args[0]));
    if (!bytes) {
        std::cerr << "ut-ref: " << uta::sanitised(bytes.error().message()) << "\n";
        return 1;
    }
    auto bundle = ubundle::read(*bytes);
    if (!bundle || !bundle->geometry || !bundle->lights || !bundle->placements) {
        std::cerr << "ut-ref: " << (bundle ? "the bundle has no geometry, lights or placements" : uta::sanitised(bundle.error().message()))
                  << "\n";
        return 1;
    }
    ubundle::applyAddedLamps(*bundle, addedLamps);
    ubundle::applySun(*bundle); // UTA-0338 SS 4.2
    ubundle::applyProps(*bundle); // UTA-0341 SS 4.6
    std::ifstream file{std::string(args[1]), std::ios::binary};
    auto materials = ubake::readMaterialLight(file);
    if (!file.eof() || !materials) {
        std::cerr << "ut-ref: " << (materials ? std::string("cannot read ") + std::string(args[1])
                                              : materials.error().message())
                  << "\n";
        return 1;
    }
    // SS 6: a file from another bake fails nothing, so say how much it covered.
    std::unordered_set<std::string> named;
    for (const auto& material : *materials) named.insert(material.id);
    std::size_t covered = 0, total = 0;
    if (bundle->materials)
        for (const auto& record : *bundle->materials) {
            ++total;
            covered += named.contains(record.id);
        }
    std::cerr << "ut-ref: the material light file names " << covered << " of the bundle's " << total
              << " materials\n";

    std::optional<ubake::Vec3> sky;
    if (const auto view = ubundle::skyViewOf(*bundle))
        sky = ubake::Vec3{view->location[0], view->location[1], view->location[2]};
    // UTA-0338 SS 4.4: the sun is no actor, so it joins the baked lights by hand,
    // as the bake adds it.
    std::vector<ubundle::Light> lights = ubake::bakedLights(*bundle->lights, *bundle->placements);
    for (const ubundle::Light& light : *bundle->lights)
        if (light.effect == ubundle::SUN_EFFECT) lights.push_back(light);
    // UTA-0685: an added lamp beside a pool dims its glow here and not in the
    // bake, whose lamps are a layer apart; --no-added-lamps compares alike.
    std::optional<ubake::PoolGlow> pools;
    if (bundle->rooms && bundle->zones) pools.emplace(*bundle->geometry, *bundle->rooms, *bundle->zones);
    const ref::Reference reference(*bundle->geometry, std::move(lights), sky, *materials, bundle->paintedSky,
                                   pools ? &*pools : nullptr);
    // Two cores stay free so the machine stays usable during a long trace.
    // hardware_concurrency is 0 where it cannot tell; unsigned, so subtracting
    // first would wrap to billions of threads (UTA-0372).
    const unsigned cores = std::thread::hardware_concurrency();
    const unsigned workers = cores > 2 ? cores - 2 : 1;

    // `index` counts cameras, not lines: a blank line is skipped, as ut-shot
    // skips it, so <out prefix>-<n> and ut-shot's <shot prefix>-<n> are the
    // same view.
    std::string line;
    int index = 0;
    while (std::getline(std::cin, line)) {
        if (tools::isBlankCameraLine(line)) continue;
        const std::optional<tools::CameraLine> read = tools::readCameraLine(line);
        if (!read) {
            std::cerr << "ut-ref: camera line " << index << " does not read\n";
            return 1;
        }
        if (!tools::usableHorizontalFov(read->horizontalFovDegrees)) {
            std::cerr << "ut-ref: camera line " << index << ": a field of view is above 0 and below 180\n";
            return 1;
        }
        const urender::Camera& camera = read->camera;
        const double fov = read->horizontalFovDegrees;
        const auto out = reference.trace(camera, fov, width, height, samples, depth, workers);
        const std::string path = std::string(args[6]) + "-" + std::to_string(index) + ".f32";
        std::ofstream write(path, std::ios::binary);
        write.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size() * sizeof(float)));
        write.close();
        if (!write) {
            std::cerr << "ut-ref: could not write " << path << "\n";
            return 1;
        }
        std::cout << path << "\n";
        ++index;
    }
    if (index == 0) {
        std::cerr << "ut-ref: the input holds no camera\n";
        return 1;
    }
    return 0;
}

int score(const std::vector<std::string_view>& args) {
    std::uint32_t width = 0, height = 0;
    int views = 0;
    if (args.size() != 5 || !tools::readNumber(args[2], width) || !tools::readNumber(args[3], height)
        || !tools::readNumber(args[4], views) || !tools::usableSize(width, height) || views < 1) {
        usage();
        return 2;
    }
    std::printf("%5s %6s %8s %8s %7s %7s %7s %8s %6s %6s\n", "view", "blocks", "ref", "ren", "total", "stops",
                "direct", "indirect", "sky", "later");
    std::vector<ref::Score> scores;
    for (int n = 0; n < views; ++n) {
        const auto reference = readFloats(std::string(args[0]) + "-" + std::to_string(n) + ".f32",
                                          std::size_t{width} * height * ref::CHANNELS);
        const auto terms = readPfm(std::string(args[1]) + "-" + std::to_string(n) + "-light.pfm", width, height);
        if (reference.empty() || terms.empty()) {
            std::cerr << "ut-ref: view " << n << ": a file is missing or not " << width << " x " << height << "\n";
            return 1;
        }
        const ref::Score s = ref::scoreView(reference, terms, width, height);
        std::printf("%5d %6zu %8.4f %8.4f %7.3f %7.3f %7.3f %8.3f %6.3f %6.3f\n", n, s.blocks, s.reference,
                    s.renderer, s.total, s.stops, s.direct, s.indirect, s.sky, s.later);
        scores.push_back(s);
    }
    const auto [mean, scored] = ref::meanOf(scores);
    if (scored != scores.size())
        std::cerr << "ut-ref: " << scores.size() - scored << " of " << scores.size()
                  << " views hold nothing to compare, so the mean leaves them out\n";
    if (scored == 0) return 1;
    std::printf("%5s %6s %8.4f %8.4f %7.3f %7.3f %7.3f %8.3f %6.3f %6.3f\n", "mean", "", mean.reference,
                mean.renderer, mean.total, mean.stops, mean.direct, mean.indirect, mean.sky, mean.later);
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    uta::Logger::instance().addSink(uta::consoleSink()); // UTA-0547: no sink drops every log line
    const std::vector<std::string_view> args(argv + 1, argv + argc);
    if (tools::asksForHelp(args)) {
        usage();
        return 0;
    }
    if (args.empty()) {
        usage();
        return 2;
    }
    const std::vector<std::string_view> rest(args.begin() + 1, args.end());
    if (args[0] == "trace") return trace(rest);
    if (args[0] == "score") return score(rest);
    usage();
    return 2;
}
