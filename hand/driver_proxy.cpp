#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "gesture_math.h"
#include <cstring>
#include <cstdio>
#include <mutex>
#include <string>
#include <unordered_map>
#include <memory>
#include <atomic>
#include <cwchar>

using namespace vr;
using Handle=VRInputComponentHandle_t;
using Container=PropertyContainerHandle_t;
#include "hand_ray_properties.h"
#include "hand_ray_pose.h"
#include "click_stabilizer.h"
#include "palm_gesture.h"
#include "hand_pose_filter.h"
#include "wrist_tracker.h"
#ifdef GESTURE_TESTING
static uint64_t gestureTestNow=1000;
static uint64_t gestureNow() { return gestureTestNow; }
#else
static uint64_t gestureNow() { return GetTickCount64(); }
#endif
#ifdef GESTURE_TESTING
static handfilter::Config testFilterConfig;
#endif
static handfilter::Config readFilterConfig() {
    handfilter::Config c;
#ifdef GESTURE_TESTING
    return handfilter::sanitize(testFilterConfig);
#else
    static std::wstring path=[] {
        HMODULE self=nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(&readFilterConfig),&self);
        wchar_t name[32768]{}; GetModuleFileNameW(self,name,32768);
        std::wstring p(name); auto slash=p.find_last_of(L"\\/");
        return p.substr(0,slash+1)+L"codex-hand-filter.ini";
    }();
    auto number=[&](const wchar_t* key,double fallback) {
        wchar_t value[80]{}; GetPrivateProfileStringW(L"HandFilter",key,L"",value,80,path.c_str());
        if(!value[0]) return fallback;
        wchar_t* end=nullptr; double result=std::wcstod(value,&end);
        while(end&&(*end==L' '||*end==L'\t')) ++end;
        return end!=value&&end&&!*end&&std::isfinite(result)?result:fallback;
    };
    c.enabled=GetPrivateProfileIntW(L"HandFilter",L"Enabled",1,path.c_str())!=0;
    c.positionMinCutoff=number(L"PositionMinCutoff",c.positionMinCutoff);
    c.positionBeta=number(L"PositionBeta",c.positionBeta);
    c.rotationMinCutoff=number(L"RotationMinCutoff",c.rotationMinCutoff);
    c.rotationBeta=number(L"RotationBeta",c.rotationBeta);
    c.derivativeCutoff=number(L"DerivativeCutoff",c.derivativeCutoff);
    c.velocityCutoff=number(L"VelocityCutoff",c.velocityCutoff);
    c.maxCutoff=number(L"MaxCutoff",c.maxCutoff);
    return handfilter::sanitize(c);
#endif
}

#include "live_controls.h"
#ifdef GESTURE_TESTING
static wristtracker::Config testWristConfig;
#endif
static wristtracker::Config readWristConfig(bool masterEnabled) {
    wristtracker::Config c;
#ifdef GESTURE_TESTING
    c = testWristConfig;
#else
    ControlsIni ini(driverConfigPath(L"codex-controls.ini"));
    c.enabled = ini.flag(L"WristBridge", L"Enabled", c.enabled);
    double pct = ini.number(L"WristBridge", L"OpticalWeightPercent", c.opticalWeight * 100.0, 50.0, 95.0);
    c.opticalWeight = pct / 100.0;
    c.fingerRelaxEnabled = ini.flag(L"WristBridge", L"FingerRelaxEnabled", c.fingerRelaxEnabled);
    c.leftOutOfFovRollDeg = ini.number(L"WristBridge", L"LeftRollDeg", c.leftOutOfFovRollDeg, -180.0, 180.0);
    c.rightOutOfFovRollDeg = ini.number(L"WristBridge", L"RightRollDeg", c.rightOutOfFovRollDeg, -180.0, 180.0);
    c.rightFistOvrToggle = ini.flag(L"WristBridge", L"RightFistOvrToggle", c.rightFistOvrToggle);
    c.tripleFistWindowMs = uint64_t(ini.number(L"WristBridge", L"TripleFistWindowMs", double(c.tripleFistWindowMs), 1000.0, 5000.0));
    c.leftFistSpaceDrag = ini.flag(L"WristBridge", L"LeftFistSpaceDrag", c.leftFistSpaceDrag);
    c.rightMiddleCalibEnabled = ini.flag(L"WristBridge", L"RightMiddleCalib", c.rightMiddleCalibEnabled);
    double calibSec = ini.number(L"WristBridge", L"CalibDelaySec", double(c.calibCountdownMs) / 1000.0, 2.0, 15.0);
    c.calibCountdownMs = uint64_t(std::llround(calibSec * 1000.0));
#endif
    c = wristtracker::sanitize(c);
    if (!masterEnabled) {
        c.enabled = false;
        c.fingerRelaxEnabled = false;
        c.rightFistOvrToggle = false;
        c.leftFistSpaceDrag = false;
        c.rightMiddleCalibEnabled = false;
    }
    return c;
}

static void launchCalibHudProcess() {
#ifndef GESTURE_TESTING
    wchar_t pf[32768]{};
    if (GetEnvironmentVariableW(L"ProgramFiles", pf, 32768)) {
        std::wstring exe = std::wstring(pf) + L"\\PICO Enhancements\\PicoEnhancements.exe";
        if (GetFileAttributesW(exe.c_str()) != INVALID_FILE_ATTRIBUTES) {
            std::wstring cmd = L"\"" + exe + L"\" --calib-hud";
            STARTUPINFOW si{}; si.cb = sizeof(si);
            PROCESS_INFORMATION pi{};
            if (CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
            }
        }
    }
#endif
}

static void publishCalibHudState(wristtracker::CalibPhase phase, uint64_t remainingMs, uint64_t totalCountdownMs, bool launchApp) {
#ifndef GESTURE_TESTING
    wchar_t local[32768]{};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, 32768)) return;
    std::wstring dir = std::wstring(local) + L"\\PicoHandControl";
    CreateDirectoryW(dir.c_str(), nullptr);
    auto target = dir + L"\\calib-hud.ini", stage = target + L".tmp";
    const wchar_t* phaseStr = phase == wristtracker::CalibPhase::AwaitConfirm ? L"confirm"
        : phase == wristtracker::CalibPhase::Countdown ? L"countdown"
        : phase == wristtracker::CalibPhase::Fired ? L"fired" : L"idle";
    std::wstring apiCandidate = driverConfigPath(L"..\\..\\..\\openvr_api.dll");
    wchar_t apiFull[32768]{};
    DWORD nFull = GetFullPathNameW(apiCandidate.c_str(), 32768, apiFull, nullptr);
    std::wstring wide = L"[CalibHud]\r\nPhase=" + std::wstring(phaseStr) +
        L"\r\nRemainingMs=" + std::to_wstring(remainingMs) +
        L"\r\nTotalCountdownMs=" + std::to_wstring(totalCountdownMs) +
        L"\r\nProcessId=" + std::to_wstring(GetCurrentProcessId()) +
        L"\r\nOpenVrApi=" + (nFull > 0 && nFull < 32768 ? std::wstring(apiFull) : apiCandidate) + L"\r\n";
    int n = WideCharToMultiByte(CP_UTF8, 0, wide.data(), int(wide.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return;
    std::string data(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), int(wide.size()), data.data(), n, nullptr, nullptr);
    HANDLE file = CreateFileW(stage.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        bool ok = WriteFile(file, data.data(), DWORD(data.size()), &written, nullptr) && written == data.size();
        CloseHandle(file);
        if (ok) MoveFileExW(stage.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING);
    }
    if (launchApp) launchCalibHudProcess();
#else
    (void)phase; (void)remainingMs; (void)totalCountdownMs; (void)launchApp;
#endif
}

