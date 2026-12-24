// The functions of the engine that block sources in printed code reach (engine_table.hpp), a line each. Not here: what
// the site view answers, virtual functions, which an object brings with it, inline members, and the C library, which the
// engine and its modules share. A module that needs another one does not link, and the linker names it.
//
//   RECK2_METHOD(result, class, name, (parameters), (arguments))
//   RECK2_FUNCTION(result, slot, name, (parameters), (arguments))   also of a static member
//   RECK2_PRIVATE_METHOD(result, class, name, public_name, (parameters), (arguments))   one that a public function of the
//     class falls back to; the engine runs the public one, which gives the same
//   RECK2_CONSTRUCTOR(class, (parameters), (arguments)), RECK2_DESTRUCTOR(class)

// reCK2's script classes, for a value that has no place (Place, lean/print_cpp.hpp).
RECK2_METHOD(CKERROR, CKBehavior, GetInputParameterValue, (int i, void* to), (i, to))
RECK2_METHOD(CKObject*, CKBehavior, GetInputParameterObject, (int i), (i))
RECK2_METHOD(CKParameterIn*, CKBehavior, GetInputParameter, (int i), (i))
RECK2_METHOD(CKERROR, CKBehavior, GetOutputParameterValue, (int i, void* to), (i, to))
RECK2_METHOD(CKERROR, CKBehavior, SetOutputParameterValue, (int i, const void* from, int size), (i, from, size))
RECK2_METHOD(CKParameterOut*, CKBehavior, GetOutputParameter, (int i), (i))
RECK2_METHOD(void*, CKBehavior, GetOutputParameterWriteDataPtr, (int i), (i))
RECK2_METHOD(CKERROR, CKBehavior, GetLocalParameterValue, (int i, void* to), (i, to))
RECK2_METHOD(CKERROR, CKBehavior, SetLocalParameterValue, (int i, const void* from, int size), (i, from, size))
RECK2_METHOD(CKBeObject*, CKBehavior, GetOwner, (), ())
RECK2_METHOD(CKBeObject*, CKBehavior, GetTarget, (), ())
RECK2_METHOD(CKDWORD, CKBehavior, GetVersion, (), ())
RECK2_METHOD(void, CKBehavior, Activate, (CKBOOL on, CKBOOL reset), (on, reset))
RECK2_METHOD(CKERROR, CKParameterIn, GetValue, (void* to), (to))
RECK2_METHOD(void*, CKParameterIn, GetReadDataPtr, (), ())
RECK2_METHOD(CKParameter*, CKParameterIn, GetRealSource, (), ())
RECK2_METHOD(void, CKParameterOut, DataChanged, (), ())

// The world.
RECK2_METHOD(CKObject*, CKContext, GetObject, (CK_ID id), (id))
RECK2_METHOD(CKScene*, CKContext, GetCurrentScene, (), ())
RECK2_METHOD(CKERROR, CKContext, OutputToConsole, (CKSTRING text, CKBOOL beep), (text, beep))
RECK2_METHOD(CKBehavior*, CKBeObject, GetScript, (int i), (i))
RECK2_METHOD(int, CKBeObject, GetLastFrameMessageCount, (), ())
RECK2_METHOD(CKMessage*, CKBeObject, GetLastFrameMessage, (int i), (i))
RECK2_METHOD(CK_ARRAYTYPE, CKDataArray, GetColumnType, (int column), (column))
RECK2_METHOD(CKUINTPTR*, CKDataArray, GetElement, (size_t row, size_t column), (row, column))
RECK2_METHOD(int, CKGroup, GetObjectCount, (), ())
RECK2_METHOD(CKBeObject*, CKGroup, GetObject, (int i), (i))
RECK2_METHOD(void, CKScene, Activate, (CKSceneObject* o, CKBOOL reset), (o, reset))
RECK2_METHOD(void, CKScene, DeActivate, (CKSceneObject* o), (o))
RECK2_FUNCTION(CKBOOL, CKIsChildClassOf_object, CKIsChildClassOf, (CKObject* o, CK_CLASSID c), (o, c))
RECK2_FUNCTION(const VxVector&, VxVector_axis0, VxVector::axis0, (), ())

RECK2_DESTRUCTOR(XString)

#if defined(VX_X87_GAME)  // the engine's x87 arithmetic and what is written on it
RECK2_FUNCTION(void, vx_x87_matrix_from_rotation, vx_x87_matrix_from_rotation, (float* m, const float* axis, float angle), (m, axis, angle))
RECK2_FUNCTION(VxVector, X87FollowStep, X87FollowStep, (const X87Follow& in), (in))
RECK2_FUNCTION(VxVector, X87OrbitStep, X87OrbitStep, (const VxVector& position, const VxMatrix& rotation), (position, rotation))
RECK2_FUNCTION(VxVector, X87FlyAwayStep, X87FlyAwayStep, (const X87Flight& in), (in))
RECK2_FUNCTION(VxVector, X87ChaseStep, X87ChaseStep, (const X87Flight& in), (in))
RECK2_FUNCTION(bool, X87WithinSquare, X87WithinSquare, (const VxVector& a, const VxVector& b, float square), (a, b, square))
RECK2_FUNCTION(IVP_X87_Control, IVP_X87_Control_current, IVP_X87_Control::current, (), ())
RECK2_CONSTRUCTOR(IVP_X87_Arithmetic, (const IVP_X87_Control& control), (control))
RECK2_METHOD(IVP_U_Float80, IVP_X87_Arithmetic, load, (int32_t v), (v))
RECK2_PRIVATE_METHOD(IVP_U_Float80, IVP_X87_Arithmetic, load_general, load, (float v), (v))
RECK2_PRIVATE_METHOD(float, IVP_X87_Arithmetic, store_float_general, store_float, (const IVP_U_Float80& v), (v))
RECK2_PRIVATE_METHOD(IVP_U_Float80, IVP_X87_Arithmetic, add_general, add, (const IVP_U_Float80& a, const IVP_U_Float80& b), (a, b))
RECK2_PRIVATE_METHOD(IVP_U_Float80, IVP_X87_Arithmetic, subtract_general, subtract, (const IVP_U_Float80& a, const IVP_U_Float80& b), (a, b))
RECK2_PRIVATE_METHOD(IVP_U_Float80, IVP_X87_Arithmetic, multiply_general, multiply, (const IVP_U_Float80& a, const IVP_U_Float80& b), (a, b))
RECK2_PRIVATE_METHOD(IVP_U_Float80, IVP_X87_Arithmetic, divide_general, divide, (const IVP_U_Float80& a, const IVP_U_Float80& b), (a, b))
#endif
