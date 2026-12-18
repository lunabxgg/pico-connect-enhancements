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
    double opticalWeight = 0.85; // [0.50, 0.95]
    bool fingerRelaxEnabled = true;
    double leftOutOfFovRollDeg = 0.0;
    double rightOutOfFovRollDeg = 0.0;
    bool rightFistOvrToggle = true;
    uint64_t tripleFistWindowMs = 3000; // [1000, 5000]
    bool leftFistSpaceDrag = true;
    bool operator==(const Config& b) const {
        return enabled == b.enabled &&
            std::abs(opticalWeight - b.opticalWeight) < 1e-6 &&
            fingerRelaxEnabled == b.fingerRelaxEnabled &&
            leftOutOfFovRollDeg == b.leftOutOfFovRollDeg &&
            rightOutOfFovRollDeg == b.rightOutOfFovRollDeg &&
            rightFistOvrToggle == b.rightFistOvrToggle &&
            tripleFistWindowMs == b.tripleFistWindowMs &&
            leftFistSpaceDrag == b.leftFistSpaceDrag;
    }
};

inline Config sanitize(Config c) {
    c.opticalWeight = std::clamp(c.opticalWeight, 0.50, 0.95);
    c.leftOutOfFovRollDeg = std::clamp(c.leftOutOfFovRollDeg, -180.0, 180.0);
    c.rightOutOfFovRollDeg = std::clamp(c.rightOutOfFovRollDeg, -180.0, 180.0);
    c.tripleFistWindowMs = std::clamp<uint64_t>(c.tripleFistWindowMs, 1000, 5000);
    return c;
}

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

    bool hasOpenSkeleton = false;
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

    static constexpr uint64_t WristFreshMs = 300;
    static constexpr double MinCalibDistanceM = 0.10;
    static constexpr double MaxCalibDistanceM = 0.36;
    static constexpr double MinForearmOffsetM = 0.06;
    static constexpr double OpticalPosWeight = 0.85;   // 85% optical + 15% wrist in FOV (crisp, non-floaty)
    static constexpr double PosOffsetAlpha = 0.04;     // Keeps wrist synth closely aligned to live optical
    static constexpr double MaxWorldBiasM = 0.35;      // Safety clamp on anchored world-space bias
    static constexpr double BiasDecayTauSec = 2.5;     // Gentle 2.5s exponential decay out of FOV (imperceptible!)
    static constexpr uint64_t LostDebounceMs = 60;
    static constexpr uint64_t ReturnPosBlendMs = 280;  // Smooth 280ms glide when returning from behind back / chest
    static constexpr uint64_t LeaveRotBlendMs = 350;   // Gentle palm roll blend to standby pose
    static constexpr uint64_t ReturnRotBlendMs = 150;  // Snappier palm return
    static constexpr uint64_t FingerLeaveBlendMs = 300;// Natural finger relaxation speed (neither snap nor slow)
    static constexpr uint64_t FingerReturnBlendMs = 150;
    static constexpr uint64_t OpenTemplateStableMs = 800; // Ignore startup / FOV-entry frames when capturing open template
    static constexpr uint64_t SkelLookbackMs = 70;        // Look back ~70ms before loss to skip FOV-edge finger hyper-extension
    static constexpr float OpenFingerCurlMin = 0.004f;    // Reject degenerate all-zero startup dummy frames
    static constexpr float OpenFingerCurlMax = 0.14f;
    static constexpr float EdgeSpikeJumpDeg = 50.0f;      // Damp single-frame FOV-edge finger flip spikes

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

    void log(const char* s) { if (logger) logger->Log(s); }

    static void initRecordedStandbyPose(SideState& left, SideState& right) {
        // Exact 60-second steady mirror standby pose captured at 00:11:34 - 00:12:35.
        left = SideState{};
        left.hasOffset = true;
        left.offsetPos = {-0.158, 0.029, -0.103};
        left.offsetRot = qNorm({0.481, -0.287, 0.282, -0.777});

        right = SideState{};
        right.hasOffset = true;
        right.offsetPos = {0.174, 0.009, -0.074};
        right.offsetRot = qNorm({0.472, -0.366, -0.294, 0.744});
    }

    bool wristFresh(const SideState& s, uint64_t now) const {
        return s.wristSeen && now >= s.wristTimeMs && (now - s.wristTimeMs) <= WristFreshMs && isPoseValid(s.wristPose);
    }

    double rollFixDeg(int sideIdx) const {
        return sideIdx == 0 ? config.leftOutOfFovRollDeg : config.rightOutOfFovRollDeg;
    }

    static vr::DriverPose_t synthesizeFromWrist(const SideState& s, double forearmXRollDeg) {
        vr::DriverPose_t out = s.wristPose;
        auto qw = qNorm(s.wristPose.qRotation);
        auto worldOff = qRot(qw, s.offsetPos);
        out.vecPosition[0] = s.wristPose.vecPosition[0] + worldOff.x;
        out.vecPosition[1] = s.wristPose.vecPosition[1] + worldOff.y;
        out.vecPosition[2] = s.wristPose.vecPosition[2] + worldOff.z;
        if (std::abs(forearmXRollDeg) > 1e-4) {
            double half = forearmXRollDeg * (3.14159265358979323846 / 360.0);
            vr::HmdQuaternion_t qForearmRoll{std::cos(half), std::sin(half), 0.0, 0.0};
            out.qRotation = qNorm(qMul(qMul(qw, qForearmRoll), s.offsetRot));
        } else {
            out.qRotation = qNorm(qMul(qw, s.offsetRot));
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
        log("[wrist-bridge] initialized (v12: symmetrical stabilization, wrist+optical fusion, open-finger relaxation, OVR/OVRAS gestures)");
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
        config = c;
    }

    void onWristPose(int sideIdx, const vr::DriverPose_t& p, uint64_t now) {
        if (sideIdx < 0 || sideIdx > 1) return;
        auto& s = sides[sideIdx];
        s.wristSeen = true;
        s.wristTimeMs = now;
        s.wristPose = p;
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

        // Only WithoutController drives template capture & history; WithController follows if returning/fallback.
        std::array<vr::VRBoneTransform_t, 31> live{};
        std::memcpy(live.data(), rawBones, sizeof(vr::VRBoneTransform_t) * 31);

        // Damp single-frame edge-of-FOV outward finger flip spikes before they reach VRChat.
        bool rapidFrame = s.lastSkeletonPushMs > 0 && now >= s.lastSkeletonPushMs && (now - s.lastSkeletonPushMs) <= 45;
        float frameJumpDeg = s.hasLastOutputSkeleton ? maxFingerBoneJumpDeg(s.lastOutputSkeleton, live) : 0.0f;
        bool spiked = rapidFrame && s.hasLastOutputSkeleton && frameJumpDeg > EdgeSpikeJumpDeg;
        if (spiked) {
            blendSkeleton31(s.lastOutputSkeleton, live, 0.25f, live);
        }

        if (isWithoutController) {
            // Capture/refine natural open 5-finger template ONLY when optical has been stably tracked
            // in anatomical range for >= 800ms, never on uninitialized startup or FOV-edge frames!
            bool stableLongEnough = s.lastOpticalPoseClean && s.opticalStableSinceMs > 0 &&
                now >= s.opticalStableSinceMs && (now - s.opticalStableSinceMs) >= OpenTemplateStableMs;
            bool steadyOpen = curlsValid && !spiked && frameJumpDeg < 12.0f &&
                curls[0] >= OpenFingerCurlMin && curls[0] <= OpenFingerCurlMax &&
                curls[1] >= OpenFingerCurlMin && curls[1] <= OpenFingerCurlMax &&
                curls[2] >= OpenFingerCurlMin && curls[2] <= OpenFingerCurlMax &&
                curls[3] >= OpenFingerCurlMin && curls[3] <= OpenFingerCurlMax;
            if (stableLongEnough && steadyOpen) {
                if (!s.hasOpenSkeleton) {
                    s.openSkeleton = live;
                    s.hasOpenSkeleton = true;
                    char buf[160];
                    std::snprintf(buf, sizeof(buf),
                        "[wrist-bridge] %s captured clean open 5-finger template (curls=%.2f,%.2f,%.2f,%.2f)",
                        label, curls[0], curls[1], curls[2], curls[3]);
                    log(buf);
                } else {
                    std::array<vr::VRBoneTransform_t, 31> refined{};
                    blendSkeleton31(s.openSkeleton, live, 0.05f, refined);
                    s.openSkeleton = refined;
                }
            }

            // Record clean history frame for ~70ms pre-dropout lookback (skips FOV-edge flip frames!).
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
                if (spiked) { outBones = live; return true; }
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
        if (spiked) { outBones = live; return true; }
        return false;
    }

    // Generates the smoothly-relaxed open-finger 31-bone skeleton while optical is lost.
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

        uint64_t elapsed = now >= s.skelLeaveStartMs ? now - s.skelLeaveStartMs : 0;
        if (elapsed >= FingerLeaveBlendMs) {
            outBones = s.openSkeleton;
        } else {
            float t = float(smoothstep(double(elapsed) / double(FingerLeaveBlendMs)));
            blendSkeleton31(s.skelLeaveStart, s.openSkeleton, t, outBones);
        }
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
                            auto synthNow = synthesizeFromWrist(s, rollDeg);
                            Vec3 target{
                                optW * rawHand.vecPosition[0] + (1.0 - optW) * synthNow.vecPosition[0],
                                optW * rawHand.vecPosition[1] + (1.0 - optW) * synthNow.vecPosition[1],
                                optW * rawHand.vecPosition[2] + (1.0 - optW) * synthNow.vecPosition[2]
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
                    std::snprintf(buf, sizeof(buf), "[wrist-bridge] %s entered FOV -> blending to %.0f%% optical (pos %llums / rot %llums)",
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
                        "[wrist-bridge] %s live wrist->hand: pos=(%.3f,%.3f,%.3f) q=(%.3f,%.3f,%.3f,%.3f)",
                        label, localP.x, localP.y, localP.z, localQ.w, localQ.x, localQ.y, localQ.z);
                    log(buf);
                }

                bool validForearmDir = (sideIdx == 0) ? (localP.x <= -MinForearmOffsetM) : (localP.x >= MinForearmOffsetM);
                bool poseClean = validForearmDir && dist >= MinCalibDistanceM && dist <= MaxCalibDistanceM;
                s.lastOpticalPoseClean = poseClean;
                if (poseClean) {
                    s.offsetPos.x += (localP.x - s.offsetPos.x) * PosOffsetAlpha;
                    s.offsetPos.y += (localP.y - s.offsetPos.y) * PosOffsetAlpha;
                    s.offsetPos.z += (localP.z - s.offsetPos.z) * PosOffsetAlpha;
                }
            }

            vr::DriverPose_t out = rawHand;
            if (wristOk && s.hasOffset) {
                auto synth = synthesizeFromWrist(s, rollDeg);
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

            if (s.blendingToOptical) {
                uint64_t elapsed = now >= s.returnBlendStartMs ? now - s.returnBlendStartMs : 0;
                if (elapsed >= ReturnRotBlendMs) {
                    if (updateState) s.blendingToOptical = false;
                    out.qRotation = opticalRot;
                } else {
                    double t = smoothstep(double(elapsed) / double(ReturnRotBlendMs));
                    out.qRotation = qNlerp(s.returnStartRot, opticalRot, t);
                }
            } else {
                out.qRotation = opticalRot;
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
            // Anchor world-space bias (lastOutputPos - wristSynth) so dropout has 0.000mm snap
            // and immediately follows relative wrist movement while decaying imperceptibly over ~2.5s!
            if (wristOk && s.hasOffset && s.hasLastOutputPos) {
                auto synthNow = synthesizeFromWrist(s, rollDeg);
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
            auto synth = synthesizeFromWrist(s, rollDeg);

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
