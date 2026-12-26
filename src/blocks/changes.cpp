#include "reck2/blocks/changes.hpp"

#include <algorithm>
#include <format>
#include <utility>

namespace reck2::blocks {

namespace {

bool is_edit(const Change& change) { return std::holds_alternative<Edit>(change.what); }

// Whether a library made now is made with it.
bool counts(const Change& change) {
    return change.outcome.is == Outcome::Is::Due || change.outcome.is == Outcome::Is::Applied;
}

std::string list(const std::vector<Change>& rows, bool edits) {
    std::string text;
    for (const Change& change : rows)
        if (is_edit(change) == edits && counts(change))
            text += std::format("{}{}{}", text.empty() ? "" : ", ", change.name,
                                change.parameters.empty() ? "" : '(' + change.parameters + ')');
    return text.empty() ? "none" : text;
}

Outcome at_first(const Change& change) {
    return {change.chosen ? Outcome::Is::Due : Outcome::Is::NotApplicable};
}

}  // namespace

void Changes::add(Change change) {
    change.outcome = at_first(change);
    const auto behind = is_edit(change) ? std::ranges::find_if_not(rows_, is_edit) : rows_.end();
    rows_.insert(behind, std::move(change));
}

void Changes::choose(const std::string& edit, bool chosen) {
    for (Change& change : rows_)
        if (is_edit(change) && change.name == edit) {
            change.chosen = chosen;
            change.outcome = at_first(change);
        }
}

std::string Changes::run(Edit::When when, CKContext& context, const std::string& composition) {
    std::string refused;
    for (Change& change : rows_) {
        const Edit* const edit = std::get_if<Edit>(&change.what);
        if (!edit || edit->when != when || !counts(change))
            continue;
        Outcome outcome = edit->apply(context, composition);
        if (outcome.is == Outcome::Is::Refused)
            refused += change.name + ": " + outcome.why + '\n';
        if (when != Edit::When::File || outcome.is != Outcome::Is::NotApplicable)
            change.outcome = std::move(outcome);
    }
    return refused;
}

std::string Changes::composition_loaded(CKContext& context, const std::string& file) {
    composition_ = true;
    const std::string refused = run(Edit::When::Composition, context, file);
    return refused + file_loaded(context);
}

std::string Changes::file_loaded(CKContext& context) {
    if (!composition_)
        return {};
    std::string refused = run(Edit::When::File, context, {});
    if (file_loaded_)
        file_loaded_();
    return refused;
}

std::string Changes::before_level(CKContext& context) {
    return run(Edit::When::Level, context, {});
}

void Changes::restored(CKContext& context) {
    for (Change& change : rows_)
        if (const Edit* const edit = std::get_if<Edit>(&change.what); edit && edit->when == Edit::When::Composition && counts(change))
            change.outcome.is = Outcome::Is::Applied;
    composition_ = true;
    file_loaded(context);
}

std::string Changes::edits() const { return list(rows_, true); }
std::string Changes::passes() const { return list(rows_, false); }

}  // namespace reck2::blocks
