#pragma once
// Right pinch click stabilization: unit behavior and engine integration.
static double yawOf(const DriverPose_t& p) { return 2*std::atan2(p.qRotation.y,p.qRotation.w); }
static void clickStabilizerUnitTests() {
    using clickstab::Stabilizer;
    const double deg=3.14159265358979323846/180;
    {   // Lookback is bounded even if the fingers rested half-closed for a long time.
        Stabilizer s; for(uint64_t t=0;t<=500;t+=10) s.record(validRayPose(t*.0001),1000+t);
        s.onsetTime=1000; check(s.press(1500)&&s.lastAnchorAgeMs==200,"onset lookback is capped at 200ms");
        auto out=s.apply(validRayPose(.05),1500);
        check(std::abs(out.vecPosition[0]-.03)<1e-9,"anchor uses the recorded pose at the capped lookback");
    }
    {   // Anchor at onset; velocities cleared so prediction cannot drift.
        Stabilizer s; auto a=validRayPose(0,0); s.record(a,1000); s.onsetTime=1000;
        auto b=validRayPose(.01,3*deg); b.vecVelocity[0]=2; b.vecAngularVelocity[1]=4; s.record(b,1030);
        check(s.press(1031),"press with history anchors");
        auto out=s.apply(b,1031);
        check(out.vecPosition[0]==0&&std::abs(yawOf(out))<1e-9&&out.vecVelocity[0]==0&&out.vecAngularVelocity[1]==0,"press shows onset pose with zero velocity");
        check(s.apply(b,1031+clickstab::TapWindowMs-1).vecPosition[0]==0,"small pinch drift stays anchored through the tap window");
        auto mid=s.apply(b,1031+clickstab::TapWindowMs+clickstab::BlendMs/2);
        check(mid.vecPosition[0]>0&&mid.vecPosition[0]<.01,"long press blends back to live");
        check(s.apply(b,1031+clickstab::TapWindowMs+clickstab::BlendMs+1).vecVelocity[0]==2&&!s.active(),"blend ends exactly on the live pose");
    }
    {   // Tap: the release is also anchored, then returns.
        Stabilizer s; s.record(validRayPose(0),1000); s.onsetTime=1000; s.press(1040);
        auto live=validRayPose(.02,2*deg); s.release(1150);
        check(s.apply(live,1150+clickstab::ReleaseHoldMs-1).vecPosition[0]==0,"tap release lands on the anchor");
        check(s.apply(live,1150+clickstab::ReleaseHoldMs+clickstab::BlendMs+1).vecPosition[0]==.02,"after a tap the ray returns to the live hand");
    }
    {   // Intentional movement breaks out at once (drag / re-aim).
        Stabilizer s; s.record(validRayPose(0),1000); s.onsetTime=1000; s.press(1010);
        auto turned=validRayPose(0,12*deg);
        s.apply(turned,1020); auto next=s.apply(turned,1020+clickstab::BreakoutBlendMs/2);
        check(yawOf(next)>0&&yawOf(next)<12*deg,"large rotation starts a fast return immediately");
        check(std::abs(yawOf(s.apply(turned,1020+clickstab::BreakoutBlendMs+1))-12*deg)<1e-9,"drag follows the hand after the short blend");
        Stabilizer m; m.record(validRayPose(0),1000); m.onsetTime=1000; m.press(1010);
        m.apply(validRayPose(.05),1020); check(m.apply(validRayPose(.05),1020+clickstab::BreakoutBlendMs+1).vecPosition[0]==.05,"large translation also breaks out");
    }
    {   // Safety.
        Stabilizer s; check(!s.press(1000),"no history: no anchor");
        s.record(validRayPose(0),1000); s.press(1001); auto lost=validRayPose(.3); lost.poseIsValid=false;
        auto out=s.apply(lost,1002); check(!out.poseIsValid&&out.vecPosition[0]==.3&&!s.active(),"tracking loss cancels the anchor and passes through");
        auto nan=validRayPose(); nan.vecPosition[1]=std::numeric_limits<double>::quiet_NaN(); s.record(nan,1003);
        check(!s.press(1004),"invalid samples clear history");
    }
}
static void clickStabilizerEngineTests() {
    const double deg=3.14159265358979323846/180;
    testFilterConfig=handfilter::Config{}; testFilterConfig.enabled=false; testLiveControls=LiveControls{};
    {
        RayHarness h; auto aimed=validRayPose(0,0); h.pose=aimed; h.arm();
        // The pinch itself drags the hand 3 degrees / 1 cm before the press threshold.
        h.pose=validRayPose(.01,3*deg); h.frame(h.pinch,30);
        check(h.input.scalars[20]==1,"trigger still presses on the first pinch frame");
        check(h.lastOutput.vecPosition[0]==0&&std::abs(yawOf(h.lastOutput))<1e-6,"press lands where the ray pointed before the fingers closed");
        check(h.log.contains("[codex-click] right pinch anchored"),"anchor logged");
        for(int i=0;i<5;++i) h.frame(h.pinch,20);
        check(h.lastOutput.vecPosition[0]==0,"short hold stays on target");
        h.frame(h.open,10); h.frame(h.open,70);
        check(h.input.scalars[20]==0&&h.lastOutput.vecPosition[0]==0,"tap release lands on target");
        for(int i=0;i<12;++i) h.frame(h.open,20);
        check(std::abs(h.lastOutput.vecPosition[0]-.01)<1e-9,"ray returns to the live hand after the tap");
    }
    {
        RayHarness h; h.pose=validRayPose(); h.arm(); h.frame(h.pinch,20);
        h.pose=validRayPose(0,15*deg); h.frame(h.pinch,20); h.frame(h.pinch,20); h.frame(h.pinch,30); h.frame(h.pinch,20);
        check(std::abs(yawOf(h.lastOutput)-15*deg)<1e-6&&h.input.scalars[20]==1,"drag starts immediately when the hand clearly moves");
        h.pose.vecPosition[0]=.2; h.frame(h.pinch,10);
        check(h.lastOutput.vecPosition[0]==.2,"drag keeps following");
    }
    {
        RayHarness h; h.pose=validRayPose(); h.arm(); h.frame(h.pinch,10); h.pose=validRayPose(.01); h.frame(h.pinch,10);
        gestureTestNow+=301; engine.tick();
        check(h.input.scalars[20]==0&&std::abs(h.host.last.vecPosition[0]-.01)<1e-9,"stale skeleton releases and republishes the live pose");
    }
    {
        testLiveControls.clickStabilize=false; RayHarness h; h.pose=validRayPose(); h.arm();
        h.pose=validRayPose(.01,3*deg); h.frame(h.pinch,30);
        check(h.input.scalars[20]==1&&h.lastOutput.vecPosition[0]==.01,"switch off: press uses the live pose");
        testLiveControls.clickStabilize=true; testLiveControls.rightTrigger=false; RayHarness off; off.pose=validRayPose(); off.arm();
        off.pose=validRayPose(.01); off.frame(off.pinch,30);
        check(off.lastOutput.vecPosition[0]==.01&&off.input.scalars[20]==0,"trigger mapping off: no anchor");
        engine.stop();
    }
    testLiveControls=LiveControls{}; testFilterConfig=handfilter::Config{};
}
