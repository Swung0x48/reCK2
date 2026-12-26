// block-check: a building block's own function and its kernel, called with the
// same inputs in two worlds that are alike, in a real engine
// (docs/spec/block-table.md section 6).
//
//   block-check list                       the kernels compiled
//   block-check test NAME|all [ROUNDS]     own function against kernel
//   block-check control NAME|all [ROUNDS]  own function against itself: what
//                                          differs here says nothing about kernels
//   block-check table                      the block table against the kernels
//   block-check call                       blocks made up to be awkward, called both ways
//
// NAME is a guid or a part of a kernel's source name. With `all` every block
// runs in a process of its own.

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>

#include <ivu_x87.hxx>

#include "cases.hpp"
#include "world.hpp"

void reck2_all_kernels(std::vector<reck2::blocks::Kernel>& out);

namespace block_check {
namespace {

using reck2::blocks::Kernel;

constexpr int kSteps = 40;

std::string guid_text(CKGUID guid) {
    char text[20];
    std::snprintf(text, sizeof text, "%08x,%08x", static_cast<unsigned>(guid.d1), static_cast<unsigned>(guid.d2));
    return text;
}

const char* name_of(CKGUID guid) {
    CKObjectDeclaration* d = CKGetObjectDeclarationFromGuid(guid);
    return d ? d->GetName() : "?";
}

void set_precision(IVP_X87_Arithmetic::Precision precision) {
    IVP_X87_Control control = IVP_X87_Control::current();
    control.precision = precision;
    IVP_X87_Control::set(control);
}

// "ID class C NAME", and the first word of the two states that differs.
std::string first_difference(const std::string& a, const std::string& b) {
    std::size_t at = 0;
    while (at < a.size() && at < b.size() && a[at] == b[at])
        ++at;
    const std::size_t name = std::strlen(a.c_str()) + 1;
    std::uint32_t x = 0, y = 0;
    if (at >= name) {
        at -= (at - name) % 4;
        std::memcpy(&x, a.data() + at, std::min<std::size_t>(4, a.size() - at));
        std::memcpy(&y, b.data() + at, std::min<std::size_t>(4, b.size() - at));
    }
    char text[80];
    std::snprintf(text, sizeof text, ", word %d: %08x %08x (sizes %d %d)", static_cast<int>(at) - static_cast<int>(name) >> 2, x, y,
                  static_cast<int>(a.size()), static_cast<int>(b.size()));
    return a.c_str() + std::string(text);
}

std::string at_difference(const std::string& a, const std::string& b) {
    const auto at = std::mismatch(a.begin(), a.end(), b.begin(), b.end()).first - a.begin();
    return " at " + std::to_string(at) + " of " + std::to_string(a.size());
}

// What the call of a kernel left of the graph's state against what an ordinary one left,
// port word by port word, and what follows from the two. Empty: the same.
// open: the outputs that were open before; row: null for a block without one.
std::string compare_calls(World& own, World& other, const reck2::lean::BlockRow* row, std::uint64_t active,
                          std::uint64_t open, bool leave) {
    const std::uint64_t left = own.active_outputs();
    if (row && ((left & ~open) & ~reck2::lean::outputs_from(*row, active)))
        return "an output that the row says cannot open";
    std::string a, b;
    if (!other.by_kernel()) {
        own.observe_calls(a);
        other.observe_calls(b);
        own.scan();
        other.scan();
        return a != b ? "ports or flags" : "";
    }
    const std::uint64_t still_open = other.active_outputs();
    if (left != (still_open | other.result().opened))
        return "outputs opened";
    if (still_open & ~open)
        return "an output opened behind the kernel's back";
    if (leave) {
        other.leave_open();
        own.observe_calls(a);
        other.observe_calls(b);
        if (a != b)
            return "ports or flags, outputs left open";
    }
    own.scan();
    if (leave || still_open)  // else nobody has to look
        other.scan();
    own.observe_calls(a);
    other.observe_calls(b);
    return a != b ? "ports or flags, outputs taken" : "";
}

// The row that holds for a kernel's function, with a kernel in it or not.
const reck2::lean::BlockRow* any_row(const Kernel& k) {
    const reck2::lean::BlockRow* row = reck2::lean::block_row({k.guid.d1, k.guid.d2}, k.version);
    return row && reck2::lean::holds_for(*row, k.name) ? row : nullptr;
}

// Puts the function of ours that a pass may have for the block (BlockRow::stand_in) in the place of its own, if there is one.
void take_stand_in(const std::vector<Kernel>& kernels, CKBehavior* block) {
    const Kernel* const own = reck2::blocks::kernel_of(kernels, block);
    const reck2::lean::BlockRow* const row = own ? any_row(*own) : nullptr;
    if (!row || !row->stand_in)
        return;
    for (const Kernel& k : kernels)
        if (k.name && any_row(k) == row && std::strcmp(k.name, row->stand_in) == 0)
            block->SetFunction(k.own);
}

// 0: equal throughout. Prints one line: guid, name, result, functions met,
// rounds built, calls, calls that changed something, comparisons of the whole
// world, links made (every other call used the last call's), calls that opened
// outputs, opened by a message, the outputs ever opened (bits), first difference.
int test(const std::vector<Kernel>& kernels, CKGUID guid, bool control, int rounds, int render_engine) {
    const Case* special = case_of(guid);
    const Case plain{guid};
    const Case& c = special ? *special : plain;
    World own(render_engine, c.picture), other(render_engine, c.picture);
    std::set<const Kernel*> functions;
    std::uint64_t outputs = 0;
    int calls = 0, acted = 0, worlds = 0, built = 0, opened = 0, woken = 0;
    std::string a, b, before, wrong;
    std::vector<std::string> all_a, all_b;

    for (int round = 0; round < rounds && wrong.empty(); ++round) {
        const auto seed = static_cast<std::uint64_t>(round) * 1000003u + guid.d1;
        Random ra(seed), rb(seed);
        if (!own.build(guid, c.prepare, c.defaults, ra) || !other.build(guid, c.prepare, c.defaults, rb))
            continue;
        if (round & 4) {
            take_stand_in(kernels, own.block());
            take_stand_in(kernels, other.block());
        }
        const Kernel* kernel = reck2::blocks::kernel_of(kernels, own.block());
        if (!kernel || !reck2::blocks::row_of(*kernel))
            continue;  // a function no kernel was made of, or none the table has
        const reck2::lean::BlockRow* row = any_row(*kernel);
        ++built;
        functions.insert(kernel);
        if (!control)
            other.install(kernels);
        // Both precisions the game runs at; half of the rounds with the
        // special values.
        const auto precision = round & 1 ? IVP_X87_Arithmetic::PRECISION_64 : IVP_X87_Arithmetic::PRECISION_24;
        const bool wild = !c.tame && (round & 2) != 0;
        for (int step = 0; step < kSteps && wrong.empty(); ++step) {
            own.stir(ra, wild, c.one_input);
            other.stir(rb, wild, c.one_input);
            if (!own.block() || !other.block())
                break;
            const auto frame_time = [&](Random& r) { return !c.defaults && r.chance(20) ? r.number(wild) : 1000.0f / 66.0f; };
            const float delta = frame_time(ra);
            frame_time(rb);
            woken += own.woken() != 0;
            own.observe(before);
            const CKDWORD waited = own.block()->GetFlags() & CKBEHAVIOR_WAITSFORMESSAGE;
            const std::uint64_t active = own.active_inputs(), open = own.active_outputs();
            set_precision(precision);
            std::srand(static_cast<unsigned>(seed) + static_cast<unsigned>(step));
            const int result_a = own.execute(delta);
            const int rand_a = std::rand();
            set_precision(precision);
            std::srand(static_cast<unsigned>(seed) + static_cast<unsigned>(step));
            const int result_b = other.execute(delta);
            const int rand_b = std::rand();
            ++calls;
            opened += own.active_outputs() != 0;
            outputs |= own.active_outputs() & ~open;
            own.observe(a);
            other.observe(b);
            const bool waits = own.block() && (own.block()->GetFlags() & CKBEHAVIOR_WAITSFORMESSAGE) != waited;
            acted += a != before || own.active_outputs() != open || waits;
            std::string what = compare_calls(own, other, row, active, open, step % 4 == 3);
            if (other.by_kernel() ? (result_a ^ result_b) & CKBR_ACTIVATENEXTFRAME : result_a != result_b)
                what = "result";
            else if (row && (result_a & CKBR_ACTIVATENEXTFRAME) && !reck2::lean::asks_again(*row))
                what = "it asks to be run again, the row says it never does";
            else if (own.woken() != other.woken())
                what = "an output a message opened";
            else if (rand_a != rand_b)
                what = "random numbers drawn";
            else if (a != b)
                what = "parameters" + at_difference(a, b);
            else if (!other.tables_hold())
                what = "an address table unlike one made now";
            if (!what.empty())
                wrong = "round " + std::to_string(round) + " step " + std::to_string(step) + ": " + what;
            if (wrong.empty() && step % 8 == 7) {
                own.observe_all(all_a);
                other.observe_all(all_b);
                ++worlds;
                for (std::size_t i = 0; i < all_a.size() && i < all_b.size() && wrong.empty(); ++i)
                    if (all_a[i] != all_b[i])
                        wrong = "round " + std::to_string(round) + " step " + std::to_string(step) + ": object " +
                                first_difference(all_a[i], all_b[i]);
                if (all_a.size() != all_b.size())
                    wrong = "number of objects";
            }
        }
    }
    std::printf("%s\t%s\t%s\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%llx\t%s\n", guid_text(guid).c_str(), name_of(guid),
                !wrong.empty() ? "DIFFERENT" : built == 0 ? "NOT BUILT" : "equal",
                static_cast<int>(functions.size()), built, calls, acted, worlds, other.links_made(), opened, woken,
                static_cast<unsigned long long>(outputs), wrong.c_str());
    std::fflush(stdout);
    return wrong.empty() && built ? 0 : 1;
}

// Every kernel the block table names is there, under the name the row gives.
int check_table(const std::vector<Kernel>& kernels) {
    int missing = 0;
    for (const reck2::lean::BlockRow& row : reck2::lean::block_table()) {
        const CKGUID guid(row.guid.d1, row.guid.d2);
        const bool named = std::strcmp(name_of(guid), row.name) == 0;
        const bool found = !row.kernel || std::any_of(kernels.begin(), kernels.end(), [&](const Kernel& k) { return reck2::blocks::row_of(k) == &row; });
        const bool version = CKGetObjectDeclarationFromGuid(guid) && CKGetObjectDeclarationFromGuid(guid)->GetVersion() == row.version;
        std::printf("%s\t%s\t%s\n", guid_text(guid).c_str(), row.name,
                    !named ? "ANOTHER NAME" : !version ? "ANOTHER VERSION" : !found ? "NO KERNEL" : row.kernel ? "kernel" : "through CK");
        missing += !named || !version || !found;
    }
    return missing;
}

}  // namespace
}  // namespace block_check

