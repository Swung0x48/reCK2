// The C++ side of tools/stencils/make.py.
//
//   reck2-stencils SITES             writes the source of the stencils (lean::stencil_source) with those of the sites in
//                                    the file SITES, a lean::form_line each
//   reck2-stencils SITES --digits    its hash, and that of the part without sites
//   reck2-stencils SITES TABLE       whether TABLE, a file make.py wrote, was made of that very source; status 1: it was not

#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#include "reck2/lean/stencils.hpp"

namespace lean = reck2::lean;

int main(int argc, char** argv) {
    if (argc < 2 || argc > 3) {
        std::cerr << "reck2-stencils SITES [--digits | TABLE]\n";
        return 2;
    }
    std::ifstream file(argv[1]);
    std::vector<lean::SiteForm> forms;
    for (std::string line; std::getline(file, line);) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        const std::optional<lean::SiteForm> form = lean::read_form(line);
        if (!form) {
            std::cerr << argv[1] << ": no site: " << line << '\n';
            return 2;
        }
        if (form_line(*form) != line) {
            std::cerr << argv[1] << ": it reads as another one: " << line << '\n';
            return 2;
        }
        forms.push_back(*form);
    }
    if (forms.empty()) {
        std::cerr << argv[1] << ": it has no sites\n";
        return 2;
    }
    const std::string all = lean::stencil_digits(forms), fixed = lean::stencil_digits({});
    if (argc == 2) {
        std::cout << lean::stencil_source(forms);
        return 0;
    }
    if (argv[2] == std::string("--digits")) {
        std::cout << all << '\n' << fixed << '\n';
        return 0;
    }
    std::ifstream in(argv[2]);
    const std::string table{std::istreambuf_iterator<char>(in), {}};
    if (table.find('"' + all + '"') != std::string::npos && table.find('"' + fixed + '"') != std::string::npos)
        return 0;
    std::cerr << argv[2] << " was not made of today's stencils: the steps, the sites' text or the list of sites changed since. "
              << "Run tools/stencils/make.py\n";
    return 1;
}
