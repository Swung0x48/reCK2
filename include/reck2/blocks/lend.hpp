#pragma once

// How a building block gets at the address of a value. CKLent.h, which the block libraries bring, asks here and hands out
// a handle that cannot be kept. Edit and Write mark the value (state/mark.hpp). Read does not: nobody can write through
// its handle. With CK2 that header declares the same for itself, over CK's raw functions.
//
// A library compiled with CK_LENT_ONLY cannot name the raw functions.

#include "CKTypes.h"

class CKObject;

namespace reck2::blocks {
struct EngineTable;
EngineTable engine_table();  // it takes the classes' Lend functions into the table for sites
}  // namespace reck2::blocks

#define CK_LENDS 1

enum class CKLoan { Read, Edit, Write };  // GetReadDataPtr; the same, to write through; GetWriteDataPtr

// Also of the views and sites blocks are compiled against (view.hpp, site_view.inc): they have the same functions.
struct CKLend {
    template <class P, class... A>
    static void* Parameter(P* p, CKLoan how, A... update) { return p->Lend(how, update...); }
    template <class B>
    static void* Input(B* b, CKLoan how, int i) { return b->LendInput(how, i); }
    template <class B>
    static void* Output(B* b, CKLoan how, int i) { return b->LendOutput(how, i); }
    template <class B>
    static void* Local(B* b, CKLoan how, int i) { return b->LendLocal(how, i); }

    // The handles alive in the object's world. A library compiled with CK_COUNT_LENDS, for a test, counts them, and a
    // snapshot is refused while there is one.
    static int* Count(CKObject* of);
};

// In CK's classes: what the raw functions are to the source that includes them.
#if defined(CK_LENT_ONLY)
#define CK_RAW_ADDRESSES private
#else
#define CK_RAW_ADDRESSES public
#endif
