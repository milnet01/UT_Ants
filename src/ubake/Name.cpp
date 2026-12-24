// The baker version and the bake name --
// docs/specs/UTA-0011-map-baker.md SS 4.3 and SS 4.4.

#include "ubake/Name.h"

#include "core/FileSystem.h"
#include "core/Jobs.h"
#include "core/Sha256.h"
#include "ubundle/Bundle.h"
#include "umat/Library.h"
#include "umat/Material.h"
#include "urecipe/Lookup.h"

#include <algorithm>
#include <format>
#include <set>
#include <string>
#include <utility>

namespace uta::ubake {
namespace {

constexpr std::byte LF{0x0A};

/// Every package `package` imports, folded -- upkg::importedPackages, the
/// supported call (UTA-0070). The set feeds the bake name through closure(),
/// so any change to what it holds renames every bake.
std::set<std::string> foldedImports(const upkg::Package& package) {
    std::set<std::string> out;
    if (const auto names = upkg::importedPackages(package); names.has_value())
        for (const std::string_view name : *names) out.insert(detail::fold(name));
    return out;
}

void addText(Sha256& hasher, std::string_view text) {
    hasher.add(std::as_bytes(std::span<const char>(text.data(), text.size())));
}

void addByte(Sha256& hasher, std::byte value) {
    hasher.add(std::span<const std::byte>(&value, 1));
}

} // namespace

std::string bakerVersion() {
    return std::format("r{}-f{}-l{:016x}", BAKER_REVISION, ubundle::FORMAT_VERSION,
                       umat::libraryDigest());
}

Result<std::string> bakeName(const std::filesystem::path& map, Install& install,
                             const urecipe::Recipe* recipe, const std::filesystem::path& replacements) {
    UTA_TRY(const std::vector<std::byte> bytes, uta::fs::readFile(map));
    return detail::bakeName(bytes, detail::mapNameOf(map), install, recipe, replacements);
}

namespace detail {

std::string hex(std::span<const std::byte> bytes) {
    static constexpr std::string_view DIGITS = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (const std::byte part : bytes) {
        const auto value = std::to_integer<unsigned>(part);
        out += DIGITS[value >> 4];
        out += DIGITS[value & 0xFU];
    }
    return out;
}

std::string fittedName(std::string_view name, std::uint64_t budgetBytes) {
    Sha256 hasher;
    addText(hasher, "uta-bake-fitted-1");
    addByte(hasher, LF);
    addText(hasher, name);
    // At the default budget the name stays UTA-0245's own, so fitted bakes
    // made before the budget joined the name keep theirs (UTA-0367).
    if (budgetBytes != umat::TEXTURE_BUDGET_BYTES) {
        addByte(hasher, LF);
        addText(hasher, std::to_string(budgetBytes));
    }
    return hex(hasher.finish());
}

std::string mapNameOf(const std::filesystem::path& map) {
    return urecipe::mapNameOf(map); // one rule: a recipe's file is found by it
}

std::string bakeNameOf(const NameInputs& inputs) {
    // SS 4.4's byte string, item by item. Every variable-length field ends in
    // LF, so no two different inputs can run into the same string -- INV-4's
    // {ab, c} against {a, bc}.
    Sha256 hasher;
    addText(hasher, "uta-bake-name-2");
    addByte(hasher, LF);
    addText(hasher, inputs.bakerVersion);
    addByte(hasher, LF);
    // Item 3: 0x00 for no recipe, so a bake without one keeps its name, else
    // 0x01 and the recipe's bake digest (UTA-0113 SS 4.4).
    addOptionalDigest(hasher, inputs.recipeDigest);
    // UTA-0181 SS 4.2: the replacements, counted, each its key and its digest
    // -- 0x01 and the 32 bytes, or 0x00 for a file that could not be read.
    const auto count = static_cast<std::uint32_t>(inputs.replacements.size());
    for (int shift = 0; shift < 32; shift += 8) addByte(hasher, static_cast<std::byte>((count >> shift) & 0xFF));
    for (const Replacement& replacement : inputs.replacements) {
        addText(hasher, replacement.key());
        addByte(hasher, LF);
        addOptionalDigest(hasher, replacement.digest);
    }
    addText(hasher, inputs.mapName);
    addByte(hasher, LF);
    hasher.add(inputs.mapDigest);
    addClosure(hasher, inputs.closure);
    return hex(hasher.finish());
}

void addOptionalDigest(Sha256& hasher, const std::optional<std::array<std::byte, 32>>& digest) {
    if (digest.has_value()) {
        addByte(hasher, std::byte{0x01});
        hasher.add(*digest);
    } else {
        addByte(hasher, std::byte{0x00});
    }
}

void addClosure(Sha256& hasher, std::span<const ClosureEntry> closure) {
    std::vector<const ClosureEntry*> sorted;
    for (const ClosureEntry& entry : closure) sorted.push_back(&entry);
    std::sort(sorted.begin(), sorted.end(),
              [](const ClosureEntry* a, const ClosureEntry* b) { return a->name < b->name; });
    for (const ClosureEntry* entry : sorted) {
        addText(hasher, entry->name);
        addByte(hasher, LF);
        // An absent package still contributes its name, so installing or
        // repairing it later renames the bake (INV-3).
        addOptionalDigest(hasher, entry->digest);
    }
}

Result<std::vector<std::string>> closure(const upkg::Package& map,
                                         const upkg::PackageResolver& resolver) {
    std::set<std::string> seen = foldedImports(map);
    std::vector<std::string> pending(seen.begin(), seen.end());
    for (std::size_t next = 0; next < pending.size(); ++next) {
        UTA_TRY(const upkg::Package* const package, resolver(pending[next]));
        if (package == nullptr) continue;
        for (const std::string& name : foldedImports(*package)) {
            if (seen.insert(name).second) pending.push_back(name);
        }
    }
    return std::vector<std::string>(seen.begin(), seen.end());
}

Result<std::string> bakeName(std::span<const std::byte> mapBytes, std::string_view mapName,
                             Install& install, const urecipe::Recipe* recipe,
                             const std::filesystem::path& replacements, std::vector<Replacement>* found,
                             JobSystem* jobs) {
    auto map = upkg::Package::open(mapBytes);
    if (!map.has_value())
        return std::unexpected(map.error().withContext("the map " + std::string(mapName)));

    const upkg::PackageResolver resolver = install.resolver();
    UTA_TRY(const std::vector<std::string> names, closure(*map, resolver));

    NameInputs inputs;
    inputs.bakerVersion = bakerVersion();
    inputs.mapName = std::string(mapName);
    inputs.mapDigest = sha256(mapBytes);
    if (recipe != nullptr) inputs.recipeDigest = urecipe::bakeDigest(*recipe);
    // Opened one at a time, as the install's cache is not shared between
    // threads; hashed together on `jobs`, the name step's whole cost
    // (UTA-0657).
    std::vector<std::span<const std::byte>> bytes;
    std::vector<std::size_t> hashed; // into inputs.closure, an entry per span
    for (const std::string& name : names) {
        UTA_TRY(const upkg::Package* const opened, resolver(name));
        // SS 4.4: the map itself is left out. UTA-0719: another package under
        // the map's name is not the map, and what it holds reaches the bake.
        if (name == mapName && (opened == nullptr || std::ranges::equal(install.bytesOf(name), mapBytes))) continue;
        if (opened != nullptr) {
            hashed.push_back(inputs.closure.size());
            bytes.push_back(install.bytesOf(name));
        }
        inputs.closure.push_back(ClosureEntry{name, std::nullopt});
    }
    const auto hashOne = [&](std::size_t i) { inputs.closure[hashed[i]].digest = sha256(bytes[i]); };
    if (jobs != nullptr) {
        // A digest left unset would name the bake as if its package were absent.
        if (const std::size_t threw = jobs->parallelFor(bytes.size(), hashOne); threw != 0)
            return fail(ErrorCode::Unknown, "the bake name: " + std::to_string(threw) + " jobs threw while hashing");
    } else {
        for (std::size_t i = 0; i < bytes.size(); ++i) hashOne(i);
    }
    // UTA-0181 SS 4.2: the folders of the map's own package and of its closure.
    std::set<std::string> counted(names.begin(), names.end());
    counted.insert(std::string(mapName));
    UTA_TRY(inputs.replacements, findReplacements(replacements, counted));
    std::string name = bakeNameOf(inputs);
    if (found != nullptr) *found = std::move(inputs.replacements);
    return name;
}

} // namespace detail

} // namespace uta::ubake
