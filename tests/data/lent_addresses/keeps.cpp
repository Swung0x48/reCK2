// What tools/lent-addresses/check.py has to find; compiled by nobody.
static float* last;

int Keeps(const CKBehaviorContext& context) {
    float* const value = (float*)context.Behavior->GetLocalParameterWriteDataPtr(0);
    *value = 1.0f;
    last = value;
    return CKBR_OK;
}