enum class Side { Unknown, Other, Hmd, Left, Right, LeftWrist, RightWrist, LeftElbow, RightElbow };
enum class Kind { Boolean, Scalar, Skeleton };
struct Component { Container container; std::string path; Kind kind; };
struct Hand {
    Container container=0;
    Handle rayPose=0;
    bool rayAttempted=false,rayFault=false;
    DriverPose_t latestPose{},rawPose{}; // Published output and latest raw source.
    uint32_t deviceIndex=k_unTrackedDeviceIndexInvalid;
    bool havePose=false,poseDirty=false; // poseDirty: last output differed from the live pose
    clickstab::Stabilizer stab;
    handfilter::PoseFilter filter;
    bool filterAnnounced=false;
    Side side=Side::Unknown;
    bool poseValid=false, systemOut=false, gripOut=false, triggerOut=false, yOut=false;
    bool gestureGrip=false, gestureTrigger=false, gestureY=false, leftStabPinch=false;
    bool nativeSystem=false,nativeSystemTouch=false;
    uint64_t poseTime=0, skeletonTime=0, withoutTime=0, lastStatus=0;
    Handle system=0, systemTouch=0, grip=0, gripClick=0, gripTouch=0;
    Handle trigger=0, triggerClick=0, triggerTouch=0, yClick=0, yTouch=0, skeletonHandle=0;
    gestures::FourFingerGrip fist;
    gestures::FourFingerGrip ovrFullFist;
    gestures::PinkyPinch pinkyPinch;
    gestures::IndexPinch pinch;
    gestures::PalmUpGate palmGate;
    uint64_t lastPalmLog=0;
    std::array<float,4> curls{};
};

