#include "world.hpp"
#include "RCKCurve.h"
#include "RCKCurvePoint.h"
#include "RCKKeyedAnimation.h"
#include "RCKObjectAnimation.h"
#include "RCKSprite3D.h"
#include "RCKMaterial.h"

namespace reck2::snapshot {

namespace {

struct Curve : RCKCurve {
    static void transfer(CKContext& ck, RCKCurve& c, Archive& io) {
        io.objects(ck, c.*&Curve::m_ControlPoints);
        io(c.*&Curve::m_Opened, c.*&Curve::m_Length, c.*&Curve::m_StepCount,
           c.*&Curve::m_FittingCoeff, c.*&Curve::m_Color);
    }
};

struct Point : RCKCurvePoint {
    static void transfer(CKContext& ck, RCKCurvePoint& p, Archive& io) {
        io.object(ck, p.*&Point::m_Curve);
        io(p.*&Point::m_Tension, p.*&Point::m_Continuity, p.*&Point::m_Bias, p.*&Point::m_Length,
           p.*&Point::m_TangentIn, p.*&Point::m_m_TangentOut, p.*&Point::m_UseTCB, p.*&Point::m_Linear);
    }
};

struct Track : RCKObjectAnimation {
    static void transfer(CKContext& ck, RCKObjectAnimation& a, Archive& io) {
        io(a.*&Track::m_Flags, a.*&Track::m_CurrentStep, a.*&Track::m_MergeFactor);
        io.object(ck, a.*&Track::m_Entity);
    }
};

struct Animation : RCKKeyedAnimation {
    static void transfer(RCKKeyedAnimation& a, Archive& io) {
        io(a.*&Animation::m_Length, a.*&Animation::m_Step, a.*&Animation::m_Flags,
           a.*&Animation::m_FrameRate, a.*&Animation::m_MergeFactor, a.*&Animation::m_Vector);
    }
};

struct Sprite : RCKSprite3D {
    static void transfer(World& world, RCKSprite3D& s, Archive& io) {
        if (world.needs.picture) io.object(world.ck, s.*&Sprite::m_Material);
        io(s.*&Sprite::m_Mode, s.*&Sprite::m_Offset, s.*&Sprite::m_Rect);
    }
};

}  // namespace

void motion(World& world, Archive& io) {
    auto& ck = world.ck;
    each<RCKCurve>(ck, CKCID_CURVE, [&](auto& c) { Curve::transfer(ck, c, io); });
    each<RCKCurvePoint>(ck, CKCID_CURVEPOINT, [&](auto& p) { Point::transfer(ck, p, io); });
    each<RCKObjectAnimation>(ck, CKCID_OBJECTANIMATION, [&](auto& t) { Track::transfer(ck, t, io); });
    each<RCKKeyedAnimation>(ck, CKCID_KEYEDANIMATION, [&](auto& a) { Animation::transfer(a, io); });
    if (world.needs.picture || world.needs.camera) // The view update turns sprites by their mode.
        each<RCKSprite3D>(ck, CKCID_SPRITE3D, [&](auto& s) { Sprite::transfer(world, s, io); });
}

}  // namespace reck2::snapshot
