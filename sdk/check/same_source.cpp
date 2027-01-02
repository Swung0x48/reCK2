// What a host may write for CK2 has to compile for reCK2 as it is, and mean the same: same_source.py compiles this file
// against CK2's headers as they are, and against those of reCK2. Nothing here may name what only one of them has.
// What it does is checked where it runs: tools/ck-runtime/snapshots.cpp.

#include "CKAll.h"

// A row is an XSArray of cells.
CKUINTPTR rows(CKDataArray *array, CKUINTPTR value) {
    (*array->GetRow(0))[1] = value;
    CKDataRow *row = array->GetRow(1);
    if (!row || row->Size() == 0)
        return 0;
    for (CKUINTPTR *cell = row->Begin(); cell != row->End(); ++cell)
        *cell += value;
    for (CKUINTPTR &cell : *row)
        cell = value;
    for (int i = 0; i < row->Size(); ++i)
        (*row)[i] = i;
    CKDataRow &first = *array->FindRow(0, CKEQUAL, value);
    first[0] |= 1;
    *first.At(1) = value;
    *first.Find(value) = 0;
    first.Fill(value);
    first.Swap(0, 1);
    first.Swap(*row);
    first.Sort();
    first.BubbleSort();
    memset(&first[0], 0, first.Size() * sizeof(CKUINTPTR));

    const CKDataRow before = *row;
    *row = first;
    first = before;
    CKDataRow other;
    other = first;
    XSArray<CKUINTPTR> cells = *row;
    cells = first;
    *row = cells;

    const CKDataRow *read = array->GetRow(2);
    const CKUINTPTR *begin = read->Begin();
    CKUINTPTR sum = (*read)[0] + *begin + *read->At(1);
    for (const CKUINTPTR *cell = read->Begin(); cell != read->End(); ++cell)
        sum += *cell;
    for (CKUINTPTR cell : *read)
        sum += cell;
    return sum + read->IsHere(value) + read->GetPosition(value) + read->GetMemoryOccupation() + (int) (*read)[0];
}

CKDataRow copied(CKDataArray *array) { return *array->InsertRow(); }
int by_first(CKDataRow *a, CKDataRow *b) { return (int) (*a)[0] - (int) (*b)[0]; }
CKBOOL has_first(CKDataRow *row) { return (*row)[0] != 0; }
int by_address(const void *a, const void *b) { return by_first(*(CKDataRow **) a, *(CKDataRow **) b); }

// The rows are an XArray of pointers to them.
int matrix(CKDataArray *array, CKDataArray *other) {
    CKDataMatrix &rows = array->m_DataMatrix;
    int sum = rows.Size() + rows.IsEmpty() + rows.Allocated() + rows.GetMemoryOccupation(TRUE);
    (*rows[0])[0] = 1;
    (*array->m_DataMatrix[1])[0] = (*array->m_DataMatrix[2])[0];
    for (CKDataMatrix::Iterator it = rows.Begin(); it != rows.End(); ++it)
        (**it)[0] = 2;
    for (CKDataRow *row : rows)
        sum += (int) (*row)[0];
    CKDataRow **slots = rows.Begin();
    CKDataRow *row = slots[0];
    slots[0] = slots[1];
    slots[1] = row;
    rows[0] = rows[1];
    rows[1] = row;

    rows.RemoveAt(0);
    rows.PushBack(row);
    rows.PopFront();
    rows.PushFront(row);
    rows.Remove(row);
    rows.Insert(1, row);
    rows.Erase(row);
    rows.Insert(rows.Begin(), row);
    rows.Remove(rows.Begin());
    rows.Insert(0, row);
    rows.RemoveAt(0u, row);
    rows.PushBack(row);
    rows.FastRemove(row);
    rows.PushBack(row);
    rows.FastRemoveAt(rows.Size() - 1);
    rows.PushBack(row);
    row = rows.PopBack();
    rows.EraseAt(rows.GetPosition(row));
    rows.Reserve(20);
    rows.PushBack(row);
    rows.Move(rows.Begin(), rows.End() - 1);
    rows.Swap(0, 1);
    rows.Sort(by_address);
    rows.BubbleSort(by_address);
    rows.Resize(rows.Size());
    rows.Compact();
    sum += rows.IsHere(row) + (rows.Find(row) != rows.End()) + (rows.Front() == rows.Back()) + (*rows.At(0) == *rows.RBegin());

    XArray<CKDataRow *> list = rows;
    list = rows;
    rows = list;
    rows -= list;
    rows += list;
    rows.Swap(other->m_DataMatrix);
    other->m_DataMatrix.Swap(rows);
    other->m_DataMatrix.Clear();

    const CKDataMatrix &read = rows;
    for (const CKDataRow *each : read)
        sum += each->Size();
    return sum + (int) (*read[0])[0];
}

