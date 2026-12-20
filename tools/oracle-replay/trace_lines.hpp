#pragma once

// Reading the fields of an oracle trace line (docs/spec/oracle-trace.md
// section 2). Shared by reck2-oracle-replay and reck2-proto-check.

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "reck2/program/ids.hpp"
#include "reck2/program/program.hpp"

namespace reck2::oracle {

using Bytes = std::vector<std::uint8_t>;

std::vector<std::string_view> split(std::string_view s, char sep);

// Whole-field numbers; false for an empty field, a sign, trailing text or
// overflow.
bool dec(std::string_view s, std::uint32_t& out);
bool dec(std::string_view s, std::int32_t& out);
bool dec(std::string_view s, std::int64_t& out);
bool hex(std::string_view s, std::uint32_t& out);
// A return value: an int written as hex of its 32 bits.
bool hex_int(std::string_view s, std::int32_t& out);
// d1:d2.
bool guid(std::string_view s, program::Guid& out);
// A value: lowercase hex bytes, "-" for none.
bool bytes(std::string_view s, Bytes& out);
// A name: "-" for NULL, else quoted with %XX escapes.
bool name(std::string_view s, program::Name& out);

// A value as the file writes it.
std::string hex_text(std::span<const std::uint8_t> v);
// The little-endian u32 at `pos`; missing bytes read as 0.
std::uint32_t u32_at(std::span<const std::uint8_t> v, std::size_t pos);

// The key=value fields of a line, from position `from`, in their fixed order.
// get() of a missing key gives an empty view and clears ok; find() is for a
// key a newer exporter adds (H9), absent from older files: nullopt, ok kept.
struct Fields {
    std::vector<std::pair<std::string_view, std::string_view>> kv;
    bool ok = true;

    std::string_view get(std::string_view key);
    std::optional<std::string_view> find(std::string_view key) const;
};

Fields fields(const std::vector<std::string_view>& parts, std::size_t from);

}  // namespace reck2::oracle
