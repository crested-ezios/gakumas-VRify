#include "../../src/vr/pose/PoseMath.hpp"
#include "../../src/vr/pose/RelativePoseBridge.hpp"
#include "../../src/vr/pose/SpatialScaleProfile.hpp"
#include "../../src/vr/pose/StereoPoseMailbox.hpp"
#include "../../src/vr/camera/ProjectionIntrinsics.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>

namespace {

using gakumas::vr::pose::BridgeUpdateResult;
using gakumas::vr::pose::Pose;
using gakumas::vr::pose::Quaternion;
using gakumas::vr::pose::StereoPoseMailbox;
using gakumas::vr::pose::StereoPoseSample;
using gakumas::vr::pose::Vector3;

constexpr float kPi = 3.14159265358979323846F;

[[noreturn]] void Fail(const char* message) {
    std::cerr << "head-pose core test failed: " << message << '\n';
    std::exit(1);
}

void Expect(bool condition, const char* message) {
    if (!condition) {
        Fail(message);
    }
}

void ExpectNear(float actual, float expected, const char* message) {
    if (std::abs(actual - expected) > 1.0e-4F) {
        std::cerr << message << ": expected " << expected << ", got " << actual << '\n';
        std::exit(1);
    }
}

Quaternion AxisAngleY(float degrees) {
    const float halfRadians = degrees * kPi / 360.0F;
    return {0.0F, std::sin(halfRadians), 0.0F, std::cos(halfRadians)};
}

StereoPoseSample MakeStereoSample(
    std::uint64_t sessionGeneration,
    std::uint64_t poseEpoch,
    std::int64_t publishTime,
    Vector3 center,
    Quaternion orientation = {}) {
    StereoPoseSample sample;
    sample.valid = true;
    sample.sessionGeneration = sessionGeneration;
    sample.poseEpoch = poseEpoch;
    sample.referenceSpaceType = 3;
    sample.hostPublishTimeNanoseconds = publishTime;
    sample.viewCount = 2;
    sample.eyes[0].pose = {
        {center.x - 0.032F, center.y, center.z}, orientation};
    sample.eyes[1].pose = {
        {center.x + 0.032F, center.y, center.z}, orientation};
    return sample;
}

void TestCoordinateConversionAndComposition() {
    const Pose xr{{1.0F, 2.0F, -3.0F}, {0.1F, 0.2F, 0.3F, 0.9F}};
    const Pose unity = gakumas::vr::pose::OpenXrToUnity(xr);
    ExpectNear(unity.position.x, 1.0F, "OpenXR X conversion");
    ExpectNear(unity.position.y, 2.0F, "OpenXR Y conversion");
    ExpectNear(unity.position.z, 3.0F, "OpenXR Z conversion");
    ExpectNear(unity.orientation.x, -0.1F, "OpenXR quaternion X conversion");
    ExpectNear(unity.orientation.y, -0.2F, "OpenXR quaternion Y conversion");
    ExpectNear(unity.orientation.z, 0.3F, "OpenXR quaternion Z conversion");

    Pose composed{};
    const Pose game{{10.0F, 20.0F, 30.0F}, {}};
    const Pose baseline{{0.0F, 0.0F, 0.0F}, {}};
    const Pose moved{{0.0F, 0.0F, -0.25F}, {}};
    Expect(
        gakumas::vr::pose::TryComposeGamePose(
            game, baseline, moved, 2.0F, composed),
        "identity pose composition");
    ExpectNear(composed.position.x, 10.0F, "scaled local X");
    ExpectNear(composed.position.y, 20.0F, "scaled local Y");
    ExpectNear(composed.position.z, 30.5F, "scaled local Z");

    const Pose turnedGame{{1.0F, 2.0F, 3.0F}, AxisAngleY(90.0F)};
    Expect(
        gakumas::vr::pose::TryComposeGamePose(
            turnedGame, baseline, moved, 1.0F, composed),
        "camera-local translation composition");
    ExpectNear(composed.position.x, 1.25F, "camera-local offset follows cut rotation");
    ExpectNear(composed.position.y, 2.0F, "camera-local rotated Y");
    ExpectNear(composed.position.z, 3.0F, "camera-local rotated Z");

    const Pose rotatedHead{{}, AxisAngleY(30.0F)};
    Expect(
        gakumas::vr::pose::TryComposeGamePose(
            game, baseline, rotatedHead, 1.0F, composed),
        "head rotation composition");
    const Vector3 forward = gakumas::vr::pose::Rotate(
        composed.orientation,
        {0.0F, 0.0F, 1.0F});
    ExpectNear(forward.x, -0.5F, "OpenXR yaw handedness");
    ExpectNear(forward.z, std::cos(30.0F * kPi / 180.0F), "OpenXR yaw magnitude");

    const Pose invalid{{}, {0.0F, 0.0F, 0.0F, 0.0F}};
    Expect(
        !gakumas::vr::pose::TryComposeGamePose(
            game, invalid, moved, 1.0F, composed),
        "zero quaternion must fail closed");

    const Pose headset{{10.0F, 20.0F, 30.0F}, {}};
    const Pose hmdOpenXr{{0.0F, 0.0F, 0.0F}, {}};
    const Pose handOpenXr{{0.20F, -0.10F, -0.30F}, {}};
    Expect(
        gakumas::vr::pose::TryComposeGamePose(
            headset, hmdOpenXr, handOpenXr, 1.0F, composed),
        "tracking-space hand composes into Unity world");
    ExpectNear(composed.position.x, 10.20F, "hand world X follows OpenXR +X");
    ExpectNear(composed.position.y, 19.90F, "hand world Y follows OpenXR +Y");
    ExpectNear(composed.position.z, 30.30F, "hand world Z flips OpenXR -Z");

    const Pose yawedHeadset{{1.0F, 2.0F, 3.0F}, AxisAngleY(90.0F)};
    Expect(
        gakumas::vr::pose::TryComposeGamePose(
            yawedHeadset, hmdOpenXr, handOpenXr, 1.0F, composed),
        "hand offset follows headset yaw");
    ExpectNear(composed.position.x, 1.30F, "yawed hand uses camera-local +X from OpenXR -Z");
    ExpectNear(composed.position.y, 1.90F, "yawed hand Y");
    ExpectNear(composed.position.z, 2.80F, "yawed hand uses camera-local -Z from OpenXR +X");
}

void TestStereoCenterAndMailboxEpochs() {
    std::array<Pose, 2> eyes{
        Pose{{-0.032F, 1.6F, 0.0F}, AxisAngleY(10.0F)},
        Pose{{0.032F, 1.6F, 0.0F}, AxisAngleY(10.0F)},
    };
    eyes[1].orientation = {
        -eyes[1].orientation.x,
        -eyes[1].orientation.y,
        -eyes[1].orientation.z,
        -eyes[1].orientation.w,
    };
    Pose center{};
    Expect(
        gakumas::vr::pose::TryCenterStereoPose(eyes, center),
        "stereo center with equivalent quaternion signs");
    ExpectNear(center.position.x, 0.0F, "stereo center X");
    ExpectNear(center.position.y, 1.6F, "stereo center Y");

    StereoPoseMailbox mailbox;
    StereoPoseSample published = MakeStereoSample(4, 0, 0, {});
    mailbox.Publish(published);
    StereoPoseSample read{};
    Expect(mailbox.Read(read), "mailbox first publish");
    const std::uint64_t firstEpoch = read.poseEpoch;
    const std::uint64_t firstRevision = read.revision;
    Expect(firstEpoch != 0, "mailbox assigns pose epoch");
    Expect(read.hostPublishTimeNanoseconds > 0, "mailbox assigns host timestamp");

    mailbox.Publish(published);
    Expect(mailbox.Read(read), "mailbox repeated publish");
    Expect(read.poseEpoch == firstEpoch, "continuous tracking keeps epoch");
    Expect(read.revision > firstRevision, "publish increments revision");

    mailbox.Invalidate(4, 3);
    Expect(!mailbox.Read(read), "mailbox invalidation");
    mailbox.Publish(published);
    Expect(mailbox.Read(read), "mailbox tracking reacquisition");
    Expect(read.poseEpoch > firstEpoch, "reacquisition starts a new epoch");
    const std::uint64_t reacquiredEpoch = read.poseEpoch;

    published.sessionGeneration = 5;
    mailbox.Publish(published);
    Expect(mailbox.Read(read), "mailbox new session publish");
    Expect(read.poseEpoch > reacquiredEpoch, "new session starts a new epoch");
}

void TestRelativeBridgeLifecycleAndCuts() {
    constexpr std::int64_t now = 10'000'000'000LL;
    constexpr std::int64_t maximumAge = 250'000'000LL;
    gakumas::vr::pose::RelativePoseBridge bridge;
    Pose output{};
    const Pose gameA{{1.0F, 2.0F, 3.0F}, {}};
    const Pose gameB{{10.0F, 20.0F, 30.0F}, AxisAngleY(90.0F)};

    auto sample = MakeStereoSample(7, 11, now - 1'000'000LL, {});
    Expect(
        bridge.Update(gameA, sample, now, maximumAge, 1.0F, output) ==
            BridgeUpdateResult::BaselineLatched,
        "first tracked pose latches baseline");
    ExpectNear(output.position.x, gameA.position.x, "baseline preserves game pose");

    gakumas::vr::pose::RelativePoseBridge stereoBridge;
    gakumas::vr::pose::StereoComposedPose stereoOutput{};
    Expect(
        stereoBridge.UpdateStereo(
            gameA, sample, now, maximumAge, 1.0F, stereoOutput) ==
            BridgeUpdateResult::BaselineLatched,
        "stereo baseline latches");
    ExpectNear(
        stereoOutput.eyes[0].position.x,
        gameA.position.x - 0.032F,
        "baseline keeps left-eye IPD offset");
    ExpectNear(
        stereoOutput.eyes[1].position.x,
        gameA.position.x + 0.032F,
        "baseline keeps right-eye IPD offset");

    sample.eyes[0].pose.position.z = -0.20F;
    sample.eyes[1].pose.position.z = -0.20F;
    Expect(
        bridge.Update(gameA, sample, now, maximumAge, 1.0F, output) ==
            BridgeUpdateResult::Applied,
        "tracked motion applies");
    ExpectNear(output.position.z, 3.20F, "tracked forward motion");

    Expect(
        bridge.Update(gameB, sample, now, maximumAge, 1.0F, output) ==
            BridgeUpdateResult::Applied,
        "game camera cut remains live");
    ExpectNear(output.position.x, 10.20F, "head delta follows new game camera basis");
    ExpectNear(output.position.z, 30.0F, "cut anchor is not frozen");

    StereoPoseSample stale = sample;
    stale.hostPublishTimeNanoseconds = now - maximumAge - 1;
    Expect(
        bridge.Update(gameA, stale, now, maximumAge, 1.0F, output) ==
            BridgeUpdateResult::Unavailable,
        "stale pose fails closed");

    sample.hostPublishTimeNanoseconds = now;
    Expect(
        bridge.Update(gameA, sample, now, maximumAge, 1.0F, output) ==
            BridgeUpdateResult::BaselineLatched,
        "fresh pose after staleness re-centers");

    sample.poseEpoch = 12;
    Expect(
        bridge.Update(gameB, sample, now, maximumAge, 1.0F, output) ==
            BridgeUpdateResult::BaselineLatched,
        "tracking epoch change re-centers");
    ExpectNear(output.position.x, gameB.position.x, "epoch reset preserves cut pose");

    sample.valid = false;
    Expect(
        bridge.Update(gameA, sample, now, maximumAge, 1.0F, output) ==
            BridgeUpdateResult::Unavailable,
        "invalid pose stops bridge writes");

    sample = MakeStereoSample(8, 13, now, {});
    Expect(
        bridge.Update(gameA, sample, now, maximumAge, 1.0F, output) ==
            BridgeUpdateResult::BaselineLatched,
        "session change re-centers");

    sample.eyes[0].pose.position.x = std::numeric_limits<float>::quiet_NaN();
    Expect(
        bridge.Update(gameA, sample, now, maximumAge, 1.0F, output) ==
            BridgeUpdateResult::Unavailable,
        "non-finite tracking data fails closed");
}

void TestProjectionScalarIntrinsics() {
    using gakumas::vr::camera::PhysicalCameraIntrinsics;
    using gakumas::vr::camera::ProjectionIntrinsics;
    using gakumas::vr::camera::TryDerivePhysicalCameraIntrinsics;
    using gakumas::vr::camera::TryDeriveProjectionIntrinsics;

    ProjectionIntrinsics symmetric{};
    Expect(
        TryDeriveProjectionIntrinsics(
            -kPi * 0.25F, kPi * 0.25F,
            -kPi * 0.25F, kPi * 0.25F, symmetric),
        "symmetric projection intrinsics");
    ExpectNear(symmetric.verticalFieldOfViewDegrees, 90.0F,
               "symmetric vertical FOV");
    ExpectNear(symmetric.aspect, 1.0F, "symmetric aspect");
    ExpectNear(symmetric.lensShiftX, 0.0F, "symmetric horizontal lens shift");
    ExpectNear(symmetric.lensShiftY, 0.0F, "symmetric vertical lens shift");
    ExpectNear(symmetric.projectionM00, 1.0F, "symmetric projection m00");
    ExpectNear(symmetric.projectionM11, 1.0F, "symmetric projection m11");

    PhysicalCameraIntrinsics symmetricPhysical{};
    Expect(
        TryDerivePhysicalCameraIntrinsics(
            symmetric, 24.0F, symmetricPhysical),
        "symmetric physical camera intrinsics");
    ExpectNear(symmetricPhysical.sensorWidthMillimeters, 24.0F,
               "symmetric physical sensor width");
    ExpectNear(symmetricPhysical.sensorHeightMillimeters, 24.0F,
               "symmetric physical sensor height");
    ExpectNear(symmetricPhysical.focalLengthMillimeters, 12.0F,
               "symmetric physical focal length");

    constexpr float left = -1.2F;
    constexpr float right = 0.8F;
    constexpr float bottom = -1.1F;
    constexpr float top = 0.9F;
    ProjectionIntrinsics asymmetric{};
    Expect(
        TryDeriveProjectionIntrinsics(
            std::atan(left), std::atan(right),
            std::atan(bottom), std::atan(top), asymmetric),
        "asymmetric projection intrinsics");
    const float halfHeight = std::tan(
        asymmetric.verticalFieldOfViewDegrees * kPi / 360.0F);
    const float halfWidth = halfHeight * asymmetric.aspect;
    const float centerX = 2.0F * halfWidth * asymmetric.lensShiftX;
    const float centerY = 2.0F * halfHeight * asymmetric.lensShiftY;
    ExpectNear(centerX - halfWidth, left, "reconstructed left tangent");
    ExpectNear(centerX + halfWidth, right, "reconstructed right tangent");
    ExpectNear(centerY - halfHeight, bottom, "reconstructed bottom tangent");
    ExpectNear(centerY + halfHeight, top, "reconstructed top tangent");
    ExpectNear(asymmetric.projectionM02,
               (left + right) / (right - left),
               "asymmetric projection m02");
    ExpectNear(asymmetric.projectionM12,
               (bottom + top) / (top - bottom),
               "asymmetric projection m12");

    PhysicalCameraIntrinsics asymmetricPhysical{};
    Expect(
        TryDerivePhysicalCameraIntrinsics(
            asymmetric, 24.0F, asymmetricPhysical),
        "asymmetric physical camera intrinsics");
    ExpectNear(asymmetricPhysical.sensorWidthMillimeters,
               24.0F * asymmetric.aspect,
               "asymmetric physical sensor width");
    ExpectNear(asymmetricPhysical.sensorHeightMillimeters, 24.0F,
               "asymmetric physical sensor height");
    ExpectNear(asymmetricPhysical.focalLengthMillimeters,
               12.0F * asymmetric.projectionM11,
               "asymmetric physical focal length");

    ProjectionIntrinsics invalid{};
    Expect(
        !TryDeriveProjectionIntrinsics(
            0.1F, -0.1F, -0.5F, 0.5F, invalid),
        "inverted projection fails closed");
    Expect(
        !TryDerivePhysicalCameraIntrinsics(
            symmetric, 0.0F, symmetricPhysical),
        "invalid physical sensor height fails closed");
}

} // namespace