class GestureEngine {
    std::recursive_mutex mutex;
    std::unordered_map<Container,Hand> hands;
    std::unordered_map<Handle,Component> components;
    IVRProperties* properties=nullptr;
    IVRDriverLog* logger=nullptr;
    IVRDriverInput* input=nullptr;
    IVRServerDriverHost* poseHost=nullptr;
    DriverInput004* poseInput=nullptr;
    HandRayProperties* rayProperties=nullptr;
    bool stopping=false,calibHudPrewarmed=false;
    LiveControls controls;
    handfilter::Config filterConfig;
    wristtracker::Config wristConfig;
    wristtracker::Bridge wristBridge;
    uint64_t engineInitTime=0,lastConfigRead=0,lastStatusWrite=0,lastCalibHudWrite=0;
    double pitch() const { return controls.enabled&&controls.tiltEnabled?controls.tiltDegrees:0; }
    static bool isHand(const Hand& h) { return h.side==Side::Left||h.side==Side::Right; }
    bool stabilizing(Side side) const {
        if (!controls.enabled || !controls.clickStabilize) return false;
        return side==Side::Right ? controls.rightTrigger : (side==Side::Left);
    }
    bool fresh(const Hand& h,uint64_t now) const { return h.poseValid && now-h.poseTime<=300; }
    void log(const char* text) { if (logger) logger->Log(text); }
    void logFilterConfig() {
        char line[300];
        std::snprintf(line,sizeof(line),"[codex-hand-filter] %s; position cutoff=%.2fHz beta=%.2f; rotation cutoff=%.2fHz beta=%.2f; derivative=%.2fHz velocity=%.2fHz; hand devices only",
            filterConfig.enabled?"enabled":"disabled",filterConfig.positionMinCutoff,filterConfig.positionBeta,
            filterConfig.rotationMinCutoff,filterConfig.rotationBeta,filterConfig.derivativeCutoff,filterConfig.velocityCutoff);
        log(line);
    }
    void identify(Container c,Hand& h) {
        h.container=c;
        if (h.side!=Side::Unknown || !properties) return;
        char serial[256]{};
        PropertyRead_t r{}; r.prop=Prop_SerialNumber_String; r.pvBuffer=serial; r.unBufferSize=sizeof(serial);
        auto error=properties->ReadPropertyBatch(c,&r,1);
        if (error!=TrackedProp_Success||r.eError!=TrackedProp_Success||!serial[0]) return;
        serial[255]=0;
        if (std::strcmp(serial,"PICO_HAND_LEFT")==0) h.side=Side::Left;
        else if (std::strcmp(serial,"PICO_HAND_RIGHT")==0) h.side=Side::Right;
        else if (std::strcmp(serial,"PICO_HMD")==0) h.side=Side::Hmd;
        else if (std::strcmp(serial,"LeftWrist")==0) h.side=Side::LeftWrist;
        else if (std::strcmp(serial,"RightWrist")==0) h.side=Side::RightWrist;
        else if (std::strcmp(serial,"LeftElbow")==0) h.side=Side::LeftElbow;
        else if (std::strcmp(serial,"RightElbow")==0) h.side=Side::RightElbow;
        else h.side=Side::Other;
        if (isHand(h) || h.side==Side::Hmd || h.side==Side::LeftWrist || h.side==Side::RightWrist || h.side==Side::LeftElbow || h.side==Side::RightElbow) {
            char line[320]; std::snprintf(line,sizeof(line),"[codex-gestures] registered %s container=%llu",serial,(unsigned long long)c); log(line);
        }
    }
    void ensureRay(Hand& h) {
        if(h.side!=Side::Right||h.rayAttempted||!poseInput||!rayProperties||!rayProperties->canLock(h.container)) return;
        h.rayAttempted=true;
        auto e=poseInput->CreatePoseComponent(h.container,"/pose/tip",&h.rayPose);
        auto tip=handray::staticTip();
        if(e==VRInputError_None&&h.rayPose) e=poseInput->UpdatePoseComponent(h.rayPose,&tip,0);
        if(e!=VRInputError_None||!h.rayPose) {
            h.rayPose=0;
            char line[200]; std::snprintf(line,sizeof(line),"[codex-hand-ray] /pose/tip unavailable (input error=%d); existing hand ray retained",int(e)); log(line);
        } else log("[codex-hand-ray] standard /pose/tip registered with the original static tip");
    }
    void publishRay(Hand& h) {
        if(!h.rayPose) return;
        auto tip=handray::staticTip();
        auto error=poseInput->UpdatePoseComponent(h.rayPose,&tip,0);
        if(error!=VRInputError_None) {
            if(!h.rayFault) log("[codex-hand-ray] static tip update rejected; device pose ray remains available");
            h.rayFault=true;
        }
    }
    void publishHandPose(Hand& h,uint64_t now) {
        if(!poseHost||!h.havePose||h.deviceIndex==k_unTrackedDeviceIndexInvalid||!isHand(h)) return;
        auto out=h.latestPose;
        if(!fresh(h,now)) { out.poseIsValid=false; h.stab.reset(); }
        out=h.stab.apply(out,now);
        h.poseDirty=h.stab.active();
        out.poseTimeOffset-=double(now-h.poseTime)/1000;
        poseHost->TrackedDevicePoseUpdated(h.deviceIndex,out,sizeof(out));
    }
    void system(Hand& h,bool down) {
        if (!h.system||h.systemOut==down) return;
        bool nativeAllowed=!controls.enabled||!controls.blockOtherDashboard;
        auto e=input->UpdateBooleanComponent(h.system,down||(nativeAllowed&&h.nativeSystem),0);
        if (h.systemTouch) input->UpdateBooleanComponent(h.systemTouch,down||(nativeAllowed&&h.nativeSystemTouch),0);
        if (e==VRInputError_None) {
            h.systemOut=down;
            log(down?"[codex-gestures] left palm-up index pinch: Dashboard press":"[codex-gestures] left palm-up index pinch: Dashboard release");
        }
    }
    void grip(Hand& h,bool down) {
        if ((!h.grip&&!h.gripClick)||h.gripOut==down) return;
        auto e=VRInputError_None;
        if (h.grip) e=input->UpdateScalarComponent(h.grip,down?1.0f:0.0f,0);
        if (h.gripClick) {
            auto ce=input->UpdateBooleanComponent(h.gripClick,down,0);
            if (e==VRInputError_None) e=ce;
        }
        if (h.gripTouch) input->UpdateBooleanComponent(h.gripTouch,down,0);
        if (e==VRInputError_None) {
            h.gripOut=down;
            char line[256]; std::snprintf(line,sizeof(line),"[codex-gestures] %s Grip=%d curls=%.3f,%.3f,%.3f,%.3f",h.side==Side::Left?"left":"right",down,h.curls[0],h.curls[1],h.curls[2],h.curls[3]); log(line);
        }
    }
    void trigger(Hand& h,bool down) {
        if ((!h.trigger&&!h.triggerClick)||h.triggerOut==down) return;
        auto error=VRInputError_None;
        if (h.trigger) error=input->UpdateScalarComponent(h.trigger,down?1.0f:0.0f,0);
        if (h.triggerClick) {
            auto clickError=input->UpdateBooleanComponent(h.triggerClick,down,0);
            if (error==VRInputError_None) error=clickError;
        }
        if (h.triggerTouch) input->UpdateBooleanComponent(h.triggerTouch,down,0);
        if (error==VRInputError_None) {
            h.triggerOut=down;
            char line[160]; std::snprintf(line,sizeof(line),"[codex-gestures] %s Trigger %s",h.side==Side::Left?"left":"right",down?"press":"release"); log(line);
        }
    }
    void syncButtons(Hand& h,uint64_t now) {
        if (!isHand(h)) return;
        bool seqRunning=!stopping&&controls.enabled&&wristBridge.isDualGripSequenceRunning(now);
        bool dualGrip=!stopping&&controls.enabled&&wristBridge.isDualGripPulseActive(now);
        bool dualTrig=!stopping&&controls.enabled&&wristBridge.isDualTriggerPulseActive(now);
        bool gripVal = seqRunning ? dualGrip : (h.gestureGrip && !stopping);
        grip(h, gripVal);
        trigger(h,((h.side==Side::Right&&h.gestureTrigger)||dualTrig)&&!stopping);
        if (h.side==Side::Left) {
            bool ySeq = !stopping && controls.enabled && wristBridge.isLeftYDoubleRunning(now);
            bool yPulse = !stopping && controls.enabled && wristBridge.isLeftYDoublePulseActive(now);
            yButton(h, ySeq ? yPulse : (h.gestureY && !stopping));
        }
    }
    void yButton(Hand& h,bool down) {
        if ((!h.yClick&&!h.yTouch)||h.yOut==down) return;
        auto error=VRInputError_None;
        if (h.yClick) error=input->UpdateBooleanComponent(h.yClick,down,0);
        if (h.yTouch) {
            auto te=input->UpdateBooleanComponent(h.yTouch,down,0);
            if (error==VRInputError_None) error=te;
        }
        if (error==VRInputError_None) {
            h.yOut=down;
            char line[160]; std::snprintf(line,sizeof(line),"[codex-gestures] left thumb+pinky -> OVRAS space drag (/input/y) %s",down?"press":"release"); log(line);
        }
    }
    void release(Hand& h) {
        h.gestureGrip=false; h.gestureTrigger=false; h.gestureY=false; h.leftStabPinch=false;
        system(h,false); grip(h,false); yButton(h,false); h.fist.reset(); h.ovrFullFist.reset(); h.pinkyPinch.reset(); h.pinch.reset(); h.palmGate.reset();
        trigger(h,false);
        if(h.stab.active()) { h.stab.cancel(); h.poseDirty=true; } // next publish returns the live pose
        if (h.trigger) input->UpdateScalarComponent(h.trigger,0,0);
        if (h.triggerClick) input->UpdateBooleanComponent(h.triggerClick,false,0);
        if (h.triggerTouch) input->UpdateBooleanComponent(h.triggerTouch,false,0);
    }
public:
    void init(IVRDriverInput* i,IVRProperties* p,IVRDriverLog* l,DriverInput004* pi=nullptr,HandRayProperties* rp=nullptr,IVRServerDriverHost* ph=nullptr) {
        std::lock_guard<std::recursive_mutex> guard(mutex);
        input=i; properties=p; logger=l; stopping=false; hands.clear(); components.clear();
        poseInput=pi; rayProperties=rp; poseHost=ph;
        filterConfig=readFilterConfig();
        controls=readLiveControls(filterConfig); engineInitTime=lastConfigRead=lastStatusWrite=gestureNow();
        calibHudPrewarmed=false;
        log("[codex-gestures] v28 loaded: forearm-collinear standby, Left Grip, 4-finger OVR & MiddlePinch HUD calibration enabled");
        logFilterConfig();
        wristConfig=readWristConfig(controls.enabled);
        wristBridge.init(l);
        wristBridge.configure(wristConfig);
        publishControlsStatus(controls);
        if(!poseInput) log("[codex-hand-ray] IVRDriverInput_004 unavailable; hand ray uses the original model tip");
    }
    void record(Container c,const char* path,Handle handle,Kind kind) {
        if (!handle||!path) return;
        std::lock_guard<std::recursive_mutex> guard(mutex);
        components[handle]={c,path,kind}; auto& h=hands[c]; identify(c,h);
        if (kind==Kind::Skeleton) { ensureRay(h); h.skeletonHandle=handle; }
        // Record for all containers; identity may not yet be populated during Activate.
        std::string p(path);
        if (p=="/input/system/click") h.system=handle;
        else if (p=="/input/system/touch") h.systemTouch=handle;
        else if (p=="/input/grip/value") h.grip=handle;
        else if (p=="/input/grip/click") h.gripClick=handle;
        else if (p=="/input/grip/touch") h.gripTouch=handle;
        else if (p=="/input/trigger/value") h.trigger=handle;
        else if (p=="/input/trigger/click") h.triggerClick=handle;
        else if (p=="/input/trigger/touch") h.triggerTouch=handle;
        else if (p=="/input/y/click") h.yClick=handle;
        else if (p=="/input/y/touch") h.yTouch=handle;
        if (isHand(h)) { char line[320]; std::snprintf(line,sizeof(line),"[codex-gestures] %s component %s handle=%llu",h.side==Side::Left?"left":"right",path,(unsigned long long)handle); log(line); }
    }
    EVRInputError boolean(Handle handle,bool value,double offset) {
        std::lock_guard<std::recursive_mutex> guard(mutex);
        auto it=components.find(handle);
        if (it==components.end()) return input->UpdateBooleanComponent(handle,value,offset);
        const auto& c=it->second; auto& h=hands[c.container]; identify(c.container,h);
        if (!isHand(h)) return input->UpdateBooleanComponent(handle,value,offset);
        if(handle==h.system) h.nativeSystem=value;
        if(handle==h.systemTouch) h.nativeSystemTouch=value;
        if(!controls.enabled) return input->UpdateBooleanComponent(handle,value,offset);
        // Original hand trigger/system gestures cannot summon Dashboard.
        // Only a left index pinch while its palm faces upward creates a system pulse.
        if (handle==h.system||handle==h.systemTouch) value=(h.side==Side::Left&&h.systemOut)||(!controls.blockOtherDashboard&&value);
        else if (handle==h.gripClick||handle==h.gripTouch) value=h.gripOut&&!stopping;
        else if (handle==h.triggerClick||handle==h.triggerTouch) value=h.triggerOut&&!stopping;
        else if (handle==h.yClick||handle==h.yTouch) value=(h.side==Side::Left&&h.yOut)&&!stopping;
        else value=false;
        return input->UpdateBooleanComponent(handle,value,offset);
    }
    EVRInputError scalar(Handle handle,float value,double offset) {
        std::lock_guard<std::recursive_mutex> guard(mutex);
        auto it=components.find(handle);
        if (it==components.end()) return input->UpdateScalarComponent(handle,value,offset);
        const auto& c=it->second; auto& h=hands[c.container]; identify(c.container,h);
        if (!isHand(h)) return input->UpdateScalarComponent(handle,value,offset);
        if(!controls.enabled) return input->UpdateScalarComponent(handle,value,offset);
        if (handle==h.grip) value=(h.gripOut&&!stopping)?1.0f:0.0f;
        else if (handle==h.trigger) {
            value=(h.triggerOut&&!stopping)?1.0f:0.0f;
        } else value=0;
        return input->UpdateScalarComponent(handle,value,offset);
    }
    EVRInputError skeleton(Handle handle,EVRSkeletalMotionRange range,const VRBoneTransform_t* bones,uint32_t count) {
        std::lock_guard<std::recursive_mutex> guard(mutex);
        auto it=components.find(handle);
        if (it==components.end()||stopping) return input->UpdateSkeletonComponent(handle,range,bones,count);
        auto& h=hands[it->second.container]; identify(it->second.container,h);
        if (!isHand(h)||!controls.enabled) return input->UpdateSkeletonComponent(handle,range,bones,count);
        uint64_t now=gestureNow();
        int sideIdx = h.side==Side::Left ? 0 : 1;
        std::array<float,4> liveCurls{};
        bool liveCurlsValid = (bones && count==31 && gestures::fingerCurls(bones,count,liveCurls));
        bool isWithoutCtrl = (range == VRSkeletalMotionRange_WithoutController);
        std::array<VRBoneTransform_t,31> blendedBones{};
        bool useBlended = wristBridge.resolveSkeleton(sideIdx, bones, count, liveCurls, liveCurlsValid, isWithoutCtrl, now, blendedBones);
        auto result=input->UpdateSkeletonComponent(handle,range,useBlended?blendedBones.data():bones,count);
        ensureRay(h);
        // Both streams are normally identical for PICO hands. Prefer WithoutController;
        // accept WithController only if the other stream is absent for >100 ms.
        if (range==VRSkeletalMotionRange_WithController && h.withoutTime && now-h.withoutTime<100) return result;
        if (range==VRSkeletalMotionRange_WithoutController) h.withoutTime=now;
        if (h.skeletonTime&&now-h.skeletonTime>300) release(h);
        h.skeletonTime=now;
        if (wristBridge.isOpticalLost(sideIdx)) return result;
        if(h.side==Side::Left) {
            bool pinkyDown = false;
            if (wristConfig.leftFistSpaceDrag && result==VRInputError_None && fresh(h,now)) {
                pinkyDown = !stopping && h.pinkyPinch.update(bones, count, now);
                h.gestureY = pinkyDown;
                wristBridge.onLeftPinky(pinkyDown, now);
            } else {
                h.pinkyPinch.reset();
                h.gestureY = false;
                wristBridge.resetLeftPinky();
            }
            bool wantLeftFist = controls.leftGrip || wristConfig.rightMiddleCalibEnabled;
            if (wantLeftFist && result==VRInputError_None && fresh(h,now) && gestures::fingerCurls(bones,count,h.curls)) {
                bool leftGripClosed = controls.leftGrip && h.fist.update(h.curls, now, controls.gripIncludeIndex);
                // Suppress Left Grip while thumb+pinky Y space-drag is held so moving height never grabs objects.
                h.gestureGrip = !stopping && leftGripClosed && !pinkyDown;
                // Left 4-finger full fist 3x -> VR HUD calibration prompt (ALWAYS requires all 4 fingers, independent of gripIncludeIndex!)
                if (wristConfig.rightMiddleCalibEnabled) {
                    bool leftFullFist4 = !stopping && h.ovrFullFist.update(h.curls, now, true);
                    auto prevPhase = wristBridge.currentCalibPhase();
                    if (wristBridge.onLeftCalibFist(leftFullFist4, now)) {
                        auto newPhase = wristBridge.currentCalibPhase();
                        bool launch = (prevPhase == wristtracker::CalibPhase::Idle && newPhase == wristtracker::CalibPhase::AwaitConfirm);
                        publishCalibHudState(newPhase, wristBridge.calibRemainingMs(now), wristConfig.calibCountdownMs, launch);
                        lastCalibHudWrite = now;
                    }
                } else {
                    h.ovrFullFist.reset();
                    wristBridge.resetLeftCalibFist();
                }
            } else {
                h.fist.reset();
                h.ovrFullFist.reset();
                h.gestureGrip = false;
                wristBridge.resetLeftCalibFist();
            }
            syncButtons(h, now);
            float dotUp=0;std::array<gestures::Vec,26> model{};
            gestures::IndexPinchGeometry geometry;
            bool geomOk=result==VRInputError_None&&fresh(h,now)&&h.havePose&&
                gestures::indexPinchGeometry(bones,count,geometry,&model);
            if(stabilizing(Side::Left)) {
                if(geomOk&&geometry.indexDistance>=clickstab::OnsetDistance) h.stab.onsetTime=now;
                bool pinchDown=geomOk&&(h.leftStabPinch?geometry.indexDistance<0.35f:geometry.indexDistance<=0.25f);
                if(pinchDown&&!h.leftStabPinch&&h.stab.press(now)) {
                    publishHandPose(h,now);
                    char line[160]; std::snprintf(line,sizeof(line),"[codex-click] left pinch anchored to pose %llums before press",(unsigned long long)h.stab.lastAnchorAgeMs); log(line);
                }
                if(!pinchDown&&h.leftStabPinch) h.stab.release(now);
                h.leftStabPinch=pinchDown;
            } else {
                h.leftStabPinch=false;
            }
            bool valid=controls.leftDashboard&&geomOk&&gestures::leftPalmUpDot(model,h.rawPose,dotUp);
            bool wasUp=h.palmGate.up,wasPressing=h.pinch.pressing;
            bool palmUp=h.palmGate.update(dotUp,valid,controls.leftPalmUpAngle);
            // Observe opening even when the palm is down, but start the hold
            // only when BOTH the index pinch and upward palm are present.
            bool pulse=h.pinch.update(geometry,now,valid,palmUp?controls.leftHoldMs:UINT64_MAX,true);
            if(!palmUp) {h.pinch.pressing=false;h.pinch.pulseUntil=0;pulse=false;}
            system(h,pulse);
            bool changed=wasUp!=palmUp||wasPressing!=h.pinch.pressing;
            if(valid&&(now-h.lastStatus>5000||(changed&&now-h.lastPalmLog>=250))) {
                h.lastStatus=now;char line[240];
                h.lastPalmLog=now;
                std::snprintf(line,sizeof(line),"[codex-gestures] left palm-up index pinch distance=%.3f palm_up_dot=%.3f accepted=%d armed=%d holding=%d pulse=%d",geometry.indexDistance,dotUp,palmUp,h.pinch.armed,h.pinch.pressing,pulse);log(line);
            }
        } else {
            gestures::IndexPinchGeometry geometry;
            bool valid = controls.rightTrigger && result==VRInputError_None && fresh(h,now) && gestures::indexPinchGeometry(bones,count,geometry);
            // Onset = last frame the thumb and index were still clearly apart.
            if(valid && geometry.indexDistance>=clickstab::OnsetDistance) h.stab.onsetTime=now;
            bool wasHeld = h.gestureTrigger;
            h.pinch.update(geometry,now,valid,0,false,gestures::RelaxedIndex);
            bool trigDown = valid && h.pinch.held;
            if(trigDown && !wasHeld && stabilizing(Side::Right) && h.stab.press(now)) {
                // Publish the anchored pose before the button so the press lands on it.
                publishHandPose(h,now);
                char line[160]; std::snprintf(line,sizeof(line),"[codex-click] right pinch anchored to pose %llums before press",(unsigned long long)h.stab.lastAnchorAgeMs); log(line);
            }
            if(!trigDown && wasHeld) h.stab.release(now);
            h.gestureTrigger = trigDown;
            syncButtons(h,now);
        }
        if (h.side==Side::Right) {
            bool wantFist = controls.rightGrip || wristConfig.rightFistOvrToggle;
            if (wantFist && result==VRInputError_None && fresh(h,now) && gestures::fingerCurls(bones,count,h.curls)) {
                bool gripClosed = controls.rightGrip && h.fist.update(h.curls,now,controls.gripIncludeIndex);
                // OVR 3x fist ALWAYS requires all 4 fingers curled (includeIndex = true), even when gripIncludeIndex is OFF!
                bool fullFist4 = wristConfig.rightFistOvrToggle && h.ovrFullFist.update(h.curls,now,true);
                h.gestureGrip = gripClosed;
                if (wristBridge.onRightFist(fullFist4, now)) {
                    for (auto& item:hands) if (isHand(item.second)) syncButtons(item.second, now);
                } else {
                    syncButtons(h,now);
                }
                if (controls.rightGrip && now-h.lastStatus>5000) {
                    h.lastStatus=now; char line[240];
                    std::snprintf(line,sizeof(line),"[codex-gestures] right skeleton curls=%.3f,%.3f,%.3f,%.3f Grip=%d",h.curls[0],h.curls[1],h.curls[2],h.curls[3],h.gripOut); log(line);
                }
            } else { h.fist.reset(); h.ovrFullFist.reset(); h.gestureGrip=false; wristBridge.resetRightFist(); syncButtons(h,now); }
        }
        return result;
    }
    DriverPose_t pose(uint32_t index,const DriverPose_t& pose,bool query=false) {
        if(!properties) return pose;
        Container c=properties->TrackedDeviceToPropertyContainer(index);
        std::lock_guard<std::recursive_mutex> guard(mutex);
        auto& h=hands[c]; identify(c,h);
        uint64_t now=gestureNow();
        if (h.side==Side::Hmd || index==k_unTrackedDeviceIndex_Hmd) {
            if (!query) wristBridge.onHmdPose(pose, now);
            return pose;
        }
        if (h.side==Side::LeftWrist || h.side==Side::RightWrist) {
            if (!query) wristBridge.onWristPose(h.side==Side::LeftWrist?0:1, pose, now);
            return pose;
        }
        if (h.side==Side::LeftElbow || h.side==Side::RightElbow) {
            if (!query) wristBridge.onElbowPose(h.side==Side::LeftElbow?0:1, pose, now);
            return pose;
        }
        if (!isHand(h)) return pose;
        int sideIdx = h.side==Side::Left ? 0 : 1;
        DriverPose_t effectivePose = wristBridge.resolveHandPose(sideIdx, pose, now, !query);
        h.filter.configure(filterConfig);
        bool filterFresh=h.filter.hasFresh(effectivePose,now);
        // Queries use the same published sample and never advance the filter
        // a second time for one driver sample.
        if(query&&filterFresh) {
            auto snapshot=handray::rotateWholeHand(h.filter.snapshot(now),pitch());
            return h.stab.apply(snapshot,now);
        }
        auto filtered=h.filter.update(effectivePose,now);
        auto adjusted=handray::rotateWholeHand(filtered,pitch());
        bool valid=filtered.deviceIsConnected&&filtered.poseIsValid;
        bool wasValid=h.poseValid;
        h.latestPose=adjusted; h.rawPose=effectivePose; h.deviceIndex=index; h.havePose=true;
        h.poseValid=valid; h.poseTime=now;
        if (!valid && wasValid) release(h);
        if(valid&&filterConfig.enabled&&!h.filterAnnounced) {
            log(h.side==Side::Left?"[codex-hand-filter] processing left hand poses":"[codex-hand-filter] processing right hand poses");
            h.filterAnnounced=true;
        }
        if(h.side==Side::Right&&!stopping) { ensureRay(h); publishRay(h); }
        if(!valid||!stabilizing(h.side)) h.stab.reset();
        else if(!query) h.stab.record(adjusted,now);
        auto out=h.stab.apply(adjusted,now);
        h.poseDirty=h.stab.active();
        return out;
    }
    void submitPose(uint32_t index,const DriverPose_t& raw,IVRServerDriverHost* destination) {
        // Serialize host submissions with gesture callbacks and live reconfiguration.
        std::lock_guard<std::recursive_mutex> guard(mutex);
        auto out=pose(index,raw);
        destination->TrackedDevicePoseUpdated(index,out,sizeof(out));
        // If a wrist tracker updated while its paired optical hand stopped sending frames,
        // synthesize and publish a hand pose so SteamVR never freezes the hand.
        if (properties) {
            Container c=properties->TrackedDeviceToPropertyContainer(index);
            auto it=hands.find(c);
            if (it!=hands.end() && (it->second.side==Side::LeftWrist || it->second.side==Side::RightWrist)) {
                int sideIdx = it->second.side==Side::LeftWrist ? 0 : 1;
                uint64_t now = gestureNow();
                if (wristBridge.shouldBackfillHand(sideIdx, now)) {
                    Side targetSide = sideIdx==0 ? Side::Left : Side::Right;
                    for (auto& item : hands) {
                        auto& hh = item.second;
                        if (hh.side==targetSide && hh.deviceIndex!=k_unTrackedDeviceIndexInvalid) {
                            DriverPose_t lost{};
                            lost.deviceIsConnected=false; lost.poseIsValid=false;
                            lost.result=TrackingResult_Uninitialized;
                            auto handOut = pose(hh.deviceIndex, lost);
                            destination->TrackedDevicePoseUpdated(hh.deviceIndex, handOut, sizeof(handOut));
                            break;
                        }
                    }
                }
            }
        }
    }
    DriverPose_t adjustUnactivated(const DriverPose_t& raw) {
        std::lock_guard<std::recursive_mutex> guard(mutex);
        return handray::rotateWholeHand(raw,pitch());
    }
    void resetPose(uint32_t index) {
        if(!properties||index==k_unTrackedDeviceIndexInvalid) return;
        auto c=properties->TrackedDeviceToPropertyContainer(index);
        std::lock_guard<std::recursive_mutex> guard(mutex);
        auto it=hands.find(c); if(it==hands.end()) return;
        auto& h=it->second; h.filter.reset(); h.stab.reset(); h.poseValid=false;
        if(isHand(h)) release(h);
    }
    void tick() {
        std::lock_guard<std::recursive_mutex> guard(mutex);
        uint64_t now=gestureNow();
        if (!calibHudPrewarmed && controls.enabled && wristConfig.rightMiddleCalibEnabled && now >= engineInitTime + 4000) {
            calibHudPrewarmed = true;
            publishCalibHudState(wristtracker::CalibPhase::Idle, 0, wristConfig.calibCountdownMs, true);
        }
        bool calibChanged = wristBridge.tickCalibration(now);
        auto cPhase = wristBridge.currentCalibPhase();
        if (calibChanged || (cPhase != wristtracker::CalibPhase::Idle && now - lastCalibHudWrite >= 80)) {
            publishCalibHudState(cPhase, wristBridge.calibRemainingMs(now), wristConfig.calibCountdownMs, false);
            lastCalibHudWrite = now;
        }
        if(now-lastConfigRead>=1000) {
            lastConfigRead=now;
            auto nextFilter=readFilterConfig();
            auto nextControls=readLiveControls(nextFilter);
            auto nextWrist=readWristConfig(nextControls.enabled);
            bool wristChanged=!(nextWrist==wristConfig);
            if(wristChanged) {
                if(!nextWrist.leftFistSpaceDrag && wristConfig.leftFistSpaceDrag) {
                    for(auto& item:hands) if(item.second.side==Side::Left) { item.second.pinkyPinch.reset(); item.second.gestureY=false; wristBridge.resetLeftPinky(); yButton(item.second,false); }
                }
                wristConfig=nextWrist;
                wristBridge.configure(wristConfig);
                char line[240];
                std::snprintf(line,sizeof(line),
                    "[wrist-bridge] settings applied: fusion=%d opt=%.0f%% fingerRelax=%d roll=(%.1f,%.1f) ovr=%d(%llums) ovras=%d",
                    wristConfig.enabled?1:0, wristConfig.opticalWeight*100.0, wristConfig.fingerRelaxEnabled?1:0,
                    wristConfig.leftOutOfFovRollDeg, wristConfig.rightOutOfFovRollDeg,
                    wristConfig.rightFistOvrToggle?1:0, (unsigned long long)wristConfig.tripleFistWindowMs,
                    wristConfig.leftFistSpaceDrag?1:0);
                log(line);
            }
            bool controlsChanged=!(nextControls==controls),filterChanged=!(nextFilter==filterConfig);
            bool revisionChanged=nextControls.revision!=controls.revision;
            if(controlsChanged||filterChanged) {
                if(controlsChanged) for(auto& item:hands) if(isHand(item.second)) release(item.second);
                controls=nextControls; filterConfig=nextFilter;
                if(filterChanged) logFilterConfig();
                for(auto& item:hands) {
                    auto& h=item.second; if(!isHand(h)) continue;
                    h.filter.configure(filterConfig); h.filterAnnounced=false; h.stab.reset();
                    bool nativeAllowed=!controls.enabled||!controls.blockOtherDashboard;
                    if(controlsChanged) {
                        // Native values may have been forwarded with the master
                        // switch off, even when the custom output cache is false.
                        if(h.trigger) input->UpdateScalarComponent(h.trigger,0,0);
                        if(h.grip) input->UpdateScalarComponent(h.grip,0,0);
                        for(auto handle:{h.triggerClick,h.triggerTouch,h.gripClick,h.gripTouch,h.yClick,h.yTouch})
                            if(handle) input->UpdateBooleanComponent(handle,false,0);
                        if(h.system) input->UpdateBooleanComponent(h.system,nativeAllowed&&h.nativeSystem,0);
                        if(h.systemTouch) input->UpdateBooleanComponent(h.systemTouch,nativeAllowed&&h.nativeSystemTouch,0);
                    }
                    if(h.havePose&&fresh(h,now)) {
                        h.latestPose=handray::rotateWholeHand(h.filter.update(h.rawPose,h.poseTime),pitch());
                        publishHandPose(h,now);
                    }
                    publishRay(h);
                }
                log("[codex-controls] live settings applied; held custom buttons released before remapping");
            }
            controls.revision=nextControls.revision;
            if(controlsChanged||filterChanged||wristChanged||revisionChanged||now-lastStatusWrite>=3000) {
                publishControlsStatus(controls); lastStatusWrite=now;
            }
        }
        for (auto& item:hands) {
            auto& h=item.second; identify(item.first,h); if (!isHand(h)) continue;
            if(!controls.enabled) continue;
            if (!fresh(h,now)) { if (h.poseValid) release(h); h.poseValid=false; h.filter.reset(); }
            if (h.side==Side::Left) {
                if (now-h.skeletonTime>300) {h.fist.reset();h.ovrFullFist.reset();h.pinkyPinch.reset();h.gestureGrip=false;h.gestureY=false;wristBridge.resetLeftPinky();wristBridge.resetLeftCalibFist();grip(h,false);yButton(h,false);h.pinch.reset();h.palmGate.reset();h.leftStabPinch=false;}
                system(h,!stopping&&fresh(h,now)&&h.palmGate.up&&h.pinch.pulseUntil>now);
            }
            if (h.side==Side::Right && now-h.skeletonTime>300) {
                h.fist.reset(); h.ovrFullFist.reset(); h.pinch.reset(); h.gestureGrip=false; h.gestureTrigger=false;
                wristBridge.resetRightFist();
            }
            syncButtons(h,now);
            int sideIdx = h.side==Side::Left ? 0 : 1;
            if (h.skeletonHandle && wristBridge.shouldPushFallbackSkeleton(sideIdx, now)) {
                std::array<VRBoneTransform_t,31> relaxedBones{};
                if (wristBridge.synthesizeFallbackSkeleton(sideIdx, now, relaxedBones)) {
                    input->UpdateSkeletonComponent(h.skeletonHandle, VRSkeletalMotionRange_WithoutController, relaxedBones.data(), 31);
                    input->UpdateSkeletonComponent(h.skeletonHandle, VRSkeletalMotionRange_WithController, relaxedBones.data(), 31);
                }
            }
            if(h.side==Side::Right) publishRay(h);
            if(h.poseDirty) publishHandPose(h,now);
        }
    }
    void stop() {
        std::lock_guard<std::recursive_mutex> guard(mutex); stopping=true;
        for (auto& item:hands) if (isHand(item.second)) release(item.second);
    }
};
static GestureEngine engine;

