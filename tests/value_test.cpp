// Parameter value rules, one case per rule of docs/notes/ck-scheduling.md
// section 3 (the bullet is named in each case).

#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

#include "reck2/program/edit.hpp"
#include "reck2/program/flags.hpp"
#include "reck2/program/program.hpp"
#include "reck2/state/store.hpp"
#include "reck2/value/types.hpp"
#include "reck2/value/values.hpp"
#include "test.hpp"

using namespace reck2::program;
using namespace reck2::state;
using namespace reck2::value;

namespace {

constexpr Guid Float{0x47884c3f, 0x432c2c20};
constexpr Guid Angle{0x47884c3f, 0x00000005};  // derived from Float
constexpr Guid Int{0x5a5716fd, 0x44e276d7};
constexpr Guid Text{0x6e2c6a7e, 0x2a5a1f49};
constexpr Guid Logged{0x11111111, 0x00000001};      // Float with a recording copier
constexpr Guid LoggedText{0x11111111, 0x00000002};  // Text with a recording copier
constexpr Guid Count{0x22222222, 0x00000001};
constexpr Guid Twice{0x22222222, 0x00000002};
constexpr Guid Sub{0x22222222, 0x00000003};

using Bytes = std::vector<std::uint8_t>;

Bytes u32(std::uint32_t v) {
    return {static_cast<std::uint8_t>(v), static_cast<std::uint8_t>(v >> 8), static_cast<std::uint8_t>(v >> 16),
            static_cast<std::uint8_t>(v >> 24)};
}

std::uint32_t as_u32(std::span<const std::uint8_t> b) {
    if (b.size() < 4)
        return 0xFFFFFFFF;
    return std::uint32_t{b[0]} | std::uint32_t{b[1]} << 8 | std::uint32_t{b[2]} << 16 | std::uint32_t{b[3]} << 24;
}

Bytes bytes(std::span<const std::uint8_t> b) {
    return Bytes(b.begin(), b.end());
}

// Types with CK's copy kinds (CKCallbackFunctions.cpp); some GUIDs and sizes
// are made up for the test. Two more record the destinations their copier is
// called for.
struct Types {
    TypeRegistry reg;
    std::vector<ParamId> copied;  // destinations, in copy order

    Types() {
        reg.add_type({GuidNone, {}, 0, CopyKind::SetValue, {}});
        reg.add_type({Float, {}, 4, CopyKind::Dword, {}});
        reg.add_type({Angle, Float, 4, CopyKind::Dword, {}});
        reg.add_type({Int, {}, 4, CopyKind::Dword, {}});
        reg.add_type({Text, {}, 0, CopyKind::SetValue, {}});
        const CopyFn record = [this](Values& v, ParamId dest, ParamId src) {
            copied.push_back(dest);
            const Bytes b = bytes(v.read(src, false));
            v.store().set_value_raw(dest, b);
        };
        reg.add_type({Logged, Float, 4, CopyKind::Custom, record});
        reg.add_type({LoggedText, Text, 0, CopyKind::Custom, record});
    }

    ParamInit init() const {
        return [this](ParamId, const Param& p) { return reg.initial_value(p.type); };
    }
};

}  // namespace