void TestOffsetPoseOnLocalX() {
    Pose out{};
    const Pose identity{{1.0F, 2.0F, 3.0F}, {}};
    Expect(
        gakumas::vr::pose::TryOffsetPoseOnLocalX(identity, 0.032F, out),
        "identity local-X offset");
    ExpectNear(out.position.x, 1.032F, "identity local +X");
    ExpectNear(out.position.y, 2.0F, "identity local Y unchanged");
    ExpectNear(out.position.z, 3.0F, "identity local Z unchanged");

    const Pose yaw180{{0.0F, 0.0F, 0.0F}, AxisAngleY(180.0F)};
    Expect(
        gakumas::vr::pose::TryOffsetPoseOnLocalX(yaw180, 0.032F, out),
        "yaw-180 local-X offset");
    ExpectNear(out.position.x, -0.032F, "yaw-180 local +X is world -X");
    ExpectNear(out.position.y, 0.0F, "yaw-180 local Y unchanged");
    ExpectNear(out.position.z, 0.0F, "yaw-180 local Z unchanged");

    Expect(
        !gakumas::vr::pose::TryOffsetPoseOnLocalX(
            identity, std::numeric_limits<float>::quiet_NaN(), out),
        "NaN local-X fails closed");
}

void TestTicketAdmissionIgnoresWallClock() {
    using gakumas::vr::pose::PoseAdmission;
    StereoPoseMailbox mailbox;
    auto sample = MakeStereoSample(7, 11, 0, {});
    sample.frameId = 4;
    sample.inputEpoch = 2;
    sample.viewStateFlags = 0xF;
    mailbox.Publish(sample);
    StereoPoseSample stored{};
    Expect(mailbox.ReadByFrameId(4, stored), "ticket slot stores N");
    sample.frameId = 5;
    mailbox.Publish(sample);
    StereoPoseSample first{};
    Expect(mailbox.ReadByFrameId(4, first), "N stays readable after N+1 publish");
    Expect(first.frameId == 4, "ReadByFrameId does not return latest-wins");

    PoseAdmission admission{};
    admission.frameId = 4;
    admission.sessionGeneration = 7;
    admission.inputEpoch = 2;
    admission.referenceSpaceType = 3;
    StereoPoseSample accepted{};
    Expect(mailbox.ReadAccepted(admission, accepted), "matching ticket is accepted");

    PoseAdmission wrongTicket = admission;
    wrongTicket.frameId = 99;
    Expect(!mailbox.ReadAccepted(wrongTicket, accepted), "wrong frameId is rejected");
    PoseAdmission wrongEpoch = admission;
    wrongEpoch.inputEpoch = 8;
    Expect(!mailbox.ReadAccepted(wrongEpoch, accepted), "wrong input epoch is rejected");

    gakumas::vr::pose::RelativePoseBridge bridge;
    Pose output{};
    const Pose game{{1.0F, 2.0F, 3.0F}, {}};
    constexpr std::int64_t now = 10'000'000'000LL;
    first.hostPublishTimeNanoseconds = now - 500'000'000LL;
    Expect(
        bridge.Update(game, first, now, 250'000'000LL, 1.0F, output, &admission) ==
            BridgeUpdateResult::BaselineLatched,
        "same ticket 500 ms later is still valid");
    first.hostPublishTimeNanoseconds = now - 300'000'000LL;
    Expect(
        bridge.Update(game, first, now, 250'000'000LL, 1.0F, output, &admission) ==
            BridgeUpdateResult::Applied,
        "same ticket 300 ms later stays live");

    StereoPoseSample freshWrong = first;
    freshWrong.frameId = 6;
    freshWrong.hostPublishTimeNanoseconds = now;
    PoseAdmission current = admission;
    Expect(
        bridge.Update(game, freshWrong, now, 250'000'000LL, 1.0F, output, &current) ==
            BridgeUpdateResult::Unavailable,
        "fresh sample with the wrong ticket is rejected");
    freshWrong.cancelled = true;
    freshWrong.frameId = 4;
    Expect(
        bridge.Update(game, freshWrong, now, 250'000'000LL, 1.0F, output, &admission) ==
            BridgeUpdateResult::Unavailable,
        "cancelled ticket is rejected");
}

