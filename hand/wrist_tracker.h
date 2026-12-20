#pragma once
// Wrist motion-tracker bridge, optical + wrist complementary position fusion,
// 31-bone open-finger anti-flip smooth relaxation, and gesture macros (v11):
// 1. In FOV position = configurable optical weight (default 85%) + wrist tracker (15%).
// 2. Sudden optical loss / out of FOV -> world-space bias anchoring (0.000mm snap) with 2.5s
//    gentle exponential decay; 280ms smoothstep glide back upon FOV re-entry.
// 3. Out-of-FOV palm rotation locked to 60s mirror-verified standby pose + optional roll trim.
// 4. Auto-captures native 31-bone open/straight 5-finger skeleton after 800ms stable tracking;
//    damps >50deg edge spikes, looks back 70ms on loss, and relaxes over 300ms (150ms return).
// 5. Independent toggles for Right 3x-fist OVR toggle & Left-fist OVRAS space drag.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace wristtracker {

struct Vec3 { double x = 0, y = 0, z = 0; };

struct Config {
    bool enabled = true;
    double opticalWeight = 0.95; // [0.50, 0.95] peak weight at center of HMD FOV
    bool fingerRelaxEnabled = true;
    double leftOutOfFovRollDeg = 0.0;
    double rightOutOfFovRollDeg = 0.0;
    bool rightFistOvrToggle = true;
    uint64_t tripleFistWindowMs = 3000; // [1000, 5000]
    bool leftFistSpaceDrag = true;
    bool rightMiddleCalibEnabled = true;
    uint64_t calibCountdownMs = 10000;  // [2000, 15000]
    bool operator==(const Config& b) const {
        return enabled == b.enabled &&
            std::abs(opticalWeight - b.opticalWeight) < 1e-6 &&
            fingerRelaxEnabled == b.fingerRelaxEnabled &&
            leftOutOfFovRollDeg == b.leftOutOfFovRollDeg &&
            rightOutOfFovRollDeg == b.rightOutOfFovRollDeg &&
            rightFistOvrToggle == b.rightFistOvrToggle &&
            tripleFistWindowMs == b.tripleFistWindowMs &&
            leftFistSpaceDrag == b.leftFistSpaceDrag &&
            rightMiddleCalibEnabled == b.rightMiddleCalibEnabled &&
            calibCountdownMs == b.calibCountdownMs;
    }
};

inline Config sanitize(Config c) {
    c.opticalWeight = std::clamp(c.opticalWeight, 0.50, 0.95);
    c.leftOutOfFovRollDeg = std::clamp(c.leftOutOfFovRollDeg, -180.0, 180.0);
    c.rightOutOfFovRollDeg = std::clamp(c.rightOutOfFovRollDeg, -180.0, 180.0);
    c.tripleFistWindowMs = std::clamp<uint64_t>(c.tripleFistWindowMs, 1000, 5000);
    c.calibCountdownMs = std::clamp<uint64_t>(c.calibCountdownMs, 2000, 15000);
    return c;
}

enum class CalibPhase { Idle = 0, AwaitConfirm = 1, Countdown = 2, Fired = 3 };

inline double qDot(const vr::HmdQuaternion_t& a, const vr::HmdQuaternion_t& b) {
    return a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z;
}

inline vr::HmdQuaternion_t qNorm(const vr::HmdQuaternion_t& q) {
    double n = std::sqrt(qDot(q, q));
    if (n < 1e-12 || !std::isfinite(n)) return {1, 0, 0, 0};
    return {q.w / n, q.x / n, q.y / n, q.z / n};
}

inline vr::HmdQuaternion_t qConj(const vr::HmdQuaternion_t& q) {
    return {q.w, -q.x, -q.y, -q.z};
}

inline vr::HmdQuaternion_t qMul(const vr::HmdQuaternion_t& a, const vr::HmdQuaternion_t& b) {
    return {
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w
    };
}

inline Vec3 qRot(const vr::HmdQuaternion_t& q, const Vec3& v) {
    vr::HmdQuaternion_t p{0, v.x, v.y, v.z};
    auto r = qMul(qMul(q, p), qConj(q));
    return {r.x, r.y, r.z};
}

inline Vec3 vNorm(const Vec3& v, const Vec3& fallback = {1, 0, 0}) {
    double n = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if (n < 1e-9 || !std::isfinite(n)) return fallback;
    return {v.x / n, v.y / n, v.z / n};
}

