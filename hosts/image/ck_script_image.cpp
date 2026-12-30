#include "ck_script_image.h"

#include <algorithm>
#include <cstring>

using reck2::image::Item;
using reck2::image::ItemKind;
using reck2::image::Saved;

namespace {

constexpr uint32_t kNoItem = 0xFFFFFFFFu;

uint32_t IdOf(CKObject *o) { return o ? static_cast<uint32_t>(o->GetID()) : 0u; }

// The behavior a parameter belongs to: its own, or the one of its operation. Null: none.
CKBehavior *BehaviorOf(CKParameter *p) {
    CKObject *owner = p->GetOwner();
    if (CKParameterOperation *op = CKParameterOperation::Cast(owner)) owner = op->GetOwner();
    return CKBehavior::Cast(owner);
}

uint32_t RootOf(CKBehavior *b) {
    while (b && b->GetParent()) b = b->GetParent();
    return IdOf(b);
}

// FNV-1a over words.
class Hash {
public:
    void Add(uint32_t v) { m_Value = (m_Value ^ v) * 1099511628211ull; }
    void Add(CKObject *o) { Add(IdOf(o)); }
    void Add(CKGUID g) { Add(static_cast<uint32_t>(g.d1)), Add(static_cast<uint32_t>(g.d2)); }
    uint64_t Value() const { return m_Value; }

private:
    uint64_t m_Value = 14695981039346656037ull;
};

template <class T> void Append(std::vector<uint8_t> &out, T v) {
    const size_t at = out.size();
    out.resize(at + sizeof(T));
    std::memcpy(out.data() + at, &v, sizeof(T));
}

template <class T> T Take(std::span<const uint8_t> &in) {
    T v{};
    if (in.size() >= sizeof(T)) std::memcpy(&v, in.data(), sizeof(T)), in = in.subspan(sizeof(T));
    return v;
}

}  // namespace

// Reads and writes the run-time members of CK's objects.
class CKScriptImageAccess {
public:
    static size_t SizeOf(CKBehavior *b) {
        const size_t links = b->m_GraphData ? static_cast<size_t>(b->m_GraphData->m_SubBehaviorLinks.Size()) : 0;
        return 8 + 4 * static_cast<size_t>(b->m_InputArray.Size() + b->m_OutputArray.Size()) + 8 * links;
    }
    static size_t Links(CKBehavior *b) {
        return b->m_GraphData ? static_cast<size_t>(b->m_GraphData->m_SubBehaviorLinks.Size()) : 0;
    }
    static size_t Waiting(CKBehavior *b) {
        return b->m_GraphData ? static_cast<size_t>(b->m_GraphData->m_Links.Size()) : 0;
    }

