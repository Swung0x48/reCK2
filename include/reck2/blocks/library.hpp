#pragma once

// What makes compiled scripts a CK plugin: the one unit of a library that is not a script (lean/library.hpp writes it)
// includes this and ends with RECK2_LIBRARY.

#include "reck2/blocks/module.hpp"

namespace reck2::blocks {

// native::Library::take_engine.
inline void take_engine(const lean::native::Library& library, const void* table) {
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
inline CKPluginInfo* library_info(CK_INITINSTANCEFCT init) {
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
    info.plugin.m_InitInstanceFct = init;
    return &info.plugin;
}

}  // namespace reck2::blocks

#if defined(_WIN32)
#define RECK2_EXPORT extern "C" __declspec(dllexport)
#else
#define RECK2_EXPORT extern "C" __attribute__((visibility("default")))
#endif

// What every CK plugin exports. `table`: the library's native::Library, which its init function hands to the context.
// Nothing is called through the engine's table there, and of the engine's layout only what every plugin goes by is used:
// where a context has its behaviour manager, and the order of that one's virtual functions.
#define RECK2_LIBRARY(table)                                                                    \
    RECK2_EXPORT int CKGetPluginInfoCount() { return 1; }                                       \
    RECK2_EXPORT CKPluginInfo* CKGetPluginInfo(int) {                                           \
        return reck2::blocks::library_info([](CKContext* context) -> CKERROR {                  \
            context->m_BehaviorManager->TakeScripts(table);                                     \
            return CK_OK;                                                                       \
        });                                                                                     \
    }
