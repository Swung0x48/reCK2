// The compiler of scripts: from the game's files to libraries of compiled scripts (docs/spec/native-code.md section 4).
//
//   reck2_aot --game ROOT OUT --needs SET[,SET]... [--map FILE]... [--edits NAME[,NAME]...] [--counted] [--jobs N]
//             [--compiler COMPILER]
//
// loads the files of the game in the folder ROOT, plays nothing, and makes a library of all their scripts for each SET, with
// its manifest, in OUT/<set>, which is named as text() of hosts/own/host_needs.h spells it: OUT/camera+random. SET: what
// the host needs of the game, as the player's --needs takes it. What was compiled stays in OUT/printed/<set>.
//   --map: a level that is not the game's; its scripts go into the same libraries.
//   --edits: the changes of hosts/own/script_edits.h that the host makes on the scripts, all of them; the word none: it
//   makes none. Without: player-hotfixes and explosion-random. The player of a TAS makes tas-legacy too.
//   --counted: for a player that counts runs (--script-profile runs): the code says of every site and child graph that it
//   runs; the text is the same.
//   --jobs: compilers at a time (1).
//   --compiler: as the system finds it, else the one this program was built with; its arguments come from this build's kit
//   (reck2_module_kit), so it is one that takes those: MSVC's on Windows, which wants its environment set, GCC or Clang
//   elsewhere.
//
//   reck2_aot --compile PRINTED FOLDER [PRINTED FOLDER]... [--of FILE | --each] [--jobs N] [--compiler COMPILER]
//
// makes the scripts of each folder PRINTED, where a running engine printed them (--print-modules of the player,
// Shelf::print_to), one library in the FOLDER beside it, with its manifest. A script that several have alike is compiled
// once. FILE: whose scripts they are (base.cmo); its library is Assembly-FILE.dll. --each: a library for each script.
//
//   reck2_aot --manifest LIBRARY
//
// writes the library's manifest anew, by what it says itself.

#include <algorithm>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "CKAll.h"

#include "game.hpp"
#include "host_needs.h"
#include "make.hpp"

namespace {

namespace fs = std::filesystem;

[[noreturn]] void end(int result) {
    std::cout.flush();
    std::_Exit(result);  // the engine's plugins are not made for an end in the middle
}

[[noreturn]] void fail(const std::string& what) {
    std::cerr << "reck2_aot: " << what << std::endl;
    end(1);
}

void start_engine() {
    if (const CKERROR result = CKStartUp(); result != CK_OK)
        fail("CKStartUp: error " + std::to_string(result));
}

std::vector<std::string> split(const std::string& list) {
    std::vector<std::string> words;
    std::stringstream in(list);
    for (std::string word; std::getline(in, word, ',');)
        words.push_back(word);
    return words;
}

// The arguments: what an option takes, one after the other, and what is none.
class Arguments {
public:
    Arguments(int argc, char** argv) : at_(argv), end_(argv + argc) {}

    bool more() const { return at_ != end_; }
    std::string next() { return *at_++; }
    std::string value(const std::string& option) {
        if (!more())
            fail(option + " wants a value");
        return next();
    }

private:
    char** at_;
    char** end_;
};

// Whether it is an option of every way to compile.
bool take(const std::string& option, Arguments& arguments, reck2::aot::Making& making) {
    if (option == "--jobs")
        making.jobs = static_cast<unsigned>(std::strtoul(arguments.value(option).c_str(), nullptr, 10));
    else if (option == "--compiler")
        making.compiler = arguments.value(option);
    else
        return false;
    return true;
}

unsigned needs_of(const std::string& set) {
    const std::optional<unsigned> needs = host_needs::read(set);
    if (!needs)
        fail("not a set of needs: " + set);
    return host_needs::complete(*needs, [](const std::string& line) { std::cerr << line << '\n'; });
}

void make_game(Arguments arguments, reck2::aot::Making making) {
    reck2::aot::Game game;
    std::vector<fs::path> folders;
    while (arguments.more()) {
        const std::string option = arguments.next();
        if (take(option, arguments, making))
            continue;
        if (option == "--needs") {
            for (const std::string& set : split(arguments.value(option)))
                if (const unsigned needs = needs_of(set); std::ranges::find(game.needs, needs) == game.needs.end())
                    game.needs.push_back(needs);
        } else if (option == "--map") {
            game.maps.push_back(fs::absolute(arguments.value(option)));
        } else if (option == "--edits") {
            const std::string names = arguments.value(option);
            game.edits = names == "none" ? std::vector<std::string>{} : split(names);
        } else if (option == "--counted") {
            game.counted = true;
        } else if (option.starts_with("--")) {
            fail("not an option of --game: " + option);
        } else {
            folders.emplace_back(fs::absolute(option));
        }
    }
    if (folders.size() != 2 || game.needs.empty())
        fail("--game wants the game's folder, the one for the libraries, and --needs");
    game.root = fs::canonical(folders[0]);
    game.out = folders[1];
    start_engine();
    making.sets = print_game(game);
    end(make_libraries(making) == 0 ? 0 : 1);
}

void compile(Arguments arguments, reck2::aot::Making making) {
    std::vector<fs::path> folders;
    while (arguments.more()) {
        const std::string option = arguments.next();
        if (take(option, arguments, making))
            continue;
        if (option == "--each")
            making.each = true;
        else if (option == "--of")
            making.of = arguments.value(option);
        else if (option.starts_with("--"))
            fail("not an option of --compile: " + option);
        else
            folders.emplace_back(option);
    }
    if (folders.empty() || folders.size() % 2 != 0)
        fail("--compile wants pairs of folders: the printed scripts, and where their library goes");
    for (std::size_t i = 0; i < folders.size(); i += 2)
        making.sets.push_back({folders[i], folders[i + 1]});
    start_engine();  // the plugin manager; no context, no file
    end(make_libraries(making) == 0 ? 0 : 1);
}

}  // namespace

int main(int argc, char** argv) try {
    const std::string_view way = argc > 1 ? argv[1] : "";
    reck2::aot::Making making;
    making.compiler = RECK2_MODULE_COMPILER;
    if (way == "--game")
        make_game({argc - 2, argv + 2}, making);
    if (way == "--compile")
        compile({argc - 2, argv + 2}, making);
    if (way == "--manifest" && argc == 3) {
        start_engine();
        if (const std::string wrong = reck2::aot::write_manifest(argv[2]); !wrong.empty())
            fail(std::string(argv[2]) + ": " + wrong);
        end(0);
    }
    fail("usage: reck2_aot --game ROOT OUT --needs SET,... [--map FILE]... [--edits NAME,...] [--counted] | reck2_aot --compile PRINTED "
         "FOLDER... [--of FILE | --each] | reck2_aot --manifest LIBRARY; the first two take --jobs N and --compiler COMPILER");
} catch (const std::exception& e) {
    fail(e.what());
}