int main(int argc, char** argv) {
    using namespace block_check;
    const std::string mode = argc > 1 ? argv[1] : "";
    const std::string which = argc > 2 ? argv[2] : "all";
    const int render_engine = start_engine();
    if (render_engine < 0) {
        std::fprintf(stderr, "the engine did not start\n");
        return 2;
    }
    std::vector<reck2::blocks::Kernel> kernels;
    reck2_all_kernels(kernels);

    if (mode == "list") {
        for (const auto& k : kernels)
            std::printf("%s\t%08x\t%s\t%s\t%s\n", guid_text(k.guid).c_str(), static_cast<unsigned>(k.version), name_of(k.guid), k.source,
                        k.name ? k.name : "");
        return 0;
    }
    if (mode == "test" || mode == "control") {
        const int rounds = argc > 3 ? std::atoi(argv[3]) : 40;
        int failed = 0;
        std::set<std::string> done;
        for (const auto& k : kernels) {
            const std::string guid = guid_text(k.guid);
            if (!done.insert(guid).second)
                continue;  // another function of the same block
            if (which == "all") {
                // Its own process: a block may take the whole one down.
                const std::string command = std::string(argv[0]) + " " + mode + " " + guid + " " + std::to_string(rounds);
                if (const int status = std::system(command.c_str())) {
                    ++failed;
                    if (status != 1)
                        std::printf("%s\t%s\tCRASHED\t%d\n", guid.c_str(), name_of(k.guid), status), std::fflush(stdout);
                }
            } else if (guid == which || (which.find(',') == std::string::npos && std::strstr(k.source, which.c_str()))) {
                failed += test(kernels, k.guid, mode == "control", rounds, render_engine);
            }
        }
        return failed ? 1 : 0;
    }
    if (mode == "table")
        return check_table(kernels) ? 1 : 0;
    if (mode == "call")
        return check_calls(kernels, render_engine);
    std::fprintf(stderr, "block-check list | test|control NAME|all [ROUNDS] | table | call\n");
    return 2;
}
