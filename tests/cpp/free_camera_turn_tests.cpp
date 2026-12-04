#include "../../src/vr/VrFreeCamera.hpp"
#include "../../src/vr/pose/PoseMath.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>

namespace {

using gakumas::vr::camera::VrFreeCameraAnchor;
using gakumas::vr::camera::VrFreeCameraCommands;
using gakumas::vr::camera::VrFreeCameraMode;
using gakumas::vr::camera::VrFreeCameraRig;
using gakumas::vr::camera::VrFreeCameraTurnMode;
using gakumas::vr::camera::WorldGripTracker;
using gakumas::vr::pose::Pose;
using gakumas::vr::pose::Quaternion;
using gakumas::vr::pose::Vector3;

constexpr float kPi = 3.14159265358979323846F;

[[noreturn]] void Fail(const char* message) {
    std::cerr << "free camera turn test failed: " << message << '\n';
    std::exit(1);
}

void Expect(bool condition, const char* message) {
    if (!condition) {
        Fail(message);
    }
}

void ExpectNear(float actual, float expected, float tolerance, const char* message) {
    if (std::abs(actual - expected) > tolerance) {
        std::cerr << message << ": expected " << expected << ", got " << actual
                  << " (diff=" << std::abs(actual - expected) << " > " << tolerance << ")\n";
        std::exit(1);
    }
}

float ExtractYawDegrees(const Pose& pose) {
    // Quaternion to yaw angle in degrees
    const float y = 2.0F * (pose.orientation.w * pose.orientation.y + pose.orientation.x * pose.orientation.z);
    const float x = 1.0F - 2.0F * (pose.orientation.y * pose.orientation.y + pose.orientation.z * pose.orientation.z);
    return std::atan2(y, x) * 180.0F / kPi;
}

void TestSnapTurnFreeMode() {
    VrFreeCameraRig rig;
    VrFreeCameraCommands commands;
    commands.hasModeRequest = true;
    commands.modeRequest = VrFreeCameraMode::Free;
    commands.turnMode = static_cast<int>(VrFreeCameraTurnMode::Snap);
    commands.dtSeconds = 0.016F;

    VrFreeCameraAnchor anchor{};
    Pose gamePose{{0.0F, 1.0F, 0.0F}, {0.0F, 0.0F, 0.0F, 1.0F}};

    auto result = rig.Update(commands, anchor, gamePose, false, {});
    Expect(result.mode == VrFreeCameraMode::Free, "Rig entered Free mode");
    commands.hasModeRequest = false;

    const float initialYaw = ExtractYawDegrees(result.rigPose);

    // 1. Flick right stick to 0.8 (above engage threshold 0.60)
    commands.rightStickX = 0.8F;
    commands.rightStickY = 0.0F;
    result = rig.Update(commands, anchor, gamePose, false, {});
    const float yawAfterFlick = ExtractYawDegrees(result.rigPose);
    ExpectNear(yawAfterFlick - initialYaw, 30.0F, 0.5F, "Snap turn 30 deg on first flick");

    // 2. Holding stick at 0.8 for multiple frames must NOT turn further
    for (int i = 0; i < 10; ++i) {
        result = rig.Update(commands, anchor, gamePose, false, {});
        ExpectNear(ExtractYawDegrees(result.rigPose), yawAfterFlick, 0.01F,
                   "Snap turn must not turn while held");
    }

    // 3. Release stick below release threshold 0.40
    commands.rightStickX = 0.0F;
    result = rig.Update(commands, anchor, gamePose, false, {});
    ExpectNear(ExtractYawDegrees(result.rigPose), yawAfterFlick, 0.01F,
               "Snap turn stays unchanged after stick release");

    // 4. Second flick turns another 30 degrees
    commands.rightStickX = 0.8F;
    result = rig.Update(commands, anchor, gamePose, false, {});
    ExpectNear(ExtractYawDegrees(result.rigPose) - initialYaw, 60.0F, 0.5F,
               "Snap turn second flick adds 30 deg");
}

void TestSmoothTurnFreeMode() {
    VrFreeCameraRig rig;
    VrFreeCameraCommands commands;
    commands.hasModeRequest = true;
    commands.modeRequest = VrFreeCameraMode::Free;
    commands.turnMode = static_cast<int>(VrFreeCameraTurnMode::Smooth);
    commands.turnSpeed = 120.0F; // 120 degrees per second
    commands.dtSeconds = 0.1F;   // 100ms per frame

    VrFreeCameraAnchor anchor{};
    Pose gamePose{{0.0F, 1.0F, 0.0F}, {0.0F, 0.0F, 0.0F, 1.0F}};

    auto result = rig.Update(commands, anchor, gamePose, false, {});
    commands.hasModeRequest = false;
    const float initialYaw = ExtractYawDegrees(result.rigPose);

    // 1. Center stick: yaw does not change
    commands.rightStickX = 0.0F;
    commands.rightStickY = 0.0F;
    result = rig.Update(commands, anchor, gamePose, false, {});
    ExpectNear(ExtractYawDegrees(result.rigPose), initialYaw, 0.01F, "Centered stick no turn");

    // 2. Deadzone: stick at 0.10 (below deadzone 0.15): yaw does not change
    commands.rightStickX = 0.10F;
    result = rig.Update(commands, anchor, gamePose, false, {});
    ExpectNear(ExtractYawDegrees(result.rigPose), initialYaw, 0.01F, "Deadzone stick no turn");

    // 3. Hold stick fully right (rightStickX = 1.0) for 5 frames of dt=0.1s (total 0.5s)
    // Full deflection -> 120 deg/s * 0.5s = 60 degrees.
    commands.rightStickX = 1.0F;
    for (int i = 0; i < 5; ++i) {
        result = rig.Update(commands, anchor, gamePose, false, {});
    }
    const float yawAfterTurn = ExtractYawDegrees(result.rigPose);
    ExpectNear(yawAfterTurn - initialYaw, 60.0F, 0.5F, "Smooth turn rotates continuously at 120 deg/s");

    // 4. Release stick: turning stops immediately
    commands.rightStickX = 0.0F;
    for (int i = 0; i < 5; ++i) {
        result = rig.Update(commands, anchor, gamePose, false, {});
        ExpectNear(ExtractYawDegrees(result.rigPose), yawAfterTurn, 0.01F,
                   "Yaw remains stationary after release");
    }

    // 5. Half deflection left: rightStickX = -0.5F
    // Scaled by ApplyDeadzone: (0.5 - 0.15) / (1.0 - 0.15) = 0.35 / 0.85 =~ 0.41176
    // In 0.1s: -0.41176 * 120 * 0.1 =~ -4.94 degrees
    commands.rightStickX = -0.5F;
    result = rig.Update(commands, anchor, gamePose, false, {});
    const float expectedDelta = -((0.5F - 0.15F) / (1.0F - 0.15F)) * 120.0F * 0.1F;
    ExpectNear(ExtractYawDegrees(result.rigPose) - yawAfterTurn, expectedDelta, 0.2F,
               "Partial stick deflection scales turn rate proportionally");
}

void TestVerticalDominanceSuppressesSmoothTurn() {
    VrFreeCameraRig rig;
    VrFreeCameraCommands commands;
    commands.hasModeRequest = true;
    commands.modeRequest = VrFreeCameraMode::Free;
    commands.turnMode = static_cast<int>(VrFreeCameraTurnMode::Smooth);
    commands.turnSpeed = 120.0F;
    commands.dtSeconds = 0.05F;

    VrFreeCameraAnchor anchor{};
    Pose gamePose{{0.0F, 1.0F, 0.0F}, {0.0F, 0.0F, 0.0F, 1.0F}};

    auto result = rig.Update(commands, anchor, gamePose, false, {});
    commands.hasModeRequest = false;
    const float initialYaw = ExtractYawDegrees(result.rigPose);
    const float initialY = result.rigPose.position.y;

    // Moving up (rightStickY = 0.8) with slight horizontal drift (rightStickX = 0.2)
    // |Y| = 0.8 >= 1.5 * |X| = 0.30 -> verticalDominant = true
    commands.rightStickY = 0.8F;
    commands.rightStickX = 0.2F;
    result = rig.Update(commands, anchor, gamePose, false, {});

    // Vertical position should increase, yaw should NOT change
    Expect(result.rigPose.position.y > initialY, "Camera height increased");
    ExpectNear(ExtractYawDegrees(result.rigPose), initialYaw, 0.01F,
               "Vertical dominant stick does not drift yaw");
}

void TestHeadPivotPreservation() {
    VrFreeCameraRig rig;
    VrFreeCameraCommands commands;
    commands.hasModeRequest = true;
    commands.modeRequest = VrFreeCameraMode::Free;
    commands.turnMode = static_cast<int>(VrFreeCameraTurnMode::Smooth);
    commands.turnSpeed = 120.0F;
    commands.dtSeconds = 0.1F;

    VrFreeCameraAnchor anchor{};
    Pose gamePose{{0.0F, 0.0F, 0.0F}, {0.0F, 0.0F, 0.0F, 1.0F}};
    // Head is 0.5m forward and 1.7m high from rig origin
    Pose headPose{{0.0F, 1.7F, 0.5F}, {0.0F, 0.0F, 0.0F, 1.0F}};

    auto result = rig.Update(commands, anchor, gamePose, true, headPose);
    commands.hasModeRequest = false;

    // Turn right smoothly
    commands.rightStickX = 1.0F;
    result = rig.Update(commands, anchor, gamePose, true, headPose);

    // After turning, the distance from rig position to head pivot must be preserved
    // (pivot was headPose.position)
    const float initialDist = std::hypot(headPose.position.x - 0.0F, headPose.position.z - 0.0F);
    const float newDist = std::hypot(headPose.position.x - result.rigPose.position.x,
                                     headPose.position.z - result.rigPose.position.z);
    ExpectNear(newDist, initialDist, 0.01F, "Pivot around user's head preserves radius");
}

void TestXButtonOffToFreeHandoffSeeding() {
    VrFreeCameraRig rig;
    VrFreeCameraCommands commands;
    commands.dtSeconds = 0.016F;
    VrFreeCameraAnchor anchor{};

    const float yaw45Rad = 45.0F * kPi / 180.0F;
    const Pose motionPoseA{
        {-10.8F, 1.3F, 14.4F},
        {0.0F, std::sin(yaw45Rad * 0.5F), 0.0F, std::cos(yaw45Rad * 0.5F)}};

    auto result = rig.Update(commands, anchor, motionPoseA, false, {});
    Expect(result.mode == VrFreeCameraMode::Off && !result.poseValid,
           "Off mode leaves Base Camera authority untouched");

    commands.modePresses = 1;
    result = rig.Update(commands, anchor, motionPoseA, false, {});
    commands.modePresses = 0;
    Expect(result.mode == VrFreeCameraMode::Free && result.poseValid,
           "X press enters Free mode with valid rig pose");
    ExpectNear(result.rigPose.position.x, motionPoseA.position.x, 1e-4F,
               "Free mode seeds X from Base Camera handoff pose");
    ExpectNear(result.rigPose.position.z, motionPoseA.position.z, 1e-4F,
               "Free mode seeds Z from Base Camera handoff pose");
    ExpectNear(ExtractYawDegrees(result.rigPose), 45.0F, 0.1F,
               "Free mode seeds yaw from Base Camera handoff pose");

    // Move away in Free mode, return to Off, then re-enter Free from a new VMD pose.
    commands.leftStickY = 1.0F;
    result = rig.Update(commands, anchor, motionPoseA, false, {});
    commands.leftStickY = 0.0F;

    commands.hasModeRequest = true;
    commands.modeRequest = VrFreeCameraMode::Off;
    result = rig.Update(commands, anchor, motionPoseA, false, {});
    commands.hasModeRequest = false;
    Expect(result.mode == VrFreeCameraMode::Off && !result.poseValid,
           "Returning to Off releases rig pose back to Base Camera");

    const Pose motionPoseB{{2.5F, 1.6F, -3.2F}, {0.0F, 0.0F, 0.0F, 1.0F}};
    commands.modePresses = 1;
    result = rig.Update(commands, anchor, motionPoseB, false, {});
    Expect(result.mode == VrFreeCameraMode::Free && result.poseValid,
           "Re-entering Free from Off succeeds");
    ExpectNear(result.rigPose.position.x, motionPoseB.position.x, 1e-4F,
               "Re-entering Free re-seeds from updated Base Camera pose");
    ExpectNear(result.rigPose.position.z, motionPoseB.position.z, 1e-4F,
               "Re-entering Free re-seeds Z from updated Base Camera pose");
}

void TestWorldGripTrackerAndFreeCameraMove() {
    using gakumas::vr::camera::WorldGripTracker;
    using gakumas::vr::pose::Quaternion;
    using gakumas::vr::pose::TryMapWorldGripDelta;
    using gakumas::vr::pose::Vector3;

    WorldGripTracker tracker;
    // Must be armed by low grip first; starting already pressed does not grab.
    tracker.Update(true, 0.90F, true, {0.0F, 1.0F, 0.0F}, 100'000'000LL);
    Expect(!tracker.IsActive(), "WorldGrip must arm at low grip first");

    tracker.Update(true, 0.10F, true, {0.0F, 1.0F, 0.0F}, 110'000'000LL);
    tracker.Update(true, 0.80F, true, {0.0F, 1.0F, -0.30F}, 120'000'000LL);
    Expect(tracker.IsActive() && !tracker.IsDragMoved(),
           "WorldGrip engages at >=0.72 without immediate drag flag");

    // Pull hand backward in OpenXR (+Z) by 0.10m and down (-Y) by 0.05m.
    tracker.Update(true, 0.80F, true, {0.0F, 0.95F, -0.20F}, 130'000'000LL);
    Expect(tracker.IsDragMoved(), "WorldGrip marks dragMoved after >=15mm motion");
    const auto accum = tracker.AccumulatedDeltaOpenXr();
    ExpectNear(accum.y, -0.05F, 1e-5F, "WorldGrip OpenXR Y delta");
    ExpectNear(accum.z, 0.10F, 1e-5F, "WorldGrip OpenXR Z delta");

    // 300ms gap (>250ms) resets current grab anchor without jumping accumulator.
    tracker.Update(true, 0.80F, true, {0.50F, 1.50F, 0.0F}, 450'000'000LL);
    Expect(!tracker.IsActive(), "Stale sample >250ms cancels active grab");
    ExpectNear(tracker.AccumulatedDeltaOpenXr().z, 0.10F, 1e-5F,
               "Stale cancel does not add jump delta");

    // Map OpenXR delta to Unity camera-local space (head at identity orientation):
    // Pulling hand backward (+Z OpenXR -> -Z Unity) moves camera forward (+Z Unity)
    // and pulling hand down (-Y) moves camera up (+Y).
    Vector3 localDelta{};
    Expect(TryMapWorldGripDelta(accum, Quaternion{0.0F, 0.0F, 0.0F, 1.0F}, 1.0F, localDelta),
           "TryMapWorldGripDelta succeeds");
    ExpectNear(localDelta.y, 0.05F, 1e-5F, "Pulling hand down raises camera");
    ExpectNear(localDelta.z, 0.10F, 1e-5F, "Pulling hand toward self moves camera forward");

    // Apply mapped delta to Free camera rotated 90 deg yaw (+Z local -> +X world).
    VrFreeCameraRig rig;
    VrFreeCameraCommands commands;
    commands.hasModeRequest = true;
    commands.modeRequest = VrFreeCameraMode::Free;
    commands.dtSeconds = 0.016F;
    const float yaw90 = 90.0F * kPi / 180.0F;
    const Pose gamePose{{0.0F, 1.0F, 0.0F}, {0.0F, std::sin(yaw90 * 0.5F), 0.0F, std::cos(yaw90 * 0.5F)}};
    auto res = rig.Update(commands, VrFreeCameraAnchor{}, gamePose, false, {});
    commands.hasModeRequest = false;
    commands.worldGripLocalDelta = localDelta;
    res = rig.Update(commands, VrFreeCameraAnchor{}, gamePose, false, {});
    ExpectNear(res.rigPose.position.x, 0.10F, 1e-4F,
               "WorldGrip forward delta follows 90-deg rig yaw along +X");
    ExpectNear(res.rigPose.position.y, 1.05F, 1e-4F,
               "WorldGrip vertical delta raises rig Y");
}

void TestFreeCameraLocomotionScale() {
    VrFreeCameraRig rig;
    VrFreeCameraCommands commands;
    commands.hasModeRequest = true;
    commands.modeRequest = VrFreeCameraMode::Free;
    commands.dtSeconds = 0.1F;
    commands.locomotionScale = 0.5F;

    const Pose gamePose{{0.0F, 1.0F, 0.0F}, {0.0F, 0.0F, 0.0F, 1.0F}};
    auto res = rig.Update(commands, VrFreeCameraAnchor{}, gamePose, false, {});
    commands.hasModeRequest = false;
    commands.leftStickY = 1.0F;
    res = rig.Update(commands, VrFreeCameraAnchor{}, gamePose, false, {});
    ExpectNear(res.rigPose.position.z,
               VrFreeCameraRig::kFreeMoveSpeed * 0.5F * 0.1F,
               1e-4F,
               "Free camera stick movement scales by locomotionScale=0.5");
}

void TestWorldGripHandAnchoredRotation() {
    WorldGripTracker tracker;
    const Quaternion q0{0.0F, 0.0F, 0.0F, 1.0F};
    const float yawHandStep = 0.30F;
    const Quaternion q1{
        0.0F, std::sin(-yawHandStep * 0.5F), 0.0F, std::cos(-yawHandStep * 0.5F)};

    // Release sample first so WorldGripTracker arms before engaging grip.
    tracker.Update(true, 0.0F, true, {0.2F, 1.0F, -0.5F}, 90'000'000LL, false, true, q0);
    // Engage grip without trigger first (arming frame).
    tracker.Update(true, 0.85F, true, {0.2F, 1.0F, -0.5F}, 100'000'000LL, false, true, q0);
    // Move hand + squeeze trigger -> seeds trigger orientation on first held sample.
    tracker.Update(true, 0.85F, true, {0.3F, 1.0F, -0.6F}, 116'000'000LL, true, true, q0);
    // Rotate hand while still moving slightly.
    tracker.Update(true, 0.85F, true, {0.35F, 1.0F, -0.7F}, 132'000'000LL, true, true, q1);
    Expect(tracker.IsDragMoved(), "Rotation past threshold marks dragMoved");
    ExpectNear(tracker.AccumulatedYawRadians(), yawHandStep, 1e-4F,
               "WorldGripTracker accumulates hand yaw");
    Expect(tracker.HasAnchor(), "WorldGripTracker reports current hand anchor");

    // Verify exact hand-anchor world invariance in VrFreeCameraRig::Free:
    // Before step: rig is at origin (0, 1, 0), yaw = 0, hand local anchor A_prev = (0.3, 0, 0.6).
    // Hand moves to A_curr = (0.35, 0, 0.7) -> deltaLocal = -(A_curr - A_prev) = (-0.05, 0, -0.1)
    // and hand turns clockwise (+yawHandStep) -> camera rig yaw changes by -yawHandStep.
    // World point at hand BEFORE = rigPos_0 + R_y(0) * A_prev = (0.3, 1.0, 0.6).
    // World point at hand AFTER  = rigPos_1 + R_y(-yawHandStep) * A_curr MUST equal (0.3, 1.0, 0.6)!
    VrFreeCameraRig rig;
    VrFreeCameraCommands commands;
    commands.hasModeRequest = true;
    commands.modeRequest = VrFreeCameraMode::Free;
    commands.dtSeconds = 0.016F;
    const Pose gamePose{{0.0F, 1.0F, 0.0F}, {0.0F, 0.0F, 0.0F, 1.0F}};
    auto res = rig.Update(commands, VrFreeCameraAnchor{}, gamePose, false, {});
    commands.hasModeRequest = false;
    commands.worldGripLocalDelta = {-0.05F, 0.0F, -0.10F};
    commands.worldGripYawDeltaRadians = -yawHandStep;
    commands.worldGripAnchorValid = true;
    commands.worldGripAnchorLocal = {0.35F, 0.0F, 0.70F};
    res = rig.Update(commands, VrFreeCameraAnchor{}, gamePose, false, {});

    const Vector3 rotatedAnchor = gakumas::vr::pose::Rotate(
        res.rigPose.orientation, commands.worldGripAnchorLocal);
    const Vector3 handWorldAfter{
        res.rigPose.position.x + rotatedAnchor.x,
        res.rigPose.position.y + rotatedAnchor.y,
        res.rigPose.position.z + rotatedAnchor.z};
    ExpectNear(handWorldAfter.x, 0.30F, 1e-4F, "Hand world anchor X remains pinned");
    ExpectNear(handWorldAfter.y, 1.00F, 1e-4F, "Hand world anchor Y remains pinned");
    ExpectNear(handWorldAfter.z, 0.60F, 1e-4F, "Hand world anchor Z remains pinned");
}

void TestTwoHandWorldGripManipulation() {
    WorldGripTracker tracker;
    const Quaternion q0{0.0F, 0.0F, 0.0F, 1.0F};

    // Release both grips first so tracker arms both hands cleanly.
    tracker.Update(
        true, 0.0F, true, {0.20F, 1.0F, -0.50F}, 90'000'000LL,
        false, true, q0, 0.0F, true, {-0.20F, 1.0F, -0.50F});
    // Engage Right grip -> single-hand mode.
    tracker.Update(
        true, 0.85F, true, {0.20F, 1.0F, -0.50F}, 100'000'000LL,
        false, true, q0, 0.0F, true, {-0.20F, 1.0F, -0.50F});
    Expect(tracker.IsActive() && !tracker.IsTwoHanded(), "Single-hand engaged");

    // Squeeze Left grip too -> seamless transition into two-hand mode with zero delta jump.
    tracker.Update(
        true, 0.85F, true, {0.20F, 1.0F, -0.50F}, 116'000'000LL,
        false, true, q0, 0.90F, true, {-0.20F, 1.0F, -0.50F});
    Expect(tracker.IsTwoHanded(), "Two-hand mode engaged");
    Expect(tracker.ShouldSuppressLeftGripUi(),
           "Left grip UI toggle suppressed once two-hand grip engages");

    // Move midpoint +0.10 in X (from 0.0 to 0.10), steer clockwise +0.25 rad, and spread hands apart by 1.10x (0.40 -> 0.44m).
    const float yawTurn = 0.25F;
    const float halfSep = 0.22F;
    const Vector3 midNext{0.10F, 1.0F, -0.50F};
    const Vector3 rightNext{
        midNext.x + halfSep * std::cos(yawTurn),
        midNext.y,
        midNext.z + halfSep * std::sin(yawTurn)};
    const Vector3 leftNext{
        midNext.x - halfSep * std::cos(yawTurn),
        midNext.y,
        midNext.z - halfSep * std::sin(yawTurn)};
    tracker.Update(
        true, 0.85F, true, rightNext, 132'000'000LL,
        false, true, q0, 0.90F, true, leftNext);

    ExpectNear(tracker.AccumulatedDeltaOpenXr().x, 0.10F, 1e-4F,
               "Two-hand midpoint translation X");
    ExpectNear(tracker.AccumulatedYawRadians(), yawTurn, 1e-4F,
               "Two-hand horizontal yaw steering");
    ExpectNear(tracker.AccumulatedLogScale(), std::log(1.10F), 1e-4F,
               "Two-hand log scale increase");
    ExpectNear(tracker.AnchorOpenXr().x, midNext.x, 1e-4F,
               "Two-hand anchor tracks midpoint");

    // Release Right grip while Left grip still held -> Left UI suppression remains latched until Left releases.
    tracker.Update(
        true, 0.0F, true, rightNext, 148'000'000LL,
        false, true, q0, 0.90F, true, leftNext);
    Expect(!tracker.IsActive(), "Two-hand stops when Right grip releases");
    Expect(tracker.ShouldSuppressLeftGripUi(),
           "Left grip stays suppressed until Left grip itself releases");
    tracker.Update(
        true, 0.0F, true, rightNext, 164'000'000LL,
        false, true, q0, 0.0F, true, leftNext);
    Expect(!tracker.ShouldSuppressLeftGripUi(),
           "Left grip suppression clears after Left release");

    // Verify VrFreeCameraRig keeps midpoint anchor fixed under simultaneous move + yaw + scale.
    VrFreeCameraRig rig;
    VrFreeCameraCommands commands;
    commands.hasModeRequest = true;
    commands.modeRequest = VrFreeCameraMode::Free;
    commands.dtSeconds = 0.016F;
    const Pose gamePose{{0.0F, 1.0F, 0.0F}, {0.0F, 0.0F, 0.0F, 1.0F}};
    auto res = rig.Update(commands, VrFreeCameraAnchor{}, gamePose, false, {});
    commands.hasModeRequest = false;
    // Before step: scale=1.0, midpoint_prev = (0.0, 0.0, 0.5), world = (0.0, 1.0, 1.5 - 1.0?) -> (0.0, 1.0, 0.5).
    // Step moves midpoint (+0.1, 0, 0) in Unity -> midpoint_curr_phys = (0.1, 0, 0.5), deltaLocal = (-0.1, 0, 0),
    // rotates rig by -yawTurn, and spreads hands by exp(logScale) -> FreeWorldScale = 1.0 / 1.10.
    const float logScale = std::log(1.10F);
    commands.worldGripLocalDelta = {-0.10F, 0.0F, 0.0F};
    commands.worldGripYawDeltaRadians = -yawTurn;
    commands.worldGripLogScaleDelta = logScale;
    commands.worldGripAnchorValid = true;
    commands.worldGripAnchorLocal = {0.10F, 0.0F, 0.50F};
    res = rig.Update(commands, VrFreeCameraAnchor{}, gamePose, false, {});

    ExpectNear(res.worldGripScale, 1.0F / 1.10F, 1e-4F,
               "FreeWorldScale scales inversely with hand spread");
    const Vector3 scaledAnchor{
        commands.worldGripAnchorLocal.x * res.worldGripScale,
        commands.worldGripAnchorLocal.y * res.worldGripScale,
        commands.worldGripAnchorLocal.z * res.worldGripScale};
    const Vector3 rotatedAnchor = gakumas::vr::pose::Rotate(
        res.rigPose.orientation, scaledAnchor);
    const Vector3 midpointWorldAfter{
        res.rigPose.position.x + rotatedAnchor.x,
        res.rigPose.position.y + rotatedAnchor.y,
        res.rigPose.position.z + rotatedAnchor.z};
    ExpectNear(midpointWorldAfter.x, 0.00F, 1e-4F, "Two-hand midpoint X pinned");
    ExpectNear(midpointWorldAfter.y, 1.00F, 1e-4F, "Two-hand midpoint Y pinned");
    ExpectNear(midpointWorldAfter.z, 0.50F, 1e-4F, "Two-hand midpoint Z pinned");

    // Reset restores worldGripScale back to 1.0.
    commands = {};
    commands.resetPresses = 1;
    res = rig.Update(commands, VrFreeCameraAnchor{}, gamePose, false, {});
    ExpectNear(res.worldGripScale, 1.0F, 1e-4F, "Free camera reset restores scale 1.0");
}

} // namespace

int main() {
    std::cout << "Running free camera turn tests...\n";
    TestSnapTurnFreeMode();
    TestSmoothTurnFreeMode();
    TestVerticalDominanceSuppressesSmoothTurn();
    TestHeadPivotPreservation();
    TestXButtonOffToFreeHandoffSeeding();
    TestWorldGripTrackerAndFreeCameraMove();
    TestFreeCameraLocomotionScale();
    TestWorldGripHandAnchoredRotation();
    TestTwoHandWorldGripManipulation();
    std::cout << "All free camera turn tests passed.\n";
    return 0;
}
