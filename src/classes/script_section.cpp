#include "reck2/own/script_section.hpp"

#include <algorithm>
#include <map>
#include <utility>
#include <vector>

#include "CKAll.h"
#include "access.hpp"
#include "reck2/own/script_state.hpp"

namespace reck2::own {

namespace {

// Names through the public API. For one capture or restore: it remembers which objects there are.
class CkWorld final : public World {
public:
    CkWorld(CKContext& context, const GameFolder& folder) : ck_(context), folder_(folder) {}

    std::string written(const std::string& text) override { return folder_.written(text); }
    std::string here(const std::string& text) override { return folder_.here(text); }

    Named::What what(program::Guid type) override {
        const auto [it, first] = types_.try_emplace({type.d1, type.d2}, Named::What::Number);
        if (first)
            it->second = look_up(guid(type));
        return it->second;
    }

    // A number nobody has a name for stays that number: of an object that is gone, of a message there never was.
    Named name(Named::What what, std::uint32_t number) override {
        const Named itself{Named::What::Number, 0, {}, number};
        const auto named = [&](const char* text) { return text ? Named{what, 0, text, 0} : itself; };
        switch (what) {
        case Named::What::Object: {
            CKObject* const o = number != 0 ? ck_.GetObject(number) : nullptr;
            if (!o)
                return itself;
            const program::Name name = name_of(*o);
            const std::vector<CK_ID>& same = objects(o->GetClassID())[name];
            const auto place = std::ranges::lower_bound(same, number) - same.begin();
            return {what, static_cast<std::uint32_t>(o->GetClassID()), name, static_cast<std::uint32_t>(place)};
        }
        case Named::What::Message: {
            CKMessageManager& messages = *ck_.GetMessageManager();
            return named(number < static_cast<std::uint32_t>(messages.GetMessageTypeCount())
                             ? messages.GetMessageTypeName(static_cast<CKMessageType>(number)) : nullptr);
        }
        case Named::What::Attribute: {
            CKAttributeManager& attributes = *ck_.GetAttributeManager();
            return named(number < static_cast<std::uint32_t>(attributes.GetAttributeCount())
                             ? attributes.GetAttributeNameByType(static_cast<CKAttributeType>(number)) : nullptr);
        }
        case Named::What::Number:
        case Named::What::Text: break;
        }
        return itself;
    }

    std::optional<std::uint32_t> number(const Named& name) override {
        const auto found = [](int n) { return n >= 0 ? std::optional(static_cast<std::uint32_t>(n)) : std::nullopt; };
        const auto text = [&] { return const_cast<CKSTRING>(name.name ? name.name->c_str() : ""); };
        switch (name.what) {
        case Named::What::Object: {
            const std::vector<CK_ID>& same = objects(static_cast<CK_CLASSID>(name.object_class))[name.name];
            return name.number < same.size() ? std::optional<std::uint32_t>(same[name.number]) : std::nullopt;
        }
        case Named::What::Message: {
            CKMessageManager& messages = *ck_.GetMessageManager();
            for (int i = 0; i < messages.GetMessageTypeCount(); ++i)  // AddMessageType would make one
                if (const char* const known = messages.GetMessageTypeName(i); known && name.name == known)
                    return static_cast<std::uint32_t>(i);
            return {};
        }
        case Named::What::Attribute: return found(ck_.GetAttributeManager()->GetAttributeTypeByName(text()));
        case Named::What::Number:
        case Named::What::Text: break;
        }
        return {};
    }

private:
    static program::Name name_of(CKObject& o) { return o.GetName() ? program::Name(o.GetName()) : std::nullopt; }

    Named::What look_up(CKGUID type) {
        CKParameterManager& types = *ck_.GetParameterManager();
        if (type == CKPGUID_MESSAGE)
            return Named::What::Message;
        if (type == CKPGUID_ATTRIBUTE)
            return Named::What::Attribute;
        if (type == CKPGUID_STRING)
            return Named::What::Text;
        const CKParameterTypeDesc* const t = types.GetParameterTypeDescription(type);
        // The bytes of a structure are the CK_IDs of its members.
        return t && (t->Cid != 0 || (t->dwFlags & CKPARAMETERTYPE_STRUCT)) ? Named::What::Object : Named::What::Number;
    }

    using ByName = std::map<program::Name, std::vector<CK_ID>>;  // of one class, by CK_ID
    ByName& objects(CK_CLASSID of) {
        const auto [it, first] = classes_.try_emplace(of);
        if (first) {
            const CK_ID* const list = ck_.GetObjectsListByClassID(of);
            std::vector<CK_ID> all(list, list + ck_.GetObjectsCountByClassID(of));
            std::ranges::sort(all);
            for (const CK_ID id : all)
                if (CKObject* const o = ck_.GetObject(id))
                    it->second[name_of(*o)].push_back(id);
        }
        return it->second;
    }

