# -*- coding: utf-8 -*-
"""Final class of every public method of the script-side CK classes, and the bytecode operation it maps to.

Usage: api_map.py <api_methods.tsv> > ck-api-map.tsv
Input comes from api_methods.py (first guess by name).  This file holds the hand review: OVERRIDE fixes the
class, OP names the edit operation or the state it touches.  Classes:
  edit    changes the program (graph bytecode); bumps the root's structure version
  write   changes state in the store
  read    reads state
  sread   reads the program (handles, counts, constants)
  ptr     hands out a raw pointer into the store
  exec    runs code (a block function, a callback, the scheduler)
  other   editor data, casts, diagnostics
"""
import io
import sys

OVERRIDE = {
    ("CKBehavior", "BuildIteratorStack"): "exec", ("CKBehavior", "RunIteratorStack"): "exec", ("CKBehavior", "Execute"): "exec",
    ("CKBehavior", "SetFlags"): "edit+write", ("CKBehavior", "ModifyFlags"): "edit+write", ("CKBehavior", "GetFlags"): "sread+read",
    ("CKBehavior", "IsUsingFunction"): "sread", ("CKBehavior", "IsTargetable"): "sread", ("CKBehavior", "IsUsingTarget"): "sread",
    ("CKBehavior", "GetTarget"): "read", ("CKBehavior", "ReplaceTargetParameter"): "edit",
    ("CKBehavior", "GetFunction"): "sread", ("CKBehavior", "SetCallbackFunction"): "edit",
    ("CKBehavior", "CallCallbackFunction"): "exec", ("CKBehavior", "CallSubBehaviorsCallbackFunction"): "exec",
    ("CKBehavior", "IsParentScriptActiveInScene"): "read", ("CKBehavior", "SetVersion"): "edit", ("CKBehavior", "SetPrototypeGuid"): "edit",
    ("CKBehavior", "ReplaceOutput"): "edit", ("CKBehavior", "ReplaceInput"): "edit", ("CKBehavior", "ReplaceInputParameter"): "edit",
    ("CKBehavior", "ReplaceOutputParameter"): "edit", ("CKBehavior", "ExportInputParameter"): "edit", ("CKBehavior", "ExportOutputParameter"): "edit",
    ("CKBehavior", "EnableInputParameter"): "write", ("CKBehavior", "EnableOutputParameter"): "write",
    ("CKBehavior", "GetInputParameterObject"): "read", ("CKBehavior", "GetOutputParameterObject"): "read", ("CKBehavior", "GetLocalParameterObject"): "read",
    ("CKBehavior", "SetOutputParameterObject"): "write", ("CKBehavior", "SetLocalParameterObject"): "write",
    ("CKBehavior", "IsLocalParameterSetting"): "sread", ("CKBehavior", "SetPriority"): "edit", ("CKBehavior", "SetSubBehaviorOwner"): "edit",
    ("CKBehavior", "NotifyEdition"): "exec", ("CKBehavior", "NotifySettingsEdition"): "exec",
    ("CKBehavior", "GetInterfaceChunk"): "other", ("CKBehavior", "SetInterfaceChunk"): "other", ("CKBehavior", "ErrorMessage"): "other",
    ("CKBehaviorIO", "Cast"): "other", ("CKBehaviorIO", "SetOldFlags"): "write", ("CKBehaviorIO", "GetOldFlags"): "read",
    ("CKBehaviorLink", "Cast"): "other", ("CKBehaviorLink", "SetInitialActivationDelay"): "edit", ("CKBehaviorLink", "GetFlags"): "read",
    ("CKBehaviorLink", "SetFlags"): "write",
    ("CKParameter", "IsCompatibleWith"): "sread", ("CKParameter", "MessageDeleteAfterUse"): "other", ("CKParameter", "Cast"): "other",
    ("CKParameterIn", "Cast"): "other", ("CKParameterOut", "Cast"): "other", ("CKParameterLocal", "Cast"): "other",
    ("CKParameterOperation", "Cast"): "other",
    ("CKParameterOut", "Update"): "exec", ("CKParameterLocal", "SetAsMyselfParameter"): "edit", ("CKParameterLocal", "IsMyselfParameter"): "sread",
    ("CKParameterOperation", "DoOperation"): "exec", ("CKParameterOperation", "Update"): "edit", ("CKParameterOperation", "GetOperationFunction"): "sread",
}

