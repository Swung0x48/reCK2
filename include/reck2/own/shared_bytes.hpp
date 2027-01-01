#pragma once

// What never changes, in parts that copies taken one after the other share: a snapshot taken a few frames after another
// one differs from it in few places.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace reck2::own {

// A list of such parts. A copy costs a pointer for every Width of them, and set() takes only those apart it lies among.
template <typename T>
class SharedList {
public:
    std::size_t size() const { return size_; }
    const T& operator[](std::size_t i) const { return *(*leaves_[i / Width])[i % Width]; }
    // Whether both have one and the same part there. Two parts can be equal all the same.
    bool shares(const SharedList& o, std::size_t i) const {
        if (i >= size_ || i >= o.size_) return false;
        const auto &a = leaves_[i / Width], &b = o.leaves_[i / Width];
        return a == b || (*a)[i % Width] == (*b)[i % Width];
    }
    // Calls f(i) for the others, as far as both reach.
    template <typename F>
    void each_other(const SharedList& o, const F& f) const {
        for (std::size_t n = 0; n < (std::min)(leaves_.size(), o.leaves_.size()); ++n)
            if (leaves_[n] != o.leaves_[n])
                for (std::size_t i = n * Width; i < (std::min)({(n + 1) * Width, size_, o.size_}); ++i)
                    if (!shares(o, i)) f(i);
    }
    bool same(const SharedList& o) const { return size_ == o.size_ && leaves_ == o.leaves_; }
    // At a place it has, or behind the last.
    void set(std::size_t i, std::shared_ptr<const T> part) {
        size_ = (std::max)(size_, i + 1);
        if (i / Width == leaves_.size())
            leaves_.push_back(std::make_shared<Leaf>());
        auto& leaf = leaves_[i / Width];
        if (leaf.use_count() != 1)
            leaf = std::make_shared<Leaf>(*leaf);
        (*leaf)[i % Width] = std::move(part);
    }
    void shorten(std::size_t size) {
        if (size >= size_) return;
        size_ = size;
        leaves_.resize((size + Width - 1) / Width);
    }

private:
    static constexpr std::size_t Width = 16;
    using Leaf = std::array<std::shared_ptr<const T>, Width>;
    std::vector<std::shared_ptr<Leaf>> leaves_;
    std::size_t size_ = 0;
};

class SharedBytes {
public:
    static constexpr std::size_t Grain = 1024;
    using Bytes = std::array<unsigned char, Grain>;

    class Writer;
    SharedBytes() = default;
    // Shares every grain that `last` has at the same place.
    SharedBytes(std::span<const unsigned char> bytes, const SharedBytes& last);

    std::size_t size() const { return size_; }
    static constexpr std::size_t grains(std::size_t size) { return (size + Grain - 1) / Grain; }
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
        if (list_.same(o.list_)) return size_ == o.size_;
        for (std::size_t at = 0; size_ == o.size_ && at < size_; at += Grain)
            if (!list_.shares(o.list_, at / Grain) && std::memcmp(grain(at / Grain), o.grain(at / Grain), from(at).size()))
                return false;
        return size_ == o.size_;
    }

    // Calls f(number) for the grains that are not one and the same in both, as far as both reach.
    template <typename F>
    void each_other(const SharedBytes& o, const F& f) const { list_.each_other(o.list_, f); }
    // Another size, whose new bytes put() gives.
    void resize(std::size_t size) {
        size_ = size;
        list_.shorten(grains(size));
    }
    // The bytes of a grain, as many as there are of the last one. It stays the one it is if they are equal.
    void put(std::size_t number, const void* bytes) {
        const std::size_t n = (std::min)(Grain, size_ - number * Grain);
        if (number < list_.size() && !std::memcmp(grain(number), bytes, n)) return;
        auto made = std::make_shared<Bytes>();
        std::memcpy(made->data(), bytes, n);
        list_.set(number, std::move(made));
    }

private:
    SharedList<Bytes> list_;
    std::size_t size_ = 0;

    const unsigned char* grain(std::size_t number) const { return list_[number].data(); }
};

// Takes the bytes piece by piece.
class SharedBytes::Writer {
public:
    explicit Writer(const SharedBytes& last) : made_(last), count_(last.list_.size()) {}

    void add(const void* data, std::size_t n) {
        for (auto* from = static_cast<const unsigned char*>(data); n;) {
            const std::size_t in = size_ % Grain, k = (std::min)(n, Grain - in);
            const std::size_t number = size_ / Grain;
            const unsigned char* const old = number < count_ ? made_.grain(number) : nullptr;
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
        made_.resize(size_);
        return std::move(made_);
    }

private:
    void close(std::size_t number) {
        if (fresh_) made_.list_.set(number, std::move(fresh_));
        fresh_.reset();
    }

    SharedBytes made_;
    std::size_t count_, size_ = 0;
    std::shared_ptr<Bytes> fresh_;  // the open grain, once it differs from the last one
};

inline SharedBytes::SharedBytes(std::span<const unsigned char> bytes, const SharedBytes& last) {
    Writer writer(last);
    writer.add(bytes.data(), bytes.size());
    *this = writer.finish();
}

}  // namespace reck2::own
