#pragma once

// The printed code an engine has for its scripts (docs/spec/native-code.md section 4). The host names the folders in
// which libraries of printed scripts lie and says what it needs; the plugin manager loads them; a script is asked for by
// its structure when it is packed. What is not to be had, and why, is there for the host to read. No compiler is ever
// called here; that is tools/aot. A part of reck2_engine_table (reck2_module_kit): whoever only runs scripts need not
// have it.

#include <cstddef>
#include <filesystem>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "reck2/blocks/runner.hpp"
#include "reck2/blocks/sites.hpp"
#include "reck2/lean/library.hpp"

namespace reck2::blocks {

// The head of the libraries this engine takes for a host with these needs. `counted`: their code says of every site and
// child graph that it runs (native::Host::visited).
lean::Head head_of(std::string needs, bool counted);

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
    struct Missing {
        std::string script;
        bool printable;  // else no library can have it: a graph of it has no body
        std::string why;
    };
    // Called when scripts that can be printed have no code, once all of a frame were asked for and before any runs. It
    // does not return: it throws, or ends the process.
    using Refuse = std::function<void(const Shelf&)>;

    // Serves the runner, and outlives its frames. `needs`: one line. `refuse`: null if a script without printed code may
    // run interpreted; the host says which, there is no default.
    Shelf(GraphRunner& runner, std::string needs, Refuse refuse);
    Shelf(const Shelf&) = delete;
    Shelf& operator=(const Shelf&) = delete;

    // Loads the libraries that lie directly in the folder. Before the scripts they are for are there.
    void add(const std::filesystem::path& folder);
    // Takes one by its table, if its head is this engine's; the format is read first, and of another format nothing else.
    // The way of every library: a program calls it itself for one that is linked into it (RECK2_SCRIPT_LIBRARY). `name`: to
    // show.
    void add(const lean::native::Library& library, std::string name);
    // Prints every script that is asked for from now on into the folder. not_printed() has what went wrong.
    void print_to(std::filesystem::path folder) { prints_ = std::move(folder); }

    // The printed code for a script that was just packed; null: it has none, which is noted once for each structure.
    const lean::native::Code* find(const GraphRunner::Instance& script, const Sites& sites, const std::string& name);

    const std::vector<Library>& libraries() const { return libraries_; }
    const std::vector<Missing>& missing() const { return missing_; }
    const std::vector<Missing>& not_printed() const { return not_printed_; }

private:
    void asked();  // all scripts of a prepare() were asked for

    lean::Head head_;
    Refuse refuse_;
    lean::Scripts scripts_;
    std::vector<Library> libraries_;
    std::vector<Missing> missing_, not_printed_;
    std::set<std::pair<std::string, std::vector<std::uint32_t>>> noted_;
    bool wanting_ = false;  // one that can be printed is missing since the last asked()
    std::filesystem::path prints_;
};

}  // namespace reck2::blocks
