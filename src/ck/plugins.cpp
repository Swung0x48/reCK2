// CKPluginManager.cpp and its part of CKGlobals.cpp, as far as plugins that only have an init function need them: libraries
// of printed scripts (docs/spec/native-code.md section 4). No categories, readers or prototypes.

#include <algorithm>
#include <cstring>
#include <string_view>

#include "CKAll.h"
#include "managers.hpp"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <dlfcn.h>
#endif

CKPluginEntry* g_TheCurrentPluginEntry = nullptr;

namespace {

struct Library {
    void* handle;
#if defined(_WIN32)
    explicit Library(const char* file) : handle(LoadLibraryA(file)) {}
    void* function(const char* name) const { return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(handle), name)); }
#else
    explicit Library(const char* file) : handle(dlopen(file, RTLD_NOW | RTLD_LOCAL)) {}
    void* function(const char* name) const { return dlsym(handle, name); }
#endif
};

// The one manager and the contexts there are, as in CKGlobals.cpp.
struct Plugins {
    CKPluginManager manager;
    XArray<CKPluginEntry*> entries;
    XArray<CKContext*> contexts;
};
Plugins& plugins() {
    static Plugins all;
    return all;
}

void init(CKPluginEntry& entry, CKContext* context) {
    g_TheCurrentPluginEntry = &entry;
    if (entry.m_PluginInfo.m_InitInstanceFct)
        entry.m_PluginInfo.m_InitInstanceFct(context);
    g_TheCurrentPluginEntry = nullptr;
}

}  // namespace

namespace reck2::ck {

void opened(CKContext* context) {
    plugins().contexts.PushBack(context);
    for (CKPluginEntry* const entry : plugins().entries)
        init(*entry, context);
}

void closed(CKContext* context) {
    plugins().contexts.Remove(context);
}

}  // namespace reck2::ck

CKPluginManager* CKGetPluginManager() {
    return &plugins().manager;
}

CKPluginManager::CKPluginManager() = default;
CKPluginManager::~CKPluginManager() = default;
CKPluginEntry::CKPluginEntry()
    : m_PluginDllIndex(), m_PositionInDll(), m_ReadersInfo(), m_BehaviorsInfo(), m_Active(), m_IndexInCategory(), m_NeededByFile() {}
CKPluginEntry::~CKPluginEntry() = default;

CKBOOL CKPluginManager::IsPluginLibraryFileName(const char* filename) {
#if defined(_WIN32)
    return std::string_view(filename).ends_with(".dll");
#elif defined(__APPLE__)
    return std::string_view(filename).ends_with(".dylib");
#else
    return std::string_view(filename).ends_with(".so");
#endif
}

CKPluginDll* CKPluginManager::GetPluginDllInfo(int index) {
    return index >= 0 && index < m_PluginDlls.Size() ? &m_PluginDlls[index] : nullptr;
}

CKERROR CKPluginManager::RegisterPlugin(CKSTRING path) {
    if (std::any_of(m_PluginDlls.Begin(), m_PluginDlls.End(), [path](const CKPluginDll& dll) { return std::strcmp(dll.m_DllFileName.CStr(), path) == 0; }))
        return CKERR_ALREADYPRESENT;
    const Library library(path);
    if (!library.handle)
        return CKERR_INVALIDPLUGIN;
    const auto count = reinterpret_cast<CKPluginGetInfoCountFunction>(library.function("CKGetPluginInfoCount"));
    const auto info = reinterpret_cast<CKPluginGetInfoFunction>(library.function("CKGetPluginInfo"));
    return info ? RegisterStaticPlugin(path, count, info) : CKERR_INVALIDPLUGIN;
}

CKERROR CKPluginManager::RegisterStaticPlugin(CKSTRING name, CKPluginGetInfoCountFunction count, CKPluginGetInfoFunction info,
                                              CKReaderGetReaderFunction, CKDLL_OBJECTDECLARATIONFUNCTION) {
    CKPluginDll dll;
    dll.m_DllFileName = name;
    dll.m_PluginInfoCount = count ? count() : 1;
    m_PluginDlls.PushBack(dll);
    for (int i = 0; i < dll.m_PluginInfoCount; ++i) {
        auto* const entry = new CKPluginEntry;  // the process's
        entry->m_PluginDllIndex = m_PluginDlls.Size() - 1;
        entry->m_PluginInfo = *info(i);
        plugins().entries.PushBack(entry);
        for (CKContext* const context : plugins().contexts)
            init(*entry, context);
    }
    return CK_OK;
}
