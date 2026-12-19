#pragma once

// The binary form of a program module and its hash (docs/spec/graph-bytecode.md
// section 5, which gives the record layout field by field).
//
// The binary is a stream of u32 words; each record starts with a word holding
// its kind (low 16 bits) and its length in words, that word included (high 16
// bits). Entries refer to each other by number. Encoding then decoding gives
// back the same module: every entry with every field, the numbering (each
// number's generation, the freed numbers and the free list's order, stale
// handles in lists), the declared world objects, the script lists, and the
// classes added to the class hierarchy. Batch state is not encoded; encode()
// refuses while a batch is open.
//
// Bytes on disk are the words in little-endian order on every platform.

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "reck2/program/program.hpp"

namespace reck2::codec {

inline constexpr std::uint32_t Magic = 0x324B4352;  // "RCK2" in little-endian bytes
inline constexpr std::uint32_t FormatVersion = 1;

// Record kinds, in the order the records appear (section 5).
enum class Record : std::uint16_t {
    Header = 1,
    String = 2,
    Behavior = 3,
    Io = 4,
    Link = 5,
    ParamIn = 6,
    Param = 7,
    Operation = 8,
    Prototype = 9,
    Free = 10,  // a freed number
    Object = 11,
    Scripts = 12,
    Class = 13,
};

// The longest record, header word included: the length has 16 bits.
inline constexpr std::uint32_t MaxRecordWords = 0xFFFF;

// String index of a NULL name.
inline constexpr std::uint32_t NullString = 0xFFFFFFFF;

// The highest class id the encoding carries. CKClassRegister numbers classes
// one after another from the built-in ones, so real ids stay far below it.
inline constexpr std::uint32_t MaxClassId = 0xFFFF;

// The words of `m`; nullopt, never a truncated stream, while a batch is open,
// when a record would be longer than MaxRecordWords (a name or a list too
// long), when a handle names a number the module never handed out, or when an
// added class id is above MaxClassId.
std::optional<std::vector<std::uint32_t>> encode(const program::Module& m);

// The module the words describe; nullopt unless they are exactly what that
// module encodes to (so one module has one encoding) in this format version.
// Stale references are well formed.
std::optional<program::Module> decode(std::span<const std::uint32_t> words);

// Words to little-endian bytes and back; from_bytes fails on a length that is
// not a multiple of 4.
std::vector<std::uint8_t> to_bytes(std::span<const std::uint32_t> words);
std::optional<std::vector<std::uint32_t>> from_bytes(std::span<const std::uint8_t> bytes);

// 64-bit FNV-1a over the little-endian bytes of the words. The hash of a
// module is the hash of its encoding: it covers everything the encoding holds,
// entry numbers and generations included, so it is the same on every platform
// and every run for the same module, and changes with the numbering. It is not
// the per-root structure hash of design.md (compile units), which has to
// ignore numbering, names and object references.
std::uint64_t hash(std::span<const std::uint32_t> words);
std::optional<std::uint64_t> hash(const program::Module& m);

}  // namespace reck2::codec