# method name -> operation (edits) or state touched (writes / reads); "" where the class alone says it
OP = {
    "AddSubBehavior": "block.add", "RemoveSubBehavior": "block.remove", "UseGraph": "block.set_kind", "UseFunction": "block.set_kind",
    "SetFunction": "block.set_kernel", "SetCallbackFunction": "block.set_kernel", "InitFromPrototype": "block.init", "InitFromGuid": "block.init",
    "InitFctPtrFromGuid": "block.set_kernel", "InitFctPtrFromPrototype": "block.set_kernel", "SetType": "set_meta", "SetVersion": "block.set_meta",
    "SetPrototypeGuid": "block.set_meta", "SetCompatibleClassID": "block.set_meta", "SetAsTargetable": "block.set_meta", "UseTarget": "block.set_target",
    "ReplaceTargetParameter": "block.set_target", "RemoveTargetParameter": "block.set_target", "SetPriority": "block.set_priority",
    "SetOwner": "set_owner", "SetSubBehaviorOwner": "set_owner",
    "AddOutput": "io.add", "CreateOutput": "io.add", "AddInput": "io.add", "CreateInput": "io.add", "RemoveOutput": "io.remove", "DeleteOutput": "io.remove",
    "RemoveInput": "io.remove", "DeleteInput": "io.remove", "ReplaceOutput": "io.replace", "ReplaceInput": "io.replace",
    "CreateInputParameter": "param.add", "InsertInputParameter": "param.add", "AddInputParameter": "param.add", "RemoveInputParameter": "param.remove",
    "ReplaceInputParameter": "param.replace", "ExportInputParameter": "param.export",
    "CreateOutputParameter": "param.add", "InsertOutputParameter": "param.add", "AddOutputParameter": "param.add", "RemoveOutputParameter": "param.remove",
    "ReplaceOutputParameter": "param.replace", "ExportOutputParameter": "param.export",
    "CreateLocalParameter": "param.add", "AddLocalParameter": "param.add", "RemoveLocalParameter": "param.remove",
    "AddSubBehaviorLink": "link.add", "RemoveSubBehaviorLink": "link.remove", "SetInBehaviorIO": "link.set_ends", "SetOutBehaviorIO": "link.set_ends",
    "SetInitialActivationDelay": "link.set_delay",
    "AddParameterOperation": "op.add", "RemoveParameterOperation": "op.remove", "Reconstruct": "op.rebuild", "Update": "op.rebuild",
    "SetDirectSource": "param.set_source", "ShareSourceWith": "param.share_source", "SetGUID": "param.set_type",
    "AddDestination": "param.add_dest", "RemoveDestination": "param.remove_dest", "RemoveAllDestinations": "param.remove_dest",
    "SetAsMyselfParameter": "param.set_meta",
    "SetFlags": "flags (program bits and state bits)", "ModifyFlags": "flags (program bits and state bits)", "GetFlags": "flags (program bits and state bits)",
    "Activate": "activation", "Reset": "activation + all block state", "ActivateInput": "io bit", "ActivateOutput": "io bit",
    "IsActive": "activation", "IsInputActive": "io bit", "IsOutputActive": "io bit", "SetOldFlags": "io / link bookkeeping", "GetOldFlags": "io / link bookkeeping",
    "SetActivationDelay": "link delay counter", "ResetActivationDelay": "link delay counter", "GetActivationDelay": "link delay counter",
    "SetValue": "value (propagates to destinations)", "CopyValue": "value (propagates to destinations)", "SetStringValue": "value (propagates to destinations)",
    "SetOutputParameterValue": "value (propagates to destinations)", "SetLocalParameterValue": "value", "SetOutputParameterObject": "value (propagates to destinations)",
    "SetLocalParameterObject": "value", "SetInputParameterDefaultValue": "value", "DataChanged": "propagation to destinations",
    "GetValue": "value (may evaluate an operation)", "GetStringValue": "value (may evaluate an operation)", "GetValueObject": "value (may evaluate an operation)",
    "GetInputParameterValue": "value (may evaluate an operation)", "GetOutputParameterValue": "value", "GetLocalParameterValue": "value",
    "GetInputParameterObject": "value (may evaluate an operation)", "GetOutputParameterObject": "value", "GetLocalParameterObject": "value",
    "GetDataSize": "value size", "GetReadDataPtr": "value (may evaluate an operation)", "GetWriteDataPtr": "value, no propagation",
    "GetInputParameterReadDataPtr": "value (may evaluate an operation)", "GetOutputParameterWriteDataPtr": "value, no propagation",
    "GetLocalParameterReadDataPtr": "value", "GetLocalParameterWriteDataPtr": "value, no propagation",
    "Enable": "enabled bit", "EnableInputParameter": "enabled bit", "EnableOutputParameter": "enabled bit", "IsEnabled": "enabled bit",
    "IsInputParameterEnabled": "enabled bit", "IsOutputParameterEnabled": "enabled bit", "GetLastExecutionTime": "profile time",
    "GetTarget": "value of the target parameter", "IsParentScriptActiveInScene": "scene activity (world)",
    "Execute": "runs the behaviour", "RunIteratorStack": "runs the scheduler", "BuildIteratorStack": "runs the scheduler", "DoOperation": "evaluates the operation",
    "CallCallbackFunction": "calls the block's callback", "CallSubBehaviorsCallbackFunction": "calls callbacks", "NotifyEdition": "calls callbacks",
    "NotifySettingsEdition": "calls callbacks",
}

FIX = {"edit?": "edit", "?": "other", "state write": "write", "state read": "read", "structure read": "sread", "pointer": "ptr", "callback": "exec"}


def main():
    out = io.TextIOWrapper(sys.stdout.buffer, encoding="utf-8", newline="\n")
    out.write("class\tmethod\tparameters\tkind\tmaps to\n")
    for line in io.open(sys.argv[1], encoding="utf-8"):
        cls, guess, ret, name, params, _ = line.rstrip("\n").split("\t")
        kind = OVERRIDE.get((cls, name), FIX.get(guess, guess))
        op = OP.get(name, "")
        if name == "Update" and cls == "CKParameterOut":
            op = "evaluates the owning operation"
        if name == "SetType" and cls == "CKBehavior":
            op = "block.set_meta"
        if name == "SetType" and cls == "CKBehaviorIO":
            op = "io.set_type"
        if name in ("SetType", "SetGUID") and cls.startswith("CKParameter"):
            op = "param.set_type"
        if name == "SetOwner":
            op = "set_owner"
        if kind in ("sread", "other") and op and not op.startswith("flags"):
            op = ""
        out.write("%s\t%s\t%s\t%s\t%s\n" % (cls, name, params, kind, op))
    out.flush()


main()
