// TT Set Dynamic Position lets one object follow another. This is it for a host that needs no camera: one that follows
// stays where it is, any other target moves as ever. Asked in every call, as the target is only given in play.
//
// Compiled behind the block's own source wherever that is (BlockRow::stand_in): on the engine's classes, on the views and
// in printed code.
int SetDynamicPositionOfNoCamera(const CKBehaviorContext& context) {
    CKBehavior* const block = context.Behavior;
    if (!CKIsChildClassOf(block->GetTarget(), CKCID_CAMERA))
        return SetDynamicPosition(context);
    for (int i = 0; i < 2; ++i)  // On, Off
        if (block->IsInputActive(i)) {
            block->ActivateInput(i, FALSE);
            block->ActivateOutput(i);
        }
    return CKBR_OK;
}
