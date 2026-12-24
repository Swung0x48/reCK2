#include "reck2/own/nodes.hpp"

#include <algorithm>
#include <cstring>
#include <functional>
#include <utility>

namespace reck2::own {

using program::Kind;
using program::Module;
using program::Ref;

bool Nodes::Node::holds(const void* at) const {
    const void* const begin = memory.get();
    const void* const end = memory.get() + NodeRecord::bytes(record()->shape) / sizeof(std::uint32_t);
    return !std::less<>()(at, begin) && std::less<>()(at, end);
}

bool Nodes::Node::lists(const program::Behavior& b) const {
    const auto outputs = ports.begin() + record()->shape.inputs;
    return std::equal(ports.begin(), outputs, b.inputs.begin(), b.inputs.end()) &&
           std::equal(outputs, ports.end(), b.outputs.begin(), b.outputs.end()) && links == b.links;
}

Nodes::Node Nodes::make(const program::Behavior& b) {
    const NodeShape shape{static_cast<std::uint32_t>(b.inputs.size()), static_cast<std::uint32_t>(b.outputs.size()),
                          static_cast<std::uint32_t>(b.links.size())};
    Node node;
    node.memory = std::make_unique<std::uint32_t[]>(NodeRecord::bytes(shape) / sizeof(std::uint32_t));
    init_record(node.memory.get(), shape);
    node.ports = b.inputs;
    node.ports.insert(node.ports.end(), b.outputs.begin(), b.outputs.end());
    node.links = b.links;
    return node;
}

Nodes::Nodes(const Nodes& o) : slots_(o.slots_) {
    for (std::size_t i = 0; i < slots_.size(); ++i) {
        Slot& s = slots_[i];
        if (s.generation == 0)
            continue;
        switch (s.kind) {
        case Kind::Io: s.at = s.alone ? words_.add(*static_cast<const std::uint32_t*>(s.at)) : nullptr; break;
        case Kind::ParamIn: s.at = words_.add(*static_cast<const std::uint32_t*>(s.at)); break;
        case Kind::Link: s.at = s.alone ? countdowns_.add(*static_cast<const Countdown*>(s.at)) : nullptr; break;
        case Kind::Param: {
            const auto& from = *static_cast<const ParamValue*>(s.at);
            ParamValue* const to = values_.add({});
            to->assign(from.bytes());
            to->bits = from.bits;
            s.at = to;
            break;
        }
        case Kind::Behavior: {
            const auto& from = *static_cast<const Node*>(s.at);
            const std::size_t words = NodeRecord::bytes(from.record()->shape) / sizeof(std::uint32_t);
            Node to{std::make_unique<std::uint32_t[]>(words), from.ports, from.links};
            std::memcpy(to.memory.get(), from.memory.get(), words * sizeof(std::uint32_t));
            s.at = nodes_.add(std::move(to));
            break;
        }
        case Kind::Operation:
        case Kind::Prototype: break;
        }
    }
    // The ports and links that lie in a record.
    for (std::size_t i = 0; i < slots_.size(); ++i) {
        if (slots_[i].generation == 0 || slots_[i].kind != Kind::Behavior)
            continue;
        const auto& from = *static_cast<const Node*>(o.slots_[i].at);
        const auto& to = *static_cast<const Node*>(slots_[i].at);
        for (std::size_t k = 0; k < from.ports.size(); ++k)
            if (Slot* s = find(from.ports[k], Kind::Io); s && o.port(from.ports[k]) == from.port(k))
                s->at = to.port(k);
        for (std::size_t k = 0; k < from.links.size(); ++k)
            if (Slot* s = find(from.links[k], Kind::Link); s && o.countdown(from.links[k]) == from.countdown(k))
                s->at = to.countdown(k);
    }
}

void Nodes::add(const Module& m, Ref entry) {
    if (entry.index >= slots_.size())
        slots_.resize(m.entry_count());
    Slot& s = slots_[entry.index];
    drop(s);
    s = {*m.kind(entry), entry.generation, nullptr, false};
    switch (s.kind) {
    case Kind::Behavior: s.at = nodes_.add(make({})); break;
    case Kind::Io: s.at = words_.add(0); s.alone = true; break;
    case Kind::Link: s.at = countdowns_.add({}); s.alone = true; break;
    case Kind::ParamIn: s.at = words_.add(0); break;
    case Kind::Param: s.at = values_.add({}); break;
    case Kind::Operation: break;
    case Kind::Prototype: s = {}; break;
    }
}

// Ends the state in a slot; what lies in the record of a behaviour that goes gets a place of its own.
void Nodes::drop(Slot& s, std::vector<Ref>* moved) {
    if (s.generation == 0)
        return;
    switch (s.kind) {
    case Kind::Behavior: {
        auto* const node = static_cast<Node*>(s.at);
        leave(*node, moved);
        nodes_.remove(node);
        break;
    }
    case Kind::Io:
        if (s.alone)
            words_.remove(static_cast<std::uint32_t*>(s.at));
        break;
    case Kind::Link:
        if (s.alone)
            countdowns_.remove(static_cast<Countdown*>(s.at));
        break;
    case Kind::ParamIn: words_.remove(static_cast<std::uint32_t*>(s.at)); break;
    case Kind::Param: values_.remove(static_cast<ParamValue*>(s.at)); break;
    case Kind::Operation:
    case Kind::Prototype: break;
    }
    s = {};
}

void Nodes::put(Slot& s, void* place) {
    const auto move = [&]<typename T>(program::Pool<T>& own, T* from) {
        T* const to = place ? static_cast<T*>(place) : own.add({});
        *to = *from;
        if (s.alone)
            own.remove(from);
        s.alone = !place;
        s.at = to;
    };
    if (s.kind == Kind::Io)
        move(words_, static_cast<std::uint32_t*>(s.at));
    else
        move(countdowns_, static_cast<Countdown*>(s.at));
}

void Nodes::leave(const Node& node, std::vector<Ref>* moved) {
    const auto all = [&](const auto& ids, Kind kind) {
        for (const Ref id : ids)
            if (Slot* s = find(id, kind); s && node.holds(s->at)) {
                put(*s, nullptr);
                if (moved)
                    moved->push_back(id);
            }
    };
    all(node.ports, Kind::Io);
    all(node.links, Kind::Link);
}

void Nodes::level(const Module& m, program::BehaviorId id, std::vector<Ref>& moved) {
    const program::Behavior* b = m.behavior(id);
    Slot* const slot = find(id, Kind::Behavior);
    if (!b || !slot)
        return;
    auto& node = *static_cast<Node*>(slot->at);
    if (node.lists(*b))
        return;
    Node next = make(*b);
    next.record()->flags = node.record()->flags;
    const auto take = [&](const auto& ids, Kind kind, const auto& place) {
        for (std::size_t i = 0; i < ids.size(); ++i)
            if (Slot* s = find(ids[i], kind); s && !next.holds(s->at)) {
                put(*s, place(i));
                moved.push_back(ids[i]);
            }
    };
    take(next.ports, Kind::Io, [&](std::size_t i) { return next.port(i); });
    take(next.links, Kind::Link, [&](std::size_t i) { return next.countdown(i); });
    leave(node, &moved);
    node = std::move(next);
    moved.push_back(id);
}

std::vector<Ref> Nodes::level(const Module& m) {
    slots_.resize(m.entry_count());
    std::vector<Ref> fresh;
    for (std::uint32_t i = 0; i < m.entry_count(); ++i) {
        const Ref e = m.entry(i);
        const std::uint32_t generation = m.kind(e).value_or(Kind::Prototype) == Kind::Prototype ? 0 : e.generation;
        if (slots_[i].generation == generation)
            continue;
        drop(slots_[i]);
        if (generation != 0)
            fresh.push_back(e);
    }
    for (const Ref e : fresh)
        add(m, e);
    std::vector<Ref> moved;
    for (std::uint32_t i = 0; i < m.entry_count(); ++i)
        level(m, m.as_behavior(m.entry(i)), moved);
    return fresh;
}

}  // namespace reck2::own
