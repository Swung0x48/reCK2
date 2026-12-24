#include "reck2/own/value.hpp"

#include <bit>

namespace reck2::own {

namespace {

constexpr std::size_t MostAligned = 16;

std::size_t alignment(std::size_t bytes) {
    return std::min(std::bit_ceil(bytes), MostAligned);
}

}  // namespace

std::uint8_t* ValueArena::add(std::size_t bytes) {
    ++values_;
    for (Free& f : free_)
        if (f.bytes == bytes && !f.places.empty()) {
            std::uint8_t* const at = f.places.back();
            f.places.pop_back();
            std::fill_n(at, bytes, std::uint8_t{0});
            return at;
        }
    const std::size_t mask = alignment(bytes) - 1;
    used_ = (used_ + mask) & ~mask;
    if (used_ + bytes > room_) {
        room_ = std::max(ChunkBytes, bytes);
        used_ = 0;
        chunks_.push_back(std::make_unique<std::byte[]>(room_));
    }
    auto* const at = reinterpret_cast<std::uint8_t*>(chunks_.back().get() + used_);
    used_ += bytes;
    return at;
}

void ValueArena::remove(std::uint8_t* at, std::size_t bytes) {
    --values_;
    fill_freed(at, bytes);
    for (Free& f : free_)
        if (f.bytes == bytes)
            return f.places.push_back(at);
    free_.push_back({bytes, {at}});
}

void ParamValue::Release::operator()(std::uint8_t* at) const {
    if (arena)
        return arena->remove(at, bytes);
    fill_freed(at, bytes);
    delete[] at;
}

void ParamValue::resize(std::int32_t bytes) {
    if (bytes == size)
        return;
    size = bytes;
    data.reset();
    if (bytes <= 0)
        return;
    const auto n = static_cast<std::size_t>(bytes);
    data = {arena ? arena->add(n) : new std::uint8_t[n](), Release{arena, n}};
}

}  // namespace reck2::own
