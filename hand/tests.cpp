#define GESTURE_TESTING
#include "driver_proxy.cpp"
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>
#include <map>

static int checks=0;
static void check(bool b,const char* label) { ++checks; if(!b) throw std::runtime_error(label); }
static void check(bool b,const std::string& label) { check(b,label.c_str()); }
using Bones=std::array<VRBoneTransform_t,31>;
static Bones hand(const std::array<float,4>& bend) {
    Bones b{}; for(auto& bone:b) bone.orientation.w=1;
    for(int f=0;f<4;++f) {
        int p=7+5*f; b[p].position.v[0]=float(f)*0.02f;
        b[p].position.v[1]=0.06f;
        for(int j=1;j<=3;++j) b[p+j].position.v[1]=0.025f;
        for(int j=1;j<=2;++j) b[p+j].orientation={std::cos(bend[f]/2),std::sin(bend[f]/2),0,0};
    }
    return b;
}
static Bones fingerContact(int finger) {
    auto b=hand({0,0,0,0});
    std::array<gestures::Vec,26> p{}; std::array<float,4> curls{};
    gestures::fingerCurls(b.data(),31,curls,&p);
    auto tip=p[10+finger*5]; b[5].position={{tip.x,tip.y,tip.z+0.006f,1}};
    return b;
}
static Bones fiveFingerContact() {
    auto b=hand({0,0,0,0});
    gestures::Vec target{.03f,.12f,0};
    for(int finger=0;finger<4;++finger) {
        int base=7+5*finger;
        auto tip=target;tip.x+=(finger-1.5f)*.002f;
        gestures::Vec start{b[base].position.v[0],b[base].position.v[1],b[base].position.v[2]};
        auto step=(tip-start)*(1.0f/3);
        for(int joint=1;joint<=3;++joint) b[base+joint].position={{step.x,step.y,step.z,1}};
    }
    b[5].position={{target.x,target.y,.006f,1}};
    return b;
}
class FakeInput final : public DriverInput004 {
public:
    std::unordered_map<Handle,float> scalars;
    std::unordered_map<Handle,bool> booleans;
    int skeletonCalls=0;
    const VRBoneTransform_t* lastSkeleton=nullptr;
    Handle next=100;
    std::unordered_map<Handle,HmdMatrix34_t> poses;
    std::vector<std::string> events;
    std::vector<Container> poseContainers;
    std::vector<std::string> posePaths;
    bool failPoseCreate=false,failPoseUpdate=false;
    EVRInputError CreateBooleanComponent(Container,const char*,Handle* h) override { *h=next++; return VRInputError_None; }
    EVRInputError UpdateBooleanComponent(Handle h,bool b,double) override { booleans[h]=b; return VRInputError_None; }
    EVRInputError CreateScalarComponent(Container,const char*,Handle* h,EVRScalarType,EVRScalarUnits) override { *h=next++; return VRInputError_None; }
    EVRInputError UpdateScalarComponent(Handle h,float f,double) override { scalars[h]=f; events.push_back("scalar"); return VRInputError_None; }
    EVRInputError CreateHapticComponent(Container,const char*,Handle* h) override { *h=next++; return VRInputError_None; }
    EVRInputError CreateSkeletonComponent(Container,const char*,const char*,const char*,EVRSkeletalTrackingLevel,const VRBoneTransform_t*,uint32_t,Handle* h) override { *h=next++; return VRInputError_None; }
    EVRInputError UpdateSkeletonComponent(Handle,EVRSkeletalMotionRange,const VRBoneTransform_t* b,uint32_t) override { ++skeletonCalls; lastSkeleton=b; return VRInputError_None; }
    EVRInputError CreatePoseComponent(Container c,const char* p,Handle* h) override {
        poseContainers.push_back(c); posePaths.emplace_back(p); if(failPoseCreate) return VRInputError_InvalidParam;
        *h=next++; return VRInputError_None;
    }
    EVRInputError UpdatePoseComponent(Handle h,const HmdMatrix34_t* p,double) override {
        if(failPoseUpdate) return VRInputError_InvalidParam;
        poses[h]=*p; events.push_back("pose"); return VRInputError_None;
    }
    EVRInputError CreateEyeTrackingComponent(Container,const char*,Handle*) override { return VRInputError_InvalidParam; }
    EVRInputError UpdateEyeTrackingComponent(Handle,const VREyeTrackingData_t*,double) override { return VRInputError_InvalidParam; }
};
class FakeProperties final : public IVRProperties {
public:
    std::unordered_map<Container,std::string> serials{{1,"PICO_HAND_LEFT"},{2,"PICO_HAND_RIGHT"},{3,"PICO_CONTROLLER_RIGHT"},{4,"OTHER_HAND"}};
    ETrackedPropertyError ReadPropertyBatch(Container c,PropertyRead_t* r,uint32_t n) override {
        for(uint32_t i=0;i<n;++i) {
            auto s=serials.find(c);
            if(s==serials.end()) r[i].eError=TrackedProp_UnknownProperty;
            else { std::snprintf(static_cast<char*>(r[i].pvBuffer),r[i].unBufferSize,"%s",s->second.c_str()); r[i].eError=TrackedProp_Success; }
        }
        return TrackedProp_Success;
    }
    ETrackedPropertyError WritePropertyBatch(Container,PropertyWrite_t*,uint32_t) override { return TrackedProp_Success; }
    const char* GetPropErrorNameFromEnum(ETrackedPropertyError) override { return "fake"; }
    Container TrackedDeviceToPropertyContainer(TrackedDeviceIndex_t i) override { return i; }
};
class FakeLog final : public IVRDriverLog {
public:
    std::vector<std::string> lines;
    void Log(const char* line) override { lines.emplace_back(line); }
    bool contains(const char* text) const { for(auto& l:lines) if(l.find(text)!=std::string::npos) return true; return false; }
};
#include "timing_tests.h"
#include "hand_ray_tests.h"
#include "test_pose_host.h"
#include "ray_engine_tests.h"
#include "click_stabilizer_tests.h"
#include "interface_routing_tests.h"
#include "whole_hand_tests.h"
#include "hand_filter_tests.h"
#include "live_controls_tests.h"
#include "palm_gesture_tests.h"
static void wristBridgeConfigTests() {
    testLiveControls=LiveControls{}; testFilterConfig=handfilter::Config{}; testWristConfig=wristtracker::Config{};
    testWristConfig.leftFistSpaceDrag=true;
    testWristConfig.rightFistOvrToggle=true;
    testWristConfig.tripleFistWindowMs=3000;
    Harness h;
    engine.record(1,"/input/y/click",18,Kind::Boolean);
    engine.record(1,"/input/y/touch",19,Kind::Boolean);
    // Left thumb+pinky contact -> Y button when leftFistSpaceDrag is on (fist must NOT trigger!)
    h.arm(1); h.frame(1,h.four,10);
    check(!h.input.booleans[18]&&!h.input.booleans[19],"left fist does NOT accidentally trigger /input/y");
    auto pinkyContact=fingerContact(3);
    h.frame(1,pinkyContact,10);
    check(h.input.booleans[18]&&h.input.booleans[19],"left thumb+pinky contact presses /input/y for OVRAS space drag");
    // Tap thumb+pinky 3x within 2s -> exclusive Left Y double-tap sequence (40ms OFF -> 80ms ON -> 80ms OFF -> 80ms ON)
    h.hold(1,h.open,30);
    h.frame(1,pinkyContact,400); h.hold(1,h.open,30);
    h.frame(1,pinkyContact,400);
    check(!h.input.booleans[18],"3x left thumb+pinky within 2s starts 40ms lead-off");
    h.frame(1,h.open,50); check(h.input.booleans[18],"Left Y double-tap pulse #1 ON");
    h.frame(1,h.open,80); check(!h.input.booleans[18],"Left Y double-tap gap OFF");
    h.frame(1,h.open,80); check(h.input.booleans[18],"Left Y double-tap pulse #2 ON");
    h.frame(1,h.open,80); check(!h.input.booleans[18],"Left Y double-tap ends OFF");
    // Hot-disable leftFistSpaceDrag -> releases /input/y immediately
    testWristConfig.leftFistSpaceDrag=false;
    gestureTestNow+=1000; h.frame(1,pinkyContact,10);
    check(!h.input.booleans[18]&&!h.input.booleans[19],"disabling leftFistSpaceDrag releases /input/y");

    // 1. Left 3-finger Grip + mutual exclusion with thumb+pinky Y drag
    testLiveControls.gripIncludeIndex=false; testLiveControls.leftGrip=true; testWristConfig.leftFistSpaceDrag=true;
    gestureTestNow+=1000; h.arm(1);
    h.frame(1,h.three,20);
    check(h.input.scalars[12]==1&&!h.input.booleans[18],"left back-3-finger bend presses Left Grip when gripIncludeIndex=false");
    h.frame(1,pinkyContact,20);
    check(h.input.booleans[18]&&h.input.scalars[12]==0,"left thumb+pinky Y drag suppresses Left Grip");
    h.hold(1,h.open,40);

    // 2. Right 4-finger OVR 3x fist works even when gripIncludeIndex=false AND 3-finger Grip is held between clenches!
    gestureTestNow+=2000; h.arm(2);
    h.frame(2,h.three,20);
    check(h.input.scalars[22]==1,"right 3-finger Grip held with gripIncludeIndex=false");
    h.frame(2,h.four,100); h.hold(2,h.three,40); // clench 1 (index curls then extends, back 3 stay curled!)
    h.frame(2,h.four,300); h.hold(2,h.three,40); // clench 2
    h.frame(2,h.four,300);                       // clench 3 -> triggers OVR double-tap!
    check(h.input.scalars[12]==0&&h.input.scalars[22]==0,"4-finger 3x fist triggers OVR lead-off even while gripIncludeIndex=false");
    h.frame(2,h.open,60);
    check(h.input.scalars[12]==1&&h.input.scalars[22]==1,"4-finger 3x fist pulses BOTH grips with gripIncludeIndex=false");
    gestureTestNow+=1500; h.arm(2);

    // 3. Left 4-finger full fist 3x within 3s (even while gripIncludeIndex=false) -> AwaitConfirm -> 1x Left fist confirm -> 5s countdown -> simultaneous Left+Right Trigger
    testWristConfig.rightMiddleCalibEnabled=true; testWristConfig.calibCountdownMs=5000;
    gestureTestNow+=1000; h.arm(1);
    h.frame(1,h.four,20); h.hold(1,h.three,40); // clench 1 (4 fingers, even while back 3 stay curled!)
    h.frame(1,h.four,300); h.hold(1,h.three,40); // clench 2
    h.frame(1,h.four,300);                       // clench 3 -> enters AwaitConfirm
    check(h.input.scalars[10]==0&&h.input.scalars[20]==0,"left 4-finger fist 3x enters AwaitConfirm without premature trigger click");
    h.hold(1,h.open,40);
    // Confirm once with left 4-finger fist within 2s -> starts 5s countdown
    h.frame(1,h.four,300); h.hold(1,h.open,40);
    gestureTestNow+=4900; engine.pose(1,h.pose); engine.pose(2,h.pose); engine.tick();
    check(h.input.scalars[10]==0&&h.input.scalars[20]==0,"dual trigger not yet fired at 4.9s");
    gestureTestNow+=150; engine.pose(1,h.pose); engine.pose(2,h.pose); engine.tick();
    check(h.input.scalars[10]==1&&h.input.scalars[20]==1,"5s countdown fires simultaneous Left+Right Trigger");
    testLiveControls=LiveControls{};
    // Right 3x fist within 3s -> triggers dual grip double-tap sequence
    h.arm(2);
    h.frame(2,h.four,20); h.hold(2,h.open,40);
    h.frame(2,h.four,500); h.hold(2,h.open,40);
    h.frame(2,h.four,500);
    // At sequence start (0ms < 40ms lead-off), grip is 0; at +60ms (in first 90ms tap), BOTH left & right grips are 1!
    check(h.input.scalars[12]==0&&h.input.scalars[22]==0,"OVR double-tap lead-off clears both grips");
    h.frame(2,h.open,60);
    check(h.input.scalars[12]==1&&h.input.scalars[22]==1,"OVR double-tap pulses BOTH left and right grips");
    engine.stop();
    // Symmetrical left-hand pinch click stabilization test
    testFilterConfig.enabled=false; testLiveControls=LiveControls{}; testWristConfig.enabled=false;
    {
        RayHarness lh;
        lh.pose=validRayPose(0,0);
        engine.submitPose(1,lh.pose,&lh.host);
        engine.skeleton(13,VRSkeletalMotionRange_WithoutController,lh.open.data(),31);
        gestureTestNow+=20;
        lh.pose=validRayPose(.01,0);
        engine.submitPose(1,lh.pose,&lh.host);
        engine.skeleton(13,VRSkeletalMotionRange_WithoutController,lh.pinch.data(),31);
        check(lh.host.last.vecPosition[0]==0,"left pinch anchors to pre-pinch onset pose symmetrically with right hand");
        check(lh.log.contains("[codex-click] left pinch anchored"),"left anchor logged");
        engine.stop();
    }
    testFilterConfig=handfilter::Config{}; testWristConfig=wristtracker::Config{};
}
static void smoke(const wchar_t* path) {
    HMODULE dll=LoadLibraryExW(path,nullptr,LOAD_WITH_ALTERED_SEARCH_PATH);
    check(dll!=nullptr,"load wrapper with actual PICO dependencies");
    auto factory=reinterpret_cast<Factory>(GetProcAddress(dll,"HmdDriverFactory"));
    check(factory!=nullptr,"factory exported");
    int error=0; auto provider=static_cast<IServerTrackedDeviceProvider*>(factory(IServerTrackedDeviceProvider_Version,&error));
    check(provider!=nullptr,"actual PICO provider forwarded");
    const char* const* versions=provider->GetInterfaceVersions();
    check(versions!=nullptr,"MSVC PICO virtual interface callable from MinGW proxy");
    int n=0; while(versions[n]&&n<64) ++n; check(n>0&&n<64,"valid PICO interface list");
    error=0; check(factory("CodexUnknownInterface_999",&error)==nullptr,"unsupported interface forwarded correctly");
}
int wmain(int argc,wchar_t** argv) {
    try { testWristConfig.enabled=false; testWristConfig.leftFistSpaceDrag=false; testWristConfig.rightFistOvrToggle=false; testWristConfig.rightMiddleCalibEnabled=false; timingTests(); engineTests(); handRayTests(); rayEngineTests(); clickStabilizerUnitTests(); clickStabilizerEngineTests(); wholeHandTests(); handFilterTests(); handFilterIntegrationTests(); liveControlsTests(); palmGestureTests(); interfaceRoutingTests(); wristBridgeConfigTests(); if(argc==2) smoke(argv[1]); std::cout<<"PASS: "<<checks<<" checks\n"; return 0; }
    catch(const std::exception& e) { std::cerr<<"FAIL: "<<e.what()<<" (Win32="<<GetLastError()<<")\n"; return 1; }
}
