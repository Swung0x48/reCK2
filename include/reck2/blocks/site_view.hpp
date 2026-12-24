#pragma once

// The site view (docs/spec/native-code.md): what a block's own source sees
// when it is compiled into printed code for one block of a script. The classes
// are in site_view.inc, which every site includes into its own namespace after
// the constants the printer wrote there; this file is what they share.

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <new>

#include "CKAll.h"

#include "reck2/lean/native_steps.hpp"

#undef CreateCKBehaviorPrototype
#undef CreateCKObjectDeclaration
#define CreateCKBehaviorPrototype(name) (new CKBehaviorPrototype)
#define CreateCKObjectDeclaration(name) (new CKObjectDeclaration)
// Scripts of other objects, as the site's CKBehavior names them (Other in site_view.inc).
#define GetScript(i) GetScript(i)->*other

// The site itself: gives whether the block asks to be run again.
#define RECK2_SITE(Function)                                                                                       \
    RECK2_INLINE bool site(const reck2::lean::native::Frame& f, std::uint32_t behavior, std::uint64_t& opened) {   \
        CKBehavior block(f, behavior);                                                                             \
        CKContext context{f.context, manager(f.ref)};                                                              \
        CKParameterManager types;                                                                                  \
        const CKBehaviorContext call{&block, f.context->m_BehaviorContext.DeltaTime, &context, &types, 0, nullptr}; \
        int result;                                                                                                \
        RECK2_INLINE_CALLS result = Function(call);                                                                \
        opened = block.opened;                                                                                     \
        return (result & CKBR_ACTIVATENEXTFRAME) != 0;                                                             \
    }
// A manager whose class finds the instance itself.
#define RECK2_SITE_MANAGER(Class)                                                                                       \
    struct Class : ::Class {                                                                                            \
        RECK2_INLINE static Class* GetManager(CKContext* c) {                                                           \
            return static_cast<Class*>(static_cast<::Class*>(static_cast<CKBaseManager*>(c->its_manager)));            \
        }                                                                                                               \
    };
// The operation the block runs: the engine's own function, included before this (operations/, src/blocks/CMakeLists.txt).
#define RECK2_SITE_OPERATION(Function)                                                                                  \
    RECK2_INLINE void CK_PARAMETEROPERATION::operator()(CKContext* c, CKParameterOut* to, CKParameterIn* a, CKParameterIn* b) const { \
        RECK2_INLINE_CALLS Function(c, to, a, b);                                                                       \
    }
// Runs the function that makes a prototype for the tables it fills.
#define RECK2_FILL(site, Function)                        \
    {                                                     \
        site::CKBehaviorPrototype* made = nullptr;        \
        site::Function(&made);                            \
        delete made;                                      \
    }
