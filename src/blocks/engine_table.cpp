// The engine's side of the table: each function called as the engine itself calls it.

#include "reck2/blocks/engine_table.hpp"

#include <new>

#if defined(_MSC_VER) && !defined(_DLL)
#error "What a module allocates the engine may free: both take the C runtime from its DLL (/MD, reck2_module_kit)."
#endif

namespace reck2::blocks {
namespace {

#include RECK2_ENGINE_NAME  // EngineName, ModuleOptions (reck2_module_kit, CMakeLists.txt)

// `call`, which takes the object and the arguments of Signature, as a function.
template <typename Class, typename Signature, auto call>
struct Thunk;
template <typename Class, typename Result, typename... Args, auto call>
struct Thunk<Class, Result(Args...), call> {
    static Result run(Class* object, Args... args) { return call(object, args...); }
};

}  // namespace

EngineTable engine_table() {
    EngineTable table;
// The slot's name is put together first: windows.h has macros by the names of some methods.
#define RECK2_SLOT(result, class, slot, name, parameters, arguments) \
    table.slot = &Thunk<class, result parameters, [](class* o, auto&... a) -> result { return o->name(a...); }>::run;
#define RECK2_METHOD(result, class, name, parameters, arguments) RECK2_SLOT(result, class, class##_##name, name, parameters, arguments)
#define RECK2_PRIVATE_METHOD(result, class, name, public_name, parameters, arguments) \
    RECK2_SLOT(result, class, class##_##name, public_name, parameters, arguments)
#define RECK2_CONSTRUCTOR(class, parameters, arguments) \
    table.class##_construct = &Thunk<class, void parameters, [](class* o, auto&... a) { new (o) class(a...); }>::run;
#define RECK2_DESTRUCTOR(class) \
    table.class##_destroy = &Thunk<class, void(), [](class* o) { o->~class(); }>::run;
#define RECK2_FUNCTION(result, slot, name, parameters, arguments) table.slot = &name;
#include "reck2/blocks/engine_table.inc"
#undef RECK2_SLOT
#undef RECK2_METHOD
#undef RECK2_PRIVATE_METHOD
#undef RECK2_CONSTRUCTOR
#undef RECK2_DESTRUCTOR
#undef RECK2_FUNCTION
    return table;
}

const char* engine_name() { return EngineName; }
const char* module_options() { return ModuleOptions; }

}  // namespace reck2::blocks
