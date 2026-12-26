// new and delete of a script library are the program's (blocks/library.hpp): what one side makes the other may free. If a
// library had its own, nobody would notice with the system's allocator, and with another the heap breaks later and
// elsewhere. So this program's note what comes and goes by them, and every block of the library has to.

#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <new>
#include <vector>

#include "CKAll.h"
#include "reck2/blocks/engine_table.hpp"
#include "reck2/lean/native.hpp"
#include "test.hpp"

#if !defined(_WIN32)
#include <dlfcn.h>
#endif

namespace {

using Block = std::vector<int>;

// Blocks this program's new or delete had since start().
struct Blocks {
    std::array<void*, 8> all;
    std::size_t count = 0;
    bool noting = false;

    void start() { count = 0, noting = true; }
    void note(void* block) {
        if (noting && block && count < all.size())
            all[count++] = block;
    }
    // Whether it had these two, and no others. Ends the noting.
    bool were(const Block* block, const int* data) {
        noting = false;
        return count == 2 && std::ranges::count(all, block) == 1 && std::ranges::count(all, data) == 1;
    }
};
Blocks made, freed;

template <typename Function>
Function* function(const char* file, const char* name) {
#if defined(_WIN32)
    const HMODULE library = LoadLibraryA(file);
    return library ? reinterpret_cast<Function*>(GetProcAddress(library, name)) : nullptr;
#else
    void* const library = dlopen(file, RTLD_NOW | RTLD_LOCAL);
    return library ? reinterpret_cast<Function*>(dlsym(library, name)) : nullptr;
#endif
}

}  // namespace

void* operator new(std::size_t size) {
    void* const block = std::malloc(size);
    if (!block)
        throw std::bad_alloc();
    made.note(block);
    return block;
}
void operator delete(void* block) noexcept {
    freed.note(block);
    std::free(block);
}
void operator delete(void* block, std::size_t) noexcept { ::operator delete(block); }

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: program_new_test LIBRARY\n";
        return 2;
    }
    const auto library = function<const reck2::lean::native::Library*()>(argv[1], "CKGetScriptLibrary");
    const auto make = function<void*()>(argv[1], "reck2_test_make");
    const auto free = function<void(void*)>(argv[1], "reck2_test_free");
    reck2::test::Suite suite;
    suite.run("a block that a script library makes the program can free, and the other way round", [&](reck2::test::Suite& t) {
        if (!RECK2_CHECK(t, library && make && free))
            return;
        const reck2::blocks::EngineTable table = reck2::blocks::engine_table();
        library()->take_engine(*library(), &table);

        made.start();
        const auto* const theirs = static_cast<const Block*>(make());
        if (!RECK2_CHECK(t, made.were(theirs, theirs->data())))
            return;  // freeing it here could end the program
        delete theirs;

        const auto* const ours = new Block(100);
        const int* const data = ours->data();
        freed.start();
        free(const_cast<Block*>(ours));
        RECK2_CHECK(t, freed.were(ours, data));
    });
    return suite.finish();
}