Quaternion AxisAngleZ(float degrees) {
    const float halfRadians = degrees * kPi / 360.0F;
    return {0.0F, 0.0F, std::sin(halfRadians), std::cos(halfRadians)};
}

void TestRollIsolationComposition() {
    using gakumas::vr::pose::Multiply;
    using gakumas::vr::pose::OpenXrToUnity;
    using gakumas::vr::pose::TryComposeGamePoseRollIsolated;
    using gakumas::vr::pose::TryDecomposeUnityYawPitchRoll;
    using gakumas::vr::pose::TryFromYawPitchRoll;

    // 1. Game camera with 30-deg Dutch-angle roll is leveled when stripGameRoll=true.
    Quaternion gameTilted{};
    Expect(TryFromYawPitchRoll(0.5F, -0.2F, 30.0F * kPi / 180.0F, gameTilted),
           "build tilted game camera");
    const Pose gamePose{{1.0F, 2.0F, 3.0F}, gameTilted};
    const Pose originNeutral{{}, {}};
    Pose composed{};
    Expect(TryComposeGamePoseRollIsolated(gamePose, originNeutral, originNeutral, 1.0F, composed, true),
           "strip game camera roll");
    float yaw = 0.0F, pitch = 0.0F, roll = 0.0F;
    Expect(TryDecomposeUnityYawPitchRoll(composed.orientation, yaw, pitch, roll),
           "decompose stripped composed pose");
    ExpectNear(yaw, 0.5F, "stripped pose keeps game yaw");
    ExpectNear(pitch, -0.2F, "stripped pose keeps game pitch");
    ExpectNear(roll, 0.0F, "stripped pose removes game roll");

    // 2. Horizontal translation uses leveled game basis (tilted game camera roll
    //    must not push sideways head motion up/down).
    const Pose stepRight{{0.5F, 0.0F, 0.0F}, {}};
    Expect(TryComposeGamePoseRollIsolated(
               {{0.0F, 0.0F, 0.0F}, AxisAngleZ(45.0F)},
               originNeutral, stepRight, 1.0F, composed, true),
           "leveled translation basis");
    ExpectNear(composed.position.y, 0.0F, "leveled translation keeps Y flat");
    ExpectNear(composed.position.x, 0.5F, "leveled translation keeps X");

    // 3. Tilted HMD entry origin (15-deg roll) + 60-deg physical yaw produces ~0 roll.
    Quaternion unityTiltedOrigin{};
    Expect(TryFromYawPitchRoll(0.0F, 0.0F, 15.0F * kPi / 180.0F, unityTiltedOrigin),
           "tilted unity origin");
    Quaternion unityYawedSameTilt{};
    Expect(TryFromYawPitchRoll(-60.0F * kPi / 180.0F, 0.0F, 15.0F * kPi / 180.0F, unityYawedSameTilt),
           "yawed unity pose with unchanged entry tilt");
    // OpenXrToUnity is its own inverse on orientation (-x, -y, z, w).
    const Pose xrOrigin{{}, OpenXrToUnity({{}, unityTiltedOrigin}).orientation};
    const Pose xrYawed{{}, OpenXrToUnity({{}, unityYawedSameTilt}).orientation};
    Expect(TryComposeGamePoseRollIsolated(
               {{}, {}}, xrOrigin, xrYawed, 1.0F, composed, true),
           "yaw at tilted origin");
    Expect(TryDecomposeUnityYawPitchRoll(composed.orientation, yaw, pitch, roll),
           "decompose tilted origin yaw");
    ExpectNear(yaw, -60.0F * kPi / 180.0F, "physical yaw preserved");
    ExpectNear(roll, 0.0F, "no roll leakage from tilted origin yaw");

    // 4. Additional 15-deg physical head tilt after entry produces ~15-deg final roll.
    Quaternion unityExtraTilt{};
    Expect(TryFromYawPitchRoll(0.0F, 0.0F, 30.0F * kPi / 180.0F, unityExtraTilt),
           "unity pose with +15 deg physical roll");
    const Pose xrExtraTilt{{}, OpenXrToUnity({{}, unityExtraTilt}).orientation};
    Expect(TryComposeGamePoseRollIsolated(
               {{}, {}}, xrOrigin, xrExtraTilt, 1.0F, composed, true),
           "extra physical head tilt");
    Expect(TryDecomposeUnityYawPitchRoll(composed.orientation, yaw, pitch, roll),
           "decompose extra physical tilt");
    ExpectNear(roll, 15.0F * kPi / 180.0F, "physical post-entry roll delta retained");

    // 5. stripGameRoll=false preserves game camera roll (FirstPerson TurnAndTilt).
    Expect(TryComposeGamePoseRollIsolated(gamePose, originNeutral, originNeutral, 1.0F, composed, false),
           "preserve game roll when stripGameRoll=false");
    Expect(TryDecomposeUnityYawPitchRoll(composed.orientation, yaw, pitch, roll),
           "decompose preserved game roll");
    ExpectNear(roll, 30.0F * kPi / 180.0F, "game roll preserved when requested");

    // 6. RelativePoseBridge isolates roll when isolateRoll=true.
    gakumas::vr::pose::RelativePoseBridge isoBridge;
    gakumas::vr::pose::StereoComposedPose isoOut{};
    auto s0 = MakeStereoSample(1, 1, 1'000'000LL, {}, xrOrigin.orientation);
    Expect(isoBridge.UpdateStereo(gamePose, s0, 1'000'000LL, 100'000'000LL, 1.0F, isoOut, nullptr, true, true) ==
               BridgeUpdateResult::BaselineLatched,
           "roll-isolated bridge latch");
    Expect(TryDecomposeUnityYawPitchRoll(isoOut.center.orientation, yaw, pitch, roll),
           "decompose bridge latch");
    ExpectNear(roll, 0.0F, "bridge latch strips initial game and origin roll");
    auto s1 = MakeStereoSample(1, 1, 2'000'000LL, {}, xrYawed.orientation);
    Expect(isoBridge.UpdateStereo(gamePose, s1, 2'000'000LL, 100'000'000LL, 1.0F, isoOut, nullptr, true, true) ==
               BridgeUpdateResult::Applied,
           "roll-isolated bridge yaw apply");
    Expect(TryDecomposeUnityYawPitchRoll(isoOut.center.orientation, yaw, pitch, roll),
           "decompose bridge yaw");
    ExpectNear(roll, 0.0F, "bridge yaw keeps zero roll");
}

