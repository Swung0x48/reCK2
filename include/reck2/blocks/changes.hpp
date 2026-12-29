#pragma once

// What a host changes of the game's scripts once, and as its configuration and the files alone say
// (docs/spec/native-code.md section 9). One table for each context. The host's engine and a tool that only loads the files
// (tools/aot) fill it by the same code and run the same rows, so both have the same scripts, and a library says which rows
// it was made with.
//
//   Changes changes;                         // filled by the host, before the first file
//   runner.use_passes(changes);              // before the first script is read
//   changes.composition_loaded(context, f);  // then
//   changes.file_loaded(context);            // after every other file
//   changes.before_level(context);           // once, before a level is asked for
//
// Two levels, and all rows of the first come before those of the second, whenever they were added:
//   Edit               on the graph, with the CK API: from then on everybody finds the script so
//   StandIn, LeaveOut  passes on the way from the graph to lean code. The graph stays as the file has it; generic code,
//                      bodies and printed code are all made behind them
// Within a level the order is that of add().

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "CKAll.h"

namespace reck2::blocks {

struct Outcome {
    enum class Is : std::uint8_t {
        Due,            // its time has not come, or no file so far had anything for it
        Applied,
        NotApplicable,  // the configuration does not ask for it, or there is nothing it is for
        Refused,        // it should have been, and `why` says why it is not
    };
    Is is = Is::Due;
    std::string why{};
};

struct Edit {
    enum class When : std::uint8_t {
        Composition,  // once, after the first file and before anything of it runs
        File,         // after every file; NotApplicable: this one has nothing for it
        Level,
    };
    When when = When::Composition;
    // `composition`: the file's name, with When::Composition.
    std::function<Outcome(CKContext& context, const std::string& composition)> apply;
};

// The blocks of one kind run by another function: by an ordinary call, unless the block table knows it
// (lean::BlockRow::stand_in) and it has a kernel and a site as the block's own has. Which blocks is known when a script is
// read and stays so; what is known only in play the function itself asks.
struct StandIn {
    CKGUID kind;
    CKBEHAVIORFCT function = nullptr;
    const char* graphs[2] = {};             // only inside graphs of these names, a root script or one in it; none: everywhere
};

// Root scripts that are not executed and have no code. They stay active in CK's lists, so the order of the others is the
// same. `script`: the name; with a * at the end, how the names of several begin.
struct LeaveOut {
    const char* script;

    bool is(std::string_view name) const {
        const std::string_view wanted = script;
        return wanted.ends_with('*') ? name.starts_with(wanted.substr(0, wanted.size() - 1)) : name == wanted;
    }
};

struct Change {
    std::string name;
    std::string parameters;  // whatever else its result depends on
    std::variant<Edit, StandIn, LeaveOut> what;
    bool chosen = true;      // the condition: whether the configuration asks for it
    Outcome outcome{};
};

class Changes {
public:
    void add(Change change);
    // The condition of an edit that is known later than its row; before its time. Passes are a host's whole set or none
    // (GraphRunner::use_passes), so no name of theirs is known here.
    void choose(const std::string& edit, bool chosen);

    // Each gives a line "name: why" for every row that was refused now, and so is not run again; empty: none was.
    std::string composition_loaded(CKContext& context, const std::string& file);
    std::string file_loaded(CKContext& context);  // nothing before the composition was
    std::string before_level(CKContext& context);

    const std::vector<Change>& rows() const { return rows_; }
    // The rows of a level that are applied or due, name(parameters) if it has some, in their order: a library's head has them.
    // "none": there is none. A refused row is not among them, so whoever takes libraries asks after the composition.
    // When the host edits the graph itself it supplies just the resulting list.
    void host_edits(const std::string& edits) { host_edits_ = edits; }
    std::string edits() const;
    std::string passes() const;

private:
    friend class GraphRunner;

    std::string run(Edit::When when, CKContext& context, const std::string& composition);

    std::string host_edits_;
    std::vector<Change> rows_;
    std::function<void()> file_loaded_;  // the runner's
    bool composition_ = false;
};

}  // namespace reck2::blocks
