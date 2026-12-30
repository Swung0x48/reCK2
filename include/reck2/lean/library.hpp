#pragma once

// Libraries of printed scripts (docs/spec/native-code.md section 4), on the side of the engine and of the tool that makes
// them. A library is a CK plugin; what it hands the engine is native::Library (native.hpp). Here is what its head has to
// agree with, the lookup of a script by its structure, and the two texts about a library: its source and its manifest.
// Loading is the plugin manager's, and who asks it is blocks/shelf.hpp.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "reck2/lean/native.hpp"

namespace reck2::lean {

// What all code of a library is made for, one line each. An engine takes a library only if all are its own.
struct Head {
    std::string engine;   // what its block sources, headers and table are (blocks::engine_name)
    std::string options;  // what they are compiled with, as far as it decides results (blocks::head_of)
    std::string needs;    // what the host needs of the game: its scripts do not run alike for another set
    std::string edits = "none";   // what was changed of its scripts: Changes::edits,
    std::string passes = "none";  // and Changes::passes (blocks/changes.hpp)

    bool operator==(const Head&) const = default;
};
std::string head_text(const Head& head);
std::optional<Head> read_head(std::string_view text);  // none if it is not one to the byte

// Older libraries can still supply unchanged scripts when the differing site changes the full key.
bool compatible_engine(std::string_view built, std::string_view current);

// Why an engine of this head does not take the library; empty: it does.
std::string why_refused(const native::Library& library, const Head& head);

// The script's name as printed code and its files have it: every byte but ASCII letters and digits is a '_'.
std::string printed_name(std::string script);

// The source of the library with this head: `scripts` are the names of printed files without their ending, each
// printed_name-key_digits (print_cpp.hpp); `name` is the library's, and with it, as a printed_name, its table is declared
// (RECK2_SCRIPT_LIBRARY).
std::string library_cpp(const Head& head, const std::vector<std::string>& scripts, const std::string& name);

// What a library says of itself, for programs that do not load it. `sha256`: of its file.
std::string manifest(const native::Library& library, std::string_view sha256);

// The scripts of the libraries an engine has taken, by structure.
class Scripts {
public:
    void add(const native::Library& library);
    // Of rows with the same key the first added; null: there is none.
    const native::Code* find(std::span<const std::uint32_t> key) const {
        const auto it = rows_.find(key);
        return it != rows_.end() ? it->second->code : nullptr;
    }
    std::size_t called(std::string_view name) const;  // how many structures there are under a printed name

private:
    struct Less {
        bool operator()(std::span<const std::uint32_t> a, std::span<const std::uint32_t> b) const {
            return std::ranges::lexicographical_compare(a, b);
        }
    };
    std::map<std::span<const std::uint32_t>, const native::Row*, Less> rows_;  // the keys lie in the libraries
};

}  // namespace reck2::lean
