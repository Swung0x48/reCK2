#pragma once

// What a printed script includes first (docs/spec/native-code.md section 4): the engine's functions, each defined here as
// a call through the table the engine handed over. Block sources and headers stay as they are; what they call is this
// library's own definition of the function they were written against. In a library that is compiled to be linked into the
// program (RECK2_LINKED_IN) it is the engine's: the linker finds it.

#if defined(RECK2_MODULES_DIFFER)
#error "The libraries of the blocks a site can be made of are not compiled alike (reck2_module_kit)."
#endif

#include <cstdarg>
#include <cstdio>

#include "reck2/blocks/buffer_local.hpp"
#include "reck2/blocks/engine_table.hpp"
#include "reck2/lean/native.hpp"

namespace reck2::blocks {

inline EngineTable engine;  // one for the whole library, written when an engine takes it (take_engine, library.hpp)

template <typename Class, typename Result, typename... Args>
struct Bound {
    Result (*function)(Class*, Args...);
    Class* object;
    Result operator()(Args... args) const { return function(object, static_cast<Args>(args)...); }
};
template <typename Class, typename Result, typename... Args>
Bound(Result (*)(Class*, Args...), Class*) -> Bound<Class, Result, Args...>;

}  // namespace reck2::blocks

#if !defined(RECK2_LINKED_IN)
#define RECK2_METHOD(result, class, name, parameters, arguments) \
    inline result class ::name parameters { return reck2::blocks::Bound{reck2::blocks::engine.class##_##name, this} arguments; }
#define RECK2_CONSTRUCTOR(class, parameters, arguments) \
    inline class ::class parameters { reck2::blocks::Bound{reck2::blocks::engine.class##_construct, this} arguments; }
#define RECK2_DESTRUCTOR(class) \
    inline class ::~class() { reck2::blocks::Bound{reck2::blocks::engine.class##_destroy, this}(); }
#define RECK2_FUNCTION(result, slot, name, parameters, arguments) \
    inline result name parameters { return reck2::blocks::engine.slot arguments; }
#include "reck2/blocks/engine_table.inc"
#undef RECK2_METHOD
#undef RECK2_CONSTRUCTOR
#undef RECK2_DESTRUCTOR
#undef RECK2_FUNCTION

// Variable arguments do not go through a table: formatted here, as CK does it.
inline CKERROR CKContext::OutputToConsoleEx(CKSTRING format, ...) {
    char text[256];
    std::va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof text, format, args);
    va_end(args);
    return OutputToConsole(text, FALSE);
}
#endif
