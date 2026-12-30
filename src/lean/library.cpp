#include "reck2/lean/library.hpp"

#include <cstring>
#include <format>
#include <functional>
#include <set>
#include <utility>

#include "reck2/lean/print_cpp.hpp"

namespace reck2::lean {

namespace {

// The first difference of a line, and what each has from there on.
std::string difference(std::string_view name, std::string_view found, std::string_view wanted) {
    const auto at = static_cast<std::size_t>(std::ranges::mismatch(found, wanted).in1 - found.begin());
    constexpr std::size_t Shown = 40;
    return std::format("its line {} is another from byte {} on: '{}', here '{}'", name, at, found.substr(at, Shown), wanted.substr(at, Shown));
}

}  // namespace

std::string head_text(const Head& head) {
    return std::format("engine {}\noptions {}\nneeds {}\nedits {}\npasses {}\n", head.engine, head.options, head.needs, head.edits, head.passes);
}

std::optional<Head> read_head(std::string_view text) {
    Head head;
    std::string_view left = text;
    for (const auto& [name, value] : {std::pair("engine ", &head.engine), std::pair("options ", &head.options), std::pair("needs ", &head.needs),
                                      std::pair("edits ", &head.edits), std::pair("passes ", &head.passes)}) {
        const std::size_t end = left.find('\n');
        if (!left.starts_with(name) || end == std::string_view::npos)
            return std::nullopt;
        *value = left.substr(std::strlen(name), end - std::strlen(name));
        left.remove_prefix(end + 1);
    }
    return left.empty() ? std::optional(std::move(head)) : std::nullopt;
}

bool compatible_engine(std::string_view built, std::string_view current) {
    // Only the Extra site changed. Its buffer binding differs in width from the
    // old pointer operand. The call table and every other site still match.
    const bool previous = built.starts_with("71ebc2c1343c-") || built.starts_with("cfc2d3e767b2-");
    return built == current || (previous && current.starts_with("760710e7fbb6-") && current.substr(12) == built.substr(12));
}

std::string why_refused(const native::Library& library, const Head& head) {
    if (library.format != native::LibraryFormat)
        return std::format("its table has the format {}, here it is {}", library.format, native::LibraryFormat);
    if (!compatible_engine(library.engine, head.engine))
        return difference("engine", library.engine, head.engine);
    if (library.options != head.options)
        return difference("options", library.options, head.options);
    if (library.needs != head.needs)
        return difference("needs", library.needs, head.needs);
    if (library.edits != head.edits)
        return difference("edits", library.edits, head.edits);
    if (library.passes != head.passes)
        return difference("passes", library.passes, head.passes);
    return {};
}

std::string printed_name(std::string script) {
    const auto stays = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); };
    std::ranges::replace_if(script, std::not_fn(stays), '_');
    return script;
}

std::string library_cpp(const Head& head, const std::vector<std::string>& scripts, const std::string& name) {
    std::string out = "// Written by reck2_aot; not to be edited.\n#include \"reck2/blocks/library.hpp\"\n";
    std::string rows;
    std::set<std::string> declared;  // two names may share one code
    for (const std::string& script : scripts) {
        const std::size_t dash = script.rfind('-');
        const std::string code = code_symbol(std::string_view(script).substr(dash + 1));
        if (declared.insert(code).second)
            out += std::format("extern const reck2::lean::native::Code {};\n", code);
        rows += std::format("    {{\"{}\", &{}}},\n", script.substr(0, dash), code);
    }
    out += std::format("namespace {{\nconstexpr reck2::lean::native::Row Rows[] = {{\n{}}};\n", rows);
    out += std::format("}}\nRECK2_SCRIPT_LIBRARY({0});\n"
                       "constinit const reck2::lean::native::Library reck2_script_library_{0} = {{reck2::lean::native::LibraryFormat,\n",
                       printed_name(name));
    for (const std::string& line : {head.engine, head.options, head.needs, head.edits, head.passes})
        out += std::format("    R\"reck2({})reck2\",\n", line);
    return out + "    Rows, reck2::blocks::take_engine};\n";
}

std::string manifest(const native::Library& library, std::string_view sha256) {
    const Head head{library.engine, library.options, library.needs, library.edits, library.passes};
    std::string text = std::format("reck2-library {}\n{}sha256 {}\n", native::LibraryFormat, head_text(head), sha256);
    for (const native::Row& row : library.rows) {
        text += std::format("script {}", row.name);
        for (const std::uint32_t word : row.code->key)
            text += std::format(" {}", word);
        text += '\n';
    }
    return text;
}

void Scripts::add(const native::Library& library) {
    for (const native::Row& row : library.rows)
        rows_.emplace(row.code->key, &row);
}

std::size_t Scripts::called(std::string_view name) const {
    return static_cast<std::size_t>(std::ranges::count_if(rows_, [name](const auto& row) { return row.second->name == name; }));
}

}  // namespace reck2::lean
