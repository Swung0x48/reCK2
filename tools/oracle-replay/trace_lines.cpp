#include "trace_lines.hpp"

#include <charconv>
#include <system_error>

namespace reck2::oracle {

namespace {

template <typename T>
bool parse_num(std::string_view s, T& out, int base) {
    const char* end = s.data() + s.size();
    const auto [p, ec] = std::from_chars(s.data(), end, out, base);
    return !s.empty() && ec == std::errc() && p == end;
}

int hex_digit(char c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

}  // namespace

std::vector<std::string_view> split(std::string_view s, char sep) {
    std::vector<std::string_view> out;
    std::size_t start = 0;
    for (;;) {
        const std::size_t at = s.find(sep, start);
        out.push_back(s.substr(start, at == std::string_view::npos ? std::string_view::npos : at - start));
        if (at == std::string_view::npos)
            return out;
        start = at + 1;
    }
}

bool dec(std::string_view s, std::uint32_t& out) { return parse_num(s, out, 10); }
bool dec(std::string_view s, std::int32_t& out) { return parse_num(s, out, 10); }
bool dec(std::string_view s, std::int64_t& out) { return parse_num(s, out, 10); }
bool hex(std::string_view s, std::uint32_t& out) { return parse_num(s, out, 16); }

bool hex_int(std::string_view s, std::int32_t& out) {
    std::uint32_t u = 0;
    if (!hex(s, u))
        return false;
    out = static_cast<std::int32_t>(u);
    return true;
}

bool guid(std::string_view s, program::Guid& out) {
    const std::size_t colon = s.find(':');
    return colon != std::string_view::npos && hex(s.substr(0, colon), out.d1) && hex(s.substr(colon + 1), out.d2);
}

bool bytes(std::string_view s, Bytes& out) {
    out.clear();
    if (s == "-")
        return true;
    if (s.empty() || s.size() % 2 != 0)
        return false;
    for (std::size_t i = 0; i < s.size(); i += 2) {
        const int hi = hex_digit(s[i]);
        const int lo = hex_digit(s[i + 1]);
        if (hi < 0 || lo < 0)
            return false;
        out.push_back(static_cast<std::uint8_t>(hi * 16 + lo));
    }
    return true;
}

bool name(std::string_view s, program::Name& out) {
    if (s == "-") {
        out.reset();
        return true;
    }
    if (s.size() < 2 || s.front() != '"' || s.back() != '"')
        return false;
    std::string text;
    for (std::size_t i = 1; i + 1 < s.size(); ++i) {
        if (s[i] != '%') {
            text += s[i];
            continue;
        }
        if (i + 3 >= s.size() || hex_digit(s[i + 1]) < 0 || hex_digit(s[i + 2]) < 0)
            return false;
        text += static_cast<char>(hex_digit(s[i + 1]) * 16 + hex_digit(s[i + 2]));
        i += 2;
    }
    out = std::move(text);
    return true;
}

std::string hex_text(std::span<const std::uint8_t> v) {
    if (v.empty())
        return "-";
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (std::uint8_t b : v) {
        out += digits[b >> 4];
        out += digits[b & 15];
    }
    return out;
}

std::uint32_t u32_at(std::span<const std::uint8_t> v, std::size_t pos) {
    std::uint32_t x = 0;
    for (std::size_t i = 0; i < 4 && pos + i < v.size(); ++i)
        x |= static_cast<std::uint32_t>(v[pos + i]) << (8 * i);
    return x;
}

std::string_view Fields::get(std::string_view key) {
    for (const auto& [k, v] : kv)
        if (k == key)
            return v;
    ok = false;
    return {};
}

std::optional<std::string_view> Fields::find(std::string_view key) const {
    for (const auto& [k, v] : kv)
        if (k == key)
            return v;
    return std::nullopt;
}

Fields fields(const std::vector<std::string_view>& parts, std::size_t from) {
    Fields f;
    for (std::size_t i = from; i < parts.size(); ++i) {
        const std::size_t eq = parts[i].find('=');
        if (eq == std::string_view::npos) {
            f.ok = false;
            continue;
        }
        f.kv.emplace_back(parts[i].substr(0, eq), parts[i].substr(eq + 1));
    }
    return f;
}

}  // namespace reck2::oracle
