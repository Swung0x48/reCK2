#pragma once

// CK class identifiers and the class hierarchy, as far as the edit operations
// need them: a behaviour's compatible class is a CK_CLASSID, and AddSubBehavior,
// RemoveSubBehavior, UseTarget and CKBeObject::AddScript compare classes with
// CKIsChildClassOf.
//
// CK builds the hierarchy at run time from class registrations (CKGlobals.cpp
// CKStartUp registers the CK2 classes, CK2_3D.dll the render classes), so it is
// data held per module. The built-in table follows the C++ class declarations in
// Ballanced's CK2 headers (CKDefines.h's indentation puts CK3dEntity and CKPlace
// at the wrong level; the headers derive CK3dEntity from CKRenderObject and
// CKPlace from CK3dEntity). A plug-in that registers another class adds it with
// `add`.

#include <cstdint>
#include <vector>

namespace reck2::program {

namespace class_id {
inline constexpr std::uint32_t Object = 1;
inline constexpr std::uint32_t ParameterIn = 2;
inline constexpr std::uint32_t ParameterOut = 3;
inline constexpr std::uint32_t ParameterOperation = 4;
inline constexpr std::uint32_t State = 5;
inline constexpr std::uint32_t BehaviorLink = 6;
inline constexpr std::uint32_t Behavior = 8;
inline constexpr std::uint32_t BehaviorIo = 9;
inline constexpr std::uint32_t Scene = 10;
inline constexpr std::uint32_t SceneObject = 11;
inline constexpr std::uint32_t RenderContext = 12;
inline constexpr std::uint32_t KinematicChain = 13;
inline constexpr std::uint32_t ObjectAnimation = 15;
inline constexpr std::uint32_t Animation = 16;
inline constexpr std::uint32_t KeyedAnimation = 18;
inline constexpr std::uint32_t BeObject = 19;
inline constexpr std::uint32_t Synchro = 20;
inline constexpr std::uint32_t Level = 21;
inline constexpr std::uint32_t Place = 22;
inline constexpr std::uint32_t Group = 23;
inline constexpr std::uint32_t Sound = 24;
inline constexpr std::uint32_t WaveSound = 25;
inline constexpr std::uint32_t MidiSound = 26;
inline constexpr std::uint32_t Entity2d = 27;
inline constexpr std::uint32_t Sprite = 28;
inline constexpr std::uint32_t SpriteText = 29;
inline constexpr std::uint32_t Material = 30;
inline constexpr std::uint32_t Texture = 31;
inline constexpr std::uint32_t Mesh = 32;
inline constexpr std::uint32_t Entity3d = 33;
inline constexpr std::uint32_t Camera = 34;
inline constexpr std::uint32_t TargetCamera = 35;
inline constexpr std::uint32_t CurvePoint = 36;
inline constexpr std::uint32_t Sprite3d = 37;
inline constexpr std::uint32_t Light = 38;
inline constexpr std::uint32_t TargetLight = 39;
inline constexpr std::uint32_t Character = 40;
inline constexpr std::uint32_t Object3d = 41;
inline constexpr std::uint32_t BodyPart = 42;
inline constexpr std::uint32_t Curve = 43;
inline constexpr std::uint32_t ParameterLocal = 45;
inline constexpr std::uint32_t Parameter = 46;
inline constexpr std::uint32_t RenderObject = 47;
inline constexpr std::uint32_t InterfaceObjectManager = 48;
inline constexpr std::uint32_t CriticalSection = 49;
inline constexpr std::uint32_t Grid = 50;
inline constexpr std::uint32_t Layer = 51;
inline constexpr std::uint32_t DataArray = 52;
inline constexpr std::uint32_t PatchMesh = 53;
}  // namespace class_id

class ClassHierarchy {
public:
    // The CK2 and CK2_3D classes.
    ClassHierarchy();

    // Registers `cid` with parent `parent` (CKClassRegister). The parent must
    // be registered already; false otherwise, or when cid is 0 or taken.
    bool add(std::uint32_t cid, std::uint32_t parent);

    // CKIsChildClassOf(CK_CLASSID, CK_CLASSID) (CKGlobals.cpp): every class is
    // its own child, registered or not; otherwise class 0 and unregistered
    // classes are nobody's child and have no children.
    bool is_child_of(std::uint32_t child, std::uint32_t parent) const;

    // The registered parent of `cid` (a root class is its own parent); 0 when
    // `cid` is not registered. Every registered class is below end().
    std::uint32_t parent_of(std::uint32_t cid) const { return cid < parent_.size() ? parent_[cid] : 0; }
    std::uint32_t end() const { return static_cast<std::uint32_t>(parent_.size()); }

private:
    std::vector<std::uint32_t> parent_;  // by class id; 0 = not registered; Object is its own parent
};

}  // namespace reck2::program