void TestSpatialScaleProfileAndIpd() {
    using gakumas::vr::pose::ResolveSpatialScale;
    using gakumas::vr::pose::SpatialScaleProfile;

    // 1. Default profile produces identity 1.0x multipliers.
    SpatialScaleProfile def{};
    const auto defResolved = ResolveSpatialScale(def, 1.0F);
    ExpectNear(defResolved.eyeOffsetScale, 1.0F, "default eyeOffsetScale");
    ExpectNear(defResolved.headTranslationScale, 1.0F, "default headTranslationScale");
    ExpectNear(defResolved.locomotionScale, 1.0F, "default locomotionScale");

    // 2. Perceived scale 2.0x (bigger idols) auto-links head/move/eye to 0.5x,
    //    while ipdScale 0.5x halves IPD independently (0.5 * 0.5 = 0.25x).
    SpatialScaleProfile autoProfile{};
    autoProfile.perceivedScale = 2.0F;
    autoProfile.ipdScale = 0.5F;
    autoProfile.autoLink = true;
    const auto autoResolved = ResolveSpatialScale(autoProfile, 1.0F);
    ExpectNear(autoResolved.headTranslationScale, 0.5F, "auto headScale = 1/2");
    ExpectNear(autoResolved.locomotionScale, 0.5F, "auto moveScale = 1/2");
    ExpectNear(autoResolved.eyeOffsetScale, 0.25F, "auto IPD = (1/2) * 0.5");

    // 3. Manual mode uses independent head/move/IPD multipliers.
    SpatialScaleProfile manualProfile{};
    manualProfile.perceivedScale = 2.0F;
    manualProfile.ipdScale = 1.5F;
    manualProfile.autoLink = false;
    manualProfile.headScale = 0.8F;
    manualProfile.locomotionScale = 1.25F;
    const auto manualResolved = ResolveSpatialScale(manualProfile, 1.0F);
    ExpectNear(manualResolved.eyeOffsetScale, 1.5F, "manual eyeOffsetScale");
    ExpectNear(manualResolved.headTranslationScale, 0.8F, "manual headScale");
    ExpectNear(manualResolved.locomotionScale, 1.25F, "manual locomotionScale");

    // 4. RelativePoseBridge applies headTranslationScale and eyeOffsetScale separately.
    gakumas::vr::pose::RelativePoseBridge bridge;
    gakumas::vr::pose::StereoComposedPose out{};
    const Pose game{{10.0F, 2.0F, 3.0F}, {}};
    auto s0 = MakeStereoSample(1, 1, 1'000'000LL, {0.0F, 0.0F, 0.0F});
    Expect(bridge.UpdateStereo(game, s0, 1'000'000LL, 100'000'000LL, 0.5F, out, nullptr, true, true, 2.0F) ==
               BridgeUpdateResult::BaselineLatched,
           "spatial bridge latch");
    // Baseline IPD half-width is 0.032m; with eyeOffsetScale=2.0 -> +-0.064m.
    ExpectNear(out.eyes[0].position.x, 10.0F - 0.064F, "scaled left eye IPD");
    ExpectNear(out.eyes[1].position.x, 10.0F + 0.064F, "scaled right eye IPD");

    // Move head +0.40m in X; with headTranslationScale=0.5, center moves +0.20m
    // while eye separation remains +-0.064m around center.
    auto s1 = MakeStereoSample(1, 1, 2'000'000LL, {0.40F, 0.0F, 0.0F});
    Expect(bridge.UpdateStereo(game, s1, 2'000'000LL, 100'000'000LL, 0.5F, out, nullptr, true, true, 2.0F) ==
               BridgeUpdateResult::Applied,
           "spatial bridge move");
    ExpectNear(out.center.position.x, 10.20F, "head translation uses headScale=0.5");
    ExpectNear(out.eyes[0].position.x, 10.20F - 0.064F, "left eye keeps scaled IPD after move");
    ExpectNear(out.eyes[1].position.x, 10.20F + 0.064F, "right eye keeps scaled IPD after move");
}

