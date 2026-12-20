// Forced into every MSVC unit that includes the Ballanced headers (src/ck/CMakeLists.txt).
//
// VxMathCompiler.h chooses the X containers' definitions (move constructors and
// more) by __cplusplus, so every unit that includes those headers must see the
// same value, or one class has two definitions (docs/impl/n1-handles.md, the
// rules of the round). The trace build compiled without /Zc:__cplusplus, where
// MSVC reports 199711L. GCC and Clang always report the real value: nothing to
// check there.
#if defined(_MSC_VER) && !defined(__clang__) && __cplusplus != 199711L
#error "a unit that includes the CK headers is compiled with /Zc:__cplusplus; build it without (src/ck/CMakeLists.txt)"
#endif
