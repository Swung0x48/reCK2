// What the lookup of names does not redirect (kernel_unit.cpp.in): two makers,
// and the functions through which classes without a view hand a source an
// object that has one.
#undef CreateCKBehaviorPrototype
#define CreateCKBehaviorPrototype ::reck2::blocks::view::new_prototype
#define CreateCKObjectDeclaration ::reck2::blocks::view::new_declaration
#define GetScript(i) GetScript(i)->* ::reck2::blocks::view::seen
#define GetParameterManager() GetParameterManager()->* ::reck2::blocks::view::seen
#define GetAttributeParameter(a) GetAttributeParameter(a)->* ::reck2::blocks::view::seen