void TestWorldGripPointAndYawMath() {
    const Pose baseline{{0.1F, 1.0F, -0.2F}, {0.0F, 0.0F, 0.0F, 1.0F}};
    Vector3 anchorLocal{};
    Expect(gakumas::vr::pose::TryMapOpenXrPointToUnityLocal(
               {0.3F, 1.2F, -0.7F}, baseline, 0.5F, anchorLocal),
           "TryMapOpenXrPointToUnityLocal succeeds");
    // OpenXR delta = (+0.2, +0.2, -0.5) -> Unity local = (+0.2, +0.2, +0.5) * 0.5
    ExpectNear(anchorLocal.x, 0.10F, "anchor X mapped and scaled");
    ExpectNear(anchorLocal.y, 0.10F, "anchor Y mapped and scaled");
    ExpectNear(anchorLocal.z, 0.25F, "anchor Z inverted OpenXR->Unity and scaled");

    // In OpenXR (+Y up, right-handed), turning right (-theta around +Y) yields
    // positive Unity +Y yaw (+theta).
    const float angle = 0.25F;
    const Quaternion qPrev{0.0F, 0.0F, 0.0F, 1.0F};
    const Quaternion qCurr{0.0F, std::sin(-angle * 0.5F), 0.0F, std::cos(-angle * 0.5F)};
    float yawDelta = 0.0F;
    Expect(gakumas::vr::pose::TryExtractWorldGripYawDelta(qPrev, qCurr, yawDelta),
           "TryExtractWorldGripYawDelta succeeds");
    ExpectNear(yawDelta, angle, "OpenXR clockwise yaw maps to +Unity yaw");

    const Quaternion qSpike{0.0F, std::sin(-1.2F * 0.5F), 0.0F, std::cos(-1.2F * 0.5F)};
    Expect(!gakumas::vr::pose::TryExtractWorldGripYawDelta(qPrev, qSpike, yawDelta),
           "Tracking orientation spike must be rejected");

    // Two-hand span steering: in OpenXR, left=(-0.3,0,-0.5), right=(+0.3,0,-0.5)
    // has Unity span = (+0.6, 0, 0). Rotating the span clockwise by +0.20 rad around +Y
    // turns Unity (+X -> -Z): span_curr_unity = (0.6*cos, 0, -0.6*sin),
    // which corresponds to OpenXR span = (0.6*cos, 0, +0.6*sin).
    const float twoHandTurn = 0.20F;
    const Vector3 spanPrev{0.60F, 0.0F, 0.0F};
    const Vector3 spanCurr{
        0.60F * std::cos(twoHandTurn), 0.0F, 0.60F * std::sin(twoHandTurn)};
    float twoHandYaw = 0.0F;
    Expect(gakumas::vr::pose::TryExtractTwoHandYawDeltaOpenXr(
               spanPrev, spanCurr, twoHandYaw),
           "TryExtractTwoHandYawDeltaOpenXr succeeds");
    ExpectNear(twoHandYaw, twoHandTurn, "Two-hand clockwise span delta matches Unity +Y yaw");

    // Tiny span below 6cm minimum separation must be rejected to avoid jitter spikes.
    Expect(!gakumas::vr::pose::TryExtractTwoHandYawDeltaOpenXr(
               {0.02F, 0.0F, 0.0F}, {0.0F, 0.0F, 0.02F}, twoHandYaw),
           "Too-close hand span must be rejected");
}

int main() {
    TestCoordinateConversionAndComposition();
    TestOffsetPoseOnLocalX();
    TestStereoCenterAndMailboxEpochs();
    TestRelativeBridgeLifecycleAndCuts();
    TestTicketAdmissionIgnoresWallClock();
    TestProjectionScalarIntrinsics();
    TestRollIsolationComposition();
    TestSpatialScaleProfileAndIpd();
    TestWorldGripPointAndYawMath();
    std::cout << "Head-pose core tests passed.\n";
    return 0;
}
