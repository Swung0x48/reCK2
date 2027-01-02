#include "world.hpp"
#include "../classes/access.hpp"

namespace reck2::snapshot {

namespace {

// Calls f(cell) for the cells of the columns of a type.
template<class F>
void each_cell(CKDataArray& a, CK_ARRAYTYPE type, F f) {
    for (int c = 0; c < a.GetColumnCount(); ++c)
        for (int r = 0; a.GetColumnType(c) == type && r < a.GetRowCount(); ++r) f(*std::as_const(a).GetElement(r, c));
}

}  // namespace

void columns(World& world, Archive& io) {
    each<CKDataArray>(world.ck, CKCID_DATAARRAY, [&](CKDataArray& a) {
        int n = io.count(a.GetColumnCount());
        for (int i = 0; i < n; ++i) {
            auto& column = *a.m_FormatArray[i];
            io(column.m_Type, column.m_ParameterType);
            int length = io.count(column.m_Name ? static_cast<int>(std::strlen(column.m_Name)) : 0);
            io.bytes(column.m_Name, length);
        }
    });
}
World::Key columns_key(World& world) { return {own::Access::engine(&world.ck).columns_changed + 1}; }

void clear_cells(CKDataArray& a, const std::vector<CK_ID>& ids) {
    each_cell(a, CKARRAYTYPE_PARAMETER, [&](const CKUINTPTR& cell) {
        auto* param = reinterpret_cast<CKParameter*>(cell);
        if (param && std::ranges::find(ids, param->GetID()) != ids.end()) state::write(&cell, 0);
    });
}

// Which parameters the cells have. The cells themselves come back with the world's memory, but a parameter that was made
// again lies elsewhere.
void cell_parameters(World& world, Archive& io) {
    each<CKDataArray>(world.ck, CKCID_DATAARRAY, [&](CKDataArray& a) {
        each_cell(a, CKARRAYTYPE_PARAMETER, [&](const CKUINTPTR& cell) {
            auto* param = io.loading() ? nullptr : reinterpret_cast<CKParameter*>(cell);
            io.object(world.ck, param);
            if (io.loading() && cell != reinterpret_cast<CKUINTPTR>(param)) state::write(&cell, reinterpret_cast<CKUINTPTR>(param));
        });
    });
}
World::Key cell_parameters_key(World& world) { return {own::Access::engine(&world.ck).arrays_reshaped + 1}; }

void array_cells(World& world, const EachStored& f) {
    each<CKDataArray>(world.ck, CKCID_DATAARRAY, [&](CKDataArray& a) {
        const auto whose = label(a.GetID(), a.GetName());
        for (auto* value : {a.m_KeyColumn.Place(), a.m_Order.Place(), a.m_ColumnIndex.Place()})
            f("what is sorted in " + whose, value, sizeof(*value), {reinterpret_cast<const char*>(value), sizeof(*value)});
        for (int r = 0; r < a.GetRowCount(); ++r)
            for (int c = 0; c < a.GetColumnCount(); ++c) {
                const auto where = "the cell in row " + std::to_string(r) + ", column " + std::to_string(c) + " of " + whose;
                const CKUINTPTR& cell = *std::as_const(a).GetElement(r, c);
                const auto type = a.GetColumnType(c);
                const auto* text = type == CKARRAYTYPE_STRING ? reinterpret_cast<const char*>(cell) : nullptr;
                // Of a number or an object 32 bits are its own. Which text or parameter it is: the text, cell_parameters().
                const bool number = type != CKARRAYTYPE_STRING && type != CKARRAYTYPE_PARAMETER;
                f(where, &cell, sizeof(cell), number ? std::string_view(reinterpret_cast<const char*>(&cell), sizeof(CKDWORD)) : text ? "text" : "");
                if (text) f(where, text, std::strlen(text) + 1, text);
            }
    });
}

}  // namespace reck2::snapshot
