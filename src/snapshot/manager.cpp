#include "world.hpp"
#include "../classes/access.hpp"

#include <map>
#include <random>
#include <string_view>

namespace reck2::snapshot {

namespace {

Needs parse(const char* needs) {
    if (!needs || !*needs) return {};
    std::string_view words(needs);
    Needs result{false, false, false, false};
    bool all = false;
    while (!words.empty()) {
        auto end = words.find('+');
        auto word = words.substr(0, end);
        if (word == "picture") result.picture = true;
        else if (word == "sound") result.sound = true;
        else if (word == "camera" || word == "timeline") result.camera = true;
        else if (word == "random" || word == "simulation") result.random = true;
        else if (word == "whole") result.whole = true;
        else if (word != "nothing" && word != "replay") all = true;
        if (end == words.npos) break;
        words.remove_prefix(end + 1);
    }
    if (all) result.picture = result.sound = true;
    result.camera |= result.picture || result.sound;
    result.random |= result.camera;
    return result;
}

class Manager final : public CKSnapshotManager {
public:
    Manager(CKContext& ck, const char* needs)
        : m_Context(&ck), lifetime_(own::EngineSnapshots::generation(ck)), needs_(parse(needs)) {}

    CKDWORD GetVersion() const override {
        refresh();
        return RECK2_SNAPSHOT_API_VERSION;
    }
    CKSTRING GetLastErrorText() const override {
        return refresh() ? error_.c_str() : "context closed";
    }

    void GetCapabilities(CKSnapshotSink sink, void* user) const override {
        if (!refresh() || !sink) return;
        auto row = [&](const char* name, bool supported, const char* reason) {
            sink({name, supported, reason, nullptr, nullptr}, user);
        };
        row("scripts", true, "records, plain values, delayed links and frame order");
        row("CKParameter", true, "plain data, collections, curves and state chunks");
        row("indirect values", false, "non-null opaque values need an owning manager");
        row("CKObject", true, "allocator, world flags and plain object lifetimes");
        row("births and deaths", true, "plain objects, BeObjects, groups, materials and 2D entities without scripts, attributes or app data");
        row("table cells", true, "ordinary owned parameter cells can be made again");
        row("other lifetimes", false, "both lives of a reused ID need a recipe");
        row("other classes", false, "unknown classes have no CK record");
        row("resources", false, "authored assets, names and application data must remain stable");
        row("temporary message parameters", false, "releasing a message can delete its parameters");
        row("CKBeObject", true, "priority, waiting, execution time and messages");
        row("CKGroup", true, "ordered membership");
        row("CKDataArray", true, "rows and cells with the same column layout");
        row("CKScene", true, "membership, descriptor flags and initial values");
        row("attributes and dependencies", false, "checked for changes before loading");
        row("CKTimeManager", true, "simulation time and limits");
        row("x87", true, "VxMath control word on the context thread");
        row("CK3dEntity", true, "hierarchy, transforms, flags and bounds");
        row("motion", true, "curves and animation cursors with unchanged keyframes");
        row("CKCamera", needs_.camera, "follows camera needs");
        row("picture", needs_.picture, "materials, lights, textures, scene and mesh values");
        row("CKWaveSound", needs_.sound, "logical fields only, device state belongs to its manager");
        row("random", needs_.random, "context sequence");
        row("render callbacks", needs_.picture, "code stays loaded and arguments must be resolvable");
        row("drawing", false, "drawing caches and device resources are outside CK state");
        row("other managers", false, "must declare support or no state");
        row("module globals", false, "CK cannot discover DLL globals or function-local static state");
    }

    CKSnapshotResult AddSupport(CKBaseManager* owner, CKSnapshotSupport* support) override {
        if (active_) return CKSNAPSHOT_BUSY;
        if (!refresh()) return CKSNAPSHOT_REFUSED;
        if (lost_) return CKSNAPSHOT_LOST;
        retire();
        if (owner ? m_Context->GetManagerByGuid(owner->GetGuid()) != owner || builtin(owner) : !support)
            return fail("expected an active external manager, or the host's own support");
        if (std::ranges::find(owners_, owner, &Section::owner) != owners_.end())
            return fail(owner ? "manager already declared" : "the host's support is already declared");
        owners_.push_back({owner ? owner->GetGuid() : CKGUID(), owner, support, {}});
        world_.reset();
        images_.clear();
        error_.clear();
        return CKSNAPSHOT_OK;
    }

    CKSnapshotResult FindUnsupported(CKSnapshotSink sink, void* user) override {
        return run([&] {
            Image probe;
            return inspect(&probe, sink, user);
        });
    }

