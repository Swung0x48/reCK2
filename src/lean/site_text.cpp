#include "site_text.hpp"

#include <algorithm>
#include <format>
#include <set>
#include <string_view>
#include <utility>

#include "reck2/lean/block_table.hpp"

namespace reck2::lean {

namespace {

using Where = Place::Where;

std::string guid(program::Guid g) {
    return std::format("CKGUID({:#x}, {:#x})", g.d1, g.d2);
}

class Text {
public:
    explicit Text(const SiteText& site) : site_(site) {}

    // Of the value with this name.
    static std::string address(const std::string& name, const Place& place) {
        return place.where == Where::State ? "s + " + name : std::format("static_cast<const std::byte*>(ref[{}])", name);
    }
    // A function of a constant number: a switch folds where a table does not.
    template <typename T, typename F>
    void choice(const char* head, const std::vector<T>& list, const char* otherwise, const F& one) {
        out_ += std::format("RECK2_INLINE {} {{\n    switch (i) {{\n", head);
        for (std::size_t i = 0; i < list.size(); ++i)
            if (const std::string answer = one(list[i], i); answer != otherwise)
                out_ += std::format("    case {}: {}\n", i, answer);
        out_ += std::format("    default: {}\n    }}\n}}\n", otherwise);
    }
    // One asked only with a number the list has (has_input in site_view.inc): the default is the most common answer, and
    // what all share needs no switch.
    template <typename T, typename F>
    void common_choice(const char* head, const std::vector<T>& list, const char* of_none, const F& one) {
        std::vector<std::string> answers;
        for (const T& item : list)
            answers.push_back(one(item));
        const auto common = std::ranges::max_element(answers, {}, [&](const std::string& a) { return std::ranges::count(answers, a); });
        choice(head, answers, common == answers.end() ? of_none : common->c_str(), [](const std::string& a, std::size_t) { return a; });
    }
    // The input parameters. A block may go over them in a loop (Test), and MSVC unrolls that, or leaves a short one, only
    // when the answers in it are small: no switch where one answer or a table will do.
    void inputs(const std::vector<SiteShape::Operand>& in) {
        using Operand = SiteShape::Operand;
        constexpr const char* At = "const std::byte* in_at([[maybe_unused]] State s, [[maybe_unused]] Refs ref, int i)";
        const auto alike = [&](const Operand& o) { return has_place(o.place) && o.place.where == in[0].place.where; };
        if (!site_.holes && !in.empty() && std::ranges::all_of(in, alike)) {
            std::string list;
            for (std::size_t i = 0; i < in.size(); ++i)
                list += std::format("{}pIn_{}", i == 0 ? "" : ", ", i);
            out_ += std::format("RECK2_INLINE {} {{\n    static constexpr std::uint32_t at[] = {{{}}};\n    return {};\n}}\n", At, list,
                                address("at[i]", in[0].place));
        } else {
            choice(At, in, "return nullptr;", [](const Operand& o, std::size_t i) {
                return has_place(o.place) ? std::format("return {};", address(std::format("pIn_{}", i), o.place)) : "return nullptr;";
            });
        }
        common_choice("constexpr int in_size(int i)", in, "return 0;", [&](const Operand& o) {
            if (!has_place(o.place))
                return std::string(o.place.where == Where::NoSource ? "return NoSource;" : "return 0;");
            const auto first = std::ranges::find_if(in, [&](const Operand& p) { return has_place(p.place) && p.place.size == o.place.size; });
            return std::format("return pIn_{}_size;", first - in.begin());
        });
        common_choice("CKGUID in_type(int i)", in, "return CKGUID(0, 0);",
                      [](const Operand& o) { return std::format("return {};", guid(o.type)); });
        std::set<std::string> floats;
        for (const Operand& o : in)
            if (o.from_float)
                floats.insert("type == " + guid(o.type));
        std::string any;
        for (const std::string& one : floats)
            any += (any.empty() ? "" : " || ") + one;
        out_ += std::format("RECK2_INLINE bool from_float([[maybe_unused]] CKGUID type) {{ return {}; }}\n", any.empty() ? "false" : any);
    }
    std::string all(const BlockRow& row, const SiteShape& shape) {
        using Operand = SiteShape::Operand;
        out_ += std::format("namespace {} {{\n", site_.name);
        out_ += std::format("inline constexpr int Inputs = {}, Outputs = {}, Ports = {}, Locals = {};\n", shape.in.size(), shape.out.size(),
                            shape.ports.size(), shape.local.size());
        const auto constant = [&](const std::string& name, const Place& place) {
            if (!has_place(place))
                return;
            if (const auto value = site_.constant(name, place))
                out_ += value_constants(name, place, value->first, value->second);
        };
        const auto constants = [&](const char* name, const std::vector<Operand>& list) {
            for (std::size_t i = 0; i < list.size(); ++i)
                constant(std::format("{}_{}", name, i), list[i].place);
        };
        const auto places = [&](const char* what, const char* name, const std::vector<Operand>& list) {
            const auto called = [&](std::size_t i) { return std::format("{}_{}", name, i); };
            constants(name, list);
            choice(std::format("const std::byte* {}_at([[maybe_unused]] State s, [[maybe_unused]] Refs ref, int i)", what).c_str(), list, "return nullptr;",
                   [&](const Operand& o, std::size_t i) {
                       return has_place(o.place) ? std::format("return {};", address(called(i), o.place)) : "return nullptr;";
                   });
            choice(std::format("constexpr int {}_size(int i)", what).c_str(), list, "return 0;", [&](const Operand& o, std::size_t i) {
                return has_place(o.place) ? std::format("return {}_size;", called(i)) : o.place.where == Where::NoSource ? "return NoSource;" : "return 0;";
            });
        };
        const auto types = [&](const char* what, const std::vector<Operand>& list) {
            choice(std::format("CKGUID {}_type(int i)", what).c_str(), list, "return CKGUID(0, 0);",
                   [](const Operand& o, std::size_t) { return std::format("return {};", guid(o.type)); });
        };
        constants("pIn", shape.in);
        inputs(shape.in);
        places("out", "pOut", shape.out);
        types("out", shape.out);
        choice("constexpr CK_CLASSID out_class(int i)", shape.out, "return 0;",
               [](const Operand& o, std::size_t) { return std::format("return {};", o.object_class); });
        const auto copy = [](std::size_t i, std::size_t n) { return std::format("pOut_{}_copy_{}", i, n); };
        for (std::size_t i = 0; i < shape.out.size(); ++i)
            for (std::size_t n = 0; n < shape.out[i].copies.size(); ++n)
                constant(copy(i, n), shape.out[i].copies[n]);
        choice("void send([[maybe_unused]] State s, [[maybe_unused]] Refs ref, int i)", shape.out, "return;", [&](const Operand& o, std::size_t i) {
            std::string t;
            for (std::size_t n = 0; n < o.copies.size(); ++n)
                t += std::format("write({0}, {1}, {2}_size); ", address(copy(i, n), o.copies[n]), address(std::format("pOut_{}", i), o.place), copy(i, n));
            return t + "return;";
        });
        places("local", "pLocal", shape.local);
        places("target", "pTarget", {{shape.target, {}, 0, false, {}}});
        out_ += std::format("inline constexpr CK_CLASSID TargetClass = {};\n", shape.target_class);
        std::vector<std::string> ports;
        for (std::size_t i = 0; i < shape.ports.size(); ++i)
            ports.push_back(std::format("In_{}", i));
        choice("std::uint32_t& port([[maybe_unused]] State s, [[maybe_unused]] const Header& h, int i)", ports, "RECK2_NOWHERE;",
               [this](const std::string& at, std::size_t) { return std::format("return own_state<std::uint32_t>(s, {}{});", site_.port_base, at); });
        const bool manager = row.site.manager != program::Guid{};
        if (manager)
            out_ += lean::constant(site_.holes ? "ByAddress" : "std::uint32_t", "ManagerRef", (site_.holes ? "V" : "") + std::to_string(shape.manager));
        out_ += std::format("RECK2_INLINE void* manager([[maybe_unused]] Refs ref) {{ return {}; }}\n", manager ? "const_cast<void*>(ref[ManagerRef])" : "nullptr");
        out_ += std::format("inline constexpr int Operation[2] = {{0, {}}};  // which one, whether its arguments change places\n", shape.swapped ? 1 : 0);
        out_ += "#include \"reck2/blocks/site_view.inc\"\n";
        if (row.site.manager_class)
            out_ += std::format("RECK2_SITE_MANAGER({})\n", row.site.manager_class);
        if (shape.operation)
            out_ += std::format("#include \"operations/{0}.inc\"\nRECK2_SITE_OPERATION({0})\n", shape.operation->function);
        // Declared inline before its source defines it: MSVC follows no request at the call (forceinline_calls) here.
        const auto source = [this](const char* function, const std::string& file) {
            out_ += std::format("RECK2_INLINE int {}(const CKBehaviorContext&);\n#include \"{}\"\n", function, file);
        };
        source(row.site.function, row.kernel);
        const std::string& stand_in = site_.stand_in;
        if (!stand_in.empty())
            source(row.stand_in, std::format("reck2/blocks/stand_ins/{}.inc", stand_in));
        out_ += std::format("RECK2_SITE({})\n}}\n", stand_in.empty() ? row.site.function : row.stand_in);
        return std::move(out_);
    }

private:
    const SiteText& site_;
    std::string out_;
};

}  // namespace

bool has_place(const Place& p) {
    return p.where == Where::State || p.where == Where::Ref;
}

std::string constant(std::string_view type, std::string_view name, const std::string& value, const std::string& more) {
    return std::format("inline constexpr {} {} = {};{}{}\n", type, name, value, more.empty() ? "" : "  // ", more);
}
std::string value_constants(const std::string& name, const Place& place, const std::string& at, const std::string& size, const std::string& more) {
    return constant(place.where == Where::State ? "InBlock" : "ByAddress", name, at, more) + constant("int", name + "_size", size);
}

std::string SiteText::of(const BlockRow& row, const SiteShape& shape) const {
    return Text(*this).all(row, shape);
}

}  // namespace reck2::lean
