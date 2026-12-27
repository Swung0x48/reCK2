// The functions of the engine that block sources in printed code reach (engine_table.hpp), a line each. Not here: what
// the site view answers, virtual functions, which an object brings with it, inline members, and the C library, which the
// engine and the libraries share. A script that needs another one does not link, and the linker names it.
//
//   RECK2_METHOD(result, class, name, (parameters), (arguments))
//   RECK2_FUNCTION(result, slot, name, (parameters), (arguments))   also of a static member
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
#if defined(VX_X87_GAME)  // inline without the x87
RECK2_FUNCTION(void, Vx3DRotateVector, Vx3DRotateVector, (VxVector* to, const VxMatrix& m, const VxVector* v), (to, m, v))
#endif
#if defined(_MSC_VER) && defined(_M_IX86)  // inline elsewhere
RECK2_FUNCTION(void, VxQuaternionSinCos, VxQuaternionSinCos, (double angle, double& sine, double& cosine), (angle, sine, cosine))
#endif

RECK2_DESTRUCTOR(XString)

#if defined(VX_HAS_PARAMETER_MATH)  // inline without the x87
RECK2_FUNCTION(float, VxParameterMath_Subtract, VxParameterMath::Subtract, (float a, float b), (a, b))
#endif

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
// The operations are written out in the headers; these are what they fall back to.
RECK2_FUNCTION(x87_float80_t, x87_state_load_f32_slow, x87_state_load_f32_slow, (x87_state_t* s, float v), (s, v))
RECK2_FUNCTION(float, x87_state_store_f32_slow, x87_state_store_f32_slow, (x87_state_t* s, x87_float80_t a), (s, a))
RECK2_FUNCTION(x87_float80_t, x87_state_add_slow, x87_state_add_slow, (x87_state_t* s, x87_float80_t a, x87_float80_t b, unsigned neg_b), (s, a, b, neg_b))
RECK2_FUNCTION(x87_float80_t, x87_state_mul_slow, x87_state_mul_slow, (x87_state_t* s, x87_float80_t a, x87_float80_t b), (s, a, b))
RECK2_FUNCTION(x87_float80_t, x87_state_div_slow, x87_state_div_slow, (x87_state_t* s, x87_float80_t a, x87_float80_t b), (s, a, b))
#endif