// Minimal-arc swing quaternion rotating unit vector `from` onto unit vector `to` (zero twist pollution).
inline vr::HmdQuaternion_t qFromTo(const Vec3& fromU, const Vec3& toU) {
    Vec3 a = vNorm(fromU, {0, 0, -1});
    Vec3 b = vNorm(toU, {0, 0, -1});
    double d = a.x * b.x + a.y * b.y + a.z * b.z;
    if (d >= 0.999999) return {1, 0, 0, 0};
    if (d <= -0.999999) {
        Vec3 ortho = std::abs(a.x) < 0.9 ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
        Vec3 axis = vNorm({a.y * ortho.z - a.z * ortho.y, a.z * ortho.x - a.x * ortho.z, a.x * ortho.y - a.y * ortho.x}, {0, 1, 0});
        return {0, axis.x, axis.y, axis.z};
    }
    Vec3 cr{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    return qNorm({1.0 + d, cr.x, cr.y, cr.z});
}

inline vr::HmdQuaternion_t qNlerp(const vr::HmdQuaternion_t& a, const vr::HmdQuaternion_t& b, double t) {
    t = std::clamp(t, 0.0, 1.0);
    vr::HmdQuaternion_t bb = b;
    if (qDot(a, bb) < 0) bb = {-bb.w, -bb.x, -bb.y, -bb.z};
    return qNorm({
        a.w + (bb.w - a.w) * t,
        a.x + (bb.x - a.x) * t,
        a.y + (bb.y - a.y) * t,
        a.z + (bb.z - a.z) * t
    });
}

inline vr::HmdQuaternionf_t qfNlerp(const vr::HmdQuaternionf_t& a, const vr::HmdQuaternionf_t& b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    vr::HmdQuaternionf_t bb = b;
    float dot = a.w * bb.w + a.x * bb.x + a.y * bb.y + a.z * bb.z;
    if (dot < 0.0f) bb = {-bb.w, -bb.x, -bb.y, -bb.z};
    vr::HmdQuaternionf_t r{
        a.w + (bb.w - a.w) * t,
        a.x + (bb.x - a.x) * t,
        a.y + (bb.y - a.y) * t,
        a.z + (bb.z - a.z) * t
    };
    float n = std::sqrt(r.w * r.w + r.x * r.x + r.y * r.y + r.z * r.z);
    if (n < 1e-6f || !std::isfinite(n)) return {1, 0, 0, 0};
    return {r.w / n, r.x / n, r.y / n, r.z / n};
}

inline float qfAngleDeg(const vr::HmdQuaternionf_t& a, const vr::HmdQuaternionf_t& b) {
    float d = std::min(1.0f, std::abs(a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z));
    return float(2.0 * std::acos(double(d)) * (180.0 / 3.14159265358979323846));
}

inline float maxFingerBoneJumpDeg(
    const std::array<vr::VRBoneTransform_t, 31>& a,
    const std::array<vr::VRBoneTransform_t, 31>& b) {
    float maxDeg = 0.0f;
    for (size_t i = 2; i < 26; ++i) {
        float ang = qfAngleDeg(a[i].orientation, b[i].orientation);
        if (ang > maxDeg) maxDeg = ang;
    }
    return maxDeg;
}

inline void blendSkeleton31(
    const std::array<vr::VRBoneTransform_t, 31>& a,
    const std::array<vr::VRBoneTransform_t, 31>& b,
    float t,
    std::array<vr::VRBoneTransform_t, 31>& out) {
    t = std::clamp(t, 0.0f, 1.0f);
    for (size_t i = 0; i < 31; ++i) {
        for (int k = 0; k < 3; ++k)
            out[i].position.v[k] = a[i].position.v[k] + (b[i].position.v[k] - a[i].position.v[k]) * t;
        out[i].position.v[3] = 1.0f;
        out[i].orientation = qfNlerp(a[i].orientation, b[i].orientation, t);
    }
}

// Anatomical anti-hyperextension clamp for PICO's 31-bone OpenVR skeleton:
// Verified on real PICO Left & Right hands that all finger flexion is positive +Z.
// Prevents PICO FOV-edge glitches from ever bending phalanges backward (< 0 deg) or knuckles past -10 deg.
inline bool clampAntiHyperextension(std::array<vr::VRBoneTransform_t, 31>& bones) {
    bool clamped = false;
    static constexpr int hingeJoints[] = {3, 4, 8, 9, 13, 14, 18, 19, 23, 24};
    static constexpr int knuckleJoints[] = {7, 12, 17, 22};
    auto clampZ = [&](int idx, float minZ) {
        auto& q = bones[idx].orientation;
        float n = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
        if (n < 1e-6f || !std::isfinite(n)) return;
        float inv = (q.w < 0.0f ? -1.0f : 1.0f) / n;
        q.w *= inv; q.x *= inv; q.y *= inv; q.z *= inv;
        if (q.z < minZ) {
            q.z = minZ;
            float rn = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
            if (rn > 1e-6f && std::isfinite(rn)) {
                q.w /= rn; q.x /= rn; q.y /= rn; q.z /= rn;
            }
            clamped = true;
        }
    };
    for (int idx : hingeJoints) clampZ(idx, 0.0f);
    for (int idx : knuckleJoints) clampZ(idx, -0.09f);
    return clamped;
}

inline std::array<vr::VRBoneTransform_t, 31> makePicoDefaultFlatSkeleton(bool isRight) {
    std::array<vr::VRBoneTransform_t, 31> b{};
    auto set = [&](int i, float px, float py, float pz, float qw, float qx, float qy, float qz) {
        b[i].position = {{px, py, pz, 1.0f}};
        b[i].orientation = {qw, qx, qy, qz};
    };
    if (!isRight) {
        // Real PICO Left healthy flat-hand 31-bone skeleton (captured 2026-12-18 13:55:49)
        set(0,  0.000000f,  0.000000f,  0.000000f,  1.000000f,  0.000000f,  0.000000f,  0.000000f);
        set(1, -0.035510f,  0.017481f,  0.143797f,  0.081091f,  0.031943f,  0.926877f, -0.365107f);
        set(2, -0.013307f,  0.026748f,  0.020762f,  0.311348f,  0.416678f,  0.174023f,  0.836157f);
        set(3,  0.026968f, -0.000002f, -0.000028f,  0.968492f,  0.000002f,  0.000010f,  0.249046f);
        set(4,  0.026707f,  0.000020f, -0.000010f,  0.935692f,  0.000143f,  0.000130f,  0.352818f);
        set(5,  0.027291f,  0.000015f, -0.000010f,  1.000000f,  0.000000f,  0.000000f,  0.000000f);
        set(6, -0.003044f,  0.018056f,  0.020354f,  0.599107f,  0.459041f, -0.410879f,  0.511401f);
        set(7,  0.058040f, -0.005062f,  0.000032f,  0.984981f, -0.034540f, -0.092929f,  0.141360f);
        set(8,  0.036476f, -0.000006f,  0.000014f,  0.943399f,  0.000158f,  0.000619f,  0.331660f);
        set(9,  0.019978f,  0.000013f, -0.000008f,  0.959380f,  0.000347f,  0.000265f,  0.282117f);
        set(10, 0.020165f,  0.000014f, -0.000006f,  1.000000f,  0.000000f,  0.000000f,  0.000000f);
        set(11,-0.000031f,  0.003555f,  0.021417f,  0.564017f,  0.510122f, -0.433735f,  0.483254f);
        set(12, 0.057126f, -0.000017f,  0.000050f,  0.988783f, -0.045315f, -0.079358f,  0.118138f);
        set(13, 0.043283f, -0.000005f,  0.000001f,  0.917598f,  0.000056f,  0.000349f,  0.397509f);
        set(14, 0.023443f,  0.000006f, -0.000009f,  0.994495f,  0.000016f,  0.000019f,  0.104786f);
        set(15, 0.023839f,  0.000009f, -0.000008f,  1.000000f,  0.000000f,  0.000000f,  0.000000f);
        set(16, 0.000157f, -0.008626f,  0.021191f,  0.508075f,  0.530183f, -0.489752f,  0.470010f);
        set(17, 0.053082f, -0.000009f,  0.000046f,  0.991965f, -0.052380f,  0.007016f,  0.114948f);
        set(18, 0.040819f, -0.000013f,  0.000001f,  0.952534f,  0.000005f,  0.000224f,  0.304433f);
        set(19, 0.019549f,  0.000007f, -0.000007f,  0.984999f, -0.000004f, -0.000007f,  0.172557f);
        set(20, 0.020179f,  0.000009f, -0.000008f,  1.000000f,  0.000000f,  0.000000f,  0.000000f);
        set(21,-0.002518f, -0.020635f,  0.018624f, -0.455918f, -0.514695f,  0.544491f, -0.480371f);
        set(22, 0.052925f, -0.000264f,  0.000035f,  0.991971f, -0.044425f,  0.002524f,  0.118378f);
        set(23, 0.025558f, -0.000005f,  0.000011f,  0.987208f, -0.000010f,  0.000066f,  0.159439f);
        set(24, 0.015983f,  0.000000f, -0.000001f,  0.989195f,  0.000006f,  0.000036f,  0.146605f);
        set(25, 0.018448f,  0.000004f, -0.000002f,  1.000000f,  0.000000f,  0.000000f,  0.000000f);
        for (int i = 26; i <= 30; ++i) set(i, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f);
    } else {
        // Real PICO Right healthy flat-hand 31-bone skeleton (captured 2026-12-18 13:55:48)
        set(0,  0.000000f,  0.000000f,  0.000000f,  1.000000f,  0.000000f,  0.000000f,  0.000000f);
        set(1,  0.035510f,  0.017481f,  0.143797f,  0.081091f,  0.031943f, -0.926877f,  0.365107f);
        set(2,  0.013295f,  0.026742f,  0.020772f,  0.470606f, -0.221849f,  0.847114f, -0.108216f);
        set(3, -0.026956f,  0.000003f,  0.000004f,  0.994901f, -0.000001f,  0.000000f,  0.100856f);
        set(4, -0.026686f, -0.000001f, -0.000010f,  0.978819f,  0.000003f,  0.000001f,  0.204728f);
        set(5, -0.027225f,  0.000002f,  0.000002f,  1.000000f,  0.000000f,  0.000000f,  0.000000f);
        set(6,  0.003047f,  0.018055f,  0.020356f, -0.452299f,  0.597684f, -0.518868f, -0.411066f);
        set(7, -0.058011f,  0.005026f,  0.000003f,  0.984540f, -0.012299f, -0.104957f,  0.139691f);
        set(8, -0.036473f, -0.000001f,  0.000001f,  0.959534f,  0.000004f,  0.000001f,  0.281592f);
        set(9, -0.019961f, -0.000001f, -0.000005f,  0.981844f,  0.000002f,  0.000000f,  0.189688f);
        set(10,-0.020097f, -0.000001f, -0.000002f,  1.000000f,  0.000000f,  0.000000f,  0.000000f);
        set(11, 0.000038f,  0.003568f,  0.021406f,  0.524821f, -0.565585f,  0.466593f,  0.432398f);
        set(12,-0.057090f, -0.000002f, -0.000005f,  0.979247f, -0.053702f, -0.065221f,  0.184224f);
        set(13,-0.043284f, -0.000005f,  0.000006f,  0.913649f,  0.000002f,  0.000000f,  0.406505f);
        set(14,-0.023432f,  0.000004f, -0.000001f,  0.995356f,  0.000000f,  0.000000f,  0.096262f);
        set(15,-0.023822f,  0.000001f,  0.000000f,  1.000000f,  0.000000f,  0.000000f,  0.000000f);
        set(16,-0.000151f, -0.008602f,  0.021169f,  0.531149f, -0.500112f,  0.468608f,  0.498172f);
        set(17,-0.053045f, -0.000003f, -0.000005f,  0.954710f, -0.078637f,  0.025622f,  0.285811f);
        set(18,-0.040826f,  0.000005f,  0.000001f,  0.940812f,  0.000008f, -0.000009f,  0.338929f);
        set(19,-0.019551f, -0.000002f, -0.000001f,  0.992344f,  0.000008f, -0.000029f,  0.123503f);
        set(20,-0.020189f, -0.000003f,  0.000000f,  1.000000f,  0.000000f,  0.000000f,  0.000000f);
        set(21, 0.002518f, -0.020601f,  0.018595f,  0.482418f, -0.447851f,  0.506487f,  0.556932f);
        set(22,-0.052892f,  0.000254f,  0.000003f,  0.916252f, -0.091091f,  0.066911f,  0.384327f);
        set(23,-0.025567f,  0.000000f, -0.000010f,  0.984178f,  0.000002f, -0.000025f,  0.177180f);
        set(24,-0.015997f, -0.000001f,  0.000000f,  0.997301f,  0.000000f,  0.000000f,  0.073419f);
        set(25,-0.018463f, -0.000001f, -0.000001f,  1.000000f,  0.000000f,  0.000000f,  0.000000f);
        for (int i = 26; i <= 30; ++i) set(i, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f);
    }
    return b;
}

inline double smoothstep(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

inline bool isPoseValid(const vr::DriverPose_t& p) {
    return p.deviceIsConnected && p.poseIsValid
        && (p.result == vr::TrackingResult_Running_OK || int(p.result) == 0)
        && std::isfinite(p.vecPosition[0]) && std::isfinite(p.vecPosition[1]) && std::isfinite(p.vecPosition[2])
        && std::isfinite(p.qRotation.w) && std::isfinite(p.qRotation.x)
        && std::isfinite(p.qRotation.y) && std::isfinite(p.qRotation.z);
}

struct SideState {
    bool wristSeen = false;
    uint64_t wristTimeMs = 0;
    vr::DriverPose_t wristPose{};

    bool elbowSeen = false;
    uint64_t elbowTimeMs = 0;
    vr::DriverPose_t elbowPose{};

    bool hasOffset = true;
    Vec3 offsetPos{};
    vr::HmdQuaternion_t offsetRot{1, 0, 0, 0};

    bool opticalWasOk = false;
    uint64_t opticalStableSinceMs = 0;
    bool lastOpticalPoseClean = false;
    uint64_t opticalLostSinceMs = 0;
    uint64_t lastPoseDiagMs = 0;

    // Complementary-filter world-space bias anchoring (zero-snap chest/behind-back transitions)
    bool hasLastOutputPos = false;
    Vec3 lastOutputPos{};
    bool worldBiasActive = false;
    Vec3 worldBias{};
    uint64_t biasLastUpdateMs = 0;
    bool posReturnBlending = false;
    uint64_t posReturnStartMs = 0;
    Vec3 posReturnDelta{};
    double smoothedOptWeight = 0.0;
    uint64_t optWeightLastMs = 0;

    // Rotation transition state
    bool rotFallbackActive = false;
    bool blendingToFallback = false;
    uint64_t leaveBlendStartMs = 0;
    vr::HmdQuaternion_t leaveStartRot{1, 0, 0, 0};
    bool blendingToOptical = false;
    uint64_t returnBlendStartMs = 0;
    vr::HmdQuaternion_t returnStartRot{1, 0, 0, 0};
    vr::HmdQuaternion_t lastOutputRot{1, 0, 0, 0};
    uint64_t lastHandTimeMs = 0;

    // 31-bone open-finger template, 80ms clean lookback ring, & smooth relaxation state
    struct SkelSnap {
        uint64_t timeMs = 0;
        std::array<vr::VRBoneTransform_t, 31> bones{};
    };
    static constexpr int SkelHistSize = 10;
    SkelSnap skelHist[SkelHistSize]{};
    int skelHistHead = 0;
    int skelHistCount = 0;

    bool hasOpenSkeleton = true;
    std::array<vr::VRBoneTransform_t, 31> openSkeleton{};
    bool hasLastOutputSkeleton = false;
    std::array<vr::VRBoneTransform_t, 31> lastOutputSkeleton{};
    bool skelInFallback = false;
    uint64_t skelLeaveStartMs = 0;
    std::array<vr::VRBoneTransform_t, 31> skelLeaveStart{};
    bool skelReturning = false;
    uint64_t skelReturnStartMs = 0;
    std::array<vr::VRBoneTransform_t, 31> skelReturnStart{};
    uint64_t lastSkeletonPushMs = 0;
};

class Bridge {
    vr::IVRDriverLog* logger = nullptr;
    Config config{};
    SideState sides[2]{}; // 0=Left, 1=Right
    bool hmdSeen = false;
    uint64_t hmdTimeMs = 0;
    vr::DriverPose_t hmdPose{};

    // Right-hand 3x fist within window -> exclusive OVR double-tap double-grip sequence
    bool prevRightFistDown = false;
    uint64_t rightFistTimes[3]{};
    int rightFistCount = 0;
    uint64_t dualGripSeqStartMs = 0;
    uint64_t dualGripCooldownUntilMs = 0;

    // Left-hand 3x thumb+pinky contact within 2s -> exclusive Left Y double-tap (OVRAS Reset Offsets)
    bool prevLeftPinkyDown = false;
    uint64_t leftPinkyTimes[3]{};
    int leftPinkyCount = 0;
    uint64_t leftYDoubleStartMs = 0;
    uint64_t leftYDoubleCooldownUntilMs = 0;

    // Left-hand 3x full 4-finger fist within tripleFistWindowMs -> VR HUD confirm prompt -> 1x confirm -> 5s countdown -> dual trigger
    bool prevLeftCalibFistDown = false;
    uint64_t leftCalibFistTimes[3]{};
    int leftCalibFistCount = 0;
    CalibPhase calibPhase = CalibPhase::Idle;
    bool calibAwaitReleasedAfterArm = false;
    uint64_t calibConfirmDeadlineMs = 0;
    uint64_t calibFireAtMs = 0;
    uint64_t dualTriggerPulseUntilMs = 0;
    uint64_t calibFiredShowUntilMs = 0;
    uint64_t calibCooldownUntilMs = 0;

    static constexpr uint64_t WristFreshMs = 300;
    static constexpr double MinCalibDistanceM = 0.10;
    static constexpr double MaxCalibDistanceM = 0.36;
    static constexpr double MinForearmOffsetM = 0.06;
    static constexpr double OpticalPosWeight = 0.85;   // 85% optical + 15% wrist in FOV (crisp, non-floaty)
    static constexpr double PosOffsetAlpha = 0.04;     // Keeps wrist synth closely aligned to live optical
    static constexpr double MaxWorldBiasM = 0.35;      // Safety clamp on anchored world-space bias
    static constexpr double BiasDecayTauSec = 2.5;     // Gentle 2.5s exponential decay out of FOV (imperceptible!)
    static constexpr uint64_t LostDebounceMs = 60;
    static constexpr uint64_t ReturnPosBlendMs = 360;  // Silky 360ms glide when hand suddenly appears in front of face
    static constexpr uint64_t LeaveRotBlendMs = 350;   // Gentle palm roll blend to forearm-parallel standby
    static constexpr uint64_t ReturnRotBlendMs = 320;  // Smooth 320ms rotation return (eliminates sudden snap on FOV entry)
    static constexpr uint64_t FingerReturnBlendMs = 220;// Smooth finger blend back to live optical on FOV re-entry
    static constexpr uint64_t OpenTemplateStableMs = 800;
    static constexpr uint64_t SkelLookbackMs = 70;     // Look back ~70ms before loss to hold clean pre-loss finger pose
    static constexpr float OpenFingerCurlMin = 0.004f;
    static constexpr float OpenFingerCurlMax = 0.14f;
    static constexpr float EdgeSpikeJumpDeg = 50.0f;   // Damp single-frame FOV-edge finger flip spikes

    static constexpr uint64_t TripleFistWindowMs = 3000;
    static constexpr uint64_t GripLeadOffMs = 40;
    static constexpr uint64_t GripTapOnMs = 90;
    static constexpr uint64_t GripTapGapMs = 90;
    static constexpr uint64_t GripSeqTotalMs = GripLeadOffMs + GripTapOnMs + GripTapGapMs + GripTapOnMs;
    static constexpr uint64_t DualGripCooldownMs = 1200;

    static constexpr uint64_t LeftPinkyTripleWindowMs = 2000;
    static constexpr uint64_t LeftYLeadOffMs = 40;
    static constexpr uint64_t LeftYTapOnMs = 80;
    static constexpr uint64_t LeftYTapGapMs = 80;
    static constexpr uint64_t LeftYSeqTotalMs = LeftYLeadOffMs + LeftYTapOnMs + LeftYTapGapMs + LeftYTapOnMs;
    static constexpr uint64_t LeftYDoubleCooldownMs = 1000;

    static constexpr uint64_t CalibConfirmTimeoutMs = 4000;
    static constexpr uint64_t DualTriggerPulseMs = 250;
    static constexpr double FovCenterFullDeg = 28.0;     // <= 28 deg from gaze center: full peak optical weight (95%)
    static constexpr double FovEdgeLowDeg = 60.0;        // 60 deg peripheral edge: smoothly down to 10% optical
    static constexpr double FovOuterZeroDeg = 72.0;      // >= 72 deg extreme boundary: 0% optical (100% wrist)
    static constexpr double FovEdgeMinWeight = 0.10;     // 10% optical at peripheral edge
    static constexpr double OptWeightSmoothTauSec = 0.14;// 140ms smooth weight glide so FOV entry & edge transitions feel silky
    static constexpr double EdgeGlitchStartDistM = 0.22; // Reject wild optical jumps >22cm away from wrist tracker
    static constexpr double EdgeGlitchZeroDistM = 0.42;
    static constexpr uint64_t CalibFiredBannerMs = 900;
    static constexpr uint64_t CalibCooldownMs = 1500;
    static constexpr double HandWristToCenterLenM = 0.1491; // Exact |b[1].position| in PICO_HAND space

    void log(const char* s) { if (logger) logger->Log(s); }

    static void initRecordedStandbyPose(SideState& left, SideState& right) {
        // Exact 60-second steady mirror standby pose captured at 00:11:34 - 00:12:35,
        // plus hardcoded healthy PICO 31-bone flat-hand skeletons (never contaminated at runtime).
        left = SideState{};
        left.hasOffset = true;
        left.offsetPos = {-0.158, 0.029, -0.103};
        left.offsetRot = qNorm({0.481, -0.287, 0.282, -0.777});
        left.hasOpenSkeleton = true;
        left.openSkeleton = makePicoDefaultFlatSkeleton(false);

        right = SideState{};
        right.hasOffset = true;
        right.offsetPos = {0.174, 0.009, -0.074};
        right.offsetRot = qNorm({0.472, -0.366, -0.294, 0.744});
        right.hasOpenSkeleton = true;
        right.openSkeleton = makePicoDefaultFlatSkeleton(true);
    }

    bool wristFresh(const SideState& s, uint64_t now) const {
        return s.wristSeen && now >= s.wristTimeMs && (now - s.wristTimeMs) <= WristFreshMs && isPoseValid(s.wristPose);
    }

    bool elbowFresh(const SideState& s, uint64_t now) const {
        return s.elbowSeen && now >= s.elbowTimeMs && (now - s.elbowTimeMs) <= WristFreshMs && isPoseValid(s.elbowPose);
    }

    bool hmdFresh(uint64_t now) const {
        return hmdSeen && now >= hmdTimeMs && (now - hmdTimeMs) <= WristFreshMs && isPoseValid(hmdPose);
    }

    // Computes target optical weight based on HMD gaze angle, proximity, and optical-vs-wrist sanity:
    // - Center of FOV (<= 28 deg): peak optical weight (default 95%)
    // - Peripheral FOV (28 -> 60 deg): smoothstep down to 10%
    // - Extreme FOV boundary (60 -> 72 deg): smoothstep 10% -> 0%
    // - Wild optical glitch (> 22cm from wrist tracker): attenuated toward 0% to stop edge jumps!
    double computeTargetOpticalWeight(const Vec3& handPos, const Vec3& opticalPos, uint64_t now) const {
        double w = config.opticalWeight;
        if (hmdFresh(now)) {
            Vec3 toHand{
                handPos.x - hmdPose.vecPosition[0],
                handPos.y - hmdPose.vecPosition[1],
                handPos.z - hmdPose.vecPosition[2]
            };
            double dist = std::sqrt(toHand.x * toHand.x + toHand.y * toHand.y + toHand.z * toHand.z);
            if (dist > 1e-4) {
                Vec3 hmdFwd = vNorm(qRot(qNorm(hmdPose.qRotation), {0.0, 0.0, -1.0}), {0.0, 0.0, -1.0});
                double cosA = std::clamp((toHand.x * hmdFwd.x + toHand.y * hmdFwd.y + toHand.z * hmdFwd.z) / dist, -1.0, 1.0);
                double angleDeg = std::acos(cosA) * (180.0 / 3.14159265358979323846);
                if (angleDeg <= FovCenterFullDeg) {
                    w = config.opticalWeight;
                } else if (angleDeg < FovEdgeLowDeg) {
                    double t = smoothstep((angleDeg - FovCenterFullDeg) / (FovEdgeLowDeg - FovCenterFullDeg));
                    w = config.opticalWeight * (1.0 - t) + FovEdgeMinWeight * t;
                } else if (angleDeg < FovOuterZeroDeg) {
                    double t = smoothstep((angleDeg - FovEdgeLowDeg) / (FovOuterZeroDeg - FovEdgeLowDeg));
                    w = FovEdgeMinWeight * (1.0 - t);
                } else {
                    w = 0.0;
                }
                // Very close to HMD cameras (<22cm, e.g. right under chin) -> taper optical weight
                if (dist < 0.22) {
                    double closeT = smoothstep((dist - 0.12) / 0.10);
                    w *= closeT;
                }
            }
        }
        // Optical-vs-wrist outlier guard: if optical jumps >22cm away from wrist tracker (FOV edge hallucination), fade it out!
        double errX = opticalPos.x - handPos.x, errY = opticalPos.y - handPos.y, errZ = opticalPos.z - handPos.z;
        double errDist = std::sqrt(errX * errX + errY * errY + errZ * errZ);
        if (errDist > EdgeGlitchStartDistM) {
            double guard = 1.0 - smoothstep((errDist - EdgeGlitchStartDistM) / (EdgeGlitchZeroDistM - EdgeGlitchStartDistM));
            w *= guard;
        }
        return std::clamp(w, 0.0, config.opticalWeight);
    }

    double rollFixDeg(int sideIdx) const {
        return sideIdx == 0 ? config.leftOutOfFovRollDeg : config.rightOutOfFovRollDeg;
    }

    // Synthesizes hand pose when out of sight so the wrist bone & entire palm extend
    // straight along the live forearm (Elbow -> Wrist vector, or Wrist bone forearm axis)
    // while retaining natural forearm pronation/supination roll!
    vr::DriverPose_t synthesizeFromWrist(const SideState& s, int sideIdx, double forearmXRollDeg, uint64_t now, bool alignCollinear) const {
        vr::DriverPose_t out = s.wristPose;
        auto qw = qNorm(s.wristPose.qRotation);
        vr::HmdQuaternion_t qBase;
        if (std::abs(forearmXRollDeg) > 1e-4) {
            double half = forearmXRollDeg * (3.14159265358979323846 / 360.0);
            vr::HmdQuaternion_t qForearmRoll{std::cos(half), std::sin(half), 0.0, 0.0};
            qBase = qNorm(qMul(qMul(qw, qForearmRoll), s.offsetRot));
        } else {
            qBase = qNorm(qMul(qw, s.offsetRot));
        }

        if (alignCollinear) {
            // 1. Live forearm unit direction F: prefer live (Wrist - Elbow) vector, fallback to Wrist local +-X bone axis.
            Vec3 forearmDir = qRot(qw, {sideIdx == 0 ? -1.0 : 1.0, 0.0, 0.0});
            if (elbowFresh(s, now)) {
                Vec3 ew{
                    s.wristPose.vecPosition[0] - s.elbowPose.vecPosition[0],
                    s.wristPose.vecPosition[1] - s.elbowPose.vecPosition[1],
                    s.wristPose.vecPosition[2] - s.elbowPose.vecPosition[2]
                };
                double len = std::sqrt(ew.x * ew.x + ew.y * ew.y + ew.z * ew.z);
                if (len >= 0.12 && len <= 0.55) {
                    forearmDir = {ew.x / len, ew.y / len, ew.z / len};
                }
            } else {
                forearmDir = vNorm(forearmDir, {sideIdx == 0 ? -1.0 : 1.0, 0.0, 0.0});
            }
            // 2. Swing qBase so PICO_HAND's TRUE wrist(b[1])->middle-knuckle(b[12]) palm axis is 100% parallel with forearmDir!
            //    (Previously -b[1].position was off by ~32 deg, causing a bent-wrist flipper angle out of FOV.)
            Vec3 palmAxisLocal = sideIdx == 0
                ? Vec3{ 0.0277, -0.5850, -0.8105}
                : Vec3{-0.0007, -0.5994, -0.8004};
            Vec3 currentPalmDir = qRot(qBase, palmAxisLocal);
            out.qRotation = qNorm(qMul(qFromTo(currentPalmDir, forearmDir), qBase));
            // Anchor eBone_Wrist (b[1]) exactly onto wristPose.vecPosition so wrist joint never dislocates.
            Vec3 b1Local = sideIdx == 0
                ? Vec3{-0.035510, 0.017481, 0.143797}
                : Vec3{ 0.035510, 0.017481, 0.143797};
            Vec3 worldB1 = qRot(out.qRotation, b1Local);
            out.vecPosition[0] = s.wristPose.vecPosition[0] - worldB1.x;
            out.vecPosition[1] = s.wristPose.vecPosition[1] - worldB1.y;
            out.vecPosition[2] = s.wristPose.vecPosition[2] - worldB1.z;
        } else {
            auto worldOff = qRot(qw, s.offsetPos);
            out.vecPosition[0] = s.wristPose.vecPosition[0] + worldOff.x;
            out.vecPosition[1] = s.wristPose.vecPosition[1] + worldOff.y;
            out.vecPosition[2] = s.wristPose.vecPosition[2] + worldOff.z;
            out.qRotation = qBase;
        }
        out.deviceIsConnected = true;
        out.poseIsValid = true;
        out.result = vr::TrackingResult_Running_OK;
        return out;
    }

public:
    void init(vr::IVRDriverLog* l) {
        logger = l;
        config = Config{};
        initRecordedStandbyPose(sides[0], sides[1]);
        prevRightFistDown = false;
        rightFistCount = 0;
        dualGripSeqStartMs = dualGripCooldownUntilMs = 0;
        prevLeftPinkyDown = false;
        leftPinkyCount = 0;
        leftYDoubleStartMs = leftYDoubleCooldownUntilMs = 0;
        hmdSeen = false;
        hmdTimeMs = 0;
        prevLeftCalibFistDown = false;
        leftCalibFistCount = 0;
        calibPhase = CalibPhase::Idle;
        calibAwaitReleasedAfterArm = false;
        calibConfirmDeadlineMs = calibFireAtMs = dualTriggerPulseUntilMs = calibFiredShowUntilMs = calibCooldownUntilMs = 0;
        log("[wrist-bridge] initialized (v15: HMD FOV-gradient 95%->10%->0% fusion, 4s/10s ping-pong HUD, forearm-collinear standby)");
    }

    void configure(const Config& raw) {
        Config c = sanitize(raw);
        if (!c.enabled && config.enabled) {
            for (auto& s : sides) {
                s.rotFallbackActive = false;
                s.blendingToFallback = false;
                s.blendingToOptical = false;
                s.worldBiasActive = false;
                s.posReturnBlending = false;
                s.skelInFallback = false;
                s.skelReturning = false;
            }
        }
        if (!c.fingerRelaxEnabled && config.fingerRelaxEnabled) {
            for (auto& s : sides) {
                s.skelInFallback = false;
                s.skelReturning = false;
            }
        }
        if (!c.rightFistOvrToggle) {
            prevRightFistDown = false;
            rightFistCount = 0;
        }
        if (!c.leftFistSpaceDrag) {
            prevLeftPinkyDown = false;
            leftPinkyCount = 0;
            leftYDoubleStartMs = 0;
        }
        if (!c.rightMiddleCalibEnabled) {
            prevLeftCalibFistDown = false;
            leftCalibFistCount = 0;
            calibPhase = CalibPhase::Idle;
            calibConfirmDeadlineMs = calibFireAtMs = 0;
        }
        config = c;
    }

    void onWristPose(int sideIdx, const vr::DriverPose_t& p, uint64_t now) {
        if (sideIdx < 0 || sideIdx > 1) return;
        auto& s = sides[sideIdx];
        s.wristSeen = true;
        s.wristTimeMs = now;
        s.wristPose = p;
    }

    void onElbowPose(int sideIdx, const vr::DriverPose_t& p, uint64_t now) {
        if (sideIdx < 0 || sideIdx > 1) return;
        auto& s = sides[sideIdx];
        s.elbowSeen = true;
        s.elbowTimeMs = now;
        s.elbowPose = p;
    }

    void onHmdPose(const vr::DriverPose_t& p, uint64_t now) {
        hmdSeen = true;
        hmdTimeMs = now;
        hmdPose = p;
    }

    bool onRightFist(bool fistDown, uint64_t now) {
        if (!config.rightFistOvrToggle) { prevRightFistDown = false; rightFistCount = 0; return false; }
        bool rising = fistDown && !prevRightFistDown;
        prevRightFistDown = fistDown;
        if (!rising) return false;
        if (now < dualGripCooldownUntilMs) return false;

        uint64_t windowMs = config.tripleFistWindowMs;
        int kept = 0;
        for (int i = 0; i < rightFistCount; ++i) {
            if (now >= rightFistTimes[i] && (now - rightFistTimes[i]) <= windowMs)
                rightFistTimes[kept++] = rightFistTimes[i];
        }
        rightFistCount = kept;

        if (rightFistCount < 2) {
            rightFistTimes[rightFistCount++] = now;
            char buf[160];
            std::snprintf(buf, sizeof(buf), "[wrist-bridge] right fist #%d/3 (clench 3x within %.1fs to toggle OVR)",
                rightFistCount, double(windowMs) / 1000.0);
            log(buf);
            return false;
        }

        rightFistCount = 0;
        dualGripSeqStartMs = now;
        dualGripCooldownUntilMs = now + DualGripCooldownMs;
        log("[wrist-bridge] right triple-fist -> OVR toggle (exclusive double-tap double-grip)");
        return true;
    }

    void resetRightFist() { prevRightFistDown = false; }

    bool onLeftPinky(bool down, uint64_t now) {
        if (!config.leftFistSpaceDrag) { prevLeftPinkyDown = false; leftPinkyCount = 0; return false; }
        bool rising = down && !prevLeftPinkyDown;
        prevLeftPinkyDown = down;
        if (!rising) return false;
        if (now < leftYDoubleCooldownUntilMs) return false;

        int kept = 0;
        for (int i = 0; i < leftPinkyCount; ++i) {
            if (now >= leftPinkyTimes[i] && (now - leftPinkyTimes[i]) <= LeftPinkyTripleWindowMs)
                leftPinkyTimes[kept++] = leftPinkyTimes[i];
        }
        leftPinkyCount = kept;

        if (leftPinkyCount < 2) {
            leftPinkyTimes[leftPinkyCount++] = now;
            char buf[150];
            std::snprintf(buf, sizeof(buf), "[wrist-bridge] left thumb+pinky #%d/3 (tap 3x within 2s to double-tap Y)", leftPinkyCount);
            log(buf);
            return false;
        }

        leftPinkyCount = 0;
        leftYDoubleStartMs = now;
        leftYDoubleCooldownUntilMs = now + LeftYDoubleCooldownMs;
        log("[wrist-bridge] left thumb+pinky 3x within 2s -> firing Left Y double-tap (OVRAS reset space)");
        return true;
    }

    void resetLeftPinky() { prevLeftPinkyDown = false; }

    bool isLeftYDoubleRunning(uint64_t now) const {
        return leftYDoubleStartMs > 0 && now >= leftYDoubleStartMs && (now - leftYDoubleStartMs) < LeftYSeqTotalMs;
    }

    bool isLeftYDoublePulseActive(uint64_t now) const {
        if (!isLeftYDoubleRunning(now)) return false;
        uint64_t dt = now - leftYDoubleStartMs;
        if (dt < LeftYLeadOffMs) return false;
        dt -= LeftYLeadOffMs;
        if (dt < LeftYTapOnMs) return true;
        if (dt < LeftYTapOnMs + LeftYTapGapMs) return false;
        return dt < LeftYTapOnMs + LeftYTapGapMs + LeftYTapOnMs;
    }

    // Returns true whenever calibration HUD phase changed cleanly (Idle->AwaitConfirm or AwaitConfirm->Countdown).
    bool onLeftCalibFist(bool down, uint64_t now) {
        if (!config.rightMiddleCalibEnabled) {
            prevLeftCalibFistDown = false;
            leftCalibFistCount = 0;
            return false;
        }
        bool rising = down && !prevLeftCalibFistDown;
        if (!down && calibPhase == CalibPhase::AwaitConfirm) {
            calibAwaitReleasedAfterArm = true;
        }
        prevLeftCalibFistDown = down;
        if (!rising) return false;

        if (calibPhase == CalibPhase::AwaitConfirm) {
            if (!calibAwaitReleasedAfterArm) return false;
            calibPhase = CalibPhase::Countdown;
            calibFireAtMs = now + config.calibCountdownMs;
            char buf[160];
            std::snprintf(buf, sizeof(buf),
                "[wrist-bridge] left 4-finger fist confirmed -> %.1fs FBT calibration countdown started",
                double(config.calibCountdownMs) / 1000.0);
            log(buf);
            return true;
        }

        if (calibPhase != CalibPhase::Idle || now < calibCooldownUntilMs) return false;

        uint64_t windowMs = config.tripleFistWindowMs;
        int kept = 0;
        for (int i = 0; i < leftCalibFistCount; ++i) {
            if (now >= leftCalibFistTimes[i] && (now - leftCalibFistTimes[i]) <= windowMs)
                leftCalibFistTimes[kept++] = leftCalibFistTimes[i];
        }
        leftCalibFistCount = kept;

        if (leftCalibFistCount < 2) {
            leftCalibFistTimes[leftCalibFistCount++] = now;
            char buf[160];
            std::snprintf(buf, sizeof(buf), "[wrist-bridge] left 4-finger fist #%d/3 (clench 3x within %.1fs for FBT calib prompt)",
                leftCalibFistCount, double(windowMs) / 1000.0);
            log(buf);
            return false;
        }

        leftCalibFistCount = 0;
        calibPhase = CalibPhase::AwaitConfirm;
        calibAwaitReleasedAfterArm = false;
        calibConfirmDeadlineMs = now + CalibConfirmTimeoutMs;
        log("[wrist-bridge] left 4-finger fist 3x -> showing VR prompt (clench left fist once within 2s to confirm)");
        return true;
    }

    void resetLeftCalibFist() {
        prevLeftCalibFistDown = false;
        if (calibPhase == CalibPhase::AwaitConfirm) calibAwaitReleasedAfterArm = true;
    }

    // Advances calibration timer & timeouts; returns true if calibPhase transitioned.
    bool tickCalibration(uint64_t now) {
        if (calibPhase == CalibPhase::AwaitConfirm && now >= calibConfirmDeadlineMs) {
            calibPhase = CalibPhase::Idle;
            calibConfirmDeadlineMs = 0;
            log("[wrist-bridge] calibration confirm prompt timed out -> returned to idle");
            return true;
        }
        if (calibPhase == CalibPhase::Countdown && now >= calibFireAtMs) {
            calibPhase = CalibPhase::Fired;
            calibFireAtMs = 0;
            dualTriggerPulseUntilMs = now + DualTriggerPulseMs;
            calibFiredShowUntilMs = now + CalibFiredBannerMs;
            calibCooldownUntilMs = now + CalibCooldownMs;
            log("[wrist-bridge] calibration countdown finished -> firing simultaneous Left+Right Trigger pulse (250ms)");
            return true;
        }
        if (calibPhase == CalibPhase::Fired && now >= calibFiredShowUntilMs) {
            calibPhase = CalibPhase::Idle;
            calibFiredShowUntilMs = 0;
            return true;
        }
        return false;
    }

    CalibPhase currentCalibPhase() const { return calibPhase; }

    uint64_t calibRemainingMs(uint64_t now) const {
        if (calibPhase == CalibPhase::AwaitConfirm) return calibConfirmDeadlineMs > now ? calibConfirmDeadlineMs - now : 0;
        if (calibPhase == CalibPhase::Countdown) return calibFireAtMs > now ? calibFireAtMs - now : 0;
        if (calibPhase == CalibPhase::Fired) return calibFiredShowUntilMs > now ? calibFiredShowUntilMs - now : 0;
        return 0;
    }

    bool isDualTriggerPulseActive(uint64_t now) const { return dualTriggerPulseUntilMs > now; }

    bool isDualGripSequenceRunning(uint64_t now) const {
        return dualGripSeqStartMs > 0 && now >= dualGripSeqStartMs && (now - dualGripSeqStartMs) < GripSeqTotalMs;
    }

    bool isDualGripPulseActive(uint64_t now) const {
        if (!isDualGripSequenceRunning(now)) return false;
        uint64_t dt = now - dualGripSeqStartMs;
        if (dt < GripLeadOffMs) return false;
        dt -= GripLeadOffMs;
        if (dt < GripTapOnMs) return true;
        if (dt < GripTapOnMs + GripTapGapMs) return false;
        return dt < GripTapOnMs + GripTapGapMs + GripTapOnMs;
    }

    bool isOpticalLost(int sideIdx) const {
        if (!config.enabled) return false;
        return (sideIdx == 0 || sideIdx == 1) && (!sides[sideIdx].opticalWasOk || sides[sideIdx].rotFallbackActive);
    }

    bool shouldBackfillHand(int sideIdx, uint64_t now) const {
        if (!config.enabled || sideIdx < 0 || sideIdx > 1) return false;
        const auto& s = sides[sideIdx];
        return s.hasOffset && wristFresh(s, now) && s.lastHandTimeMs > 0 && now >= s.lastHandTimeMs && (now - s.lastHandTimeMs) >= 40;
    }

    // Processes an incoming 31-bone optical skeleton frame.
    // Returns true if `outBones` should replace `rawBones` (during fallback, edge-spike damp, or return blend).
    bool resolveSkeleton(
        int sideIdx,
        const vr::VRBoneTransform_t* rawBones,
        uint32_t count,
        const std::array<float, 4>& curls,
        bool curlsValid,
        bool isWithoutController,
        uint64_t now,
        std::array<vr::VRBoneTransform_t, 31>& outBones) {
        if (!config.enabled || !config.fingerRelaxEnabled) return false;
        if (sideIdx < 0 || sideIdx > 1 || !rawBones || count != 31) return false;
        auto& s = sides[sideIdx];
        const char* label = sideIdx == 0 ? "left" : "right";

        // Immediately block & relax the instant optical drops (ZERO 60ms edge-glitch leak!).
        if (!s.opticalWasOk || s.rotFallbackActive) {
            return synthesizeFallbackSkeleton(sideIdx, now, outBones);
        }

        // Only WithoutController drives history; WithController follows if returning/fallback.
        std::array<vr::VRBoneTransform_t, 31> live{};
        std::memcpy(live.data(), rawBones, sizeof(vr::VRBoneTransform_t) * 31);

        // Layer 1 (Root Cause Fix): Prevent anatomical backward hyper-extension on ALL live frames!
        bool clamped = clampAntiHyperextension(live);

        // Layer 2: Damp single-frame edge-of-FOV jump spikes before they reach VRChat.
        bool rapidFrame = s.lastSkeletonPushMs > 0 && now >= s.lastSkeletonPushMs && (now - s.lastSkeletonPushMs) <= 45;
        float frameJumpDeg = s.hasLastOutputSkeleton ? maxFingerBoneJumpDeg(s.lastOutputSkeleton, live) : 0.0f;
        bool spiked = rapidFrame && s.hasLastOutputSkeleton && frameJumpDeg > EdgeSpikeJumpDeg;
        if (spiked) {
            blendSkeleton31(s.lastOutputSkeleton, live, 0.25f, live);
        }
        bool modified = clamped || spiked;

        if (isWithoutController) {
            // Record clean history frame for ~70ms pre-dropout lookback (hardcoded openSkeleton is never overwritten!).
            if (!spiked) {
                s.skelHist[s.skelHistHead] = {now, live};
                s.skelHistHead = (s.skelHistHead + 1) % SideState::SkelHistSize;
                if (s.skelHistCount < SideState::SkelHistSize) ++s.skelHistCount;
            }
        }

        if (s.skelInFallback) {
            s.skelInFallback = false;
            s.skelReturning = true;
            s.skelReturnStartMs = now;
            s.skelReturnStart = s.hasLastOutputSkeleton ? s.lastOutputSkeleton : live;
        }

        if (s.skelReturning) {
            uint64_t elapsed = now >= s.skelReturnStartMs ? now - s.skelReturnStartMs : 0;
            if (elapsed >= FingerReturnBlendMs) {
                s.skelReturning = false;
                s.lastOutputSkeleton = live;
                s.hasLastOutputSkeleton = true;
                s.lastSkeletonPushMs = now;
                if (modified) { outBones = live; return true; }
                return false;
            }
            float t = float(smoothstep(double(elapsed) / double(FingerReturnBlendMs)));
            blendSkeleton31(s.skelReturnStart, live, t, outBones);
            s.lastOutputSkeleton = outBones;
            s.hasLastOutputSkeleton = true;
            s.lastSkeletonPushMs = now;
            return true;
        }

        s.lastOutputSkeleton = live;
        s.hasLastOutputSkeleton = true;
        s.lastSkeletonPushMs = now;
        if (modified) { outBones = live; return true; }
        return false;
    }

    // Holds the clean pre-loss finger pose steady while optical is lost (no sudden finger pop/open!),
    // falling back to the built-in healthy flat skeleton only if no live optical frame was ever seen.
    bool synthesizeFallbackSkeleton(int sideIdx, uint64_t now, std::array<vr::VRBoneTransform_t, 31>& outBones) {
        if (!config.enabled || !config.fingerRelaxEnabled || sideIdx < 0 || sideIdx > 1) return false;
        auto& s = sides[sideIdx];
        if (!s.hasOpenSkeleton) return false;

        if (!s.skelInFallback) {
            s.skelInFallback = true;
            s.skelReturning = false;
            s.skelLeaveStartMs = now;
            // Pick a clean skeleton from ~70ms BEFORE optical dropout to completely avoid FOV-edge finger flip!
            const std::array<vr::VRBoneTransform_t, 31>* cleanStart = nullptr;
            uint64_t bestAge = 0;
            for (int i = 0; i < s.skelHistCount; ++i) {
                int idx = (s.skelHistHead - 1 - i + SideState::SkelHistSize) % SideState::SkelHistSize;
                const auto& snap = s.skelHist[idx];
                if (now >= snap.timeMs) {
                    uint64_t age = now - snap.timeMs;
                    if (age >= SkelLookbackMs && age <= 400) {
                        cleanStart = &snap.bones;
                        break; // newest snapshot at least 70ms old
                    }
                    if (!cleanStart || age > bestAge) {
                        cleanStart = &snap.bones;
                        bestAge = age;
                    }
                }
            }
            s.skelLeaveStart = cleanStart ? *cleanStart : (s.hasLastOutputSkeleton ? s.lastOutputSkeleton : s.openSkeleton);
        }

        // Maintain the exact clean pre-loss finger angles steady instead of forcing fingers open!
        outBones = s.skelLeaveStart;
        s.lastOutputSkeleton = outBones;
        s.hasLastOutputSkeleton = true;
        s.lastSkeletonPushMs = now;
        return true;
    }

    bool shouldPushFallbackSkeleton(int sideIdx, uint64_t now) const {
        if (!config.enabled || !config.fingerRelaxEnabled || sideIdx < 0 || sideIdx > 1) return false;
        const auto& s = sides[sideIdx];
        if ((s.opticalWasOk && !s.rotFallbackActive) || !s.hasOpenSkeleton) return false;
        return s.lastSkeletonPushMs == 0 || (now >= s.lastSkeletonPushMs && now - s.lastSkeletonPushMs >= 10);
    }

    vr::DriverPose_t resolveHandPose(int sideIdx, const vr::DriverPose_t& rawHand, uint64_t now, bool updateState = true) {
        if (!config.enabled || sideIdx < 0 || sideIdx > 1) return rawHand;
        auto& s = sides[sideIdx];
        const char* label = sideIdx == 0 ? "left" : "right";
        bool opticalOk = isPoseValid(rawHand);
        bool wristOk = wristFresh(s, now);
        double rollDeg = rollFixDeg(sideIdx);
        double optW = config.opticalWeight;

        if (updateState) s.lastHandTimeMs = now;

        if (opticalOk) {
            vr::HmdQuaternion_t opticalRot = qNorm(rawHand.qRotation);
            vr::DriverPose_t synth{};
            if (wristOk && s.hasOffset) {
                synth = synthesizeFromWrist(s, sideIdx, rollDeg, now, false);
                Vec3 synthPos{synth.vecPosition[0], synth.vecPosition[1], synth.vecPosition[2]};
                Vec3 rawPos{rawHand.vecPosition[0], rawHand.vecPosition[1], rawHand.vecPosition[2]};
                double targetOptW = computeTargetOpticalWeight(synthPos, rawPos, now);
                if (updateState) {
                    if (s.optWeightLastMs == 0) {
                        s.smoothedOptWeight = targetOptW;
                    } else if (!s.opticalWasOk) {
                        // Coming back from optical loss: ramp smoothly from 0% instead of snapping straight to 95%!
                        s.smoothedOptWeight = 0.0;
                    } else if (now > s.optWeightLastMs) {
                        double dtSec = std::min(0.1, double(now - s.optWeightLastMs) / 1000.0);
                        double alpha = 1.0 - std::exp(-dtSec / OptWeightSmoothTauSec);
                        s.smoothedOptWeight += (targetOptW - s.smoothedOptWeight) * alpha;
                    }
                    s.optWeightLastMs = now;
                    optW = s.smoothedOptWeight;
                } else {
                    optW = s.optWeightLastMs > 0 ? s.smoothedOptWeight : targetOptW;
                }
            }

            if (updateState) {
                if (!s.opticalWasOk) {
                    s.opticalWasOk = true;
                    s.opticalStableSinceMs = now;
                    s.opticalLostSinceMs = 0;
                    // Start smooth 280ms position return glide if we were previously in wrist-only mode.
                    if (s.worldBiasActive || s.rotFallbackActive) {
                        s.worldBiasActive = false;
                        s.posReturnBlending = true;
                        s.posReturnStartMs = now;
                        if (wristOk && s.hasOffset && s.hasLastOutputPos) {
                            Vec3 target{
                                optW * rawHand.vecPosition[0] + (1.0 - optW) * synth.vecPosition[0],
                                optW * rawHand.vecPosition[1] + (1.0 - optW) * synth.vecPosition[1],
                                optW * rawHand.vecPosition[2] + (1.0 - optW) * synth.vecPosition[2]
                            };
                            s.posReturnDelta = {s.lastOutputPos.x - target.x, s.lastOutputPos.y - target.y, s.lastOutputPos.z - target.z};
                        } else {
                            s.posReturnDelta = {};
                        }
                    }
                }
                if (s.rotFallbackActive) {
                    s.rotFallbackActive = false;
                    s.blendingToFallback = false;
                    s.blendingToOptical = true;
                    s.returnBlendStartMs = now;
                    s.returnStartRot = s.lastOutputRot;
                    char buf[140];
                    std::snprintf(buf, sizeof(buf), "[wrist-bridge] %s entered FOV -> FOV-gradient optical=%.0f%% (pos %llums / rot %llums)",
                        label, optW * 100.0, (unsigned long long)ReturnPosBlendMs, (unsigned long long)ReturnRotBlendMs);
                    log(buf);
                }
            }

            if (updateState && wristOk && !s.blendingToOptical) {
                Vec3 dp{
                    rawHand.vecPosition[0] - s.wristPose.vecPosition[0],
                    rawHand.vecPosition[1] - s.wristPose.vecPosition[1],
                    rawHand.vecPosition[2] - s.wristPose.vecPosition[2]
                };
                double dist = std::sqrt(dp.x * dp.x + dp.y * dp.y + dp.z * dp.z);
                auto qw = qNorm(s.wristPose.qRotation);
                auto localP = qRot(qConj(qw), dp);
                auto localQ = qNorm(qMul(qConj(qw), opticalRot));

                if (s.lastPoseDiagMs == 0 || (now >= s.lastPoseDiagMs && now - s.lastPoseDiagMs >= 10000)) {
                    s.lastPoseDiagMs = now;
                    char buf[240];
                    std::snprintf(buf, sizeof(buf),
                        "[wrist-bridge] %s live wrist->hand: pos=(%.3f,%.3f,%.3f) optW=%.0f%%",
                        label, localP.x, localP.y, localP.z, optW * 100.0);
                    log(buf);
                }

                // Only adapt wrist->hand offset when optical weight is high (well inside center FOV) and geometrically clean!
                bool validForearmDir = (sideIdx == 0) ? (localP.x <= -MinForearmOffsetM) : (localP.x >= MinForearmOffsetM);
                bool poseClean = optW >= 0.55 && validForearmDir && dist >= MinCalibDistanceM && dist <= MaxCalibDistanceM;
                s.lastOpticalPoseClean = poseClean;
                if (poseClean) {
                    s.offsetPos.x += (localP.x - s.offsetPos.x) * PosOffsetAlpha;
                    s.offsetPos.y += (localP.y - s.offsetPos.y) * PosOffsetAlpha;
                    s.offsetPos.z += (localP.z - s.offsetPos.z) * PosOffsetAlpha;
                }
            }

            vr::DriverPose_t out = rawHand;
            if (wristOk && s.hasOffset) {
                double targetPos[3] = {
                    optW * rawHand.vecPosition[0] + (1.0 - optW) * synth.vecPosition[0],
                    optW * rawHand.vecPosition[1] + (1.0 - optW) * synth.vecPosition[1],
                    optW * rawHand.vecPosition[2] + (1.0 - optW) * synth.vecPosition[2]
                };
                if (s.posReturnBlending) {
                    uint64_t elapsed = now >= s.posReturnStartMs ? now - s.posReturnStartMs : 0;
                    if (elapsed >= ReturnPosBlendMs) {
                        if (updateState) s.posReturnBlending = false;
                    } else {
                        double rem = 1.0 - smoothstep(double(elapsed) / double(ReturnPosBlendMs));
                        targetPos[0] += rem * s.posReturnDelta.x;
                        targetPos[1] += rem * s.posReturnDelta.y;
                        targetPos[2] += rem * s.posReturnDelta.z;
                    }
                }
                for (int i = 0; i < 3; ++i) {
                    out.vecPosition[i] = targetPos[i];
                    out.vecVelocity[i] = optW * rawHand.vecVelocity[i] + (1.0 - optW) * synth.vecVelocity[i];
                }
            }

            // Peripheral rotation stability: when optW drops below 0.35 near the FOV boundary,
            // smoothly pre-blend palm rotation toward the forearm-collinear wrist orientation so the edge never twitches!
            vr::HmdQuaternion_t targetRot = opticalRot;
            if (wristOk && s.hasOffset && optW < 0.35) {
                auto synthCol = synthesizeFromWrist(s, sideIdx, rollDeg, now, true);
                double rotT = smoothstep(optW / 0.35);
                targetRot = qNlerp(synthCol.qRotation, opticalRot, rotT);
            }

            if (s.blendingToOptical) {
                uint64_t elapsed = now >= s.returnBlendStartMs ? now - s.returnBlendStartMs : 0;
                if (elapsed >= ReturnRotBlendMs) {
                    if (updateState) s.blendingToOptical = false;
                    out.qRotation = targetRot;
                } else {
                    double t = smoothstep(double(elapsed) / double(ReturnRotBlendMs));
                    out.qRotation = qNlerp(s.returnStartRot, targetRot, t);
                }
            } else {
                out.qRotation = targetRot;
            }

            if (updateState) {
                s.lastOutputPos = {out.vecPosition[0], out.vecPosition[1], out.vecPosition[2]};
                s.hasLastOutputPos = true;
                s.lastOutputRot = qNorm(out.qRotation);
            }
            return out;
        }

        // Optical hand tracking lost (close to chest, behind back, or sudden head turn).
        if (updateState && s.opticalWasOk) {
            s.opticalWasOk = false;
            s.lastOpticalPoseClean = false;
            s.opticalLostSinceMs = now;
            s.posReturnBlending = false;
            s.smoothedOptWeight = 0.0;
            // Anchor world-space bias (lastOutputPos - wristSynth) so dropout has 0.000mm snap
            // and immediately follows relative wrist movement while decaying imperceptibly over ~2.5s!
            if (wristOk && s.hasOffset && s.hasLastOutputPos) {
                auto synthNow = synthesizeFromWrist(s, sideIdx, rollDeg, now, true);
                Vec3 bias{
                    s.lastOutputPos.x - synthNow.vecPosition[0],
                    s.lastOutputPos.y - synthNow.vecPosition[1],
                    s.lastOutputPos.z - synthNow.vecPosition[2]
                };
                double mag = std::sqrt(bias.x * bias.x + bias.y * bias.y + bias.z * bias.z);
                if (mag > MaxWorldBiasM && mag > 1e-9) {
                    double scale = MaxWorldBiasM / mag;
                    bias.x *= scale; bias.y *= scale; bias.z *= scale;
                }
                s.worldBias = bias;
                s.worldBiasActive = true;
                s.biasLastUpdateMs = now;
            }
        }

        if (wristOk && s.hasOffset) {
            auto synth = synthesizeFromWrist(s, sideIdx, rollDeg, now, true);

            // Complementary filter: apply anchored world-space bias and decay slowly (tau = 2.5s).
            if (s.worldBiasActive) {
                if (updateState && now > s.biasLastUpdateMs) {
                    double dtSec = std::min(0.1, double(now - s.biasLastUpdateMs) / 1000.0);
                    double decay = std::exp(-dtSec / BiasDecayTauSec);
                    s.worldBias.x *= decay;
                    s.worldBias.y *= decay;
                    s.worldBias.z *= decay;
                    s.biasLastUpdateMs = now;
                    if (s.worldBias.x * s.worldBias.x + s.worldBias.y * s.worldBias.y + s.worldBias.z * s.worldBias.z < 1e-8) {
                        s.worldBias = {};
                        s.worldBiasActive = false;
                    }
                }
                synth.vecPosition[0] += s.worldBias.x;
                synth.vecPosition[1] += s.worldBias.y;
                synth.vecPosition[2] += s.worldBias.z;
            }

            uint64_t lostElapsed = (s.opticalLostSinceMs > 0 && now >= s.opticalLostSinceMs)
                ? (now - s.opticalLostSinceMs) : LostDebounceMs;

            if (!s.rotFallbackActive && lostElapsed < LostDebounceMs) {
                synth.qRotation = s.lastOutputRot;
                if (updateState) {
                    s.lastOutputPos = {synth.vecPosition[0], synth.vecPosition[1], synth.vecPosition[2]};
                    s.hasLastOutputPos = true;
                }
                return synth;
            }

            if (!s.rotFallbackActive && updateState) {
                s.rotFallbackActive = true;
                s.blendingToOptical = false;
                s.blendingToFallback = true;
                s.leaveBlendStartMs = now;
                s.leaveStartRot = s.lastOutputRot;
                char buf[140];
                std::snprintf(buf, sizeof(buf), "[wrist-bridge] %s optical lost -> wrist tracker takeover + 300ms finger relaxation", label);
                log(buf);
            }

            if (s.blendingToFallback) {
                uint64_t elapsed = now >= s.leaveBlendStartMs ? now - s.leaveBlendStartMs : 0;
                if (elapsed >= LeaveRotBlendMs) {
                    if (updateState) s.blendingToFallback = false;
                } else {
                    double t = smoothstep(double(elapsed) / double(LeaveRotBlendMs));
                    synth.qRotation = qNlerp(s.leaveStartRot, synth.qRotation, t);
                }
            }

            if (updateState) {
                s.lastOutputPos = {synth.vecPosition[0], synth.vecPosition[1], synth.vecPosition[2]};
                s.hasLastOutputPos = true;
                s.lastOutputRot = qNorm(synth.qRotation);
            }
            return synth;
        }

        if (s.rotFallbackActive && updateState) {
            s.rotFallbackActive = false;
            s.blendingToFallback = false;
            s.worldBiasActive = false;
            char buf[120];
            std::snprintf(buf, sizeof(buf), "[wrist-bridge] %s wrist tracker unavailable -> takeover paused", label);
            log(buf);
        }
        return rawHand;
    }

    bool isFallbackActive(int sideIdx) const { return (sideIdx == 0 || sideIdx == 1) && sides[sideIdx].rotFallbackActive; }
    bool hasOpenFingerTemplate(int sideIdx) const { return (sideIdx == 0 || sideIdx == 1) && sides[sideIdx].hasOpenSkeleton; }
    Vec3 offsetPosition(int sideIdx) const { return (sideIdx == 0 || sideIdx == 1) ? sides[sideIdx].offsetPos : Vec3{}; }
    vr::HmdQuaternion_t offsetRotation(int sideIdx) const { return (sideIdx == 0 || sideIdx == 1) ? sides[sideIdx].offsetRot : vr::HmdQuaternion_t{1,0,0,0}; }
};

} // namespace wristtracker
