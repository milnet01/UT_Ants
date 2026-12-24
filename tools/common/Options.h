// The option-value reader the C++ tools share -- UTA-0431.
//
// Header-only, like Json.h. One rule for every tool that uses it: the
// argument after a value-taking option is its value. An option given twice
// is refused unless its tool lets it repeat, and so is one with nothing after it; each refusal names the
// tool and the option.

#pragma once

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <optional>
#include <ostream>
#include <span>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <vector>

namespace uta::tools {

/// True when any argument is --help or -h (UTA-0555). The tool then writes
/// its usage and exits 0, as ut-bake and ut-bench do.
[[nodiscard]] inline bool asksForHelp(std::span<const std::string_view> args) {
    return std::ranges::any_of(args, [](std::string_view arg) { return arg == "--help" || arg == "-h"; });
}

/// 0 once everything reached `out`, else 1 after saying so on `err`: a
/// closed pipe or a full disk must not pass as a whole run (UTA-0553).
[[nodiscard]] inline int written(std::ostream& out, std::ostream& err, std::string_view tool) {
    out.flush();
    if (out) return 0;
    err << tool << ": could not write the output\n";
    return 1;
}

/// The start every tool's runCli shares: with no `parsed` arguments, the
/// usage on `err` and exit code 2; with arguments asking for help, the usage
/// and 0; else nothing, and the tool goes on to run. `Arguments` has a
/// `help` flag.
template <class Arguments>
[[nodiscard]] std::optional<int> usageExit(const std::optional<Arguments>& parsed, void (*usage)(std::ostream&),
                                           std::ostream& err) {
    if (!parsed.has_value()) {
        usage(err);
        return 2;
    }
    if (parsed->help) {
        usage(err);
        return 0;
    }
    return std::nullopt;
}

/// Whether all of `text` reads as one number, written to `into` only when it
/// does. A floating-point number must also be finite. from_chars and NOT stod:
/// stod reads the locale's decimal separator, so under a comma locale it stops
/// at the point -- measured, `0.500` consumed one character.
template <class Number>
[[nodiscard]] bool readNumber(std::string_view text, Number& into) {
    Number read{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), read);
    if (error != std::errc{} || end != text.data() + text.size()) return false;
    if constexpr (std::is_floating_point_v<Number>)
        if (!std::isfinite(read)) return false;
    into = read;
    return true;
}

class OptionValues {
public:
    /// `tool` opens each refusal written on `err`: "ut-bake: --recipe is given twice".
    OptionValues(std::string_view tool, std::span<const std::string_view> args, std::ostream& err)
        : tool_(tool), args_(args), err_(err) {}

    /// The value of the option at `args[at]`, moving `at` onto it; nullopt
    /// after saying on `err` why there is none. `repeats` allows it again.
    [[nodiscard]] std::optional<std::string_view> take(std::size_t& at, bool repeats = false) {
        const std::string_view option = args_[at];
        if (!repeats && std::ranges::find(taken_, option) != taken_.end()) {
            err_ << tool_ << ": " << option << " is given twice\n";
            return std::nullopt;
        }
        if (at + 1 >= args_.size()) {
            err_ << tool_ << ": " << option << " needs a value\n";
            return std::nullopt;
        }
        taken_.push_back(option);
        return args_[++at];
    }

    /// take's value as a whole number of at least `least`, into `into`;
    /// false after saying on `err` what was wrong.
    [[nodiscard]] bool takeWhole(std::size_t& at, unsigned& into, unsigned least) {
        const std::string_view option = args_[at];
        const std::optional<std::string_view> text = take(at);
        if (!text) return false;
        unsigned read = 0;
        if (!readNumber(*text, read) || read < least) {
            err_ << tool_ << ": " << option << " takes a whole number of at least " << least << "\n";
            return false;
        }
        into = read;
        return true;
    }

private:
    std::string_view tool_;
    std::span<const std::string_view> args_;
    std::ostream& err_;
    std::vector<std::string_view> taken_; ///< the value-taking options read so far
};

} // namespace uta::tools
