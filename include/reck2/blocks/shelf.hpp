#pragma once

// The printed code an engine has for its scripts (docs/spec/native-code.md section 4). The host names the folders in
// which libraries of printed scripts lie and says what it needs; the plugin manager loads them; a script is asked for by
// its structure when it is packed. What is not to be had, and why, is there for the host to read. No compiler is ever
// called here; that is tools/aot. A part of reck2_engine_table (reck2_module_kit): whoever only runs scripts need not
// have it.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "reck2/blocks/runner.hpp"
#include "reck2/blocks/sites.hpp"
#include "reck2/blocks/stencil_set.hpp"
#include "reck2/blocks/stitch.hpp"
#include "reck2/lean/library.hpp"

namespace reck2::blocks {

// The head of the libraries this engine takes for a host with these needs. `counted`: their code says of every site and
// child graph that it runs (native::Host::visited).
// `changes`: what was changed of its scripts, once the first file is loaded; null: nothing.
lean::Head head_of(std::string needs, bool counted, const Changes* changes = nullptr);

// Writes the script's printed source into `folder`, beside the head of all that is printed there. What went wrong, else
// empty.
std::string print_script(const std::filesystem::path& folder, const lean::Head& head, const std::string& name,
                         const GraphRunner::Instance& script, const Sites& sites);

// Has the plugin manager load the file, if it has not already, and asks the plugin for its table; null: it is a plugin
// without one, or `wrong` says what is wrong. The table's head is not looked at.
const lean::native::Library* load_library(const std::string& file, std::string& wrong);

class Shelf {
public:
    struct Library {
        std::string file;     // as the plugin manager has it; of a folder that cannot be read, that
        std::size_t scripts;
        std::string refused;  // why it is not taken; empty: it is
    };
    // What a script without printed code runs by.
    enum class Fallback {
        Stitch,     // code put together here (stitch.hpp), and interpreted where there can be none
        Interpret,  // interpreted
        Ask,        // nothing: it waits
    };
    struct Missing {
        std::string script;
        std::vector<std::uint32_t> key;  // its structure
        bool printable;  // else no library can have it: a graph of it has no body, and it always runs interpreted
        std::string why;
        std::optional<Fallback> runs;  // what it runs by, as the host chose; none: it waits for that
        bool waits = false;
        const Stitcher::Made* stitched = nullptr;  // its code, with Fallback::Stitch
        std::string not_stitched;                  // else why there is none
        std::vector<program::BehaviorId> scripts{};  // those that are so; empty: none is now. One may be gone since
    };
    // Serves the runner, and outlives its frames. Made when the runner's table of changes has run for the first file, whose
    // results are in the head of its libraries. `needs`: one line. `fallback` is the host's to say, there is no default.
    // `stencils`: what it stitches from, for as long as it is there: those of the program, or a table the host has from
    // elsewhere. In the place of one that is not this engine's, or that this processor cannot run, those of the program are
    // taken, and stencils_refused() says why. Null: none.
    //
    // With Ask no frame runs while a script waits that could be printed: CKContext::Process gives back CKERR_SCRIPTSWAIT
    // before it does anything, at the first call and in the middle of a run alike, and neither stops the program nor calls
    // the host. The host reads which wait and why in missing(), and then calls stitch() or interpret(), or add() with a library that
    // has them, or takes the script or the edit back, and calls Process again; or it calls it no more.
    Shelf(GraphRunner& runner, std::string needs, Fallback fallback, const StencilSet* stencils = stencil_set());
    Shelf(const Shelf&) = delete;
    Shelf& operator=(const Shelf&) = delete;

    // Loads the libraries that lie directly in the folder, between two frames. They are looked in for the scripts that wait,
    // for those that run interpreted, which go on by their printed code from the next frame on, and for all that are packed
    // from then on. A file the plugin manager has already is not read again: what is made later wants another path.
    void add(const std::filesystem::path& folder);
    // Takes one by its table, if its head is this engine's; the format is read first, and of another format nothing else.
    // The way of every library: a program calls it itself for one that is linked into it (RECK2_SCRIPT_LIBRARY). `name`: to
    // show.
    void add(const lean::native::Library& library, std::string name);
    // Prints every script that is asked for from now on into the folder, and beside them, in sites.txt, the forms of their
    // sites (lean/stencils.hpp). not_printed() has what went wrong.
    void print_to(std::filesystem::path folder) { prints_ = std::move(folder); }
    // What the scripts that wait run by, and any other of the same name and structure.
    void stitch() { choose(Fallback::Stitch); }
    void interpret() { choose(Fallback::Interpret); }

    // The printed code for a script that was just packed; null: it has none, which is noted once for each structure, for
    // as long as that is so.
    const lean::native::Code* find(const GraphRunner::Instance& script, Sites& sites, const std::string& name);

    const std::vector<Library>& libraries() const { return libraries_; }
    const std::vector<Missing>& missing() const { return missing_; }
    const std::vector<Missing>& not_printed() const { return not_printed_; }
    const Stitcher* stitcher() const { return stitcher_.get(); }  // null: nothing was to be stitched yet
    // Why the host's stencils are not taken; empty: they are, or are the program's, or nothing was to be stitched yet.
    const std::string& stencils_refused() const { return stencils_refused_; }

private:
    void choose(Fallback fallback);
    void note_sites(const GraphRunner::Instance& script, const Sites& sites);
    const lean::native::Code* stitched(Missing& missing, const GraphRunner::Instance& script, Sites& sites);

    GraphRunner& runner_;
    lean::Head head_;
    Fallback fallback_;
    lean::Scripts scripts_;
    std::vector<Library> libraries_;
    std::vector<Missing> missing_, not_printed_;
    std::set<std::pair<std::string, std::vector<std::uint32_t>>> printed_;
    std::filesystem::path prints_;
    std::set<std::string> sites_;  // of what was printed
    const StencilSet* const stencils_;
    std::shared_ptr<Stitcher> stitcher_;
    std::string stencils_refused_;
};

}  // namespace reck2::blocks
