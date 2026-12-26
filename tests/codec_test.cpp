#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

#include "reck2/codec/binary.hpp"
#include "reck2/codec/text.hpp"
#include "reck2/program/edit.hpp"
#include "reck2/program/flags.hpp"
#include "reck2/program/program.hpp"
#include "test.hpp"

using namespace reck2::program;
namespace codec = reck2::codec;

namespace {

constexpr Guid Float{0x47884c3f, 0x432c2c20};
constexpr Guid OpGuid{0x1a2b3c4d, 0x00000001};
constexpr Guid TestGuid{0x1a2b3c4d, 0x00000002};
constexpr Guid AddGuid{0x5e6f7081, 0x00000003};
constexpr Guid Entity3dType{0x5b8a05d5, 0x31ea28d4};

// The section 5 graph of program_test.cpp, plus everything the encoding has
// to carry beyond it: a freed number reused and two left freed (free-list
// order), a stale handle in a list and a live one of generation 2, a NULL, an
// empty and a non-ASCII name, negative priority and delay, CK_IDs, a
// compatible class, a binding and kernels naming a prototype or a host
// number, a target parameter, a floating entry, a link without ends, an object
// with two scripts and a plug-in class. Every field differs from its default
// somewhere, so a field the codec drops shows.
struct Example {
    Module m;
    BehaviorId timer, op, test, second;
    IoId stale_io, reused;
    LinkId loose;