// What the array says of its order and its key column are numbers.
int twice(int value) { return 2 * value; }
int fields(CKDataArray *array, CKDataArray *other, const CKDataArray *read) {
    array->m_KeyColumn = -1;
    array->m_Order = TRUE;
    array->m_ColumnIndex = array->m_KeyColumn;
    array->m_KeyColumn = other->m_KeyColumn;
    array->m_KeyColumn += 2;
    array->m_KeyColumn -= 1;
    array->m_Order |= 1;
    array->m_Order &= 1;
    ++array->m_ColumnIndex;
    array->m_ColumnIndex--;
    int key = array->m_KeyColumn;
    key += array->m_ColumnIndex + read->m_KeyColumn;
    int *place = &array->m_KeyColumn;
    *place = 3;
    switch (array->m_ColumnIndex) {
    case 0: return twice(array->m_KeyColumn);
    default: break;
    }
    if (array->m_Order && array->m_ColumnIndex != key && array->m_KeyColumn == other->m_KeyColumn && array->m_KeyColumn >= 0)
        return !array->m_Order;
    return array->m_Order ? array->m_KeyColumn : -array->m_ColumnIndex;
}

// A scene's description of a member: a value of its own, and the flags are one number with two names.
int describe(CKScene *scene, CKSceneObject *object, CKStateChunk *chunk) {
    CKSceneObjectDesc none, whole(object), started(object, chunk, CK_SCENEOBJECT_START_ACTIVATE), copy(started);
    CKSceneObjectDesc nobody(NULL, NULL, 0);
    none.Init();
    none.Init(object);
    none.m_Global = 0;
    none.m_Flags |= CK_SCENEOBJECT_ACTIVE;
    none.m_Flags &= ~CK_SCENEOBJECT_ACTIVE;
    whole.m_Global = none.m_Flags;
    whole.m_Flags = started.m_Global;
    copy = whole;
    if (copy == started || copy != whole || nobody.ReadState(chunk) != CK_OK)
        return 0;
    copy.Clear();

    CKSceneObjectDesc *there = scene->GetSceneObjectDesc(object);
    const CKSceneObjectDesc before = *there;
    there->m_Global ^= CK_SCENEOBJECT_ACTIVE;
    there->m_Flags = before.m_Flags;
    *there = before;
    CKDWORD *word = &there->m_Flags;
    *word = before.m_Global;
    CKDWORD flags = there->m_Global;
    flags |= there->m_Flags | there->ActiveAtStart() | there->IsActive();
    for (CKSceneObjectIterator it = scene->GetObjectIterator(); !it.End(); it++)
        flags += it.GetObjectDesc()->m_Flags;
    CKSODHash members;
    members.Insert(object->GetID(), before);
    const CKSceneObjectDesc *found = members.FindPtr(object->GetID());
    XHashTable<CKSceneObjectDesc, CK_ID> own;
    own.Insert(object->GetID(), *there);
    return (int) flags + (found != NULL) + (there->m_Object == object->GetID()) + (there->m_InitialValue == chunk);
}

// An object's flags are a number, whatever it is.
CKBOOL flag_word(CKObject *object, CKParameterOut *parameter, CKBehaviorIO *port) {
    object->m_ObjectFlags |= CK_OBJECT_NOTTOBESAVED;
    object->m_ObjectFlags &= ~CK_OBJECT_NOTTOBESAVED;
    object->m_ObjectFlags = object->m_ObjectFlags ^ CK_OBJECT_VISIBLE;
    object->m_ObjectFlags = parameter->m_ObjectFlags;
    parameter->m_ObjectFlags |= CK_PARAMETEROUT_SETTINGS;
    const CKDWORD flags = object->m_ObjectFlags;
    CKDWORD *word = &object->m_ObjectFlags;
    *word = flags;
    if (object->m_ObjectFlags & CK_OBJECT_PRIVATE)
        return FALSE;
    return (port->m_ObjectFlags & CK_BEHAVIORIO_IN) != 0 && !(object->m_ObjectFlags == flags);
}

// What classes made from CK2's may use.
class Entity : public CKBeObject {
public:
    Entity(CKContext *context) : CKBeObject(context, (CKSTRING) "entity") {
        m_ObjectFlags = CK_OBJECT_VISIBLE;
        m_Priority = 10;
        m_Waiting = 0;
        m_LastExecutionTime = 0.0f;
    }
    float spend(float time, const Entity &other) {
        m_LastExecutionTime += time;
        ++m_Waiting;
        m_Waiting--;
        if (m_Waiting > 0 || m_Priority != other.m_Priority)
            m_Priority = other.m_Priority;
        int *priority = &m_Priority;
        *priority += 1;
        return m_LastExecutionTime * 2.0f;
    }
};
CKObject *entity(CKContext *context) { return new Entity(context); }
