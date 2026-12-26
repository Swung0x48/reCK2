#pragma once

// Little-endian words, and runs of bytes with their length before them and filled up to a word.

#include <bit>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace reck2::own {

class ByteWriter {
public:
    void word(std::uint32_t value) {
        for (int shift = 0; shift < 32; shift += 8)
            out_.push_back(static_cast<std::uint8_t>(value >> shift));
    }
    void number(int value) { word(static_cast<std::uint32_t>(value)); }
    void real(float value) { word(std::bit_cast<std::uint32_t>(value)); }
    void bytes(std::span<const std::uint8_t> bytes) {
        word(static_cast<std::uint32_t>(bytes.size()));
        out_.insert(out_.end(), bytes.begin(), bytes.end());
        out_.resize((out_.size() + 3) / 4 * 4);
    }
    // nullptr is not the empty text.
    void text(const char* text) {
        word(text ? 1 : 0);
        if (text)
            bytes({reinterpret_cast<const std::uint8_t*>(text), std::strlen(text)});
    }
    const std::vector<std::uint8_t>& written() const { return out_; }

private:
    std::vector<std::uint8_t> out_;
};

// After the end everything is zero or empty, and good() says so.
class ByteReader {
public:
    explicit ByteReader(std::span<const std::uint8_t> in) : in_(in) {}

    std::uint32_t word() {
        const std::span<const std::uint8_t> at = take(4);
        std::uint32_t value = 0;
        for (std::size_t i = 0; i < at.size(); ++i)
            value |= std::uint32_t{at[i]} << (8 * i);
        return value;
    }
    int number() { return static_cast<int>(word()); }
    float real() { return std::bit_cast<float>(word()); }
    std::span<const std::uint8_t> bytes() {
        const std::size_t size = word();
        const std::span<const std::uint8_t> at = take(size);
        take((4 - size % 4) % 4);
        return at;
    }
    std::optional<std::string> text() {
        if (word() == 0)
            return {};
        const std::span<const std::uint8_t> at = bytes();
        return std::string(at.begin(), at.end());
    }
    bool good() const { return good_; }
    bool at_end() const { return good_ && in_.empty(); }

private:
    std::span<const std::uint8_t> take(std::size_t size) {
        good_ = good_ && size <= in_.size();
        if (!good_)
            return {};
        const std::span<const std::uint8_t> at = in_.first(size);
        in_ = in_.subspan(size);
        return at;
    }

    std::span<const std::uint8_t> in_;
    bool good_ = true;
};

}  // namespace reck2::own
