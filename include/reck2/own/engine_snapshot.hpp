#pragma once

// Snapshots of everything reCK2 owns of a context: the scripts' state (snapshot.hpp), the behaviour manager's frame
// record (frame_record.hpp) and, by the rows its owner gives, what the values lead to that are addresses. The rest of the
// world is the host's. Taken and put back between two frames. The order of a restore:
//
//   check        nothing is written if the scripts are others or were edited
//   (the host puts back which objects there are: a value outside the scripts that died since is there again under its
//   CK_ID, what came is gone; until then a CK_ID can name another object. An active object that died is not replaced)
//   put_back     for the world's handlers and `load`, which read values
//   (the parts of the world whose code calls the engine)
//   put_back_addresses
//   put_back     once more, last: that code may have opened ports, written values or asked for objects' next frame
//
// Values are written as bytes, never through CKParameter::SetValue, which writes the destinations too.

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "CKAll.h"
#include "reck2/own/engine.hpp"
#include "reck2/own/frame_record.hpp"
#include "reck2/own/snapshot.hpp"

namespace reck2::own {

// How to keep what an address leads to: for all values of a type, or for those a block of one kind has.
struct AddressRow {
    CKGUID type;
    CKGUID block;  // its prototype; CKGUID(): whoever has the value
    void (*save)(CKParameter& value, std::vector<std::byte>& to);
    bool (*load)(CKParameter& value, std::span<const std::byte> from);
};

struct EngineSnapshot {
    ScriptSnapshot scripts;
    FrameRecord frame;
    struct Kept {
        program::ParamId value;
        CK_ID object;
        const AddressRow* row;
        std::uint32_t end;  // of its bytes in `kept`
    };
    std::vector<Kept> rows;
    std::vector<std::byte> kept;

    std::size_t bytes() const;
};

class EngineSnapshots {
public:
    // The rows outlive the snapshots.
    explicit EngineSnapshots(CKContext& context, std::span<const AddressRow> rows = {});

    // The host gave an object it made again the number it had (its m_ID).
    void renumbered(CKObject& object);

    // `into` keeps its memory for the next one.
    void take(EngineSnapshot& into);
    // These say what is wrong, before they write anything but for a `load` that fails. The second put_back can refuse
    // too, if the host's code in between edited a script or deleted a value.
    std::optional<std::string> check(const EngineSnapshot& from);
    std::optional<std::string> put_back(const EngineSnapshot& from);
    std::optional<std::string> put_back_addresses(const EngineSnapshot& from);
    // Where two snapshots of this context part first. What the rows keep is not compared.
    std::optional<std::string> compare(const EngineSnapshot& a, const EngineSnapshot& b) const;

    // The addresses no row keeps, but for those that are null.
    std::vector<CKParameter*> without_row(const EngineSnapshot& of) const;

private:
    CKParameter* value(program::ParamId id) const { return static_cast<CKParameter*>(engine_.object(id)); }
    program::ParamId find(CK_ID object) const;  // the value it names now
    const AddressRow* row_of(CKParameter& value) const;

    CKContext& ck_;
    Engine& engine_;
    ScriptSnapshots scripts_;
    std::span<const AddressRow> rows_;
};

}  // namespace reck2::own
