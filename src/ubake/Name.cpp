// The baker version and the bake name --
// docs/specs/UTA-0011-map-baker.md SS 4.3 and SS 4.4.

#include "ubake/Name.h"

#include "core/FileSystem.h"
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
/// supported call (UTA-0070). It yields the set the outer-chain walk this
/// replaced did: every chain that ends does so at an import whose outer is
/// null, and each such import is its own chain's end. So bake names do not
/// move.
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
    if (inputs.recipeDigest.has_value()) {
        addByte(hasher, std::byte{0x01});
        hasher.add(*inputs.recipeDigest);
    } else {
        addByte(hasher, std::byte{0x00});
    }
    // UTA-0181 SS 4.2: the replacements, counted, each its key and its digest
    // -- 0x01 and the 32 bytes, or 0x00 for a file that could not be read.
    const auto count = static_cast<std::uint32_t>(inputs.replacements.size());
    for (int shift = 0; shift < 32; shift += 8) addByte(hasher, static_cast<std::byte>((count >> shift) & 0xFF));
    for (const Replacement& replacement : inputs.replacements) {
        addText(hasher, replacement.key());
        addByte(hasher, LF);
        if (replacement.digest.has_value()) {
            addByte(hasher, std::byte{0x01});
            hasher.add(*replacement.digest);
        } else {
            addByte(hasher, std::byte{0x00});
        }
    }
    addText(hasher, inputs.mapName);
    addByte(hasher, LF);
    hasher.add(inputs.mapDigest);

    std::vector<const ClosureEntry*> sorted;
    for (const ClosureEntry& entry : inputs.closure) sorted.push_back(&entry);
    std::sort(sorted.begin(), sorted.end(),
              [](const ClosureEntry* a, const ClosureEntry* b) { return a->name < b->name; });
    for (const ClosureEntry* entry : sorted) {
        addText(hasher, entry->name);
        addByte(hasher, LF);
        // An absent package still contributes its name, so installing or
        // repairing it later renames the bake (INV-3).
        if (entry->digest.has_value()) {
            addByte(hasher, std::byte{0x01});
            hasher.add(*entry->digest);
        } else {
            addByte(hasher, std::byte{0x00});
        }
    }
    return hex(hasher.finish());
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
                             const std::filesystem::path& replacements, std::vector<Replacement>* found) {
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
    for (const std::string& name : names) {
        if (name == mapName) continue; // SS 4.4: the map itself is left out
        ClosureEntry entry{name, std::nullopt};
        UTA_TRY(const upkg::Package* const opened, resolver(name));
        if (opened != nullptr) entry.digest = sha256(install.bytesOf(name));
        inputs.closure.push_back(std::move(entry));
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
