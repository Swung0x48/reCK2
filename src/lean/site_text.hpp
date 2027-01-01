#pragma once

// The part of a block's site that is its own: the constants and answers its source is compiled against (site_view.inc).

#include <functional>
#include <optional>
#include <string>

#include "reck2/lean/print_cpp.hpp"

namespace reck2::lean {

struct SiteText {
    // What the constant `name` of the site is, for a value at this place: that and the value's size, as C++. None: the
    // site's namespace has it already.
    using Constant = std::function<std::optional<std::pair<std::string, std::string>>(const std::string& name, const Place& place)>;

    std::string name;    // of its namespace, which goes on here
    std::string stand_in;  // Source::Function::name
    Constant constant;
    bool holes = false;  // the constants are not known when the site is compiled (stencil_source.cpp)
    std::string port_base{};  // what its ports' constants are to be added to

    std::string of(const BlockRow& row, const SiteShape& shape) const;
};

// The two constants of a value; `more`: a comment. Not one of a struct: MSVC folds its members late, and other code comes
// out.
std::string value_constants(const std::string& name, const Place& place, const std::string& at, const std::string& size,
                            const std::string& more = {});
std::string constant(std::string_view type, std::string_view name, const std::string& value, const std::string& more = {});

bool has_place(const Place& place);

}  // namespace reck2::lean
