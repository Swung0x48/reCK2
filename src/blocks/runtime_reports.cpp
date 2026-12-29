#include "runtime_reports.h"

#include "reck2/blocks/shelf.hpp"

namespace reck2::blocks {
namespace {

void missing(const Shelf::Missing& m, CKBehaviorSink sink, void* user) {
    CKBehaviorRow row{};
    row.name = m.script.c_str();
    row.reason = m.why.c_str();
    row.key = m.key.data();
    row.keyWords = static_cast<CKDWORD>(m.key.size());
    if (m.printable) row.flags |= CKBR_PRINTABLE;
    if (m.waits) row.flags |= CKBR_WAITING;
    if (m.stitched) row.flags |= CKBR_STITCHED;
    row.metric = "script";
    sink(row, user);
    if (m.stitched) {
        row.metric = "operations";
        row.value = m.stitched->operations;
        row.microseconds = m.stitched->microseconds;
        sink(row, user);
        row.microseconds = 0;
        row.metric = "bytes";
        row.value = m.stitched->bytes;
        sink(row, user);
        row.metric = "by_call";
        row.value = m.stitched->by_call.size();
        sink(row, user);
    } else if (!m.not_stitched.empty()) {
        row.metric = "not_stitched";
        row.reason = m.not_stitched.c_str();
        sink(row, user);
    }
}

void totals(GraphRunner& runner, CKBehaviorSink sink, void* user) {
    const auto emit = [&](const char* metric, CKQWORD value) {
        CKBehaviorRow row{};
        row.metric = metric;
        row.value = value;
        sink(row, user);
    };
    const auto& d = runner.driver();
    const auto& g = d.generic();
    emit("graphs", d.executes());
    emit("whole", d.executes() - d.natives() - g.executes());
    emit("looks", g.looks);
    emit("touched", d.counts().touched);
    emit("not_ready", g.not_ready);
    emit("refused", g.refused);
    emit("called", g.called);
    emit("written_out", g.written_out);
    emit("outside", d.counts().executes);
    emit("slept", runner.slept());
    emit("instances", d.counts().batch + d.counts().on_the_spot + d.counts().stops);
    emit("structures", runner.structures());
    emit("interpreted", d.interpreted().instances);
#ifdef RECK2_BEHAVIOR_DEBUG
    emit("native_starts", d.natives());
    emit("graph_check_points", d.counts().checks);
    emit("disagreements", d.counts().disagreements);
#endif
    if (const auto* kernels = runner.kernels()) {
#ifdef RECK2_BEHAVIOR_DEBUG
        emit("bound", kernels->counts().bound);
        emit("ordinary_kernel", runner.ordinary_kernels());
        emit("link_checks", runner.link_checks());
        emit("link_differences", runner.link_differences());
#endif
        emit("filled", kernels->counts().filled);
        emit("taken", kernels->counts().taken);
        emit("kernels", d.calls().kernels);
        emit("ordinary", d.calls().ordinary);
        emit("without", d.calls().without);
    }
}

void counts(const std::string& name, const lean::Ran& ran, CKDWORD flags, CKBehaviorSink sink, void* user) {
    const auto emit = [&](const char* metric, CKQWORD value) {
        CKBehaviorRow row{};
        row.name = name.c_str();
        row.flags = flags;
        row.metric = metric;
        row.value = value;
        sink(row, user);
    };
    using lean::Way;
    emit("native", ran.by[static_cast<size_t>(Way::Native)]);
    emit("nested", ran.by[static_cast<size_t>(Way::Nested)]);
    emit("shared", ran.by[static_cast<size_t>(Way::Shared)]);
    emit("not_packed", ran.by[static_cast<size_t>(Way::NotPacked)]);
    emit("not_at_rest", ran.by[static_cast<size_t>(Way::NotAtRest)]);
    emit("taken_out", ran.by[static_cast<size_t>(Way::TakenOut)]);
    emit("no_code", ran.by[static_cast<size_t>(Way::NoCode)]);
    emit("looks", ran.looks);
    emit("left", ran.left);
    emit("slept", ran.slept);
}

}  // namespace

bool report_runtime(GraphRunner& runner, const Shelf& shelf, CKBehaviorReport report, CKBehaviorSink sink, void* user) {
    switch (report) {
    case CKBR_LIBRARY:
        for (const auto& library : shelf.libraries()) {
            CKBehaviorRow row{};
            row.name = library.file.c_str();
            row.reason = library.refused.c_str();
            row.metric = "scripts";
            row.value = library.scripts;
            sink(row, user);
        }
        break;
    case CKBR_MISSING:
        for (const auto& m : shelf.missing()) missing(m, sink, user);
        break;
    case CKBR_PRINT_ERROR:
        for (const auto& m : shelf.not_printed()) missing(m, sink, user);
        break;
    case CKBR_TOTAL:
        totals(runner, sink, user);
        break;
    case CKBR_SCRIPT:
        for (const auto& [name, runs] : runner.ran()) {
            counts(name, runs.first, 0, sink, user);
            counts(name, runs.edited, CKBR_AFTER_EDIT, sink, user);
        }
        break;
    case CKBR_STALE:
        if (const auto* kernels = runner.kernels()) {
            for (CKBehavior* block : kernels->stale()) {
                CKBehaviorRow row{};
                row.name = block->GetName() ? block->GetName() : "";
                row.object = block->GetID();
                row.metric = "stale";
                sink(row, user);
            }
        }
        break;
    default: return false;
    }
    return true;
}

}  // namespace reck2::blocks