    CKContext& ck_;
    const GameFolder& folder_;
    std::map<std::pair<std::uint32_t, std::uint32_t>, Named::What> types_;
    std::map<CK_CLASSID, ByName> classes_;
};

using Requests = std::vector<std::pair<CK_ID, int>>;

Requests requests(const BeObjectTable& table) {
    Requests list;
    for (auto i = table.Begin(); i != table.End(); ++i)
        list.emplace_back(i.GetKey(), *i);
    return list;
}

// How many buckets a table has. It does not say, but a CK_ID is its own hash: the first power of two that shares a
// bucket with 0 comes before 1.
int buckets(BeObjectTable table) {
    for (int size = 8;; size *= 2) {
        table.Clear();
        table.Insert(1, 0, FALSE);
        table.Insert(static_cast<CK_ID>(size), 0, FALSE);
        if (table.Begin().GetKey() != 1)
            return size;
    }
}

// A table of so many buckets that is walked in the order of the list; none if there is no way in. Entries that found
// their bucket taken went on to the next one, past the end to the first: so the list may have begun anywhere.
std::optional<BeObjectTable> table_of(int buckets, const Requests& list) {
    for (std::size_t first = 0; first < std::max<std::size_t>(list.size(), 1); ++first) {
        BeObjectTable table(buckets);
        for (std::size_t i = 0; i < list.size(); ++i) {
            const auto& [object, asked] = list[(first + i) % list.size()];
            table.Insert(object, asked, FALSE);
        }
        if (requests(table) == list)
            return table;
    }
    return {};
}

constexpr int MostBuckets = 1 << 20;

}  // namespace

CKSnapshotSection ScriptSection::section() {
    return {ScriptSectionGuid, ScriptSectionVersion, this,
            [](void* state, XArray<CKBYTE>& out) {
                static_cast<ScriptSection*>(state)->capture(out);
                return true;
            },
            [](void* state, const CKBYTE* bytes, int size) {
                return static_cast<ScriptSection*>(state)->check(bytes, size);
            },
            [](void* state, const CKBYTE* bytes, int size) {
                return static_cast<ScriptSection*>(state)->read(bytes, size, Pass::Write);
            }};
}

void ScriptSection::capture(XArray<CKBYTE>& to) {
    CkWorld world(ck_, folder_);
    StateWriter out(world);
    Engine& engine = Access::engine(&ck_);
    engine.sleepers.settle();  // a countdown of a script that sleeps is behind
    write_state(out, engine.scripts);

    const CKBehaviorManager& manager = *ck_.GetBehaviorManager();
    out.word(static_cast<std::uint32_t>(manager.m_BeObjects.Size()));
    for (CKObject* const object : manager.m_BeObjects)
        out.name(Named::What::Object, object->GetID());
    const Requests next = requests(manager.m_BeObjectNextFrame);
    out.word(static_cast<std::uint32_t>(buckets(manager.m_BeObjectNextFrame)));
    out.word(static_cast<std::uint32_t>(next.size()));
    for (const auto& [object, asked] : next) {
        out.name(Named::What::Object, object);
        out.word(static_cast<std::uint32_t>(asked));
    }

    const std::vector<std::uint8_t> bytes = out.finish(needs_);
    to.Resize(static_cast<int>(bytes.size()));
    std::ranges::copy(bytes, to.Begin());
}

bool ScriptSection::check(const CKBYTE* bytes, int size) {
    if (addresses_) {
        if (!read(bytes, size, Pass::Values))
            return false;
        refused_ = addresses_();
        if (!refused_.empty())
            return false;
    }
    return read(bytes, size, Pass::Check);
}

bool ScriptSection::read(const CKBYTE* bytes, int size, Pass pass) {
    const bool write = pass == Pass::Write;
    Engine& engine = Access::engine(&ck_);
    CkWorld world(ck_, folder_);
    StateReader in(world, needs_, {bytes, static_cast<std::size_t>(size)});
    if (pass != Pass::Check)
        engine.touched({});
    if (!outline_ || !outline_->of(engine.scripts))
        outline_.emplace(engine.scripts);
    read_state(in, engine.scripts, *outline_, pass);

    XObjectPointerArray active;
    for (std::uint32_t n = in.word(); n > 0 && in.good(); --n)
        if (CKObject* const object = ck_.GetObject(in.name(Named::What::Object)))
            active.PushBack(object);
        else
            in.refuse("an active object is none here");
    const std::uint32_t buckets = in.word();
    Requests next;
    for (std::uint32_t n = in.word(); n > 0 && in.good(); --n) {
        const CK_ID object = in.name(Named::What::Object);
        next.emplace_back(object, static_cast<int>(in.word()));
    }
    std::optional<BeObjectTable> table;
    if (in.good() && buckets > 0 && buckets <= MostBuckets)
        table = table_of(static_cast<int>(buckets), next);
    if (!table)
        in.refuse("the table for the next frame cannot be made in its order");
    if (in.good() && !in.at_end())
        in.refuse("bytes after the last entry");
    if (write && in.good()) {
        CKBehaviorManager& manager = *ck_.GetBehaviorManager();
        manager.m_BeObjects = active;
        manager.m_BeObjectNextFrame = *table;
    }
    refused_ = in.why();
    return refused_.empty();
}

}  // namespace reck2::own