// PICO 20.6.5 asked for IVRDriverInput_003; PICO 20.6.7 asks for IVRDriverInput_004.
// _004 keeps the _003 methods first, so one proxy serves both: buttons and skeletons
// go through the gesture engine (native emulation blocked), pose/eye methods pass through.
class InputProxy final : public DriverInput004 {
public:
    IVRDriverInput* real=nullptr;
    DriverInput004* real4=nullptr;
    EVRInputError CreateBooleanComponent(Container c,const char* p,Handle* h) override { auto e=real->CreateBooleanComponent(c,p,h); if(e==VRInputError_None&&h) engine.record(c,p,*h,Kind::Boolean); return e; }
    EVRInputError UpdateBooleanComponent(Handle h,bool b,double t) override { return engine.boolean(h,b,t); }
    EVRInputError CreateScalarComponent(Container c,const char* p,Handle* h,EVRScalarType t,EVRScalarUnits u) override { auto e=real->CreateScalarComponent(c,p,h,t,u); if(e==VRInputError_None&&h) engine.record(c,p,*h,Kind::Scalar); return e; }
    EVRInputError UpdateScalarComponent(Handle h,float v,double t) override { return engine.scalar(h,v,t); }
    EVRInputError CreateHapticComponent(Container c,const char* p,Handle* h) override { return real->CreateHapticComponent(c,p,h); }
    EVRInputError CreateSkeletonComponent(Container c,const char* p,const char* sk,const char* base,EVRSkeletalTrackingLevel l,const VRBoneTransform_t* bones,uint32_t count,Handle* h) override { auto e=real->CreateSkeletonComponent(c,p,sk,base,l,bones,count,h); if(e==VRInputError_None&&h) engine.record(c,p,*h,Kind::Skeleton); return e; }
    EVRInputError UpdateSkeletonComponent(Handle h,EVRSkeletalMotionRange r,const VRBoneTransform_t* b,uint32_t n) override { return engine.skeleton(h,r,b,n); }
    EVRInputError CreatePoseComponent(Container c,const char* p,Handle* h) override { return real4?real4->CreatePoseComponent(c,p,h):VRInputError_InvalidParam; }
    EVRInputError UpdatePoseComponent(Handle h,const HmdMatrix34_t* m,double t) override { return real4?real4->UpdatePoseComponent(h,m,t):VRInputError_InvalidHandle; }
    EVRInputError CreateEyeTrackingComponent(Container c,const char* p,Handle* h) override { return real4?real4->CreateEyeTrackingComponent(c,p,h):VRInputError_InvalidParam; }
    EVRInputError UpdateEyeTrackingComponent(Handle h,const VREyeTrackingData_t* d,double t) override { return real4?real4->UpdateEyeTrackingComponent(h,d,t):VRInputError_InvalidHandle; }
};
static InputProxy inputProxy;

