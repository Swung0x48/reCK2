#pragma once

// The one table through which printed code in a binary of its own reaches the engine (docs/spec/native-code.md section
// 4). The engine fills it (engine_table.cpp) and hands it over when it loads the module; the module has a copy, so that a
// call through it is one load and a call. engine_table.inc lists the functions.

#include <cstddef>

#include "CKAll.h"
#include "ParameterMath.h"  // the arithmetic of the engine's operations
#if defined(VX_X87_GAME)
#include <ivu_x87.hxx>

#include "X87Kernels/x87_kernels.h"
#endif

namespace reck2::blocks {

// A method takes its object as the first argument: a pointer to a member is another thing with each compiler.
template <typename Class, typename Signature>
struct MethodOf;
template <typename Class, typename Result, typename... Args>
struct MethodOf<Class, Result(Args...)> {
    using Pointer = Result (*)(Class*, Args...);
};
template <typename Class, typename Signature>
using Method = typename MethodOf<Class, Signature>::Pointer;

struct EngineTable {
    // The program's new and delete. What a library makes the engine may free, and the other way round, but a library would
    // have its own: a DLL always, a shared object when the program holds the C++ runtime itself, as the player does.
    void* (*allocate)(std::size_t size);
    void (*release)(void* block);
#define RECK2_METHOD(result, class, name, parameters, arguments) Method<class, result parameters> class##_##name;
#define RECK2_CONSTRUCTOR(class, parameters, arguments) Method<class, void parameters> class##_construct;
#define RECK2_DESTRUCTOR(class) Method<class, void()> class##_destroy;
#define RECK2_FUNCTION(result, slot, name, parameters, arguments) result(*slot) parameters;
#include "reck2/blocks/engine_table.inc"
#undef RECK2_METHOD
#undef RECK2_CONSTRUCTOR
#undef RECK2_DESTRUCTOR
#undef RECK2_FUNCTION
};

EngineTable engine_table();

// Of the head of a library (lean::Head): a hash of the sources and headers sites are made of, with the machine and the
// object format; the definitions and options they are compiled with that decide results.
const char* engine_name();
const char* module_options();

}  // namespace reck2::blocks
