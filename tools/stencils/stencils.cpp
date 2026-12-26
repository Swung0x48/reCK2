// The C++ side of tools/stencils/make.py.
//
//   reck2-stencils SITES...             writes the source of the stencils (lean::stencil_source) with those of the sites in
//                                       the files SITES (.txt), a lean::form_line each
//   reck2-stencils SITES... --digits    its hash, and that of the part without sites
//   reck2-stencils SITES... TABLE       whether TABLE, a file make.py wrote, was made of that very source; status 1: it was
//                                       not

#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#include "reck2/lean/stencils.hpp"

namespace lean = reck2::lean;

int main(int argc, char** argv) {
    std::vector<std::string> sites(argv + 1, argv + argc);
    std::string other;  // --digits or TABLE
    if (!sites.empty() && !sites.back().ends_with(".txt")) {
        other = sites.back();
        sites.pop_back();
    }
    if (sites.empty()) {
        std::cerr << "reck2-stencils SITES... [--digits | TABLE]\n";
        return 2;
    }
    std::vector<lean::SiteForm> forms;
    for (const std::string& name : sites) {
        std::ifstream file(name);
        const std::size_t before = forms.size();
        for (std::string line; std::getline(file, line);) {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            const std::optional<lean::SiteForm> form = lean::read_form(line);
            if (!form) {
                std::cerr << name << ": no site: " << line << '\n';
                return 2;
            }
            if (form_line(*form) != line) {
                std::cerr << name << ": it reads as another one: " << line << '\n';
                return 2;
            }
            forms.push_back(*form);
        }
        if (forms.size() == before) {
            std::cerr << name << ": it has no sites\n";
            return 2;
        }
    }
    const std::string all = lean::stencil_digits(forms), fixed = lean::stencil_digits({});
    if (other.empty()) {
        std::cout << lean::stencil_source(forms);
        return 0;
    }
    if (other == "--digits") {
        std::cout << all << '\n' << fixed << '\n';
        return 0;
    }
    std::ifstream in(other);
    const std::string table{std::istreambuf_iterator<char>(in), {}};
    if (table.find('"' + all + '"') != std::string::npos && table.find('"' + fixed + '"') != std::string::npos)
        return 0;
    std::cerr << other << " was not made of today's stencils: the steps, the sites' text or the list of sites changed since. "
              << "Run tools/stencils/make.py\n";
    return 1;
}
