#pragma once
#include "openvr_driver.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace gestures {
constexpr uint64_t ActivationHoldMs=1000;
struct Vec { float x=0, y=0, z=0; };
inline Vec operator+(Vec a, Vec b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
inline Vec operator-(Vec a, Vec b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
inline Vec operator*(Vec a,float s) { return {a.x*s,a.y*s,a.z*s}; }
inline Vec cross(Vec a,Vec b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
inline float length(Vec a) { return std::sqrt(a.x*a.x+a.y*a.y+a.z*a.z); }
using Quat=vr::HmdQuaternionf_t;
inline Quat multiply(Quat a,Quat b) {
    return {a.w*b.w-a.x*b.x-a.y*b.y-a.z*b.z,
        a.w*b.x+a.x*b.w+a.y*b.z-a.z*b.y,
        a.w*b.y-a.x*b.z+a.y*b.w+a.z*b.x,
        a.w*b.z+a.x*b.y-a.y*b.x+a.z*b.w};
}
inline Vec rotate(Quat q,Vec v) {
    Vec u{q.x,q.y,q.z}; auto t=cross(u,v)*2;
    return v+t*q.w+cross(u,t);
}
// OpenVR transforms are in parent space. This metric is independent of hand
// size, left/right handedness, and the pose of the wrist in the room.
inline bool fingerCurls(const vr::VRBoneTransform_t* bones,uint32_t count,std::array<float,4>& curls,std::array<Vec,26>* model=nullptr) {
    if (!bones || count!=31) return false;
    static constexpr int parents[26]={-1,0,1,2,3,4,1,6,7,8,9,1,11,12,13,14,1,16,17,18,19,1,21,22,23,24};
    std::array<Vec,26> positions{};
    std::array<Quat,26> orientations{};
    for (int i=0;i<26;++i) {
        Vec p{bones[i].position.v[0],bones[i].position.v[1],bones[i].position.v[2]};
        auto q=bones[i].orientation;
        float norm=q.w*q.w+q.x*q.x+q.y*q.y+q.z*q.z;
        if (!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z)||
            !std::isfinite(norm)||norm<0.25f||norm>4.0f) return false;
        float inv=1/std::sqrt(norm); q={q.w*inv,q.x*inv,q.y*inv,q.z*inv};
        int parent=parents[i];
        orientations[i]=parent<0?q:multiply(orientations[parent],q);
        positions[i]=parent<0?p:positions[parent]+rotate(orientations[parent],p);
    }
    for (int f=0;f<4;++f) {
        int proximal=7+5*f;
        float chain=0;
        for (int j=0;j<3;++j) chain+=length(positions[proximal+j+1]-positions[proximal+j]);
        if (!std::isfinite(chain)||chain<0.015f||chain>0.25f) return false;
        float chord=length(positions[proximal+3]-positions[proximal]);
        curls[f]=std::clamp(1-chord/chain,0.0f,1.0f);
    }
    if (model) *model=positions;
    return true;
}

struct FourFingerGrip {
    bool down=false, pending=false;
    uint64_t since=0;
    void reset() { down=false; pending=false; since=0; }
    bool update(const std::array<float,4>& curls,uint64_t now,bool includeIndex=true) {
        // Index, middle, ring and little fingers must all curl. Thumb is excluded.
        float least=*std::min_element(curls.begin()+(includeIndex?0:1),curls.end());
        bool next=down?least>0.18f:least>=0.28f;
        if (next==down) { pending=false; return down; }
        if (!pending) { pending=true; since=now; }
        if (now-since >= (next?0u:30u)) { down=next; pending=false; }
        return down;
    }
};

struct Pinch {
    bool held=false, armed=true;
    uint64_t pulseUntil=0;
    bool update(float value,uint64_t now,bool tracking) {
        if (!std::isfinite(value)) value=0;
        if (value<=0.60f) { held=false; armed=true; }
        else if (value>=0.65f && !held) {
            held=true;
            if (tracking&&armed) pulseUntil=now+70;
            armed=false;
        }
        return pulseUntil>now;
    }
    void reset() { held=false; armed=false; pulseUntil=0; }
};

struct PinkyPinch {
    bool down=false, pending=false;
    uint64_t since=0;
    void reset() { down=false; pending=false; since=0; }
    bool update(const vr::VRBoneTransform_t* bones,uint32_t count,uint64_t now) {
        std::array<Vec,26> p{};
        std::array<float,4> curls{};
        if (!fingerCurls(bones,count,curls,&p)) { reset(); return false; }
        float width=length(p[7]-p[22]);
        if (!std::isfinite(width)||width<0.025f||width>0.18f) { reset(); return false; }
        float pinkyDist=length(p[5]-p[25])/width;
        float indexDist=length(p[5]-p[10])/width;
        float middleDist=length(p[5]-p[15])/width;
        if (!std::isfinite(pinkyDist)||!std::isfinite(indexDist)||!std::isfinite(middleDist)) { reset(); return false; }
        // Pinky must lead index & middle (ring finger may naturally co-bend with pinky).
        bool pinkyLeads=pinkyDist<=std::min(indexDist,middleDist)+0.04f;
        bool next=down?(pinkyDist<0.40f&&pinkyLeads):(pinkyDist<=0.28f&&pinkyLeads);
        if (next==down) { pending=false; return down; }
        if (!pending) { pending=true; since=now; }
        if (now-since>=(next?0u:20u)) { down=next; pending=false; }
        return down;
    }
};

struct IndexPinchGeometry {
    float indexDistance=1, otherDistance=0;
    bool fist=false;
};
inline bool indexPinchGeometry(const vr::VRBoneTransform_t* bones,uint32_t count,IndexPinchGeometry& result,std::array<Vec,26>* model=nullptr) {
    std::array<Vec,26> p{};
    std::array<float,4> curls{};
    if (!fingerCurls(bones,count,curls,&p)) return false;
    // Proximal index-to-pinky width gives a stable scale independent of palm orientation.
    float width=length(p[7]-p[22]);
    if (!std::isfinite(width)||width<0.025f||width>0.18f) return false;
    result.indexDistance=length(p[5]-p[10])/width;
    result.otherDistance=std::min({length(p[5]-p[15]),length(p[5]-p[20]),length(p[5]-p[25])})/width;
    result.fist=*std::min_element(curls.begin(),curls.end())>=0.28f;
    if(model) *model=p;
    return std::isfinite(result.indexDistance)&&std::isfinite(result.otherDistance);
}

// Which finger counts as "the" pinching finger.
//  Strict (left Dashboard, a deliberate 1 s gesture where a false trigger is costly):
//    the index must be clearly closest to the thumb; any near tie blocks or cancels.
//  Relaxed (right Trigger, used for every click and drag): in a natural pinch the
//    middle fingertip is often as close as the index, so a near tie still counts and
//    only a clearly different finger (middle/ring/little pinch) blocks or cancels.
struct FingerRule { float pressTolerance, cancelMargin; };
constexpr FingerRule StrictIndex{-.03f,-.03f};   // index must be .03 closer than any other
constexpr FingerRule RelaxedIndex{.05f,.08f};    // index may be .05 farther; cancel if another is .08 closer
constexpr float HoldDistance=.32f;   // once a timed hold has started, it continues up to this distance
constexpr uint64_t HoldGapMs=150;    // brief tracking wobbles shorter than this do not restart the hold
struct IndexPinch {
    bool armed=false, held=false, pressing=false, releasing=false;
    uint64_t pressSince=0, releaseSince=0, pulseUntil=0, lapseSince=0;
    void reset() { armed=held=pressing=releasing=false; pulseUntil=0; lapseSince=0; }
    bool update(const IndexPinchGeometry& g,uint64_t now,bool valid,uint64_t activationHoldMs=ActivationHoldMs,bool rejectFist=true,
                FingerRule rule=StrictIndex,float pressDistance=.25f,float releaseDistance=.40f) {
        if (!valid||!std::isfinite(g.indexDistance)||!std::isfinite(g.otherDistance)) { reset(); return false; }
        bool blockedFist=rejectFist&&g.fist;
        if (blockedFist) held=false;
        if (g.indexDistance>=releaseDistance) {
            pressing=false; lapseSince=0;
            if (!releasing) { releasing=true; releaseSince=now; }
            if (now-releaseSince>=70) { armed=true; held=false; }
        } else {
            releasing=false;
            // Right pinch remains available during a four-finger Grip.
            bool indexLeads=g.indexDistance<g.otherDistance+rule.pressTolerance;
            if (blockedFist||g.otherDistance+rule.cancelMargin<g.indexDistance) held=false;
            bool start=g.indexDistance<=pressDistance&&indexLeads&&!blockedFist;
            // A timed hold (left Dashboard) keeps counting while the pinch wobbles a
            // little above the press threshold, instead of restarting from zero.
            bool keep=pressing&&g.indexDistance<=std::max(pressDistance,HoldDistance)&&indexLeads&&!blockedFist;
            if (armed&&!held&&(start||keep)) {
                if (!pressing) { pressing=true; pressSince=now; }
                lapseSince=0;
                if (now-pressSince>=activationHoldMs) { pulseUntil=now+70; held=true; armed=false; pressing=false; }
            } else if (pressing&&armed&&!held&&activationHoldMs>0) {
                if (!lapseSince) lapseSince=now;
                if (now-lapseSince>=HoldGapMs) { pressing=false; lapseSince=0; }
            } else { pressing=false; lapseSince=0; }
        }
        return now<pulseUntil;
    }
};
} // namespace gestures
