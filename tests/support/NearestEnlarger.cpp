#include "common/Options.h"
#include "core/FileSystem.h"
#include "umat/Png.h"
#include "ut-ants/Png.h"
#include "ut-enlarge/Cli.h"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <ostream>
#include <span>
#include <string_view>

namespace uta::tools::texture_enlarge {

int runCli(std::span<const std::string_view> args, std::ostream&, std::ostream&) {
    if (args.size() == 2 && args[0] == "--echo")
        return args[1] == "space \u00e9 \"quote\" \\" ? 42 : 8;

    if ((args.size() != 8 && args.size() != 10) || args[0] != "-i" || args[2] != "-o"
        || args[4] != "-s" || args[args.size() - 2] != "-f" || args.back() != "png")
        return 8;
    if (args.size() == 10 && (args[6] != "-n" || args[7].empty())) return 8;
    const auto mode = args.size() == 10 ? args[7] : std::string_view{};
    unsigned scale = 0;
    if (!readNumber(args[5], scale) || scale < 2 || scale > 4) return 8;
    if (mode == "missing") return 0;
    for (const auto& entry : std::filesystem::directory_iterator(fs::pathFromUtf8(args[1]))) {
        const auto output = fs::pathFromUtf8(args[3]) / entry.path().filename();
        const auto bytes = fs::readFile(entry.path());
        if (!bytes) return 8;
        const auto input = umat::decodePng(*bytes);
        if (!input || input->width != 36 || input->height != 36) return 8;
        for (std::size_t y = 0; y < input->height; ++y)
            for (std::size_t x = 0; x < input->width; ++x) {
                const auto here = (y * input->width + x) * 4;
                const auto tile = ((16 + y % 4) * input->width + 16 + x % 4) * 4;
                if (!std::equal(input->pixels.data() + here, input->pixels.data() + here + 4,
                                input->pixels.data() + tile)) return 8;
            }
        if (mode == "non-png") {
            constexpr std::string_view text = "not a PNG";
            if (!fs::writeFileAtomically(output, std::as_bytes(std::span(text)))) return 8;
            continue;
        }
        umat::Image image{input->width * scale, input->height * scale, 4, {}};
        if (mode == "wrong-size") --image.width;
        image.pixels.resize(std::size_t{image.width} * image.height * 4);
        for (unsigned y = 0; y < image.height; ++y)
            for (unsigned x = 0; x < image.width; ++x) {
                const auto from = (std::size_t{y / scale} * input->width + x / scale) * 4;
                const auto to = (std::size_t{y} * image.width + x) * 4;
                std::copy_n(input->pixels.data() + from, 4, image.pixels.data() + to);
                if (mode == "red") {
                    image.pixels[to] = std::byte{255};
                    image.pixels[to + 1] = image.pixels[to + 2] = std::byte{0};
                }
            }
        const auto png = client::encodePng(image.pixels, image.width, image.height);
        if (!png || !fs::writeFileAtomically(output, *png)) return 8;
    }
    return mode == "exit-error" ? 7 : 0;
}

} // namespace uta::tools::texture_enlarge
