// The class layouts the handle layer relies on (docs/impl/n1-handles.md H3),
// pinned where they were measured: MSVC x64 with the pinned headers. Other
// platforms' layouts have not been measured, so nothing is asserted there.

#include <cstddef>

#include "CKAll.h"

#if defined(_MSC_VER) && defined(_M_X64)
static_assert(offsetof(CKObject, m_ID) == 8);
static_assert(offsetof(CKObject, m_Name) == 16);
static_assert(offsetof(CKObject, m_ObjectFlags) == 24);
static_assert(offsetof(CKObject, m_Context) == 32);
static_assert(sizeof(CKObject) == 40);
static_assert(sizeof(CKBehaviorIO) == 64);
static_assert(sizeof(CKBehaviorLink) == 64);
static_assert(sizeof(CKParameterIn) == 64);
static_assert(sizeof(CKParameter) == 72);
static_assert(sizeof(CKParameterOperation) == 96);
static_assert(sizeof(CKBehavior) == 192);
static_assert(sizeof(CKContext) == 1992);
#endif