    static void Read(CKBehavior *b, std::vector<uint8_t> &out) {
        Append(out, b->m_Flags), Append(out, b->m_LastExecutionTime);
        for (int k = 0; k < b->m_InputArray.Size(); ++k) Append(out, b->m_InputArray[k]->GetObjectFlags());
        for (int k = 0; k < b->m_OutputArray.Size(); ++k) Append(out, b->m_OutputArray[k]->GetObjectFlags());
        for (size_t k = 0; k < Links(b); ++k) {
            auto *l = static_cast<CKBehaviorLink *>(b->m_GraphData->m_SubBehaviorLinks[static_cast<int>(k)]);
            Append(out, l->m_ActivationDelay), Append(out, l->m_InitialActivationDelay), Append(out, l->m_OldFlags);
        }
    }
    static void ReadWaiting(CKBehavior *b, std::vector<uint8_t> &out) {
        for (int k = 0; k < b->m_GraphData->m_Links.Size(); ++k) Append(out, IdOf(b->m_GraphData->m_Links[k]));
    }
    // The comparison files include every link, even ones outside a graph.
    static void Export(CKBehavior *b, std::vector<uint8_t> &out) {
        Append(out, IdOf(b)), Append(out, b->m_Flags), Append(out, b->m_LastExecutionTime);
        for (auto *ports : {&b->m_InputArray, &b->m_OutputArray}) {
            Append(out, ports->Size());
            for (int i = 0; i < ports->Size(); ++i) Append(out, (*ports)[i]->GetObjectFlags());
        }
        Append(out, b->m_GraphData ? b->m_GraphData->m_Links.Size() : -1);
        if (b->m_GraphData) ReadWaiting(b, out);
    }
    static void Export(CKBehaviorLink *link, std::vector<uint8_t> &out) {
        Append(out, IdOf(link)), Append(out, link->m_ActivationDelay);
        Append(out, link->m_InitialActivationDelay), Append(out, link->m_OldFlags);
    }
    static void Export(CKParameter *p, std::vector<uint8_t> &out) {
        const int size = p->m_Buffer && p->m_Size > 0 ? p->m_Size : 0;
        Append(out, IdOf(p)), Append(out, size);
        if (size) out.insert(out.end(), p->m_Buffer, p->m_Buffer + size);
    }
    static bool ExecutedLastFrame(CKBehavior *b) { return (b->m_Flags & CKBEHAVIOR_EXECUTEDLASTFRAME) != 0; }

    // The writers say so first, as CK2's own do; that also marks the item for the next Refresh.
    static void Write(CKBehavior *b, std::span<const uint8_t> in) {
        b->SetFlags(static_cast<CK_BEHAVIOR_FLAGS>(Take<CKDWORD>(in)));
        b->m_LastExecutionTime = Take<float>(in);
        const auto put = [&](CKObject *io) {
            const CKDWORD flags = Take<CKDWORD>(in);
            io->ModifyObjectFlags(flags, ~flags);
        };
        for (int k = 0; k < b->m_InputArray.Size(); ++k) put(b->m_InputArray[k]);
        for (int k = 0; k < b->m_OutputArray.Size(); ++k) put(b->m_OutputArray[k]);
        for (size_t k = 0; k < Links(b); ++k) {
            auto *l = static_cast<CKBehaviorLink *>(b->m_GraphData->m_SubBehaviorLinks[static_cast<int>(k)]);
            l->m_ActivationDelay = Take<short>(in);
            if (const auto initial = Take<short>(in); l->m_InitialActivationDelay != initial) l->SetInitialActivationDelay(initial);
            l->m_OldFlags = Take<CKDWORD>(in);
        }
    }
    // The links exist: they are part of the structure, which is the state's.
    static void WriteWaiting(CKBehavior *b, std::span<const uint8_t> in) {
        b->ScriptMoved();
        b->m_GraphData->m_Links.Resize(0);
        while (!in.empty()) b->m_GraphData->m_Links.PushBack(b->GetCKContext()->GetObject(Take<uint32_t>(in)));
    }

    static std::span<const uint8_t> Value(CKParameter *p) {
        return {p->m_Buffer, p->m_Buffer && p->m_Size > 0 ? static_cast<size_t>(p->m_Size) : 0};
    }
    // Into the parameter itself: SetValue of an output would write its destinations too.
    static void WriteValue(CKParameter *p, std::span<const uint8_t> in) {
        if (in.empty()) {   // SetValue cannot take a value away
            if (CKScriptListener *listener = p->GetCKContext()->GetScriptListener()) listener->Relocated(p);
            p->ScriptWritten();
            delete[] p->m_Buffer;
            p->m_Buffer = nullptr, p->m_Size = 0;
            return;
        }
        if (!p->m_Buffer || static_cast<size_t>(p->m_Size) != in.size()) {
            p->CKParameter::SetValue(in.data(), static_cast<int>(in.size()));
            return;
        }
        p->ScriptWritten();
        std::memcpy(p->m_Buffer, in.data(), in.size());
    }

