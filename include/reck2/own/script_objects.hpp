#pragma once

// The scripts' objects from bytes, in a context that has none yet: with CK2's CKRuntimeSnapshot::CreateObjects, which
// makes all objects of a table under their numbers and asks here for those of the script classes.
//
//   ScriptObjects scripts(context, functions);
//   if (!scripts.read(bytes)) ...                                         // scripts.refused() says why
//   const CKSnapshotObjectMaker maker = scripts.maker();
//   CKRuntimeSnapshot::CreateObjects(&context, revision, table, size, &maker);
//   if (!scripts.complete()) ...
//
// The scripts are whole then and in their first state, their values empty or zero. What an object of the world has of them
// (CKBeObject's list) is its own to bring back; the state comes last (script_section.hpp).
//
// The bytes, little-endian, in words of 32 bits: Magic | Format | functions: a count, then of each its name, a length and
// its bytes, filled up to a word; no length for one that no block runs now | the program (codec/binary.hpp), with the
// CK_IDs of the table made at the same moment.

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "CKRuntimeSnapshot.h"
#include "reck2/own/engine.hpp"

namespace reck2::own {

// Who knows the functions that blocks were given beside their prototypes' (CKBehavior::SetFunction, SetCallbackFunction).
class FunctionNames {
public:
    virtual program::Name name(Engine::Function function) = 0;
    virtual Engine::Function function(const std::string& name) = 0;  // nullptr: none here

protected:
    ~FunctionNames() = default;
};

class ScriptObjects {
public:
    ScriptObjects(CKContext& context, FunctionNames& functions) : ck_(context), functions_(functions) {}
    ~ScriptObjects();
    ScriptObjects(const ScriptObjects&) = delete;
    ScriptObjects& operator=(const ScriptObjects&) = delete;

    // The scripts of the context, between two frames. Empty: refused() says why.
    std::vector<std::uint8_t> write();

    // Refuses with nothing changed. From then on the program is there, and waits for its objects.
    bool read(std::span<const std::uint8_t> bytes);
    CKSnapshotObjectMaker maker();
    // Whether every part of the program got its object, and every script object made is a part of it.
    bool complete();

    const std::string& refused() const { return refused_; }

private:
    CKObject* make(CK_ID number, CK_CLASSID cid, bool dynamic);
    bool refuse(std::string why);

    CKContext& ck_;
    FunctionNames& functions_;
    std::vector<program::Ref> entries_;  // by CK_ID
    std::size_t objects_ = 0;            // how many of them there are
    std::string refused_;
};

}  // namespace reck2::own
