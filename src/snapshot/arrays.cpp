#include "world.hpp"
#include "../classes/access.hpp"

namespace reck2::snapshot {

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

namespace {

void string_cell(Archive& io, CKUINTPTR& cell) {
    char* text = reinterpret_cast<char*>(cell);
    const int size = text ? static_cast<int>(std::strlen(text)) + 1 : 0;
    const int n = io.count(size);
    if (io.loading()) {
        if (n && n == size) {
            io.bytes(text, n);
            return;
        }
        delete[] text;
        cell = 0;
        text = n ? new char[n] : nullptr;
        cell = reinterpret_cast<CKUINTPTR>(text);
    }
    io.bytes(text, n);
}

}  // namespace

void clear_cells(CKDataArray& a, const std::vector<CK_ID>& ids) {
    for (int i = 0; i < a.GetColumnCount(); ++i) {
        if (a.GetColumnType(i) != CKARRAYTYPE_PARAMETER) continue;
        for (int r = 0; r < a.GetRowCount(); ++r) {
            auto& cell = (*a.m_DataMatrix[r])[i];
            auto* param = reinterpret_cast<CKParameter*>(cell);
            if (param && std::ranges::find(ids, param->GetID()) != ids.end()) cell = 0;
        }
    }
}

void arrays(World& world, Archive& io) {
    each<CKDataArray>(world.ck, CKCID_DATAARRAY, [&](CKDataArray& a) {
        int rows = io.count(a.GetRowCount());
        int cols = a.GetColumnCount();
        if (io.loading()) {
            // CK's AddRow and RemoveRow create and destroy parameter objects.
            // The object pass owns those lifetimes. Resize only the row storage.
            world.ck.GetBehaviorManager()->ArrayReshaped(&a);
            while (a.GetRowCount() > rows) {
                auto* row = a.m_DataMatrix.PopBack();
                for (int i = 0; i < cols; ++i)
                    if (a.GetColumnType(i) == CKARRAYTYPE_STRING) delete[] reinterpret_cast<char*>((*row)[i]);
                delete row;
            }
            while (a.GetRowCount() < rows) {
                auto* row = new CKDataRow;
                row->Resize(cols);
                std::fill(row->Begin(), row->End(), 0);
                a.m_DataMatrix.PushBack(row);
            }
        }
        io(a.m_KeyColumn, a.m_Order, a.m_ColumnIndex);
        for (int r = 0; r < rows; ++r) {
            auto& row = *a.m_DataMatrix[r];
            for (int i = 0; i < cols; ++i) {
                CKUINTPTR& cell = row[i];
                switch (a.m_FormatArray[i]->m_Type) {
                case CKARRAYTYPE_STRING: string_cell(io, cell); break;
                case CKARRAYTYPE_PARAMETER: {
                    auto* param = reinterpret_cast<CKParameter*>(cell);
                    io.object(world.ck, param);
                    if (io.loading()) cell = reinterpret_cast<CKUINTPTR>(param);
                    break;
                }
                default: {
                    // Integer, float and object cells have 32 meaningful bits.
                    CKDWORD bits = static_cast<CKDWORD>(cell);
                    io(bits);
                    if (io.loading()) cell = bits;
                    break;
                }
                }
            }
        }
    });
}

}  // namespace reck2::snapshot