class HandDeviceProxy final : public ITrackedDeviceServerDriver {
    std::atomic<uint32_t> index{k_unTrackedDeviceIndexInvalid};
public:
    ITrackedDeviceServerDriver* real;
    explicit HandDeviceProxy(ITrackedDeviceServerDriver* d):real(d) {}
    EVRInitError Activate(uint32_t i) override {
        index=i; engine.resetPose(i); auto error=real->Activate(i);
        if(error!=VRInitError_None) { engine.resetPose(i); index=k_unTrackedDeviceIndexInvalid; }
        return error;
    }
    void Deactivate() override { real->Deactivate(); engine.resetPose(index.exchange(k_unTrackedDeviceIndexInvalid)); }
    void EnterStandby() override { real->EnterStandby(); }
    void* GetComponent(const char* v) override { return real->GetComponent(v); }
    void DebugRequest(const char* r,char* out,uint32_t n) override { real->DebugRequest(r,out,n); }
    DriverPose_t GetPose() override {
        auto raw=real->GetPose(); auto i=index.load();
        return i==k_unTrackedDeviceIndexInvalid?engine.adjustUnactivated(raw):engine.pose(i,raw,true);
    }
};
class HostProxy final : public IVRServerDriverHost {
    std::mutex deviceMutex;
    std::vector<std::unique_ptr<HandDeviceProxy>> handDevices;
public:
    IVRServerDriverHost* real=nullptr;
    bool TrackedDeviceAdded(const char* s,ETrackedDeviceClass c,ITrackedDeviceServerDriver* d) override {
        ITrackedDeviceServerDriver* forwarded=d;
        if(s&&d&&(std::strcmp(s,"PICO_HAND_LEFT")==0||std::strcmp(s,"PICO_HAND_RIGHT")==0)) {
            auto wrapped=std::make_unique<HandDeviceProxy>(d); forwarded=wrapped.get();
            std::lock_guard<std::mutex> guard(deviceMutex); handDevices.push_back(std::move(wrapped));
        }
        return real->TrackedDeviceAdded(s,c,forwarded);
    }
    void TrackedDevicePoseUpdated(uint32_t i,const DriverPose_t& p,uint32_t n) override {
        if(n==sizeof(DriverPose_t)) engine.submitPose(i,p,real);
        else real->TrackedDevicePoseUpdated(i,p,n);
    }
    void VsyncEvent(double t) override { real->VsyncEvent(t); }
    void VendorSpecificEvent(uint32_t i,EVREventType t,const VREvent_Data_t& d,double o) override { real->VendorSpecificEvent(i,t,d,o); }
    bool IsExiting() override { return real->IsExiting(); }
    bool PollNextEvent(VREvent_t* e,uint32_t n) override { return real->PollNextEvent(e,n); }
    void GetRawTrackedDevicePoses(float t,TrackedDevicePose_t* p,uint32_t n) override { real->GetRawTrackedDevicePoses(t,p,n); }
    void RequestRestart(const char* r,const char* e,const char* a,const char* w) override { real->RequestRestart(r,e,a,w); }
    uint32_t GetFrameTimings(Compositor_FrameTiming* t,uint32_t n) override { return real->GetFrameTimings(t,n); }
    void SetDisplayEyeToHead(uint32_t i,const HmdMatrix34_t& l,const HmdMatrix34_t& r) override { real->SetDisplayEyeToHead(i,l,r); }
    void SetDisplayProjectionRaw(uint32_t i,const HmdRect2_t& l,const HmdRect2_t& r) override { real->SetDisplayProjectionRaw(i,l,r); }
    void SetRecommendedRenderTargetSize(uint32_t i,uint32_t w,uint32_t h) override { real->SetRecommendedRenderTargetSize(i,w,h); }
};
static HostProxy hostProxy;

