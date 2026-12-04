#pragma once

#include <array>

namespace gakumas::vr::pose {

struct Vector3 {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;
};

struct Quaternion {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;
    float w = 1.0F;
};

struct Pose {
    Vector3 position{};
    Quaternion orientation{};
};

[[nodiscard]] bool IsFinite(const Vector3& value) noexcept;
[[nodiscard]] bool IsFinite(const Quaternion& value) noexcept;
[[nodiscard]] bool TryNormalize(Quaternion value, Quaternion& normalized) noexcept;
[[nodiscard]] Quaternion Conjugate(const Quaternion& value) noexcept;
[[nodiscard]] Quaternion Multiply(
    const Quaternion& left,
    const Quaternion& right) noexcept;
[[nodiscard]] Vector3 Rotate(
    const Quaternion& rotation,
    const Vector3& value) noexcept;

// OpenXR is right-handed with forward along -Z. Unity world space is
// left-handed with forward along +Z. This reflection preserves X/Y and flips Z.
[[nodiscard]] Pose OpenXrToUnity(const Pose& openXrPose) noexcept;

[[nodiscard]] bool TryCenterStereoPose(
    const std::array<Pose, 2>& eyes,
    Pose& center) noexcept;

// Unity LookRotation: +Z forward, Y-up. Fails when `forward` is ~0.
[[nodiscard]] bool TryLookRotation(
    const Vector3& forward,
    Quaternion& out) noexcept;

// Yaw around +Y, then pitch around local +X, same as authoredVector
// (sin(yaw)·cos(pitch), sin(pitch), cos(yaw)·cos(pitch)).
[[nodiscard]] bool TryYawPitchOrientation(
    float yawRadians,
    float pitchRadians,
    Quaternion& out) noexcept;

// Unity camera local +X is right. out = center + R·(localX, 0, 0),
// same orientation. Used to place a lighting eye on the shot's local X.
[[nodiscard]] bool TryOffsetPoseOnLocalX(
    const Pose& center,
    float localX,
    Pose& out) noexcept;

// Compose the current OpenXR head delta in the local basis of the game camera.
// The gameRequested pose remains the anchor, so Cinemachine cuts and motion are
// preserved instead of being overwritten by an absolute tracking-space pose.
[[nodiscard]] bool TryComposeGamePose(
    const Pose& gameRequested,
    const Pose& openXrBaseline,
    const Pose& openXrCurrent,
    float worldScale,
    Pose& composed) noexcept;

// Decompose a Unity rotation (+Z forward, +Y up, +X right) into
// Yaw(around +Y) * Pitch(around local +X) * Roll(around local +Z).
[[nodiscard]] bool TryDecomposeUnityYawPitchRoll(
    const Quaternion& rotation,
    float& yawRadians,
    float& pitchRadians,
    float& rollRadians) noexcept;

// Reconstruct a Unity rotation from Yaw(Y) * Pitch(X) * Roll(Z).
[[nodiscard]] bool TryFromYawPitchRoll(
    float yawRadians,
    float pitchRadians,
    float rollRadians,
    Quaternion& out) noexcept;

// Roll-isolated pose composition and World Grip delta mapping adapted from
// deadpixel134/gakumas-vr (GPL-3.0-only): removes HMD entry-tilt roll leakage
// (from multiplying raw relative quaternions at a tilted origin) and optionally
// strips game camera Dutch-angle roll so only post-entry physical head tilt remains.
[[nodiscard]] bool TryComposeGamePoseRollIsolated(
    const Pose& gameRequested,
    const Pose& openXrBaseline,
    const Pose& openXrCurrent,
    float headTranslationScale,
    Pose& composed,
    bool stripGameRoll = true,
    float eyeOffsetScale = -1.0F) noexcept;

// Compose an eye or center pose with separate head-translation and eye-offset
// (IPD) scales, and optional Roll isolation.
[[nodiscard]] bool TryComposeGamePoseScaled(
    const Pose& gameRequested,
    const Pose& openXrBaseline,
    const Vector3& openXrHeadCenterPosition,
    const Pose& openXrCurrent,
    float headTranslationScale,
    float eyeOffsetScale,
    Pose& composed,
    bool isolateRoll,
    bool stripGameRoll) noexcept;

// Map a tracking-space hand displacement (OpenXR) into Unity camera-local
// translation for World Grip movement (negated so pulling the world toward you
// moves the viewpoint forward).
[[nodiscard]] bool TryMapWorldGripDelta(
    const Vector3& handDeltaOpenXr,
    const Quaternion& openXrBaselineOrientation,
    float headTranslationScale,
    Vector3& unityCameraLocalDelta) noexcept;

// Map a tracking-space OpenXR point (such as a hand anchor) into Unity
// rig-local coordinates relative to `openXrBaseline`.
[[nodiscard]] bool TryMapOpenXrPointToUnityLocal(
    const Vector3& pointOpenXr,
    const Pose& openXrBaseline,
    float headTranslationScale,
    Vector3& unityLocalPoint) noexcept;

// Extract incremental Unity +Y yaw delta (radians) from two consecutive OpenXR
// tracking-space controller orientations without gimbal lock.
[[nodiscard]] bool TryExtractWorldGripYawDelta(
    const Quaternion& previousOrientationOpenXr,
    const Quaternion& currentOrientationOpenXr,
    float& handYawDeltaUnityRadians) noexcept;

// Extract incremental Unity +Y yaw delta (radians) from consecutive left->right
// hand span vectors in OpenXR tracking space.
[[nodiscard]] bool TryExtractTwoHandYawDeltaOpenXr(
    const Vector3& previousSpanOpenXr,
    const Vector3& currentSpanOpenXr,
    float& handYawDeltaUnityRadians) noexcept;

} // namespace gakumas::vr::pose