    // Everything about a behavior that says which items it has and what is wired to what.
    static void AddStructure(CKBehavior *b, Hash &h) {
        h.Add(b), h.Add(b->GetParent()), h.Add(b->GetOwner()), h.Add(b->GetPrototypeGuid());
        h.Add(static_cast<uint32_t>(b->GetVersion())), h.Add(static_cast<uint32_t>(b->GetPriority()));
        h.Add(static_cast<uint32_t>(b->IsUsingFunction())), h.Add(static_cast<uint32_t>(b->m_CompatibleClassID));
        AddFunction(b, h), AddInput(b->GetTargetParameter(), h);
        for (const XSObjectPointerArray *ports : {&b->m_InputArray, &b->m_OutputArray}) {
            h.Add(static_cast<uint32_t>(ports->Size()));
            for (int k = 0; k < ports->Size(); ++k) {
                auto *io = static_cast<CKBehaviorIO *>((*ports)[k]);
                h.Add(io), h.Add(static_cast<uint32_t>(io->m_Links.Size()));
                for (int l = 0; l < io->m_Links.Size(); ++l) h.Add(io->m_Links[l]);
            }
        }
        h.Add(static_cast<uint32_t>(b->m_InParameter.Size()));
        for (int k = 0; k < b->m_InParameter.Size(); ++k) AddInput(static_cast<CKParameterIn *>(b->m_InParameter[k]), h);
        h.Add(static_cast<uint32_t>(b->m_OutParameter.Size()));
        for (int k = 0; k < b->m_OutParameter.Size(); ++k) AddOutput(static_cast<CKParameterOut *>(b->m_OutParameter[k]), h);
        h.Add(static_cast<uint32_t>(b->m_LocalParameter.Size()));
        for (int k = 0; k < b->m_LocalParameter.Size(); ++k) AddValue(static_cast<CKParameter *>(b->m_LocalParameter[k]), h);
        if (!b->m_GraphData) return;
        const BehaviorGraphData &g = *b->m_GraphData;
        h.Add(static_cast<uint32_t>(g.m_SubBehaviors.Size()));
        for (int k = 0; k < g.m_SubBehaviors.Size(); ++k) h.Add(g.m_SubBehaviors[k]);
        h.Add(static_cast<uint32_t>(g.m_SubBehaviorLinks.Size()));
        for (int k = 0; k < g.m_SubBehaviorLinks.Size(); ++k) {
            auto *l = static_cast<CKBehaviorLink *>(g.m_SubBehaviorLinks[k]);
            h.Add(l), h.Add(l->m_InIO), h.Add(l->m_OutIO);
        }
        h.Add(static_cast<uint32_t>(g.m_Operations.Size()));
        for (int k = 0; k < g.m_Operations.Size(); ++k) {
            auto *op = static_cast<CKParameterOperation *>(g.m_Operations[k]);
            h.Add(op), h.Add(op->GetOperationGuid());
            AddInput(op->GetInParameter1(), h), AddInput(op->GetInParameter2(), h), AddOutput(op->GetOutParameter(), h);
        }
    }

private:
    // How far the block's function is from its prototype's own: 0 unless somebody replaced it. The address itself is
    // another one in the next process; the distance is not, as long as both are in one module.
    static void AddFunction(CKBehavior *b, Hash &h) {
        if (!b->IsUsingFunction()) return;
        CKBehaviorPrototype *own = CKGetPrototypeFromGuid(b->GetPrototypeGuid());
        const auto address = [](CKBEHAVIORFCT f) { return reinterpret_cast<uintptr_t>(f); };
        h.Add(static_cast<uint32_t>(address(b->GetFunction()) - address(own ? own->GetFunction() : nullptr)));
    }
    static void AddValue(CKParameter *p, Hash &h) {
        h.Add(p);
        if (p) h.Add(p->GetGUID());
    }
    static void AddInput(CKParameterIn *in, Hash &h) {
        h.Add(in);
        if (in) h.Add(in->GetGUID()), h.Add(in->GetSharedSource()), h.Add(in->GetDirectSource());
    }
    static void AddOutput(CKParameterOut *out, Hash &h) {
        AddValue(out, h);
        const int n = out ? out->GetDestinationCount() : 0;
        h.Add(static_cast<uint32_t>(n));
        for (int k = 0; k < n; ++k) h.Add(out->GetDestination(k));
    }
};