class ContextProxy final : public IVRDriverContext {
public:
    IVRDriverContext* real=nullptr;
    IVRDriverLog* logger=nullptr;
    bool logged003=false,logged004=false;
    void* GetGenericInterface(const char* version,EVRInitError* error) override {
        if (version&&std::strcmp(version,IVRDriverInput_Version)==0) {
            if(!logged003&&logger) { logger->Log("[codex-gestures] PICO input interface IVRDriverInput_003 routed through gesture engine"); logged003=true; }
            if(error) *error=VRInitError_None;
            return &inputProxy;
        }
        if (version&&std::strcmp(version,"IVRDriverInput_004")==0&&inputProxy.real4) {
            if(!logged004&&logger) { logger->Log("[codex-gestures] PICO input interface IVRDriverInput_004 routed through gesture engine"); logged004=true; }
            if(error) *error=VRInitError_None;
            return static_cast<DriverInput004*>(&inputProxy);
        }
        if (version&&std::strcmp(version,IVRServerDriverHost_Version)==0) { if(error)*error=VRInitError_None; return &hostProxy; }
        if (version&&std::strcmp(version,IVRProperties_Version)==0) { if(error)*error=VRInitError_None; return &handRayProperties; }
        return real->GetGenericInterface(version,error);
    }
    DriverHandle_t GetDriverHandle() override { return real->GetDriverHandle(); }
};
static ContextProxy contextProxy;

