// The functions of the engine that block sources in printed code reach (engine_table.hpp), a line each. Not here: what
// the site view answers, virtual functions, which an object brings with it, inline members, and the C library, which the
// engine and the libraries share. A script that needs another one does not link, and the linker names it.
//
//   RECK2_METHOD(result, class, name, (parameters), (arguments))
//   RECK2_FUNCTION(result, slot, name, (parameters), (arguments))   also of a static member
//   RECK2_CONSTRUCTOR(class, (parameters), (arguments)), RECK2_DESTRUCTOR(class)
//
// GetElement says its own type: an engine's is const (sdk/patches/0132), plain CK2's is not.

// reCK2's script classes, for a value that has no place (Place, lean/print_cpp.hpp).
RECK2_METHOD(CKERROR, CKBehavior, GetInputParameterValue, (int i, void* to), (i, to))
RECK2_METHOD(CKObject*, CKBehavior, GetInputParameterObject, (int i), (i))
RECK2_METHOD(CKParameterIn*, CKBehavior, GetInputParameter, (int i), (i))
RECK2_METHOD(CKERROR, CKBehavior, GetOutputParameterValue, (int i, void* to), (i, to))
RECK2_METHOD(CKERROR, CKBehavior, SetOutputParameterValue, (int i, const void* from, int size), (i, from, size))
RECK2_METHOD(CKParameterOut*, CKBehavior, GetOutputParameter, (int i), (i))
RECK2_METHOD(void*, CKBehavior, LendOutput, (CKLoan how, int i), (how, i))
RECK2_METHOD(CKERROR, CKBehavior, GetLocalParameterValue, (int i, void* to), (i, to))
RECK2_METHOD(CKERROR, CKBehavior, SetLocalParameterValue, (int i, const void* from, int size), (i, from, size))
RECK2_METHOD(CKBeObject*, CKBehavior, GetOwner, (), ())
RECK2_METHOD(CKBeObject*, CKBehavior, GetTarget, (), ())
RECK2_METHOD(CKDWORD, CKBehavior, GetVersion, (), ())
RECK2_METHOD(void, CKBehavior, Activate, (CKBOOL on, CKBOOL reset), (on, reset))
RECK2_METHOD(CKERROR, CKParameterIn, GetValue, (void* to), (to))
RECK2_METHOD(void*, CKParameterIn, Lend, (CKLoan how), (how))
RECK2_METHOD(void*, CKParameter, Lend, (CKLoan how, CKBOOL update), (how, update))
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
RECK2_METHOD(decltype(static_cast<CKDataArray*>(nullptr)->GetElement(0, 0)), CKDataArray, GetElement, (size_t row, size_t column), (row, column))
RECK2_METHOD(int, CKGroup, GetObjectCount, (), ())
RECK2_METHOD(CKBeObject*, CKGroup, GetObject, (int i), (i))
RECK2_METHOD(void, CKScene, Activate, (CKSceneObject* o, CKBOOL reset), (o, reset))
RECK2_METHOD(void, CKScene, DeActivate, (CKSceneObject* o), (o))
RECK2_FUNCTION(CKBOOL, CKIsChildClassOf_object, CKIsChildClassOf, (CKObject* o, CK_CLASSID c), (o, c))
RECK2_FUNCTION(const VxVector&, VxVector_axis0, VxVector::axis0, (), ())
RECK2_FUNCTION(void, Vx3DMatrixFromRotation, Vx3DMatrixFromRotation, (VxMatrix& to, const VxVector& axis, float angle), (to, axis, angle))
#if defined(_MSC_VER) && defined(_M_IX86)  // inline elsewhere
RECK2_FUNCTION(void, VxQuaternionSinCos, VxQuaternionSinCos, (double angle, double& sine, double& cosine), (angle, sine, cosine))
#endif

RECK2_DESTRUCTOR(XString)

#if defined(VX_HAS_PARAMETER_MATH)  // inline without the x87
RECK2_FUNCTION(float, VxParameterMath_Subtract, VxParameterMath::Subtract, (float a, float b), (a, b))
#endif

#if defined(VX_X87_GAME)  // the engine's x87 arithmetic and what is written on it
RECK2_FUNCTION(VxVector, X87FollowStep, X87FollowStep, (const X87Follow& in), (in))
RECK2_FUNCTION(VxVector, X87OrbitStep, X87OrbitStep, (const VxVector& position, const VxMatrix& rotation), (position, rotation))
RECK2_FUNCTION(VxVector, X87FlyAwayStep, X87FlyAwayStep, (const X87Flight& in), (in))
RECK2_FUNCTION(VxVector, X87ChaseStep, X87ChaseStep, (const X87Flight& in), (in))
RECK2_FUNCTION(bool, X87WithinSquare, X87WithinSquare, (const VxVector& a, const VxVector& b, float square), (a, b, square))
#endif

#if VXMATH_ENABLE_X87_EMULATION  // VxScalar.h's, inline without the x87
RECK2_FUNCTION(XWORD, VxGetFPUControlWord, VxGetFPUControlWord, (), ())
RECK2_FUNCTION(void, VxFloatInitContext, VxFloatInitContext, (VxFloatContext& context, XWORD word), (context, word))
RECK2_FUNCTION(VxFloat80, VxFloat80Load_float, VxFloat80Load, (VxFloatContext& context, float v), (context, v))
RECK2_FUNCTION(VxFloat80, VxFloat80Load_int32, VxFloat80Load, (VxFloatContext& context, int32_t v), (context, v))
RECK2_FUNCTION(float, VxFloat80StoreFloat, VxFloat80StoreFloat, (VxFloatContext& context, const VxFloat80& a), (context, a))
RECK2_FUNCTION(VxFloat80, VxFloat80Add, VxFloat80Add, (VxFloatContext& context, const VxFloat80& a, const VxFloat80& b), (context, a, b))
RECK2_FUNCTION(VxFloat80, VxFloat80Subtract, VxFloat80Subtract, (VxFloatContext& context, const VxFloat80& a, const VxFloat80& b), (context, a, b))
RECK2_FUNCTION(VxFloat80, VxFloat80Divide, VxFloat80Divide, (VxFloatContext& context, const VxFloat80& a, const VxFloat80& b), (context, a, b))
#endif
