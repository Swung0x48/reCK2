// CKPluginManager.cpp, as far as libraries of printed scripts need it (docs/spec/native-code.md section 4): files are loaded
// and found again by their path. No categories, no init functions, readers or prototypes. And VxMath's VxSharedLibrary,
// which has no source there for a program without SDL on Windows.

#include <string_view>

#include "CKAll.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <dlfcn.h>
#endif

VxSharedLibrary::VxSharedLibrary() : m_LibraryHandle(nullptr) {}

void VxSharedLibrary::Attach(INSTANCE_HANDLE library) {
    m_LibraryHandle = library;
}

INSTANCE_HANDLE VxSharedLibrary::Load(const char* file) {
#if defined(_WIN32)
    m_LibraryHandle = LoadLibraryA(file);
#else
    m_LibraryHandle = dlopen(file, RTLD_NOW | RTLD_LOCAL);
#endif
    return m_LibraryHandle;
}

void* VxSharedLibrary::GetFunctionPtr(const char* name) {
#if defined(_WIN32)
    return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(m_LibraryHandle), name));
#else
    return dlsym(m_LibraryHandle, name);
#endif
}

CKPluginManager* CKGetPluginManager() {
    static CKPluginManager plugins;
    return &plugins;
}

CKPluginManager::CKPluginManager() = default;
CKPluginManager::~CKPluginManager() = default;

CKBOOL CKPluginManager::IsPluginLibraryFileName(const char* filename) {
#if defined(_WIN32)
    return std::string_view(filename).ends_with(".dll");
#elif defined(__APPLE__)
    return std::string_view(filename).ends_with(".dylib");
#else
    return std::string_view(filename).ends_with(".so");
#endif
}

CKPluginDll* CKPluginManager::GetPluginDllInfo(CKSTRING path, int*) {
    for (CKPluginDll& dll : m_PluginDlls)
        if (dll.m_DllFileName == path)
            return &dll;
    return nullptr;
}

CKERROR CKPluginManager::RegisterPlugin(CKSTRING path) {
    if (GetPluginDllInfo(path))
        return CKERR_ALREADYPRESENT;
    VxSharedLibrary library;
    CKPluginDll dll;
    dll.m_DllFileName = path;
    dll.m_DllInstance = library.Load(path);
    if (!dll.m_DllInstance || !library.GetFunctionPtr("CKGetPluginInfo"))
        return CKERR_INVALIDPLUGIN;
    m_PluginDlls.PushBack(dll);
    return CK_OK;
}
