#pragma once

// Printed code of scripts (docs/spec/native-code.md) in an engine made of reCK2's classes: which scripts have some, what
// it runs on and what it asks of the runner. When it may start is the driver's to say (lean/driver.hpp).
//
// It hears of every edit, end and new place of what a script's code was printed from beside the graph itself, the wires
// and values of its blocks (Sites): a value that only moved gets its new address at once, anything else takes the code
// from the script until the next prepare() asks for some again.
//
// Four things end a run in the middle: an edit or a write from outside, the limit on loops, a fault in a site. What the
// code had begun then ends in the driver's generic code (docs/spec/native-code.md section 6).

#include <memory>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "reck2/blocks/runner.hpp"
#include "reck2/blocks/sites.hpp"
#include "reck2/lean/native.hpp"
#include "reck2/lean/users.hpp"

namespace reck2::blocks {

class Printed;

// One script's.
class PrintedScript : public lean::NativeCode, protected lean::native::Host {
public:
    using Instance = GraphRunner::Instance;

    PrintedScript(Printed& all, Instance& script, Sites sites, const lean::native::Code& code);
    ~PrintedScript() override;

    bool run(std::int32_t limit) override;
    std::uint64_t interrupted() override;

    Instance& script() const { return script_; }
    const Sites& sites() const { return sites_; }
    // A value it names lies elsewhere now. False: it has another size too, and the code was printed for the old one.
    bool moved(program::ParamId value);

protected:
    // native::Host
    std::uint64_t kernel(std::uint32_t behavior, bool& again) override;
    bool call(std::uint32_t behavior) override;
    void visited(std::uint32_t behavior) override;

    GraphRunner& runner() const;
    bool faulted();
    lean::native::Header& header();

private:
    friend class Printed;

    bool left(std::uint32_t graph, std::uint32_t child, std::uint64_t opened, bool again) override;
    bool never_ends(std::uint32_t graph) override;
    std::uint64_t take_opened();  // Header::opened of the site that runs; 0 if it is none

    Printed& all_;
    const program::BehaviorId root_;
    // What a run reads, side by side.
    lean::native::Function run_;
    lean::native::Frame frame_;  // the same in every run but for the limit
    std::uint64_t marked_ = 0;   // Nodes::cleared when its records were marked last
    Instance& script_;
    Sites sites_;
    std::vector<std::int32_t> sizes_;  // of sites_.values
    std::vector<CKBehavior*> blocks_;  // by behavior number
    std::vector<std::uint32_t> listed_;  // its numbers in Printed::users_, each once
    bool unasked_ = false;             // an unasked-for write was said
    class Indexed;
    std::unique_ptr<Indexed> indexed_;
};

// Those of one context.
class Printed final : public program::Watcher, public own::Follower {
public:
    using Instance = GraphRunner::Instance;

    // `find`: see GraphRunner::use_printed.
    Printed(GraphRunner& runner, CKContext& context, own::Engine& engine, GraphRunner::FindPrinted find);
    ~Printed();
    Printed(const Printed&) = delete;
    Printed& operator=(const Printed&) = delete;

    // Gives a script that was just packed its code, if there is some.
    void give(Instance& instance);
    // Whether this script had code and lost it, by an edit or a notice.
    bool edited_since(program::BehaviorId script) const { return edited_.contains({script.index, script.generation}); }

    // program::Watcher, own::Follower
    void edited(program::BehaviorId) override {}  // the driver takes the whole instance out
    void changed(program::Ref entry) override { drop_users(entry); }
    void freed(program::Ref entry) override { drop_users(entry); }
    void moved(std::span<const program::Ref> entries) override;

private:
    friend class PrintedScript;

    void drop_users(program::Ref entry);
    void drop(PrintedScript& script);
    void list(std::uint32_t number, PrintedScript& script);
    void unlist(PrintedScript& script);
    bool used(program::Ref entry) const { return entry.index < used_.size() && used_[entry.index] != 0; }

    GraphRunner& runner_;
    CKContext& ck_;
    CKBehaviorManager& manager_;
    own::Engine& engine_;
    GraphRunner::FindPrinted find_;
    lean::Users<std::uint32_t, PrintedScript> users_;  // by the number of an entry its sites were read from
    std::vector<std::uint32_t> used_;  // how many users_ has of a number: nearly every notice, in a load, is of an entry nobody uses
    std::set<std::pair<std::uint32_t, std::uint32_t>> edited_;      // the scripts that had code and lost it, by root
};

}  // namespace reck2::blocks
