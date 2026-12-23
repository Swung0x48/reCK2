#include "ck_host.hpp"

#include <algorithm>
#include <utility>

// A block has its prototype's own function, or another one somebody gave it
// (hosts/unwatched), which gets a number.
reck2::lean::Source::Function CKGraphAccess::function(Behavior& b) {
    const BehaviorBlockData* const data = b.m_BlockData;
    if (!data || !data->m_Function)
        return {};
    const reck2::program::Guid guid{data->m_Guid.d1, data->m_Guid.d2};
    // Asking for the prototype of a GUID that has no declaration may go wrong.
    const bool declared = data->m_Guid.IsValid() && CKGetObjectDeclarationFromGuid(data->m_Guid);
    if (declared && CKGetPrototypeFromGuid(data->m_Guid)->GetFunction() == data->m_Function)
        return {guid, data->m_Version, 0};
    auto it = std::find(functions_.begin(), functions_.end(), data->m_Function);
    if (it == functions_.end())
        it = functions_.insert(it, data->m_Function);
    return {guid, data->m_Version, static_cast<std::uint32_t>(it - functions_.begin()) + 1};
}

std::vector<CKBehavior*> CKGraphAccess::queued(Behavior& graph) {
    const BehaviorGraphData& data = *graph.m_GraphData;
    std::vector<Behavior*> list(data.m_BehaviorIterators, data.m_BehaviorIterators + data.m_BehaviorIteratorIndex);
    for (Behavior*& b : list)
        if (!lives(b))
            b = nullptr;
    return list;
}

bool CKGraphAccess::enter(Behavior& graph) {
    timers_.emplace_back();
    if (ck_.m_ProfilingEnabled)
        timers_.back().emplace();
    graph.BeginExecute();
    return true;
}

void CKGraphAccess::leave(Behavior& graph, Behavior& parent) {
    ended(graph);
    if (ck_.m_ProfilingEnabled && timers_.back())
        graph.m_LastExecutionTime += timers_.back()->Current();
    timers_.pop_back();
    manager_.m_CurrentBehavior = &parent;
}

bool CKGraphAccess::lives(const void* object) {
    if (!living_) {
        living_.emplace();
        for (const CK_CLASSID cid : {CKCID_BEHAVIOR, CKCID_BEHAVIORIO, CKCID_BEHAVIORLINK}) {
            const CK_ID* const ids = ck_.GetObjectsListByClassID(cid);
            for (int i = 0; i < ck_.GetObjectsCountByClassID(cid); ++i)
                living_->insert(ck_.GetObject(ids[i]));
        }
    }
    return object && living_->contains(object);
}

namespace reck2::lean {

CkDriver::CkDriver(CKContext& context, std::uint32_t blocks)
    : ck_(context), host_(context), driver_(host_, cache_, {.blocks = blocks}) {
    ck_.SetGraphExecutor(this);
    ck_.SetScriptListener(this);
}

CkDriver::~CkDriver() {
    ck_.SetGraphExecutor(nullptr);
    ck_.SetScriptListener(nullptr);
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
    host_.touched();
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
    host_.touched();
    driver_.changed(what);
}

// The host overwrites priorities and delays with the rest of the state.
void CkDriver::Restored() {
    ++messages_.restored;
    driver_.all_changed();
}

}  // namespace reck2::lean
