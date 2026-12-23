#include "ck_host.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <utility>

// A block has its prototype's own function, or another one somebody gave it
// (hosts/unwatched), which gets a number.
reck2::lean::Source::Function CKGraphAccess::function(Behavior& b) {
    const BehaviorBlockData* const data = b.m_BlockData;
    if (!data || !data->m_Function)
        return {};
    const reck2::program::Guid guid{data->m_Guid.d1, data->m_Guid.d2};
    CKBehaviorPrototype* const prototype = CKGetPrototypeFromGuid(data->m_Guid);
    if (prototype && prototype->GetFunction() == data->m_Function)
        return {guid, data->m_Version, {}, 0};
    if (const char* const name = name_ ? name_(b) : nullptr)
        return {guid, data->m_Version, name, 0};
    auto it = std::find(functions_.begin(), functions_.end(), data->m_Function);
    if (it == functions_.end())
        it = functions_.insert(it, data->m_Function);
    return {guid, data->m_Version, {}, static_cast<std::uint32_t>(it - functions_.begin()) + 1};
}

std::vector<CKBehavior*> CKGraphAccess::queued(Behavior& graph) {
    const BehaviorGraphData& data = *graph.m_GraphData;
    std::vector<Behavior*> list(data.m_BehaviorIterators, data.m_BehaviorIterators + data.m_BehaviorIteratorIndex);
    for (Behavior*& b : list)
        if (!lives(b))
            b = nullptr;
    return list;
}

void CKGraphAccess::leave(Behavior& graph, Behavior& parent, Timing& timing) {
    ended(graph);
    if (ck_.m_ProfilingEnabled && timing)
        graph.m_LastExecutionTime += timing->Current();
    manager_.m_CurrentBehavior = &parent;
}

bool CKGraphAccess::is_living(const void* object) {
    if (!std::exchange(living_known_, true))
        read_living();
    return living_[place_of(object)] == object;
}

void CKGraphAccess::read_living() {
    const CK_CLASSID classes[] = {CKCID_BEHAVIOR, CKCID_BEHAVIORIO, CKCID_BEHAVIORLINK};
    std::size_t count = 1;
    for (const CK_CLASSID cid : classes)
        count += ck_.GetObjectsCountByClassID(cid);
    living_.assign(std::bit_ceil(2 * count), nullptr);
    for (const CK_CLASSID cid : classes) {
        const CK_ID* const ids = ck_.GetObjectsListByClassID(cid);
        for (int i = 0; i < ck_.GetObjectsCountByClassID(cid); ++i)
            if (const void* const object = ck_.GetObject(ids[i]))
                living_[place_of(object)] = object;
    }
}

std::size_t CKGraphAccess::place_of(const void* object) const {
    const std::uint64_t hash = reinterpret_cast<std::uintptr_t>(object) * 0x9e3779b97f4a7c15u;
    std::size_t at = hash >> (64 - std::countr_zero(living_.size()));
    while (living_[at] && living_[at] != object)
        at = (at + 1) & (living_.size() - 1);
    return at;
}

void CKGraphAccess::Watch::Moved() {
    driver_.touched(instance_);
}

void CKGraphAccess::Watch::Read() {
    driver_.reading(instance_);
}

namespace reck2::lean {

CkDriver::CkDriver(CKContext& context, CKGraphAccess::FunctionName name, Options options)
    : ck_(context), host_(context, std::move(name)), driver_(host_, cache_, options) {
    ck_.SetGraphExecutor(this);
}

CkDriver::~CkDriver() {
    driver_.all_changed();  // nothing is owed, nothing watched
    ck_.SetGraphExecutor(nullptr);
}

void CkDriver::Prepare() {
    std::vector<CK_ID> edited = std::exchange(edited_, {});
    std::sort(edited.begin(), edited.end());
    edited.erase(std::unique(edited.begin(), edited.end()), edited.end());
    for (const CK_ID id : edited)
        if (CKBehavior* const b = host_.find(id); b && b->GetType() == CKBEHAVIORTYPE_SCRIPT)
            driver_.added(id);
    driver_.prepare();
}

int CkDriver::Execute(CKBehavior* graph) {
    const int result = driver_.execute(*graph);
    CKGraphAccess::ended(*graph);
    return result;
}

void CkDriver::Edited(CKObject* what) {
    ++messages_.edited;
    host_.look_anew();
    if (!what) {
        driver_.all_changed();
        return;
    }
    driver_.changed(what);
    if (what->GetClassID() == CKCID_BEHAVIOR)
        edited_.push_back(what->GetID());
}

void CkDriver::Deleted(CKObject* what) {
    ++messages_.deleted;
    host_.look_anew();
    driver_.changed(what);
}

void CkDriver::Read() {
    driver_.reading(nullptr);
}

// Where the scripts stand is looked at anew. Nothing the code is made of is
// state; where a restore changes it all the same, Edited says so.
void CkDriver::Restored() {
    ++messages_.restored;
    driver_.touched(nullptr, nullptr);
}

}  // namespace reck2::lean
