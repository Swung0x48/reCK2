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
    const bool indexed = !sites.empty() && sites.front() == "--indexed";
    if (indexed)
        sites.erase(sites.begin());
    std::string other;  // --digits or TABLE
    if (!sites.empty() && !sites.back().ends_with(".txt")) {
        other = sites.back();
        sites.pop_back();
    }
    if (sites.empty()) {
        std::cerr << "reck2-stencils [--indexed] SITES... [--digits | TABLE]\n";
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
    const auto digits = indexed ? lean::indexed_digits : lean::stencil_digits;
    const std::string all = digits(forms), fixed = digits({});
    if (other.empty()) {
        std::cout << (indexed ? lean::indexed_source(forms) : lean::stencil_source(forms));
        return 0;
    }
    if (other == "--digits") {
        std::cout << all << '\n' << fixed << '\n';
        return 0;
    }
    std::ifstream in(other);
    const std::string table{std::istreambuf_iterator<char>(in), {}};
    const auto present = [&](const auto& hash) { return table.find('"' + hash + '"') != std::string::npos; };
    if (present(all) && present(fixed) && present(lean::indexed_digits(forms)) && present(lean::indexed_digits({})))
        return 0;
    std::cerr << other << " was not made of today's stencils: the steps, the sites' text or the list of sites changed since. "
              << "Run tools/stencils/make.py\n";
    return 1;
}