    CKSNAPSHOT Save(CKSnapshotResult* result) override {
        CKSNAPSHOT number = 0;
        auto status = run([&] {
            Image image;
            if (auto code = inspect(&image); code != CKSNAPSHOT_OK) return code;
            if (auto why = unmarked(); !why.empty()) return fail(why);
            capture(*world_, image);
            if (needs_.whole) {
                image.whole = take_whole(*world_);
                // Here a write without a mark shows at once.
                Image again;
                look_at_all(*world_);
                capture(*world_, again);
                again.managers = image.managers;
                if (auto why = compare(*world_, image, again, true, true); !why.empty()) return fail("written without a mark: " + why);
            }
            // A context's private sequence starts at a random 64-bit offset.
            // No process counter, address or draw from the gameplay RNG.
            if (!next_) {
                std::random_device random;
                next_ = (CKQWORD(random()) << 32) | random() | 1;
            }
            images_.emplace(next_, std::move(image));
            number = next_++;
            return CKSNAPSHOT_OK;
        });
        if (result) *result = status;
        return number;
    }

    CKSnapshotResult Check(CKSNAPSHOT number) override { return load(number, 0, false); }
    CKSnapshotResult Load(CKSNAPSHOT number, CKDWORD flags) override { return load(number, flags, true); }

    CKSnapshotResult Free(CKSNAPSHOT number) override {
        return run([&] {
            if (!images_.erase(number)) return fail("invalid snapshot number");
            if (images_.empty()) world_.reset();
            return CKSNAPSHOT_OK;
        });
    }

    CKQWORD GetSize(CKSNAPSHOT number) override {
        CKQWORD size = 0;
        run([&] {
            auto image = images_.find(number);
            if (image == images_.end()) return fail("invalid snapshot number");
            size = image->second.size();
            return CKSNAPSHOT_OK;
        });
        return size;
    }

    CKBOOL Compare(CKSNAPSHOT a, CKSNAPSHOT b, CKDWORD flags) override {
        return run([&] {
            if (flags & ~static_cast<CKDWORD>(CKSNAPSHOT_ANY_LIFE)) return fail("unknown compare flags");
            if (!images_.contains(a) || !images_.contains(b)) return fail("invalid snapshot number");
            writing_ = true;   // a support may put both states into the world to compare them
            error_ = compare(*world_, images_.at(a), images_.at(b), !(flags & CKSNAPSHOT_ANY_LIFE), false);
            return error_.empty() ? CKSNAPSHOT_OK : CKSNAPSHOT_REFUSED;
        }) == CKSNAPSHOT_OK;
    }

private:
    // With the complete copy: what was written past the door since the last Save or Load.
    std::string unmarked() {
        if (!needs_.whole) return {};
        if (const auto why = world_->scripts.unmarked()) return "written without a mark: " + *why;
        if (const auto why = unmarked_memory(*world_); !why.empty()) return "written without a mark: " + why;
        if (auto why = unannounced(*world_); !why.empty()) return why;
        return unannounced_support(*world_);
    }

    // Never touch the borrowed context after its script engine has gone.
    // The generation changes on ClearAll even without a current level.
    bool refresh() const {
        auto live = lifetime_.lock();
        if (!active_) {
            const auto level = live ? m_Context->GetObjectHandle(m_Context->m_CurrentLevel).Lifetime : 0;
            const bool cleared = !live || generation_ != *live;
            if (cleared || level_ != level) {
                images_.clear();
                world_.reset();
                generation_ = live ? *live : 0;
                level_ = level;
                if (cleared) lost_ = false;
            }
        }
        return bool(live);
    }

    // A manager can leave the context before the context itself dies.
    // Look up the saved GUID before dereferencing any borrowed pointer.
    void retire() {
        if (std::erase_if(owners_, [&](const Section& s) {
                return s.owner && m_Context->GetManagerByGuid(s.guid) != s.owner;
            })) {
            images_.clear();
            world_.reset();
        }
    }

    bool builtin(CKBaseManager* m) const {
        auto& ck = *m_Context;
        return m == ck.m_ObjectManager || m == ck.m_BehaviorManager ||
               m == ck.m_ParameterManager || m == ck.m_MessageManager || m == ck.m_AttributeManager ||
               m == ck.m_TimeManager || m == ck.m_PathManager || m == ck.GetManagerByGuid(RENDER_MANAGER_GUID);
    }

    CKSnapshotResult inspect(Image* image, CKSnapshotSink sink = nullptr, void* user = nullptr,
                             const own::EngineSnapshot* saved = nullptr) {
        Issues issues;
        auto& ck = *m_Context;
        auto* level = ck.GetObject(ck.m_CurrentLevel);
        if (level && level->GetClassID() != CKCID_LEVEL)
            issues.push_back({level, nullptr, "the current level ID was reused"});
        if (own::Access::engine(&ck).lent != 0)  // counted in a test's build (CKLend::Count)
            issues.push_back({nullptr, nullptr, "has lent a block the address of a value, which it still holds"});
        for (int i = 0; i < ck.GetManagerCount(); ++i) {
            auto* manager = ck.GetManager(i);
            if (!builtin(manager) && std::ranges::find(owners_, manager, &Section::owner) == owners_.end())
                issues.push_back({nullptr, manager, "manager has not declared snapshot support"});
        }
        world_->managers = owners_;
        unsupported_objects(*world_, issues);
        temporary_parameters(ck, issues);
        parameters(*world_, issues, saved);
        if (image && (issues.empty() || sink)) {
            image->managers = owners_;
            save_support(*world_, image->managers, issues);
        }
        for (auto& issue : issues) {
            auto* o = issue.object;
            auto* m = issue.manager;
            if (error_.empty()) {
                error_ = o ? label(o->GetID(), o->GetName()) : !m ? "host" : m->GetName() ? m->GetName() : "manager";
                error_ += " " + issue.reason;
            }
            if (sink) {
                auto* aspect = !o ? "manager" : CKIsChildClassOf(o, CKCID_PARAMETER) ? "parameter" : "object";
                sink({aspect, FALSE, issue.reason.c_str(), o, m}, user);
            }
        }
        return issues.empty() ? CKSNAPSHOT_OK : CKSNAPSHOT_REFUSED;
    }

