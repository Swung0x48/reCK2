#include "reck2/program/classes.hpp"

#include <array>
#include <cstddef>
#include <utility>

namespace reck2::program {

namespace {

using namespace class_id;

// (class, parent), parents before children. CK2 classes: CKGlobals.cpp
// CKStartUp; render classes: the class declarations in the CK2 headers.
constexpr std::array<std::pair<std::uint32_t, std::uint32_t>, 49> BuiltIn = {{
    {Object, Object},
    {ParameterIn, Object},
    {Parameter, Object},
    {ParameterOut, Parameter},
    {ParameterLocal, Parameter},
    {ParameterOperation, Object},
    {BehaviorLink, Object},
    {BehaviorIo, Object},
    {SceneObject, Object},
    {Synchro, Object},
    {State, Object},
    {CriticalSection, Object},
    {InterfaceObjectManager, Object},
    {RenderContext, Object},
    {KinematicChain, Object},
    {Layer, Object},
    {BeObject, SceneObject},
    {Behavior, SceneObject},
    {ObjectAnimation, SceneObject},
    {Animation, SceneObject},
    {KeyedAnimation, Animation},
    {Scene, BeObject},
    {Level, BeObject},
    {Group, BeObject},
    {Sound, BeObject},
    {DataArray, BeObject},
    {WaveSound, Sound},
    {MidiSound, Sound},
    {Material, BeObject},
    {Texture, BeObject},
    {Mesh, BeObject},
    {PatchMesh, Mesh},
    {RenderObject, BeObject},
    {Entity2d, RenderObject},
    {Sprite, Entity2d},
    {SpriteText, Sprite},
    {Entity3d, RenderObject},
    {Grid, Entity3d},
    {CurvePoint, Entity3d},
    {Sprite3d, Entity3d},
    {Curve, Entity3d},
    {Camera, Entity3d},
    {TargetCamera, Camera},
    {Light, Entity3d},
    {TargetLight, Light},
    {Character, Entity3d},
    {Object3d, Entity3d},
    {BodyPart, Object3d},
    {Place, Entity3d},
}};

}  // namespace

ClassHierarchy::ClassHierarchy() {
    for (const auto& [cid, parent] : BuiltIn)
        add(cid, parent);
}

bool ClassHierarchy::add(std::uint32_t cid, std::uint32_t parent) {
    if (cid == 0)
        return false;
    if (cid >= parent_.size())
        parent_.resize(cid + 1, 0);
    if (parent_[cid] != 0)
        return false;
    if (cid != parent && (parent >= parent_.size() || parent_[parent] == 0))
        return false;
    parent_[cid] = parent;
    return true;
}

bool ClassHierarchy::is_child_of(std::uint32_t child, std::uint32_t parent) const {
    if (child == parent)
        return true;
    if (child == 0 || parent == 0 || child >= parent_.size())
        return false;
    // Walk up; Object is its own parent and ends the walk.
    for (std::uint32_t c = child; c != 0;) {
        const std::uint32_t up = parent_[c];
        if (up == parent)
            return true;
        if (up == c)
            return false;
        c = up;
    }
    return false;
}

}  // namespace reck2::program
