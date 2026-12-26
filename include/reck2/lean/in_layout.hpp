#pragma once

// What the printer asks a host for (Placement, print_cpp.hpp), from the layout of the script itself: printed code runs
// on the block the interpreted code runs on. A value has no offset there; the shape of a site names those by address.

#include <cstddef>
#include <map>

#include "reck2/lean/layout.hpp"
#include "reck2/lean/native.hpp"
#include "reck2/lean/print_cpp.hpp"
#include "reck2/own/record.hpp"

namespace reck2::lean {

static_assert(Layout::HeaderBytes == sizeof(native::Header) && native::HeaderAt == 0);
static_assert(sizeof(native::Graph) == sizeof(own::ChildMasks) &&
              offsetof(native::Graph, active) == offsetof(own::ChildMasks, active) &&
              offsetof(native::Graph, waiting) == offsetof(own::ChildMasks, waiting));
static_assert(Layout::QueueBytes == sizeof(native::Queue));
static_assert(native::PortOn == own::PortActive);
static_assert(sizeof(native::Countdown) == sizeof(own::Countdown) &&
              offsetof(native::Countdown, left) == offsetof(own::Countdown, left) &&
              offsetof(native::Countdown, waiting) == offsetof(own::Countdown, waiting));

class InLayout final : public Placement {
public:
    // The script must have one: a host that owns its scripts makes it (Reader::read).
    explicit InLayout(const Compiled& script) : source_(script.source), layout_(script.outline.layout) {}

    std::map<std::uint32_t, SiteShape> sites;  // by behaviour

    std::uint32_t graph(std::uint32_t procedure) const override { return layout_.graphs[procedure]; }
    std::uint32_t queue(std::uint32_t procedure) const override { return layout_.queues[procedure]; }
    std::uint32_t port(std::uint32_t io) const override { return layout_.port(source_, io); }
    std::uint32_t countdown(std::uint32_t link) const override { return layout_.countdown(source_, link); }
    const SiteShape* site(std::uint32_t behavior) const override {
        const auto at = sites.find(behavior);
        return at == sites.end() ? nullptr : &at->second;
    }

private:
    const Source& source_;
    const Layout& layout_;
};

}  // namespace reck2::lean