class ProviderProxy final : public IServerTrackedDeviceProvider {
public:
    IServerTrackedDeviceProvider* real=nullptr;
    EVRInitError Init(IVRDriverContext* c) override {
        if(!c) return VRInitError_Init_InvalidInterface;
        contextProxy.real=c;
        inputProxy.real=static_cast<IVRDriverInput*>(c->GetGenericInterface(IVRDriverInput_Version,nullptr));
        hostProxy.real=static_cast<IVRServerDriverHost*>(c->GetGenericInterface(IVRServerDriverHost_Version,nullptr));
        auto p=static_cast<IVRProperties*>(c->GetGenericInterface(IVRProperties_Version,nullptr));
        auto l=static_cast<IVRDriverLog*>(c->GetGenericInterface(IVRDriverLog_Version,nullptr));
        auto pi=static_cast<DriverInput004*>(c->GetGenericInterface("IVRDriverInput_004",nullptr));
        if(!inputProxy.real||!hostProxy.real||!p) return VRInitError_Init_InterfaceNotFound;
        handRayProperties.real=p; handRayProperties.logger=l; inputProxy.real4=pi; contextProxy.logger=l;
        engine.init(inputProxy.real,p,l,pi,&handRayProperties,hostProxy.real);
        return real->Init(&contextProxy);
    }
    void Cleanup() override { engine.stop(); real->Cleanup(); }
    const char* const* GetInterfaceVersions() override { return real->GetInterfaceVersions(); }
    void RunFrame() override { real->RunFrame(); engine.tick(); }
    bool ShouldBlockStandbyMode() override { return real->ShouldBlockStandbyMode(); }
    void EnterStandby() override { real->EnterStandby(); }
    void LeaveStandby() override { real->LeaveStandby(); }
};
static ProviderProxy providerProxy;

