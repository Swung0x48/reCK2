#pragma once

// What makes compiled scripts a CK plugin: the one unit of a library that is not a script (lean/library.hpp writes it)
// includes this.

#include <cstdlib>
#include <new>

#include "reck2/blocks/module.hpp"

namespace reck2::blocks {

// native::Library::take_engine; static, so that each of several libraries in one program makes its own scripts ready.
static void take_engine(const lean::native::Library& library, const void* table) {
    [[maybe_unused]] static const bool ready = [&] {
        engine = *static_cast<const EngineTable*>(table);
        for (const lean::native::Row& row : library.rows)
            row.code->prepare();
        return true;
    }();
}

// The same for every library of printed scripts, so that a program can tell them from other plugins.
inline const CKGUID LibraryGuid(0x7ec25c21, 0x4c1b0a7d);

// The strings are nobody's own and never freed: what XString does for that is the engine's, which is not known yet.
inline CKPluginInfo* library_info() {
    union Info {
        Info() : plugin() {
            const auto say = [](XString& to, const char* text) { static_cast<XBaseString&>(to) = XBaseString(text); };
            plugin.m_GUID = LibraryGuid;
            say(plugin.m_Description, "Compiled scripts");
            say(plugin.m_Author, "reCK2");
            say(plugin.m_Summary, "Scripts printed as C++ and compiled, for the engine they name");
            plugin.m_Version = lean::native::LibraryFormat;
            plugin.m_Type = CKPLUGIN_EXTENSION_DLL;
        }
        ~Info() {}
        CKPluginInfo plugin;
    };
    static Info info;
    return &info.plugin;
}

}  // namespace reck2::blocks

// What a library exports, unless it is compiled to be linked into the program (RECK2_LINKED_IN): what every CK plugin does,
// and its table for the engine (native::LibraryFunction). It has no init function: the engine reads, and the library calls
// nothing before it was taken.
#if !defined(RECK2_LINKED_IN)
#if defined(_WIN32)
#define RECK2_EXPORT extern "C" __declspec(dllexport)
#else
#define RECK2_EXPORT extern "C" __attribute__((visibility("default")))
#endif

RECK2_EXPORT int CKGetPluginInfoCount() { return 1; }
RECK2_EXPORT CKPluginInfo* CKGetPluginInfo(int) { return reck2::blocks::library_info(); }

// The engine's, by the table. A library makes nothing before an engine took it: what would, ends the program here, since
// the engine's delete does not know such a block.
void* operator new(std::size_t size) {
    if (!reck2::blocks::engine.allocate)
        std::abort();
    return reck2::blocks::engine.allocate(size);
}
void operator delete(void* block) noexcept {
    if (block)
        reck2::blocks::engine.release(block);
}
void operator delete(void* block, std::size_t) noexcept { ::operator delete(block); }

#undef RECK2_SCRIPT_LIBRARY
#define RECK2_SCRIPT_LIBRARY(name)                                                                                          \
    extern const reck2::lean::native::Library reck2_script_library_##name;                                                  \
    RECK2_EXPORT const reck2::lean::native::Library* CKGetScriptLibrary() { return &reck2_script_library_##name; }          \
    static_assert(true)
#endif
