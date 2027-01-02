// The data array handle (docs/spec/graph-bytecode.md 8.6, "array";
// docs/impl/n2-world.md W5): the members of CKDataArray that Get Cell and Set
// Cell call, and SetElementStringValue's integer and string paths, on the
// world area's array record. Every CKDataArray of reCK2 is an ArrayHandle
// (handles.hpp), so these definitions of the header class's own members read
// the record by m_ID. The rules are CK2's CKDataArray.cpp (function names
// below). A cell is the full CKUINTPTR word, never converted.
//
// A cell of a parameter column holds a CKParameterOut in CK, an object with
// a CK_ID of its own, which reCK2 does not make: the gate refuses arrays with
// one, and a member that would touch such a cell is fatal.

#include <cstdint>
#include <cstring>
#include <type_traits>

#include "CKAll.h"
#include "handles.hpp"

namespace {

static_assert(std::is_same_v<CKUINTPTR, std::uintptr_t>, "a cell is a state::ArrayRow word");
static_assert(reck2::state::StringColumn == CKARRAYTYPE_STRING);

reck2::state::ArrayRow& array_row(CKContext* context, CK_ID id) {
    if (reck2::state::ArrayRow* row = reck2::ck::world_of(context).array(id))
        return *row;
    reck2::ck::no_record(id, "array");
}

bool in_range(const reck2::state::ArrayRow& a, int row, int column) {
    return row >= 0 && static_cast<std::size_t>(row) < a.cells.size() && column >= 0 &&
           static_cast<std::size_t>(column) < a.column_types.size();
}

}  // namespace

CK_CLASSID CKDataArray::m_ClassID = CKCID_DATAARRAY;

// CKDataArray.cpp's constructor; the columns and rows are in the world area,
// so m_FormatArray and m_DataMatrix stay empty (and the destructor frees
// nothing of theirs).
CKDataArray::CKDataArray(CKContext* Context, CKSTRING Name)
    : CKBeObject(Context, Name), m_KeyColumn(-1), m_Order(FALSE), m_ColumnIndex(0) {}

CKDataArray::~CKDataArray() = default;

CK_CLASSID CKDataArray::GetClassID() {
    return m_ClassID;
}

// CKDataArray.cpp GetColumnType: 0 out of range.
CK_ARRAYTYPE CKDataArray::GetColumnType(int c) {
    const reck2::state::ArrayRow& a = array_row(m_Context, m_ID);
    if (c < 0 || static_cast<std::size_t>(c) >= a.column_types.size())
        return static_cast<CK_ARRAYTYPE>(0);
    return static_cast<CK_ARRAYTYPE>(a.column_types[static_cast<std::size_t>(c)]);
}

// CKDataArray.cpp GetElement: NULL out of range, else the cell's word in the
// row (a negative int from a block is a huge size_t, so NULL too).
CKUINTPTR* CKDataArray::GetElement(size_t i, size_t c) {
    reck2::state::ArrayRow& a = array_row(m_Context, m_ID);
    if (i >= a.cells.size() || c >= a.column_types.size())
        return nullptr;
    if (a.column_types[c] == CKARRAYTYPE_PARAMETER)
        reck2::ck::fatal("CKDataArray::GetElement on a parameter column");
    return &a.cells[i][c];
}

// CKDataArray.cpp GetRow: NULL out of range. A record's row is no CKDataRow, so
// this is a copy of it, good until the next call and only to read: what is
// written to it is lost. Get Cell, the one block here that calls it, reads.
CKDataRow* CKDataArray::GetRow(int n) {
    const reck2::state::ArrayRow& a = array_row(m_Context, m_ID);
    if (n < 0 || static_cast<std::size_t>(n) >= a.cells.size())
        return nullptr;
    for (const std::uint32_t type : a.column_types)
        if (type == CKARRAYTYPE_PARAMETER)
            reck2::ck::fatal("CKDataArray::GetRow with a parameter column");
    const auto& cells = a.cells[static_cast<std::size_t>(n)];
    CKDataRow& row = static_cast<reck2::ck::ArrayHandle*>(this)->read_row;
    row.Resize(static_cast<int>(cells.size()));
    for (std::size_t c = 0; c < cells.size(); ++c)
        row[static_cast<unsigned>(c)] = cells[c];
    return &row;
}

// CKDataArray.cpp SetElementValueFromParameter: FALSE without a parameter or
// out of range; a write to the sorted column clears m_Order; an int, float
// or object cell takes the first 4 bytes of the value zero-extended, and
// stays as it was without a value. A string cell takes GetStringValue, which
// reCK2 does not build (the string functions only read, types.cpp): fatal.
// CK reads 4 bytes from a shorter value; reCK2 stops there.
CKBOOL CKDataArray::SetElementValueFromParameter(int i, int c, CKParameter* pout) {
    reck2::state::ArrayRow& a = array_row(m_Context, m_ID);
    if (!pout || !in_range(a, i, c))
        return FALSE;
    if (a.order && c == a.column_index)
        a.order = false;
    switch (a.column_types[static_cast<std::size_t>(c)]) {
    case CKARRAYTYPE_STRING:
        reck2::ck::fatal("CKDataArray::SetElementValueFromParameter on a string column");
    case CKARRAYTYPE_PARAMETER:
        reck2::ck::fatal("CKDataArray::SetElementValueFromParameter on a parameter column");
    default:
        if (const void* data = pout->GetReadDataPtr()) {
            if (pout->GetDataSize() < static_cast<int>(sizeof(CKDWORD)))
                reck2::ck::fatal("CKDataArray::SetElementValueFromParameter with a value shorter than 4 bytes");
            CKDWORD d = 0;
            std::memcpy(&d, data, sizeof d);
            a.cells[static_cast<std::size_t>(i)][static_cast<std::size_t>(c)] = d;
        }
        return TRUE;
    }
}

// CKDataArray.cpp SetElementStringValue: FALSE without a text or out of
// range; it leaves m_Order as it is. An int cell takes atoi's value
// sign-extended to the word (static_cast<CKUINTPTR>(int)), a string cell its
// own copy of the text ("" stays a non-null ""). On the key column CK first
// searches the rows (FindRow), a float cell takes atof, an object cell a
// lookup by name, a parameter cell its own SetStringValue: no listed block
// calls this member, so those are fatal.
CKBOOL CKDataArray::SetElementStringValue(int i, int c, CKSTRING svalue) {
    reck2::state::ArrayRow& a = array_row(m_Context, m_ID);
    if (!svalue || !in_range(a, i, c))
        return FALSE;
    const auto row = static_cast<std::size_t>(i);
    const auto column = static_cast<std::size_t>(c);
    const std::uint32_t type = a.column_types[column];
    if (c == a.key_column && (type == CKARRAYTYPE_INT || type == CKARRAYTYPE_FLOAT || type == CKARRAYTYPE_STRING))
        reck2::ck::fatal("CKDataArray::SetElementStringValue on the key column");
    switch (type) {
    case CKARRAYTYPE_INT:
        a.cells[row][column] = static_cast<CKUINTPTR>(reck2::ck::read_int(svalue));
        return TRUE;
    case CKARRAYTYPE_STRING:
        a.set_text(row, column, svalue);
        return TRUE;
    case CKARRAYTYPE_FLOAT:
    case CKARRAYTYPE_OBJECT:
    case CKARRAYTYPE_PARAMETER:
        reck2::ck::fatal("CKDataArray::SetElementStringValue on a float, object or parameter column");
    default:
        return FALSE;
    }
}
