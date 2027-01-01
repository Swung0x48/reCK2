#include "reck2/blocks/sites.hpp"
#include "reck2/lean/regions.hpp"

#include <algorithm>
#include <cstring>
#include <optional>

#include "../classes/access.hpp"
#include "reck2/blocks/link.hpp"
#include "reck2/lean/block_table.hpp"

namespace reck2::blocks {

namespace {

using lean::Place;
using lean::SiteShape;

class Shapes {
public:
    Shapes(CKContext& context, const own::Nodes& nodes, Sites& to)
        : context_(context), types_(*context.GetParameterManager()), nodes_(nodes), to_(to), refs_(to.refs),
          first_(to.regions ? std::ssize(refs_) : 0) {}

    // Nothing: the block gets no site.
    std::optional<SiteShape> of(const lean::BlockRow& row, CKBehavior* block) {
        if (!has_its_sources(row, block))
            return std::nullopt;
        Link link;
        link_block(block, link);
        to_.entries.insert(to_.entries.end(), link.entries.begin(), link.entries.end());
        SiteShape shape;
        for (std::uint32_t i = 0; i < link.inputs; ++i) {
            CKParameterIn* const in = block->GetInputParameter(static_cast<int>(i));
            shape.in.push_back({in->GetRealSource() ? place(link.input[i]) : Place{Place::Where::NoSource}, own::guid(in->GetGUID()), 0,
                                types_.IsDerivedFrom(in->GetGUID(), CKPGUID_FLOAT) != 0, {}});
        }
        for (std::uint32_t i = 0; i < link.outputs; ++i) {
            const CKBlockLink::Operand& o = link.output[i];
            CKParameterOut* const out = block->GetOutputParameter(static_cast<int>(i));
            shape.out.push_back({place(o), own::guid(out->GetGUID()), static_cast<std::uint32_t>(out->GetParameterClassID()), false, {}});
            for (const CKBlockLink::Copy* c = link.copies + o.first; c != link.copies + o.first + o.count; ++c)
                shape.out.back().copies.push_back(place({c->to, c->bytes}));
        }
        const bool extra = row.guid == program::Guid{0x36106bd9, 0x51813906};
        if (extra && link.locals < 2)
            return std::nullopt;
        for (std::uint32_t i = 0; i < link.locals; ++i) {
            if (extra && i == 1) {
                CKParameterLocal* const local = block->GetLocalParameter(1);
                if (!local || local->GetGUID() != CKPGUID_VOIDBUF || local->IsMyselfParameter())
                    return std::nullopt;
                const auto index = static_cast<std::uint32_t>(refs_.size());
                refs_.push_back(nullptr);
                to_.buffers.push_back({{own::Access::id(local), index},
                                       {own::Access::value(*local).data(), local->GetDataSize(), block->GetID()}});
                shape.local.push_back({{Place::Where::Ref, index, sizeof(BufferLocal)}, {}, 0, false, {}});
            } else {
                shape.local.push_back({place(link.local[i]), {}, 0, false, {}});
            }
        }
        shape.target = place(link.target);
        shape.target_class = static_cast<std::uint32_t>(link.target_class);
        if (row.site.manager != program::Guid{}) {
            CKBaseManager* const manager = context_.GetManagerByGuid(own::guid(row.site.manager));
            if (!manager)
                return std::nullopt;
            shape.manager = ref(manager);
        }
        if (row.is(lean::block::RunsOp) && !operation(block->GetLocalParameter(0), shape))
            return std::nullopt;
        for (const program::Ref entry : link.values) {
            const program::ParamId parameter{entry.index, entry.generation};
            if (const auto at = std::find(refs_.begin() + first_, refs_.end(), nodes_.value(parameter)->data()); at != refs_.end())
                to_.values.push_back({parameter, static_cast<std::uint32_t>(at - refs_.begin())});
        }
        return shape;
    }

private:
    std::uint32_t ref(const void* address) {
        const std::ptrdiff_t at = std::find(refs_.begin() + first_, refs_.end(), address) - refs_.begin();
        if (at == std::ssize(refs_))
            refs_.push_back(address);
        return static_cast<std::uint32_t>(at);
    }
    Place place(const CKBlockLink::Operand& o) {
        return o.data ? Place{Place::Where::Ref, ref(o.data), o.size} : Place{};
    }
    // Which one the block Op runs: DoOp.cpp's load callback left it in local parameter 0, as its A_LocalOpStruct.
    bool operation(CKParameterLocal* local, SiteShape& shape) const {
        struct {
            CK_PARAMETEROPERATION function;
            CKBOOL swap;
        } bound = {};
        if (!local || local->GetDataSize() != static_cast<int>(sizeof bound))
            return false;
        std::memcpy(&bound, own::Access::value(*local).data(), sizeof bound);
        const auto rows = lean::operation_table();
        const auto row = std::ranges::find_if(rows, [&](const lean::OperationRow& o) {
            return bound.function && bound.function == types_.GetOperationFunction(own::guid(o.operation), own::guid(o.result),
                                                                                   own::guid(o.first), own::guid(o.second));
        });
        shape.operation = row == rows.end() ? nullptr : &*row;
        shape.swapped = bound.swap != 0;
        return shape.operation != nullptr;
    }

    CKContext& context_;
    CKParameterManager& types_;
    const own::Nodes& nodes_;
    Sites& to_;
    std::vector<const void*>& refs_;
    const std::ptrdiff_t first_;  // a region site has a contiguous slice, including its own aliases
};

}  // namespace

Sites sites_of(const lean::Instance<own::OwnHost>& script, const own::Engine& engine) {
    const lean::Source& source = script.compiled->source;
    Sites out{lean::InLayout(*script.compiled), {}, {}, {}, {}};
    out.regions = lean::needs_regions(*script.compiled);
    for (std::uint32_t b = 0; b < source.behaviors.size(); ++b) {
        const lean::Source::Function& function = source.behaviors[b].function;
        if (source.behaviors[b].graph || source.behaviors[b].shape.outputs > lean::KernelOutputs ||
            !lean::may_have_site(function))
            continue;
        const auto& row = *lean::block_row(function.prototype, function.version);
        // Direct site writes do not maintain a wide input index. A block with an at-rest site
        // also needs a second call path when it has input. Leave both to the linked kernel.
        if (out.regions && (!source.options.kernels || row.site.at_rest ||
                            source.behaviors[b].shape.inputs > own::SparseSet::Width ||
                            !lean::called_by_kernel(row, source.behaviors[b].outputs.size())))
            continue;
        const own::Node& node = *script.records.behaviors[b];
        CKBehavior* const block = own::object<CKBehavior>(engine, node.id);
        std::optional<SiteShape> shape =
            Shapes(*block->GetCKContext(), engine.scripts.nodes, out).of(row, block);
        if (!shape)
            continue;
        for (std::uint32_t i = 0; i < node.record->shape.inputs; ++i) {
            const auto at = reinterpret_cast<const std::byte*>(node.port(i)) - node.memory.get();
            shape->ports.push_back(static_cast<std::uint32_t>(at));
        }
        out.placement.sites.emplace(b, *std::move(shape));
    }
    // Install the references after the vector has finished growing.
    for (auto& buffer : out.buffers)
        out.refs[buffer.source.ref] = &buffer.local;
    return out;
}

}  // namespace reck2::blocks