using Factory=void* (__cdecl*)(const char*,int*);
static Factory originalFactory=nullptr;
static std::once_flag loadFlag;
extern "C" __declspec(dllexport) void* HmdDriverFactory(const char* version,int* error) {
    std::call_once(loadFlag,[] {
        HMODULE self=nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&HmdDriverFactory),&self);
        wchar_t path[32768]{};
        DWORD size=GetModuleFileNameW(self,path,32768);
        if(!size||size>=32768) return;
        std::wstring full(path); auto sep=full.find_last_of(L"\\/");
        if(sep==std::wstring::npos) return;
        full.resize(sep+1); full+=L"driver_pico.codex-base.dll";
        // Dependencies are resolved alongside the existing PICO DLL.
        HMODULE base=LoadLibraryExW(full.c_str(),nullptr,LOAD_WITH_ALTERED_SEARCH_PATH);
        if(base) originalFactory=reinterpret_cast<Factory>(GetProcAddress(base,"HmdDriverFactory"));
    });
    if(!originalFactory) { if(error)*error=VRInitError_Driver_Failed; return nullptr; }
    void* result=originalFactory(version,error);
    if(result&&version&&std::strcmp(version,IServerTrackedDeviceProvider_Version)==0) {
        providerProxy.real=static_cast<IServerTrackedDeviceProvider*>(result); return &providerProxy;
    }
    return result;
}