int main() {
    reck2::test::Suite suite;

    suite.run("input read: the real source is the direct source or the end of the shared chain (3, Input read)",
              [](reck2::test::Suite& t) {
                  Types ty;
                  Module m;
                  const BehaviorId g = m.add_graph({}, "G");
                  const ParamId l = m.add_local_param(g, Float, "l");
                  const BehaviorId b = m.add_block(g, m.add_prototype({1, 2}, 1), "B");
                  const ParamInId a = m.add_input_param(b, Float, "a");
                  const ParamInId s1 = m.add_input_param(b, Float, "s1");
                  const ParamInId s2 = m.add_input_param(b, Float, "s2");
                  const ParamInId c1 = m.add_input_param(b, Float, "c1");
                  const ParamInId c2 = m.add_input_param(b, Float, "c2");
                  const ParamInId dead = m.add_input_param(b, Float, "dead");
                  const ParamInId to_dead = m.add_input_param(b, Float, "to dead");
                  m.set_source_raw(a, l);
                  m.share_source_raw(s1, a);
                  m.share_source_raw(s2, s1);
                  m.share_source_raw(c1, c2);  // a cycle: CK's GetRealSource gives NULL
                  m.share_source_raw(c2, c1);
                  m.share_source_raw(to_dead, dead);
                  m.free_entry(dead);
                  Store store;
                  if (!RECK2_CHECK(t, store.add_script(m, g, ty.init())))
                      return;
                  Values v(m, store, ty.reg);
                  const Bytes one = u32(0x3f800000);
                  store.set_value_raw(l, one);

                  RECK2_CHECK(t, v.real_source(a) == l && v.real_source(s2) == l);
                  RECK2_CHECK(t, bytes(v.read(s2)) == one);
                  Bytes buf(4);
                  RECK2_CHECK(t, v.get_value(s2, buf) == Result::Ok && buf == one);
                  RECK2_CHECK(t, !v.real_source(c1) && v.read(c1).empty());
                  RECK2_CHECK(t, v.get_value(c1, buf) == Result::NotInitialized);
                  RECK2_CHECK(t, !v.real_source(to_dead));
              });

    suite.run("write propagation: destinations in list order, depth first; a SetValue copier propagates twice "
              "(3, Write propagation)",
              [](reck2::test::Suite& t) {
                  Types ty;
                  Module m;
                  const BehaviorId g = m.add_graph({}, "G");
                  const BehaviorId b = m.add_block(g, m.add_prototype({1, 2}, 1), "B");
                  // A -> [B, C], B -> [D]: D is written before C.
                  const ParamId a = m.add_output_param(b, Float, "A");
                  const ParamId bo = m.add_output_param(b, Float, "B");
                  const ParamId c = m.add_local_param(g, Logged, "C");
                  const ParamId d = m.add_local_param(g, Logged, "D");
                  m.add_destination_raw(a, bo);
                  m.add_destination_raw(a, c);
                  m.add_destination_raw(bo, d);
                  // T -> [U], U -> [W], strings: U's copier is SetValue, a
                  // virtual call that propagates, and CopyValue propagates again.
                  const ParamId tx = m.add_output_param(b, Text, "T");
                  const ParamId u = m.add_output_param(b, Text, "U");
                  const ParamId w = m.add_local_param(g, LoggedText, "W");
                  m.add_destination_raw(tx, u);
                  m.add_destination_raw(u, w);
                  // An empty value: SetValue with size 0 is NOTINITIALIZED and
                  // does not propagate.
                  const ParamId e = m.add_output_param(b, Text, "E");
                  m.add_destination_raw(e, w);
                  Store store;
                  if (!RECK2_CHECK(t, store.add_script(m, g, ty.init())))
                      return;
                  Values v(m, store, ty.reg);

                  const Bytes x = u32(7);
                  RECK2_CHECK(t, v.set_value(a, x.data(), 4) == Result::Ok);
                  RECK2_CHECK(t, ty.copied == (std::vector<ParamId>{d, c}));
                  RECK2_CHECK(t, bytes(v.read(bo)) == x && bytes(v.read(d)) == x && bytes(v.read(c)) == x);

                  ty.copied.clear();
                  const Bytes hi{'h', 'i', 0};
                  RECK2_CHECK(t, v.set_value(tx, hi.data(), 3) == Result::Ok);  // 0 bytes -> 3: reallocated
                  RECK2_CHECK(t, ty.copied == (std::vector<ParamId>{w, w}));
                  RECK2_CHECK(t, bytes(v.read(u)) == hi && bytes(v.read(w)) == hi);

                  // The write pointer does not propagate (CKParameter::GetWriteDataPtr).
                  ty.copied.clear();
                  v.write_ptr(a)[0] = 9;
                  RECK2_CHECK(t, ty.copied.empty() && as_u32(v.read(bo)) == 7);
                  // Size 0 keeps the size and copies that many bytes (CKParameter::SetValue).
                  const Bytes y = u32(5);
                  RECK2_CHECK(t, v.set_value(a, y.data(), 0) == Result::Ok && bytes(v.read(a)) == y);
                  RECK2_CHECK(t, as_u32(v.read(bo)) == 5);
                  ty.copied.clear();
                  RECK2_CHECK(t, v.set_value(e, hi.data(), 0) == Result::NotInitialized && v.read(e).empty());
                  RECK2_CHECK(t, ty.copied.empty());
              });

    suite.run("a copier that edits the destination list: read by position, an appended destination is visited, "
              "a removed one is not (defined here; CK's iterator dangles)",
              [](reck2::test::Suite& t) {
                  Types ty;
                  // X's copier runs `edit` once.
                  std::function<void()> edit;
                  constexpr Guid Editing{0x11111111, 0x00000003};
                  ty.reg.add_type({Editing, Float, 4, CopyKind::Custom, [&](Values&, ParamId dest, ParamId) {
                                       ty.copied.push_back(dest);
                                       if (edit)
                                           std::exchange(edit, {})();
                                   }});
                  Module m;
                  const BehaviorId g = m.add_graph({}, "G");
                  const BehaviorId b = m.add_block(g, m.add_prototype({1, 2}, 1), "B");
                  const ParamId a = m.add_output_param(b, Float, "A");
                  const ParamId x = m.add_local_param(g, Editing, "X");
                  const ParamId y = m.add_local_param(g, Logged, "Y");
                  const ParamId z = m.add_local_param(g, Logged, "Z");
                  m.add_destination_raw(a, x);
                  m.add_destination_raw(a, y);
                  Store store;
                  if (!RECK2_CHECK(t, store.add_script(m, g, ty.init())))
                      return;
                  Values v(m, store, ty.reg);
                  const Bytes one = u32(1);

                  edit = [&] { m.add_destination_raw(a, z); };
                  RECK2_CHECK(t, v.set_value(a, one.data(), 4) == Result::Ok);
                  RECK2_CHECK(t, ty.copied == (std::vector<ParamId>{x, y, z}));

                  ty.copied.clear();
                  edit = [&] { remove_destination(m, a, y); };  // [X, Y, Z] -> [X, Z]
                  RECK2_CHECK(t, v.set_value(a, one.data(), 4) == Result::Ok);
                  RECK2_CHECK(t, ty.copied == (std::vector<ParamId>{x, z}));
              });

    suite.run("a cycle of destinations or operations ends at once (defined here; CK overflows the stack)",
              [](reck2::test::Suite& t) {
                  Types ty;
                  int runs = 0;
                  ty.reg.add_operation(Twice, Int, Int, GuidNone, [&runs](Values& v, ParamId, ParamInId in1, ParamInId) {
                      ++runs;
                      v.read(in1);
                  });
                  Module m;
                  const BehaviorId g = m.add_graph({}, "G");
                  const BehaviorId b = m.add_block(g, m.add_prototype({1, 2}, 1), "B");
                  // P -> Q -> P, strings: each level propagates twice.
                  const ParamId p = m.add_output_param(b, Text, "P");
                  const ParamId q = m.add_output_param(b, Text, "Q");
                  m.add_destination_raw(p, q);
                  m.add_destination_raw(q, p);
                  // An operation reading its own output.
                  const OperationId op = m.add_operation(g, Twice, Int, Int, GuidNone);
                  m.set_source_raw(m.operation(op)->in1, m.operation(op)->out);
                  Store store;
                  if (!RECK2_CHECK(t, store.add_script(m, g, ty.init())))
                      return;
                  Values v(m, store, ty.reg);
                  v.bind(op);
                  const Bytes hi{'h', 'i', 0};
                  RECK2_CHECK(t, v.set_value(p, hi.data(), 3) == Result::Ok);
                  RECK2_CHECK(t, bytes(v.read(q)) == hi);
                  RECK2_CHECK(t, v.evaluate(op) == Result::Ok && runs == 1);
              });

    suite.run("a myself local refuses writes; an incompatible type refuses CopyValue (3, \"This\" parameters)",
              [](reck2::test::Suite& t) {
                  Types ty;
                  Module m;
                  m.declare_object(12, WorldObject{33, Float});
                  const BehaviorId g = m.add_graph({}, "G");
                  m.behavior_mut(g)->owner_object = 12;
                  const ParamId me = m.add_local_param(g, Float, "me");
                  m.param_mut(me)->object_flags |= object_flags::ParamThis;
                  const ParamId f = m.add_local_param(g, Float, "f");
                  const ParamId s = m.add_local_param(g, Text, "s");
                  Store store;
                  if (!RECK2_CHECK(t, store.add_script(m, g, ty.init())))
                      return;
                  Values v(m, store, ty.reg);
                  const Bytes x = u32(1);
                  RECK2_CHECK(t, v.set_value(me, x.data(), 4) == Result::InvalidParameter);
                  RECK2_CHECK(t, v.copy_value(me, f) == Result::InvalidParameter);
                  RECK2_CHECK(t, v.write_ptr(me).empty());
                  RECK2_CHECK(t, as_u32(v.read(me)) == 12);  // still the owner's CK_ID
                  RECK2_CHECK(t, v.copy_value(f, s) == Result::InvalidParameterType);
              });

    suite.run("operations are pulled on every read: each read runs the chain again and writes the output's "
              "destinations; no read, no run (3, Parameter operations)",
              [](reck2::test::Suite& t) {
                  Types ty;
                  int counted = 0;
                  // Count: out = number of runs so far. Twice: out = in1 + in1,
                  // reading in1 twice as CKFloatRandomFloatFloat reads p1 twice.
                  ty.reg.add_operation(Count, Int, GuidNone, GuidNone,
                                       [&counted](Values& v, ParamId out, ParamInId, ParamInId) {
                                           ++counted;
                                           const Bytes b = u32(static_cast<std::uint32_t>(counted));
                                           v.write_ptr(out)[0] = b[0];
                                       });
                  ty.reg.add_operation(Twice, Int, Int, GuidNone, [](Values& v, ParamId out, ParamInId in1, ParamInId) {
                      const std::uint32_t first = as_u32(v.read(in1));
                      const std::uint32_t second = as_u32(v.read(in1));
                      const Bytes b = u32(first + second);
                      v.write_ptr(out)[0] = b[0];
                  });
                  Module m;
                  const BehaviorId g = m.add_graph({}, "G");
                  const OperationId count = m.add_operation(g, Count, Int, GuidNone, GuidNone);
                  const OperationId twice = m.add_operation(g, Twice, Int, Int, GuidNone);
                  const OperationId idle = m.add_operation(g, Count, Int, GuidNone, GuidNone);
                  m.set_source_raw(m.operation(twice)->in1, m.operation(count)->out);
                  const ParamId copy = m.add_local_param(g, Int, "copy");
                  m.add_destination_raw(m.operation(twice)->out, copy);
                  const BehaviorId b = m.add_block(g, m.add_prototype({1, 2}, 1), "B");
                  const ParamInId pin = m.add_input_param(b, Int, "p");
                  m.set_source_raw(pin, m.operation(twice)->out);
                  Store store;
                  if (!RECK2_CHECK(t, store.add_script(m, g, ty.init())))
                      return;
                  Values v(m, store, ty.reg);
                  for (const OperationId op : {count, twice, idle})
                      v.bind(op);

                  RECK2_CHECK(t, as_u32(v.read(pin)) == 1 + 2 && counted == 2);
                  RECK2_CHECK(t, as_u32(v.read(copy)) == 3);  // the evaluation wrote the destination
                  RECK2_CHECK(t, as_u32(v.read(pin)) == 3 + 4 && counted == 4);
                  RECK2_CHECK(t, as_u32(v.read(copy)) == 7);
                  // Without update the stored bytes of the last run (GetReadDataPtr(FALSE)).
                  RECK2_CHECK(t, as_u32(v.read(m.operation(twice)->out, false)) == 7 && counted == 4);
                  // CopyValue with update evaluates the source.
                  RECK2_CHECK(t, v.copy_value(copy, m.operation(twice)->out, true) == Result::Ok && counted == 6);
                  RECK2_CHECK(t, as_u32(v.read(copy)) == 5 + 6);
                  // Nobody read "idle": it never ran.
                  RECK2_CHECK(t, as_u32(v.read(m.operation(idle)->out, false)) == 0);
              });

    suite.run("operation lookup at binding: swapped inputs, parent types, no function copies In1; the binding "
              "stays until the next bind (3, Parameter operations)",
              [](reck2::test::Suite& t) {
                  Types ty;
                  ParamInId first;
                  // Registered for (Int, Float) only; an operation on (Float, Int)
                  // finds it with the inputs swapped (CKParameterOperation::Update).
                  ty.reg.add_operation(Sub, Int, Int, Float, [&first](Values&, ParamId, ParamInId in1, ParamInId) {
                      first = in1;
                  });
                  // Registered for Float; found for Angle through DerivedFrom.
                  ty.reg.add_operation(Twice, Float, Float, Float, [&first](Values&, ParamId, ParamInId in1, ParamInId) {
                      first = in1;
                  });
                  Module m;
                  const BehaviorId g = m.add_graph({}, "G");
                  const ParamId src = m.add_local_param(g, Float, "src");
                  const OperationId sub = m.add_operation(g, Sub, Int, Float, Int);
                  const OperationId twice = m.add_operation(g, Twice, Float, Angle, Angle);
                  const OperationId none = m.add_operation(g, Count, Float, Float, Float);
                  for (const OperationId op : {sub, twice, none}) {
                      m.set_source_raw(m.operation(op)->in1, src);
                      m.set_source_raw(m.operation(op)->in2, src);
                  }
                  Store store;
                  if (!RECK2_CHECK(t, store.add_script(m, g, ty.init())))
                      return;
                  Values v(m, store, ty.reg);
                  for (const OperationId op : {sub, twice, none})
                      v.bind(op);
                  RECK2_CHECK(t, v.evaluate(sub) == Result::Ok && first == m.operation(sub)->in2);
                  RECK2_CHECK(t, v.evaluate(twice) == Result::Ok && first == m.operation(twice)->in1);
                  const Bytes x = u32(42);
                  store.set_value_raw(src, x);
                  RECK2_CHECK(t, v.evaluate(none) == Result::NotInitialized);
                  RECK2_CHECK(t, bytes(v.read(m.operation(none)->out, false)) == x);
                  // A function registered later reaches the operation only at its next bind.
                  ty.reg.add_operation(Count, Float, Float, Float, [&first](Values&, ParamId, ParamInId in1, ParamInId) {
                      first = in1;
                  });
                  RECK2_CHECK(t, v.evaluate(none) == Result::NotInitialized);
                  RECK2_CHECK(t, v.bind(none) && v.evaluate(none) == Result::Ok && first == m.operation(none)->in1);
                  // An input with a type other than CKPGUID_NONE and no source: no call.
                  first = {};
                  m.set_source_raw(m.operation(twice)->in2, {});
                  RECK2_CHECK(t, v.evaluate(twice) == Result::NotInitialized && !first);
              });

    return suite.finish();
}
