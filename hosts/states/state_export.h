// The world of the CK2 reference player as files, for hosts/tools/state_diff.py: one at the first frame the level is ready
// and one every interval of game time. They are written and compared, never read back into an engine.
#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class CKBehavior;
class CKContext;
class CKMessage;
class CKObject;
class CKParameter;
struct CKCallbacksContainer;
namespace bmmo::sim { class headless_engine; }

class CKStateExport {   // a friend of CK2's classes (hosts/ck2/0111)
public:
    // The folder exists.
    CKStateExport(bmmo::sim::headless_engine &engine, double interval_ms, std::filesystem::path folder);
    // After every tick from the level load on; frame -1 before the input's first.
    void after_tick(int64_t frame);
    // Writes the state if one is due. `host` is the player's own part, `random` the game's rand() state.
    bool before_frame(int64_t frame, double game_time_ms, const std::vector<uint8_t> &host, uint32_t random, std::string &error);

private:
    using Bytes = std::vector<uint8_t>;
    struct Writer {
        Bytes &to;
        template <class T> void put(const T &v) { raw(&v, sizeof(T)); }
        void raw(const void *p, size_t n) { to.insert(to.end(), static_cast<const uint8_t *>(p), static_cast<const uint8_t *>(p) + n); }
        void block(const void *p, size_t n) { put(static_cast<uint32_t>(n)), raw(p, n); }          // inside a part
        void part(const void *p, size_t n) { put(static_cast<uint64_t>(n)), raw(p, n); }
        void part(const std::string &s) { part(s.data(), s.size()); }
        template <class T> void part(const std::vector<T> &v) { part(v.data(), v.size() * sizeof(T)); }
    };
    // What the first state had. The lists of a later one and its picture hold what differs from it.
    struct Baseline {
        std::vector<uint64_t> objects, lifetimes;   // by id
        std::vector<std::vector<uint32_t>> class_lists;
        std::vector<uint32_t> dynamic;
        std::unordered_map<uint32_t, Bytes> picture;
        uint64_t hash() const;
    };

    bool deletions_pending() const;
    void note_names(int64_t frame);
    void take_baseline();
    bool write_first_picture();

    // The parts, in the order of the file (PARTS in state_diff.py).
    void time(Writer &), tt_time(Writer &), behaviors(Writer &), links(Writer &), parameters(Writer &), beobjects(Writer &);
    void messages(Writer &), behavior_manager(Writer &), scenes(Writer &), arrays(Writer &), entities(Writer &), render(Writer &);
    void entities_2d(Writer &), shadow(Writer &), particles(Writer &), input(Writer &), sound(Writer &), groups(Writer &);
    void attributes(Writer &), heap_parameters(Writer &), opaque(Writer &), derived_2d(Writer &), sky(Writer &);
    void callbacks(Writer &), render_contexts(Writer &), dependencies(Writer &), objects(Writer &), allocator(Writer &);
    template <int CLASS> void picture(Writer &);
    bool physics(Writer &, std::string &error);

    std::vector<uint64_t> object_table() const;
    void new_objects(Writer &);
    uint64_t initial_conditions();
    void message(Writer &, CKMessage *);
    void record(CKObject *, Bytes &out);

    // Addresses as values that mean the same in another process of this program.
    void name_addresses();
    uint64_t argument(const void *address);
    void container(Writer &, const CKCallbacksContainer *);

    bmmo::sim::headless_engine &engine_;
    CKContext *ctx_;
    const double interval_ms_;
    const std::filesystem::path folder_;
    double next_ms_;
    bool first_ = true;
    Baseline base_;
    std::ofstream names_;
    std::unordered_map<uint32_t, std::string> paths_;
    std::unordered_map<const void *, uint64_t> addresses_;
    std::unordered_map<const void *, uint64_t> unnamed_;
    std::unordered_map<uint64_t, uint64_t> chunks_;       // the initial conditions' chunks and their contents
    Bytes births_;                                        // the physics bodies made so far
    uint64_t birth_count_ = 0;
    std::map<std::string, uint64_t> lifetimes_;           // body, the birth of its present life
    std::set<std::string> surfaces_;
};
