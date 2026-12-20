#pragma once

// Pass 0 of the oracle replay (replay.hpp): writing a structure block into the
// VM's module, and reading it back apart from the writer.

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "reck2/interp/kernel.hpp"
#include "reck2/program/program.hpp"
#include "reck2/vm/vm.hpp"
#include "replay.hpp"

namespace reck2::oracle {

// Host numbers in program::Kernel, taken from the VM's counter (Vm::last_host)
// so that the handle layer's never coincide with them. Blocks with fn=host get
// the replay kernel under `replay`; callbacks named "host" get `callback`,
// which nothing registers (no message reaches a callback no prototype gives).
struct Hosts {
    std::uint32_t replay = 0;
    std::uint32_t callback = 0;
};

// How many live roots hold a CK_ID: as an entry of their walk, or as an
// object outside their walk that they reference (an X line). An entry no
// live root holds is freed: its object is gone in CK (a destroyed root takes
// its entries with it, and CK hands their CK_IDs out again).
struct Holding {
    std::uint32_t walk = 0;
    std::uint32_t refs = 0;
};

// The entry kind of a structure line's tag.
std::optional<program::Kind> kind_of_tag(std::string_view tag);

// The CK_ID of the entry a handle names; nullopt when it names none.
std::optional<std::uint32_t> object_id_of(const program::Module& m, program::Ref r);

// What one structure block did to the VM.
struct Installed {
    program::BehaviorId root;
    std::vector<std::uint32_t> walk_ids;  // CK_ID per structure entry #n
    std::vector<program::Ref> entries;    // entry per structure entry #n
    std::vector<std::uint32_t> ref_ids;   // X objects that have an entry
    bool touched_others = false;          // it rewrote an entry another live root's walk holds
};

// The CK_IDs the root held through its previous structure block.
struct PreviousBlock {
    const std::vector<std::uint32_t>& walk_ids;
    const std::vector<std::uint32_t>& ref_ids;
};

// Writes one structure block (oracle-trace.md 4.3) into the VM's module.
// Structure entry #n is the entry of its CK_ID: the existing one when the
// object table has it (the same CK object, in this root's walk before or in
// another root's, or an X object some root references), else a new one, which
// gets its CK_ID at once. Its program fields are written whole from the line,
// so every list goes in exactly as CK held it; no edit operation runs and
// nothing is re-sorted. An X object the table does not have becomes a
// floating entry of its class's kind (no walk reaches it, so no mirror lists
// it and the file records no state of it; a class no kind stands for is a
// NULL reference). The store gives the new entries their state at the next
// sync, floating ones too. `stale` is a freed entry number, made on first use.
class StructureWriter {
public:
    StructureWriter(vm::Vm& vm, program::Ref& stale, Summary& s, const interp::KernelFn& kernel, Hosts hosts,
                    const std::map<std::uint32_t, Holding>& holding, PreviousBlock previous)
        : vm_(vm), stale_(stale), s_(s), kernel_(kernel), hosts_(hosts), holding_(holding), previous_(previous) {}

    bool write(const std::vector<std::string>& text, Installed& out, std::string& error);

private:
    bool fail(std::string why) {
        if (error_.empty())
            error_ = std::move(why);
        return false;
    }
    // Holders of a CK_ID other than this root's previous structure block.
    Holding others(std::uint32_t id) const;
    program::Ref ref(std::string_view t);
    template <program::Kind K>
    std::vector<program::Id<K>> list(std::string_view t);
    bool fill(std::size_t n, const std::vector<std::string_view>& parts);

    vm::Vm& vm_;
    program::Ref& stale_;
    Summary& s_;
    const interp::KernelFn& kernel_;
    Hosts hosts_;
    const std::map<std::uint32_t, Holding>& holding_;
    PreviousBlock previous_;
    std::string error_;
    std::vector<program::Ref> entry_;          // per structure entry #n
    std::map<std::uint32_t, bool> declared_;   // X CK_IDs of this block -> built as an entry
};

// Reads back what a structure block put into the module, apart from the
// writer: structure entry #n must be an entry of its line's kind with its
// line's CK_ID, and every reference field must name the entry of the CK_ID
// the line names (#n: the CK_ID of line n; x<id>: id), of the field's kind,
// and that entry must be the object table's entry of the CK_ID, not a second
// entry carrying the same CK_ID. 0 must be empty, stale a handle that names
// nothing, and a reference to an X object whose class no entry kind stands
// for empty. Returns the number of references checked; nullopt with `error`
// set at the first mismatch.
std::optional<std::uint64_t> read_back(const program::Module& m, const vm::ObjectTable& objects,
                                       const std::vector<std::string>& text,
                                       const std::vector<program::Ref>& entries, std::string& error);

// One CK object is one entry: every live entry but a prototype must be the
// object table's entry of its own CK_ID. A second entry carrying a CK_ID
// (one the writer made instead of reusing the table's, or an older one a
// referrer kept) breaks it even when every handle still reads back the right
// CK_ID. Adds the entries found to be their CK_ID's table entry to `checked`;
// returns the first violation, empty when there is none.
std::string object_table_violation(const program::Module& m, const vm::ObjectTable& objects,
                                   std::uint64_t& checked);

}  // namespace reck2::oracle