    CKSnapshotResult load(CKSNAPSHOT number, CKDWORD flags, bool apply) {
        return run([&] {
            if (flags & ~static_cast<CKDWORD>(CKSNAPSHOT_VERIFY)) return fail("unknown load flags");
            auto image = images_.find(number);
            if (image == images_.end()) return fail("invalid snapshot number");
            const Image& from = image->second;
            if (auto code = inspect(nullptr, nullptr, nullptr, &from.scripts); code != CKSNAPSHOT_OK) return code;
            Changes changes;
            if (auto why = check(*world_, from, changes); !why.empty()) return fail(why);
            if (!apply) return CKSNAPSHOT_OK;
            if (auto why = unmarked(); !why.empty()) return fail(why);

            writing_ = true;
            restore(*world_, from, changes);
            if (flags & CKSNAPSHOT_VERIFY) {
                Image again;
                look_at_all(*world_);
                if (inspect(&again) != CKSNAPSHOT_OK) return fail(error_);
                capture(*world_, again);
                auto why = compare(*world_, from, again, true, true);
                if (from.whole)
                    if (auto more = compare_whole(*from.whole, *take_whole(*world_)); !more.empty()) why += (why.empty() ? "" : "; ") + more;
                if (!why.empty()) return fail(why);
            }
            return CKSNAPSHOT_OK;
        });
    }

    CKSnapshotResult fail(std::string why) {
        error_ = std::move(why);
        if (!writing_) return CKSNAPSHOT_REFUSED;
        lost_ = true;
        images_.clear();
        return CKSNAPSHOT_LOST;
    }

    template<class F>
    CKSnapshotResult run(F operation) {
        if (active_) return CKSNAPSHOT_BUSY;
        if (!refresh()) return CKSNAPSHOT_REFUSED;
        if (lost_) return CKSNAPSHOT_LOST;
        auto& ck = *m_Context;
        if (ck.m_DeferDestroyObjects || ck.m_BehaviorManager->m_CurrentBehavior ||
            ck.m_InClearAll || ck.m_InLoad || ck.m_ObjectManager->m_InLoadSession ||
            ck.m_DependenciesContext.GetDependenciesMap().Size()) {
            error_ = "CK is executing or loading";
            return CKSNAPSHOT_BUSY;
        }
        auto& objects = *ck.m_ObjectManager;
        if (objects.m_NeedDeleteAllDynamicObjects ||
            std::ranges::any_of(objects.m_DeferredDeletions, [](auto& list) { return list.Size() != 0; })) {
            error_ = "pending deletions";
            return CKSNAPSHOT_BUSY;
        }
        active_ = true;
        struct Reset {
            Manager& manager;
            ~Reset() { manager.active_ = manager.writing_ = false; }
        } reset{*this};
        try {
            error_.clear();
            retire();
            if (!images_.empty() && world_->scripts.check(images_.begin()->second.scripts)) {
                images_.clear();
                world_.reset();
            }
            if (!world_) world_.emplace(ck);
            world_->needs = needs_;
            return operation();
        } catch (const std::exception& e) {
            return fail(e.what());
        } catch (...) {
            return fail("snapshot operation failed");
        }
    }

    CKContext* m_Context;
    std::weak_ptr<const std::uint64_t> lifetime_;
    mutable std::uint64_t generation_ = 0;
    std::vector<Section> owners_;
    mutable std::optional<World> world_;
    mutable std::map<CKSNAPSHOT, Image> images_;
    CKSNAPSHOT next_ = 0;
    mutable CKQWORD level_ = 0;
    Needs needs_;
    bool active_ = false, writing_ = false;
    mutable bool lost_ = false;
    std::string error_;
};

}  // namespace
}  // namespace reck2::snapshot

CKSnapshotManager* CKCreateSnapshotManager(CKContext* context, const char* needs) {
    if (!context) return nullptr;
    try {
        return new reck2::snapshot::Manager(*context, needs);
    } catch (...) {
        return nullptr;
    }
}

void CKDestroySnapshotManager(CKSnapshotManager* manager) {
    delete static_cast<reck2::snapshot::Manager*>(manager);
}