using Access = CKScriptImageAccess;

CKScriptImage::CKScriptImage(CKContext *context, bool (*plain)(CKParameter *)) : m_Context(context), m_Plain(plain) {}

CKScriptImage::~CKScriptImage() {
    const XObjectPointerArray &behaviors = m_Context->GetObjectListByType(CKCID_BEHAVIOR, TRUE);
    for (int i = 0; i < behaviors.Size(); ++i) static_cast<CKBehavior *>(behaviors[i])->SetScriptWatcher(nullptr);
}

void CKScriptImage::Export(std::vector<uint8_t> &behaviors, std::vector<uint8_t> &links, std::vector<uint8_t> &values) const {
    const auto &bs = m_Context->GetObjectListByType(CKCID_BEHAVIOR, TRUE);
    Append(behaviors, bs.Size());
    for (int i = 0; i < bs.Size(); ++i) Access::Export(static_cast<CKBehavior *>(bs[i]), behaviors);
    const auto &ls = m_Context->GetObjectListByType(CKCID_BEHAVIORLINK, TRUE);
    Append(links, ls.Size());
    for (int i = 0; i < ls.Size(); ++i) Access::Export(static_cast<CKBehaviorLink *>(ls[i]), links);
    const auto &ps = m_Context->GetObjectListByType(CKCID_PARAMETER, TRUE);
    for (int i = 0; i < ps.Size(); ++i) {
        auto *p = static_cast<CKParameter *>(ps[i]);
        if (m_Plain(p)) Access::Export(p, values);
    }
}

void CKScriptImage::Deleted(CKObject *what) {
    if (std::binary_search(m_Known.begin(), m_Known.end(), what)) m_Stale = true;
}

void CKScriptImage::Written(CKParameter *what) {
    const uint32_t id = IdOf(what);
    if (id < m_ItemOfId.size() && m_ItemOfId[id] != kNoItem) Mark(m_ItemOfId[id]);
}

void CKScriptImage::Lent(CKParameter *what) { Written(what); }

// Making a behavior or a parameter is not announced as such: their number says it.
int CKScriptImage::ObjectCount() const {
    CKObjectManager *om = m_Context->m_ObjectManager;
    return om->GetObjectsCountByClassID(CKCID_BEHAVIOR) + om->GetObjectsCountByClassID(CKCID_PARAMETER) +
           om->GetObjectsCountByClassID(CKCID_PARAMETERLOCAL) + om->GetObjectsCountByClassID(CKCID_PARAMETEROUT);
}

