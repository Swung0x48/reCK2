#pragma once

// Bytes that never change, in grains that copies taken one after the other share: a snapshot taken a few frames after
// another one differs from it in few places.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace reck2::own {

class SharedBytes {
public:
    static constexpr std::size_t Grain = 1024;

    class Writer;
    SharedBytes() = default;
    // Shares every grain that `last` has at the same place.
    SharedBytes(std::span<const unsigned char> bytes, const SharedBytes& last);

    std::size_t size() const { return size_; }
    // What follows `at`, as far as it lies in one piece.
    std::span<const unsigned char> from(std::size_t at) const {
        if (at >= size_) return {};
        const std::size_t in = at % Grain;
        return {grain(at / Grain) + in, (std::min)(Grain - in, size_ - at)};
    }
    void read(std::size_t at, void* to, std::size_t n) const {
        for (auto* out = static_cast<unsigned char*>(to); n;) {
            const auto piece = from(at).first((std::min)(n, from(at).size()));
            std::memcpy(out, piece.data(), piece.size());
            out += piece.size(), at += piece.size(), n -= piece.size();
        }
    }
    std::vector<unsigned char> flat() const {
        std::vector<unsigned char> all(size_);
        read(0, all.data(), size_);
        return all;
    }
    bool operator==(std::span<const unsigned char> bytes) const {
        for (std::size_t at = 0; size_ == bytes.size() && at < size_; at += Grain)
            if (std::memcmp(grain(at / Grain), bytes.data() + at, from(at).size())) return false;
        return size_ == bytes.size();
    }
    bool operator==(const SharedBytes& o) const {
        if (list_ == o.list_) return size_ == o.size_;
        for (std::size_t at = 0; size_ == o.size_ && at < size_; at += Grain)
            if (const auto *const a = grain(at / Grain), *const b = o.grain(at / Grain); a != b && std::memcmp(a, b, from(at).size()))
                return false;
        return size_ == o.size_;
    }

private:
    using Bytes = std::array<unsigned char, Grain>;
    using Grains = std::vector<std::shared_ptr<const Bytes>>;
    std::shared_ptr<const Grains> list_;  // null: no bytes
    std::size_t size_ = 0;

    const unsigned char* grain(std::size_t number) const { return (*list_)[number]->data(); }
};

// Takes the bytes piece by piece.
class SharedBytes::Writer {
public:
    explicit Writer(const SharedBytes& last) : last_(last), count_(last.list_ ? last.list_->size() : 0) { grains_.reserve(count_ + 1); }

    void add(const void* data, std::size_t n) {
        for (auto* from = static_cast<const unsigned char*>(data); n;) {
            const std::size_t in = size_ % Grain, k = (std::min)(n, Grain - in);
            const std::size_t number = size_ / Grain;
            const unsigned char* const old = number < count_ ? last_.grain(number) : nullptr;
            if (!fresh_ && (!old || std::memcmp(old + in, from, k))) {
                fresh_ = std::make_shared<Bytes>();
                if (in) std::memcpy(fresh_->data(), old, in);
            }
            if (fresh_) std::memcpy(fresh_->data() + in, from, k);
            size_ += k, from += k, n -= k;
            if (size_ % Grain == 0) close(number);
        }
    }
    SharedBytes finish() {
        if (size_ % Grain) close(size_ / Grain);
        SharedBytes made;
        made.list_ = same_ && grains_.size() == count_ ? last_.list_ : std::make_shared<const Grains>(std::move(grains_));
        made.size_ = size_;
        return made;
    }

private:
    void close(std::size_t number) {
        same_ &= !fresh_;
        if (fresh_) grains_.push_back(std::move(fresh_));
        else grains_.push_back((*last_.list_)[number]);
        fresh_.reset();
    }

    const SharedBytes& last_;
    std::size_t count_, size_ = 0;
    Grains grains_;
    bool same_ = true;
    std::shared_ptr<Bytes> fresh_;  // the open grain, once it differs from the last one
};

inline SharedBytes::SharedBytes(std::span<const unsigned char> bytes, const SharedBytes& last) {
    Writer writer(last);
    writer.add(bytes.data(), bytes.size());
    *this = writer.finish();
}

}  // namespace reck2::own
