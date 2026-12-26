// The whole engine at one point between two frames, in bytes that another process, on another machine, starts from
// instead of loading the game's files (docs/spec/full-snapshot.md).
//
//   Magic | Format | the key, a text | a count of sections, then of each: its name, a length and its bytes | a checksum
//   of all that, 2 words
//
//   registries  message types, attribute categories and types, in the order of their numbers
//   structure   the scripts (ScriptObjects)
//   objects     every object with its number, class, name and owner (CKRuntimeSnapshot::CaptureObjects)
//   addresses   what the scripts' values point to (AddressValues)
//   contents    of every object of the world its state chunk, and what a chunk leaves out
//   managers    fonts, the database's arrays, the particles' shared meshes, activities, the numbers given out next
//   running     the state of the run (CKRuntimeSnapshot::Capture, with the scripts and the physics as sections)
//   world       flags of the objects, meshes shown, the renderer's matrices and boxes: put back last
//   particles   the particles in flight and what their systems remember
//   host        what the host adds
//
// The key says what the bytes depend on; the host makes it, and compares it itself where a difference has a reason to tell.
#pragma once

#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <vector>

#include "CKRuntimeSnapshot.h"
#include "reck2/own/game_folder.hpp"
#include "reck2/own/script_objects.hpp"

class CKRenderContext;

namespace snapshot {

using Bytes = std::vector<std::uint8_t>;

// XXH64: tells damaged bytes and other files apart, and is no protection against bytes that somebody made to fit.
std::uint64_t checksum(std::span<const std::uint8_t> bytes);

// One that is written.
struct FullFile {
    std::string key;
    std::map<std::string, Bytes> sections;

    Bytes bytes() const;
};

// One that is read. Its sections lie in the bytes it was given, which stay there as long as it does.
struct FullView {
    std::string key;
    std::map<std::string, std::span<const std::uint8_t>> sections;

    // Empty: it is one. Else why not.
    std::string parse(std::span<const std::uint8_t> bytes);
};

class FullSnapshot {
public:
    // `needs`: what the host declared, in its own words. `folder`: the game's, without a separator at its end; no byte names it.
    FullSnapshot(CKContext &context, CKRenderContext *render, reck2::own::FunctionNames &functions, std::string needs, std::string folder)
        : ck_(context), render_(render), functions_(functions), needs_(std::move(needs)), folder_(std::move(folder)) {}

    // Both say why not; empty: done.
    std::string write(FullFile &to);
    // Into a context that was reset and cleared and has its managers. Once refused, the context is thrown away.
    std::string read(const FullView &from);

private:
    std::string make_objects(const FullView &from);
    std::string running(FullFile *to, const FullView *from);

    CKContext &ck_;
    CKRenderContext *render_;
    reck2::own::FunctionNames &functions_;
    std::string needs_;
    reck2::own::GameFolder folder_;
};

}  // namespace snapshot