void CKScriptImage::MakeLayout() {
    struct Entry {
        uint32_t Root, Id;
        CKObject *Object;
        bool Behavior;
    };
    std::vector<Entry> entries;
    const XObjectPointerArray &behaviors = m_Context->GetObjectListByType(CKCID_BEHAVIOR, TRUE);
    for (int i = 0; i < behaviors.Size(); ++i)
        entries.push_back({RootOf(static_cast<CKBehavior *>(behaviors[i])), IdOf(behaviors[i]), behaviors[i], true});
    const size_t watched = entries.size();
    const XObjectPointerArray &parameters = m_Context->GetObjectListByType(CKCID_PARAMETER, TRUE);
    for (int i = 0; i < parameters.Size(); ++i) {
        auto *p = static_cast<CKParameter *>(parameters[i]);
        if (m_Plain(p)) entries.push_back({RootOf(BehaviorOf(p)), IdOf(p), p, false});
    }
    std::sort(entries.begin(), entries.end(),
              [](const Entry &a, const Entry &b) { return a.Root != b.Root ? a.Root < b.Root : a.Id < b.Id; });

    auto layout = std::make_shared<reck2::image::Layout>();
    m_Objects.clear();
    m_Watchers.assign(watched, {});   // the behaviors point into it: never resized until the next layout
    m_ItemOfId.assign(static_cast<size_t>(m_Context->m_ObjectManager->GetObjectsCount()) + 1, kNoItem);
    m_Known.clear();
    const auto room = [&](uint32_t id, size_t needed) {
        const auto more = m_Room.find(id);
        return more == m_Room.end() ? needed : std::max<size_t>(needed, more->second);
    };
    size_t watcher = 0;
    for (size_t first = 0; first < entries.size();) {
        size_t end = first;
        Hash identity;
        for (; end < entries.size() && entries[end].Root == entries[first].Root; ++end)
            if (entries[end].Behavior) Access::AddStructure(static_cast<CKBehavior *>(entries[end].Object), identity);
        layout->begin(entries[first].Root, entries[first].Root ? identity.Value() : 0);
        for (size_t i = first; i < end; ++i) {
            const Entry &e = entries[i];
            const auto item = static_cast<uint32_t>(m_Objects.size());
            m_Known.push_back(e.Object);
            m_Objects.push_back(e.Object);
            if (e.Behavior) {
                auto *b = static_cast<CKBehavior *>(e.Object);
                layout->add(ItemKind::Behavior, e.Id, Access::SizeOf(b));
                m_Watchers[watcher].Image = this, m_Watchers[watcher].Item = item;
                b->SetScriptWatcher(&m_Watchers[watcher++]);
                if (Access::Links(b)) {
                    // room for a few waiting links; a graph that has more at once is laid out again
                    m_Objects.push_back(e.Object);
                    layout->add(ItemKind::Delayed, e.Id, room(e.Id, 4 * std::max<size_t>(Access::Waiting(b), 4)));
                }
            } else {
                auto *p = static_cast<CKParameter *>(e.Object);
                layout->add(ItemKind::Value, e.Id, room(e.Id, Access::Value(p).size()));
                if (e.Id < m_ItemOfId.size()) m_ItemOfId[e.Id] = item;
            }
        }
        first = end;
    }
    std::sort(m_Known.begin(), m_Known.end());
    // Equal to the one before: the copies made since then keep sharing one.
    if (!m_Layout || !(*m_Layout == *layout)) m_Layout = std::move(layout);
    m_Block.assign(m_Layout->bytes(), 0);
    m_Dirty.assign(m_Objects.size(), 0);
    m_DirtyList.clear();
    m_Count = ObjectCount();
    m_Stale = false, m_AllDirty = true;
    ++m_Relaid;
}

void CKScriptImage::ReadItem(uint32_t item) {
    const Item &it = m_Layout->items()[item];
    std::span<const uint8_t> bytes;
    if (it.kind == ItemKind::Value) {
        bytes = Access::Value(static_cast<CKParameter *>(m_Objects[item]));
    } else {
        auto *b = static_cast<CKBehavior *>(m_Objects[item]);
        m_Scratch.clear();
        if (it.kind == ItemKind::Behavior) Access::Read(b, m_Scratch);
        else Access::ReadWaiting(b, m_Scratch);
        bytes = m_Scratch;
    }
    if (bytes.size() > it.capacity) {
        m_Room[it.object] = static_cast<uint32_t>(2 * bytes.size());
        m_Stale = true;
        return;
    }
    reck2::image::put_value(it, m_Block, bytes);
}

