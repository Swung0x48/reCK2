#pragma once

// Native code for one script (docs/spec/native-code.md): what the printer
// (print_cpp.hpp) writes is compiled against this file. The records here are
// the scheduler state of a script's block; the interpreted bodies of a host
// that owns its scripts work on the same ones. Where each record, port and
// countdown lies in the block is the host's (Placement, print_cpp.hpp). The
// block is saved state: it is read through const and written through the door
// (state/mark.hpp). What lasts only as long as an Execute lies elsewhere, in
// the scratch memory: Header, and a Queue per graph.

#include <cstddef>
#include <cstdint>
#include <span>

class CKBehavior;
class CKContext;

namespace reck2::lean::native {

struct Header {
    std::uint32_t at = 0;       // the behavior whose site or call runs, for a fault in it
    std::uint32_t changed = 0;  // not 0: printed code cannot go on in this execution, the host does (Host::left)
    std::uint64_t opened = 0;   // what that site has opened so far and is not in its ports yet
};
inline constexpr std::uint32_t HeaderAt = 0;  // the scratch memory begins with it
// Which children of a graph are on, bit n: its body's child n; own::ChildMasks (own/record.hpp), in the graph's record.
struct Graph {
    std::uint64_t active = 0;
    std::uint64_t waiting = 0;  // for a message
};
// Of a link with a delay, in its graph's record: own::Countdown (own/record.hpp).
struct alignas(4) Countdown {
    std::int16_t left = 1;
    std::uint16_t waiting = 0;  // 1: the graph counts it down
};
// What is left to do in an Execute that is under way; complete at every call.
struct Queue {
    std::uint64_t first = 0;   // children of the first stack still to come
    std::uint64_t queued = 0;  // children in `child`
    std::uint64_t late = 0;    // links with a delay of 1 that fired in it
    std::uint32_t depth = 0;
    std::int32_t calls = 0;    // of children in this Execute, before the one that runs
    std::uint8_t child[64] = {};
};

// The value of a port's word that is on: CK_BEHAVIORIO_ACTIVE, which kernels read and write too.
inline constexpr std::uint32_t PortOn = 0x40000000;

// What printed code cannot do itself. A graph's state is complete in the block at every call.
class Host {
public:
    // Runs a block by its kernel; gives the outputs it opened. again: it asks to be run again.
    virtual std::uint64_t kernel(std::uint32_t behavior, bool& again) = 0;
    // Runs it by an ordinary call; its outputs are in their words. Gives whether it is still active.
    virtual bool call(std::uint32_t behavior) = 0;
    // Header::changed is set after `child` of `graph` ran. opened: by its kernel or site; those of any other child are in
    // their words. again: it asks to be run again, or is still active; Graph::active and Queue are still as before the
    // call, but for what others wrote in it. The host finishes this graph's Execute some other way and gives whether the
    // graph stays active. It leaves `changed` until the root's ends, so every graph on the way out comes here.
    virtual bool left(std::uint32_t graph, std::uint32_t child, std::uint64_t opened, bool again) = 0;
    // The loop limit is hit: the child that was to run is on top of Queue::child and does not run. The host ends the
    // Execute with what is left over and gives whether the graph stays active. The graphs around it are left too: it
    // sets Header::changed.
    virtual bool never_ends(std::uint32_t graph) = 0;
    // Only in a build that counts what each site runs (RECK2_VISITED).
    virtual void visited(std::uint32_t /*behavior*/) {}

protected:
    ~Host() = default;
};

struct Frame {
    const std::byte* s;          // the script's block; first, as the way into a stitched script reads it (code_frames.cpp)
    const void* const* ref;      // the addresses behind Place::Where::Ref
    ::CKBehavior* const* block;  // by behavior number
    ::CKContext* context;
    Host* host;
    std::byte* scratch;
    std::int32_t limit;          // calls of children in one Execute of a graph
    void* work = nullptr;        // per-invocation storage for indexed code; unused by compact code
};
// Gives whether the script stays active.
using Function = bool (*)(const Frame&);

// A printed script: what its file defines, under the name code_symbol gives (print_cpp.hpp).
struct Code {
    std::span<const std::uint32_t> key;  // everything the code holds as a constant (key_of, print_cpp.hpp)
    Function run;
    void (*prepare)();  // fills the tables some sources keep in file scope; before the first run
};

// Compiled scripts are a CK plugin, one, some or all of them (docs/spec/native-code.md section 4). It calls
// nothing of the engine. When it is loaded the engine asks for this table, a constant of the plugin's, by the one function
// it exports beside those of a plugin, and takes the scripts if the head is its own (blocks/shelf.hpp).
struct Row {
    const char* name;  // to show; nothing goes by it
    const Code* code;
};
inline constexpr std::uint32_t LibraryFormat = 3;
struct Library {
    std::uint32_t format;  // of all that follows: LibraryFormat, or nothing else is read. First in every format
    // The head: lean::Head (library.hpp).
    const char* engine;
    const char* options;
    const char* needs;
    const char* edits;
    const char* passes;
    std::span<const Row> rows;
    // Makes its code ready to run: gives it the table of what the sites call, blocks::EngineTable, and prepares every
    // script. The engines of a process are one program and have one table, so only the first call does something; from any
    // thread.
    void (*take_engine)(const Library& library, const void* table);
};

// The exported function, by this name and of this type in every format.
inline constexpr char LibraryFunction[] = "CKGetScriptLibrary";
using GetLibrary = const Library* (*)();

}  // namespace reck2::lean::native

// Declares the table of the library called `name`, so that several can be linked into one program, which hands each to
// blocks::Shelf::add. In the source of a library that is not linked in, it also defines the exported function (library.hpp).
#define RECK2_SCRIPT_LIBRARY(name) extern const reck2::lean::native::Library reck2_script_library_##name
