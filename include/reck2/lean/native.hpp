#pragma once

// Native code for one script (docs/spec/native-code.md): what the printer
// (print_cpp.hpp) writes is compiled against this file. The records here are
// the scheduler state of a script's block; the interpreted bodies of a host
// that owns its scripts work on the same ones. Where each record, port and
// countdown lies in the block is the host's (Placement, print_cpp.hpp).

#include <cstddef>
#include <cstdint>
#include <span>

class CKBehavior;
class CKContext;

namespace reck2::lean::native {

struct Header {
    std::uint32_t at = 0;       // the behaviour whose site or call runs, for a fault in it
    std::uint32_t changed = 0;  // not 0: the script's structure changed inside this execution
    std::uint64_t opened = 0;   // what that site has opened so far
};
inline constexpr std::uint32_t HeaderAt = 0;  // a script's block begins with it
// Where a graph stands between two Executes. Bit n: its body's child n.
struct Graph {
    std::uint64_t active = 0;
    std::uint64_t waiting = 0;  // for a message
    std::uint64_t delayed = 0;  // links whose countdown runs, by number of Body::delays
    std::uint32_t input = 0;    // an own input that starts a link is on
    std::uint32_t on = 0;       // ACTIVE of the graph itself, for the interpreted bodies
};
// What is left to do in an Execute that is under way; complete at every call.
struct Queue {
    std::uint64_t first = 0;   // children of the first stack still to come
    std::uint64_t queued = 0;  // children in `child`
    std::uint64_t late = 0;    // links with a delay of 1 that fired in it
    std::uint32_t depth = 0;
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
    // Header::changed is set after `child` of `graph` ran; opened: by its kernel or site. The host finishes this
    // graph's Execute some other way and gives whether it stays active. It leaves `changed` until the root's ends,
    // so every graph on the way out comes here.
    virtual bool left(std::uint32_t graph, std::uint32_t child, std::uint64_t opened) = 0;
    // The loop limit is hit.
    virtual void never_ends(std::uint32_t graph) = 0;
    // Only in a build that counts what each site runs (RECK2_VISITED).
    virtual void visited(std::uint32_t /*behavior*/) {}

protected:
    ~Host() = default;
};

struct Frame {
    std::byte* s;                // the script's block
    void* const* ref;            // the addresses behind Place::Where::Ref
    ::CKBehavior* const* block;  // by behaviour number
    ::CKContext* context;
    Host* host;
    std::int32_t limit;          // calls of children in one Execute of a graph
};
// Gives whether the script stays active.
using Function = bool (*)(const Frame&);

struct Module {
    std::span<const std::uint32_t> key;  // everything the code holds as a constant (key_of, print_cpp.hpp)
    Function run;
    void (*prepare)();  // fills the tables some sources keep in file scope; before the first run
};

// A script printed and compiled is a binary of its own, a module (docs/spec/native-code.md section 4; module.hpp loads
// it), with this one function. `engine` is the table of what the sites call, blocks::EngineTable; a script without a
// site asks for nothing.
using Entry = const Module*(const void* engine);
inline constexpr char EntryName[] = "reck2_module";
#if defined(_WIN32)
#define RECK2_MODULE_ENTRY extern "C" __declspec(dllexport) const reck2::lean::native::Module* reck2_module
#else
#define RECK2_MODULE_ENTRY extern "C" __attribute__((visibility("default"))) const reck2::lean::native::Module* reck2_module
#endif

}  // namespace reck2::lean::native
