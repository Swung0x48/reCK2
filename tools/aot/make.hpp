#pragma once

// From printed scripts to a library (docs/spec/native-code.md section 4): the compiler. What it compiles was printed
// before, by an engine with the scripts at hand (blocks::print_script).

#include <filesystem>
#include <string>
#include <vector>

class CKContext;

namespace reck2::aot {

struct Making {
    struct Set {
        std::filesystem::path printed;  // a folder of printed scripts, all of one head
        std::filesystem::path libraries;  // the folder its library goes into; one of its own for each set
    };
    std::vector<Set> sets;
    std::string of = "base.cmo";  // the file whose scripts they are, for the library's name
    bool each = false;            // a library for each script instead, named as its printed file
    std::string compiler;
    unsigned jobs = 1;            // compilers at a time
};

// Compiles the scripts with the arguments of this build's kit (reck2_module_kit) and links each set's to a library. Code
// is compiled once for all sets of the same options, and is there once in a library, whatever names it has. Then loads
// each library, as an engine does, and only then writes its manifest. Says on stdout how it went; the compiler's own
// words go where this program's do. How many compilations and libraries failed.
int make_libraries(CKContext& context, const Making& making);

// Writes the manifest of a library, <its file>.manifest, by what it says itself. What went wrong, else empty.
std::string write_manifest(CKContext& context, const std::filesystem::path& library);

}  // namespace reck2::aot