    Example() {
        timer = m.add_graph({}, "Timer");
        const IoId timer_in = m.add_input(timer, "In");
        m.add_output(timer, "Out");
        const ParamInId limit = m.add_input_param(timer, Float, "limit");
        const ParamId verify_time = m.add_local_param(timer, Float, "verifyTime");

        op = m.add_block(timer, m.add_prototype(OpGuid, 1), "Op");
        const IoId op_in = m.add_input(op, "In");
        m.add_output(op, "Out");
        const ParamInId op_pin0 = m.add_input_param(op, Float, "A");
        const ParamInId op_pin1 = m.add_input_param(op, Float, "B");
        const ParamId op_pout = m.add_output_param(op, Float, "Result");

        test = m.add_block(timer, m.add_prototype(TestGuid, 1), "Test");
        m.add_input(test, "In");
        m.add_output(test, "True");
        const IoId test_false = m.add_output(test, "False");
        const ParamInId test_pin0 = m.add_input_param(test, Float, "A");
        const ParamInId test_pin1 = m.add_input_param(test, Float, "B");

        const OperationId add = m.add_operation(timer, AddGuid, Float, Float, Float);
        m.set_source_raw(op_pin0, verify_time);
        m.set_source_raw(op_pin1, m.operation(add)->out);
        m.add_destination_raw(op_pout, verify_time);
        m.set_source_raw(test_pin0, op_pout);
        m.share_source_raw(test_pin1, limit);
        m.add_link(timer, timer_in, op_in, 0);
        m.add_link(timer, test_false, op_in, -3);  // negative delay (a short in CK)

        set_priority(m, op, -5);
        m.add_target_param(test, Entity3dType, "Target");
        set_function(m, test, Kernel{{}, 7});
        Behavior& o = *m.behavior_mut(op);
        o.binding = o.prototype;
        o.function = Kernel{o.prototype, 0};
        o.callback = Kernel{o.prototype, 9};
        o.name = std::string("Op \xb2\xe2");  // a name in the game's code page
        set_object_id(m, op, 101);
        set_object_id(m, verify_time, 102);
        m.new_param(ParamClass::Local, Float, "floating");
        loose = m.new_link();  // NULL name, no ends

        m.declare_object(12, WorldObject{class_id::Entity3d, Entity3dType});
        second = m.add_graph({}, "Second");
        attach_script(m, 12, timer);
        attach_script(m, 12, second);
        m.behavior_mut(second)->compatible_class = class_id::Entity3d;
        m.classes().add(60, class_id::BeObject);

        // Last, so nothing else takes the numbers: three freed, one reused.
        // The test's "Spare" output stays in its list as a stale handle.
        stale_io = m.add_output(test, "Spare");
        const ParamInId a = m.new_param_in(Float, "gone a");
        const ParamInId b = m.new_param_in(Float, "gone b");
        m.free_entry(a);
        m.free_entry(stale_io);
        m.free_entry(b);
        reused = m.new_io("");  // empty name; takes b's number with generation 2
        m.behavior_mut(timer)->outputs.push_back(reused);
    }
};

std::optional<Module> round_trip(const Module& m) {
    const std::optional<std::vector<std::uint32_t>> words = codec::encode(m);
    if (!words)
        return std::nullopt;
    const std::vector<std::uint8_t> bytes = codec::to_bytes(*words);
    const std::optional<std::vector<std::uint32_t>> back = codec::from_bytes(bytes);
    return back ? codec::decode(*back) : std::nullopt;
}

// Field-by-field equality of two modules, numbering included.
bool same_module(const Module& a, const Module& b) {
    if (a.entry_count() != b.entry_count() || a.free_numbers() != b.free_numbers() ||
        a.objects() != b.objects() || a.all_scripts() != b.all_scripts())
        return false;
    for (std::uint32_t n = 0; n < a.entry_count(); ++n) {
        const Ref r = a.entry(n);
        if (r != b.entry(n) || a.generation(n) != b.generation(n) || a.kind(r) != b.kind(r))
            return false;
        if (!r)
            continue;
        bool same = false;
        switch (*a.kind(r)) {
        case Kind::Behavior: same = *a.behavior(a.as_behavior(r)) == *b.behavior(b.as_behavior(r)); break;
        case Kind::Io: same = *a.io(a.as_io(r)) == *b.io(b.as_io(r)); break;
        case Kind::Link: same = *a.link(a.as_link(r)) == *b.link(b.as_link(r)); break;
        case Kind::ParamIn: same = *a.param_in(a.as_param_in(r)) == *b.param_in(b.as_param_in(r)); break;
        case Kind::Param: same = *a.param(a.as_param(r)) == *b.param(b.as_param(r)); break;
        case Kind::Operation: same = *a.operation(a.as_operation(r)) == *b.operation(b.as_operation(r)); break;
        case Kind::Prototype:
            same = *a.prototype(PrototypeId{r.index, r.generation}) == *b.prototype(PrototypeId{r.index, r.generation});
            break;
        }
        if (!same)
            return false;
    }
    const std::uint32_t end = std::max(a.classes().end(), b.classes().end());
    for (std::uint32_t cid = 0; cid < end; ++cid) {
        if (a.classes().parent_of(cid) != b.classes().parent_of(cid))
            return false;
    }
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    reck2::test::Suite suite;

    suite.run("encode then decode gives the same module, numbering and all", [](reck2::test::Suite& t) {
        Example e;
        const Module& m = e.m;
        // What the example is meant to hold.
        RECK2_CHECK(t, m.free_numbers().size() == 2);
        RECK2_CHECK(t, m.io(e.stale_io) == nullptr);
        RECK2_CHECK(t, m.behavior(e.test)->outputs.back() == e.stale_io);
        RECK2_CHECK(t, !m.link(e.loose)->name.has_value());
        RECK2_CHECK(t, m.behavior(e.timer)->structure_version > 0);
        RECK2_CHECK(t, e.reused.generation == 2);

        std::optional<Module> back = round_trip(m);
        if (!RECK2_CHECK(t, back.has_value()))
            return;
        RECK2_CHECK(t, same_module(m, *back));
        RECK2_CHECK(t, codec::encode(*back) == codec::encode(m));
        // The free list carries over: the next entry gets the same number
        // and generation in both.
        RECK2_CHECK(t, e.m.new_io("next") == back->new_io("next"));
        RECK2_CHECK(t, back->classes().is_child_of(60, class_id::Object));
    });

    suite.run("NULL and empty names stay apart", [](reck2::test::Suite& t) {
        Module m;
        const BehaviorId g = m.add_graph({}, std::nullopt);
        m.add_input(g, "");
        std::optional<Module> back = round_trip(m);
        if (!RECK2_CHECK(t, back.has_value()))
            return;
        RECK2_CHECK(t, !back->behavior(g)->name.has_value());
        RECK2_CHECK(t, back->io(back->behavior(g)->inputs[0])->name == std::string());
    });

    suite.run("the hash is pinned and follows the content", [](reck2::test::Suite& t) {
        const Example a;
        const Example b;
        const std::optional<std::uint64_t> h = codec::hash(a.m);
        if (!RECK2_CHECK(t, h.has_value()))
            return;
        // The same value on every platform and compiler (CI runs MSVC, GCC
        // and Clang); it changes only when the format or Example changes.
        std::printf("  example hash %016llx\n", static_cast<unsigned long long>(*h));
        RECK2_CHECK(t, *h == 0x4b3fe20511c0ee9eull);
        RECK2_CHECK(t, codec::hash(b.m) == h);
        Example c;
        c.m.behavior_mut(c.op)->name = "Op2";
        RECK2_CHECK(t, codec::hash(c.m) != h);
        // Words become little-endian bytes.
        const std::vector<std::uint8_t> bytes = codec::to_bytes(std::vector<std::uint32_t>{codec::Magic});
        RECK2_CHECK(t, (bytes == std::vector<std::uint8_t>{'R', 'C', 'K', '2'}));
    });

    suite.run("a record longer than 16 bits of words is refused, not cut", [](reck2::test::Suite& t) {
        // A string record: header, byte length, the bytes four to a word.
        const std::size_t fits = (codec::MaxRecordWords - 2) * 4;
        Module m;
        const BehaviorId g = m.add_graph({}, std::string(fits, 'x'));
        RECK2_CHECK(t, round_trip(m).has_value());
        m.behavior_mut(g)->name = std::string(fits + 1, 'x');
        RECK2_CHECK(t, !codec::encode(m).has_value());
        // So is a handle to a number the module never handed out, and a
        // class id above the bound.
        m.behavior_mut(g)->name = "g";
        m.behavior_mut(g)->parent = BehaviorId{1000, 1};
        RECK2_CHECK(t, !codec::encode(m).has_value());
        m.behavior_mut(g)->parent = {};
        m.classes().add(codec::MaxClassId + 1, class_id::Object);
        RECK2_CHECK(t, !codec::encode(m).has_value());
        // So is encoding with a batch open.
        Module open;
        open.begin_batch();
        RECK2_CHECK(t, !codec::encode(open).has_value());
        open.end_batch();
    });

    suite.run("a cut or damaged stream does not decode", [](reck2::test::Suite& t) {
        const Example e;
        const std::vector<std::uint32_t> words = *codec::encode(e.m);
        int decoded = 0;
        for (std::size_t n = 0; n < words.size(); ++n)
            decoded += codec::decode(std::span(words).first(n)).has_value() ? 1 : 0;
        RECK2_CHECK(t, decoded == 0);
        // A list count far beyond the record: the timer's first list count
        // (the record after the header and the strings) is set huge.
        std::vector<std::uint32_t> bad = words;
        std::size_t pos = 0;
        while ((bad[pos] & 0xFFFF) != static_cast<std::uint32_t>(codec::Record::Behavior))
            pos += bad[pos] >> 16;
        bad[pos + 1 + 24] = 0x7FFFFFFF;  // 24 fixed words precede the first list
        RECK2_CHECK(t, !codec::decode(bad).has_value());
        RECK2_CHECK(t, !codec::from_bytes(std::vector<std::uint8_t>{1, 2, 3}).has_value());
        // An unused string added to the table (and counted in the header):
        // every record is well formed and the module is the same, but this is
        // not the module's one encoding, so its hash would not be the module's.
        std::vector<std::uint32_t> padded = words;
        const std::uint32_t string_record[] = {static_cast<std::uint32_t>(codec::Record::String) | 3u << 16, 2, 0x7a7a};
        std::size_t end_of_strings = words[0] >> 16;
        for (std::uint32_t i = 0; i < words[4]; ++i)  // header: magic, version, numbers, strings, ...
            end_of_strings += words[end_of_strings] >> 16;
        padded.insert(padded.begin() + static_cast<std::ptrdiff_t>(end_of_strings), std::begin(string_record),
                      std::end(string_record));
        padded[4] += 1;
        RECK2_CHECK(t, !codec::decode(padded).has_value());
    });

    suite.run("What decodes is what its module encodes to", [](reck2::test::Suite& t) {
        const Example e;
        const std::vector<std::uint32_t> words = *codec::encode(e.m);
        const auto only_its_own = [](const std::vector<std::uint32_t>& changed) {
            const std::optional<Module> m = codec::decode(changed);
            return !m || codec::encode(*m) == changed;
        };
        bool good = true;
        int decoded = 0;
        for (std::size_t i = 0; i < words.size(); ++i) {
            std::vector<std::uint32_t> changed = words;
            for (const std::uint32_t w : {0u, 1u, 2u, 3u, words[i] + 1, words[i] - 1, words[i] ^ 0x10000, words[i] ^ 0x80000000}) {
                changed[i] = w;
                good = good && only_its_own(changed);
                decoded += codec::decode(changed).has_value() ? 1 : 0;
            }
            for (std::size_t other = i % 16; other < words.size(); other += 16) {
                changed[i] = words[other];
                good = good && only_its_own(changed);
            }
        }
        RECK2_CHECK(t, good && decoded > 100);
        // Two records that follow each other the other way round: strings, entries, objects, classes.
        Example more;
        more.m.declare_object(13, WorldObject{class_id::Entity3d, Entity3dType});
        attach_script(more.m, 13, more.second);
        more.m.classes().add(61, class_id::BeObject);
        const std::vector<std::uint32_t> all = *codec::encode(more.m);
        int others = 0;
        for (std::size_t at = 0, next = 0; (next = at + (all[at] >> 16)) < all.size(); at = next) {
            std::vector<std::uint32_t> changed = all;
            std::rotate(changed.begin() + static_cast<std::ptrdiff_t>(at), changed.begin() + static_cast<std::ptrdiff_t>(next),
                        changed.begin() + static_cast<std::ptrdiff_t>(next + (all[next] >> 16)));
            good = good && only_its_own(changed);
            others += changed != all;
        }
        RECK2_CHECK(t, good && others > 10);
    });

    suite.run("the text dump lists entries flat, marks stale handles and NULL names", [](reck2::test::Suite& t) {
        const Example e;
        const std::string text = codec::dump(e.m);
        RECK2_CHECK(t, text.find("graph \"Timer\"") != std::string::npos);
        RECK2_CHECK(t, text.find("link null") != std::string::npos);
        RECK2_CHECK(t, text.find("io \"\"") != std::string::npos);
        RECK2_CHECK(t, text.find("\"Op \\xb2\\xe2\"") != std::string::npos);
        RECK2_CHECK(t, text.find("function=%5 callback=%5+host:9") != std::string::npos);
        RECK2_CHECK(t, text.find("%" + std::to_string(e.stale_io.index) + "!g1") != std::string::npos);
        RECK2_CHECK(t, text.find(" free gen=2") != std::string::npos);
        RECK2_CHECK(t, text.find("priority=-5") != std::string::npos);
        RECK2_CHECK(t, text.find("delay=-3") != std::string::npos);
        RECK2_CHECK(t, text.find("callback=-") != std::string::npos);
        RECK2_CHECK(t, text.find("function=host:7") != std::string::npos);
        RECK2_CHECK(t, text.find("scripts 12 list=[") != std::string::npos);
        RECK2_CHECK(t, text.find("class 60 parent=19") != std::string::npos);
    });

    // With a path argument, also write the example's binary there (the
    // reck2-dump smoke test reads it).
    if (argc > 1) {
        const Example e;
        const std::vector<std::uint8_t> bytes = codec::to_bytes(*codec::encode(e.m));
        std::ofstream out(argv[1], std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        out.close();
        const bool written = static_cast<bool>(out);
        suite.run("the example is written for reck2-dump", [written](reck2::test::Suite& t) { RECK2_CHECK(t, written); });
    }
    return suite.finish();
}