void CKScriptImage::Refresh() {
    if (ObjectCount() != m_Count) m_Stale = true;
    do {
        if (m_Stale) MakeLayout();
        if (m_AllDirty) {
            for (uint32_t i = 0; i < m_Objects.size(); ++i)
                if (m_Layout->items()[i].kind != ItemKind::Delayed) Mark(i);
            m_AllDirty = false;
        }
        m_Read.swap(m_DirtyList);
        m_DirtyList.clear();
        for (const uint32_t item : m_Read) m_Dirty[item] = 0;
        for (const uint32_t item : m_Read) {
            ReadItem(item);
            if (m_Layout->items()[item].kind != ItemKind::Behavior) continue;
            auto *b = static_cast<CKBehavior *>(m_Objects[item]);
            if (Access::Links(b)) ReadItem(item + 1);
            // The next tick begins by clearing this flag, without a word.
            if (Access::ExecutedLastFrame(b)) Mark(item);
        }
    } while (m_Stale);
}

void CKScriptImage::Save(Saved &out) {
    Refresh();
    out.layout = m_Layout;
    out.block.assign(m_Block.begin(), m_Block.end());
}

bool CKScriptImage::Accepts(const Saved &saved, std::string &why) {
    Refresh();
    if (saved.layout == m_Layout) return true;
    const auto root = reck2::image::changed_root(*saved.layout, *m_Layout);
    if (!root) return true;
    CKObject *o = m_Context->GetObject(*root);
    why = "the graph or the wiring of the script " + std::string(o && o->GetName() ? o->GetName() : "?") + " (id " +
          std::to_string(*root) + ") is not the state's";
    return false;
}

bool CKScriptImage::FindChanges(const Saved &saved, std::vector<Change> &out, std::string &why) const {
    const std::vector<Item> &live = m_Layout->items(), &old = saved.layout->items();
    if (saved.layout == m_Layout || *saved.layout == *m_Layout) {
        std::vector<uint32_t> differing;
        reck2::image::differing_items(*m_Layout, saved.block, m_Block, differing);
        for (const uint32_t i : differing) out.push_back({i, reck2::image::value(live[i], saved.block)});
        return true;
    }
    // Same scripts, other room for the values, or values without a script that came or went: item by item. Both are in
    // the same order.
    size_t i = 0;
    const auto before = [&](const Item &a, uint32_t root_a, const Item &b, uint32_t root_b) {
        return root_a != root_b ? root_a < root_b : a.object != b.object ? a.object < b.object : a.kind < b.kind;
    };
    size_t live_segment = 0, old_segment = 0;
    for (size_t k = 0; k < old.size(); ++k) {
        while (k >= saved.layout->end_item(old_segment)) ++old_segment;
        const uint32_t root = saved.layout->segments()[old_segment].root;
        for (; i < live.size(); ++i) {
            while (i >= m_Layout->end_item(live_segment)) ++live_segment;
            if (!before(live[i], m_Layout->segments()[live_segment].root, old[k], root)) break;
        }
        if (i == live.size() || live[i].object != old[k].object || live[i].kind != old[k].kind) {
            why = "the parameter " + std::to_string(old[k].object) + " of the state is gone";
            return false;
        }
        const auto now = reck2::image::value(live[i], m_Block), then = reck2::image::value(old[k], saved.block);
        if (!std::ranges::equal(now, then)) out.push_back({static_cast<uint32_t>(i), then});
    }
    return true;
}

void CKScriptImage::WriteItem(const Change &change) {
    CKObject *o = m_Objects[change.Item];
    switch (m_Layout->items()[change.Item].kind) {
        case ItemKind::Behavior: Access::Write(static_cast<CKBehavior *>(o), change.Bytes); break;
        case ItemKind::Delayed: Access::WriteWaiting(static_cast<CKBehavior *>(o), change.Bytes); break;
        case ItemKind::Value: Access::WriteValue(static_cast<CKParameter *>(o), change.Bytes); break;
    }
}

bool CKScriptImage::Restore(const Saved &saved, std::string &why) {
    std::vector<Change> changes;
    if (!Accepts(saved, why) || !FindChanges(saved, changes, why)) return false;
    for (const Change &change : changes) WriteItem(change);
    return true;
}
