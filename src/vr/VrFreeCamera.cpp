#include "VrFreeCamera.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace gakumas::vr::camera {
namespace {

constexpr float kPi = 3.14159265358979323846F;

std::atomic<int> publishedMode{static_cast<int>(VrFreeCameraMode::Off)};
std::atomic<int> requestedMode{-1};
std::atomic<int> followBoneValue{9}; // HumanBodyBones.Neck
std::atomic<std::uintptr_t> followActorToken{0};
std::atomic<bool> followIdentityRetarget{false};

[[nodiscard]] float WrapPi(float radians) noexcept {
    while (radians > kPi) {
        radians -= 2.0F * kPi;
    }
    while (radians < -kPi) {
        radians += 2.0F * kPi;
    }
    return radians;
}

// Normalized lerp: enough for frame-to-frame smoothing where the angular
// step per frame is small. Falls back to `to` when normalization fails.
[[nodiscard]] pose::Quaternion Nlerp(
    const pose::Quaternion& from,
    pose::Quaternion to,
    float alpha) noexcept {
    const float dot =
        from.x * to.x + from.y * to.y + from.z * to.z + from.w * to.w;
    if (dot < 0.0F) {
        to = {-to.x, -to.y, -to.z, -to.w};
    }
    const pose::Quaternion mixed{
        from.x + (to.x - from.x) * alpha,
        from.y + (to.y - from.y) * alpha,
        from.z + (to.z - from.z) * alpha,
        from.w + (to.w - from.w) * alpha,
    };
    pose::Quaternion normalized{};
    if (!pose::TryNormalize(mixed, normalized)) {
        return to;
    }
    return normalized;
}

[[nodiscard]] float ApplyDeadzone(float value, float deadzone) noexcept {
    if (!std::isfinite(value)) {
        return 0.0F;
    }
    const float magnitude = std::abs(value);
    if (magnitude <= deadzone) {
        return 0.0F;
    }
    const float scaled = (magnitude - deadzone) / (1.0F - deadzone);
    return std::copysign(std::min(scaled, 1.0F), value);
}

[[nodiscard]] pose::Vector3 Add(
    const pose::Vector3& left,
    const pose::Vector3& right) noexcept {
    return {left.x + right.x, left.y + right.y, left.z + right.z};
}

[[nodiscard]] pose::Vector3 Subtract(
    const pose::Vector3& left,
    const pose::Vector3& right) noexcept {
    return {left.x - right.x, left.y - right.y, left.z - right.z};
}

[[nodiscard]] pose::Vector3 Scale(const pose::Vector3& value, float scale) noexcept {
    return {value.x * scale, value.y * scale, value.z * scale};
}

[[nodiscard]] pose::Vector3 RotateAroundY(
    const pose::Vector3& value,
    float radians) noexcept {
    const float sine = std::sin(radians);
    const float cosine = std::cos(radians);
    // Unity is left-handed with +Y up: a positive yaw takes +Z toward +X.
    return {
        value.x * cosine + value.z * sine,
        value.y,
        value.z * cosine - value.x * sine,
    };
}

[[nodiscard]] float YawFromForward(
    const pose::Vector3& forward,
    float fallbackYawRadians) noexcept {
    const float horizontal = std::sqrt(forward.x * forward.x + forward.z * forward.z);
    if (!std::isfinite(horizontal) || horizontal < 1.0e-3F) {
        return fallbackYawRadians;
    }
    return std::atan2(forward.x, forward.z);
}

[[nodiscard]] float SmoothingAlpha(float dtSeconds, float tauSeconds) noexcept {
    if (dtSeconds <= 0.0F || tauSeconds <= 0.0F) {
        return 1.0F;
    }
    return 1.0F - std::exp(-dtSeconds / tauSeconds);
}

} // namespace

pose::Quaternion QuaternionFromYaw(float yawRadians) noexcept {
    const float half = yawRadians * 0.5F;
    return {0.0F, std::sin(half), 0.0F, std::cos(half)};
}

float YawFromOrientation(
    const pose::Quaternion& orientation,
    float fallbackYawRadians) noexcept {
    pose::Quaternion normalized{};
    if (!pose::TryNormalize(orientation, normalized)) {
        return fallbackYawRadians;
    }
    const pose::Vector3 forward = pose::Rotate(normalized, {0.0F, 0.0F, 1.0F});
    return YawFromForward(forward, fallbackYawRadians);
}

void PublishVrFreeCameraMode(VrFreeCameraMode mode) noexcept {
    publishedMode.store(static_cast<int>(mode), std::memory_order_release);
}

VrFreeCameraMode ReadVrFreeCameraMode() noexcept {
    return static_cast<VrFreeCameraMode>(
        publishedMode.load(std::memory_order_acquire));
}

bool IsVrFreeCameraLocomotionActive() noexcept {
    return ReadVrFreeCameraMode() != VrFreeCameraMode::Off;
}

bool IsVrFreeCameraBoneAnchorWanted() noexcept {
    const VrFreeCameraMode mode = ReadVrFreeCameraMode();
    return mode == VrFreeCameraMode::Follow ||
        mode == VrFreeCameraMode::FirstPerson;
}

bool IsVrFreeCameraFirstPerson() noexcept {
    return ReadVrFreeCameraMode() == VrFreeCameraMode::FirstPerson;
}

void RequestVrFreeCameraMode(VrFreeCameraMode mode) noexcept {
    requestedMode.store(static_cast<int>(mode), std::memory_order_release);
}

int ConsumeVrFreeCameraModeRequest() noexcept {
    return requestedMode.exchange(-1, std::memory_order_acq_rel);
}

void SetVrFreeCameraFollowBone(int humanBodyBoneValue) noexcept {
    followBoneValue.store(humanBodyBoneValue, std::memory_order_release);
}

void PublishVrFollowActorController(void* actor) noexcept {
    followActorToken.store(reinterpret_cast<std::uintptr_t>(actor), std::memory_order_release);
}

void* ReadVrFollowActorController() noexcept {
    return reinterpret_cast<void*>(followActorToken.load(std::memory_order_acquire));
}

void RequestFollowIdentityRetarget() noexcept {
    followIdentityRetarget.store(true, std::memory_order_release);
}

int ReadVrFreeCameraFollowBone() noexcept {
    return followBoneValue.load(std::memory_order_acquire);
}

int CycleVrFreeCameraFollowBone(std::uint32_t presses) noexcept {
    int value = ReadVrFreeCameraFollowBone();
    int index = 0;
    for (int i = 0; i < kVrFreeCameraBoneOptionCount; ++i) {
        if (kVrFreeCameraBoneOptions[i].humanBodyBoneValue == value) {
            index = i;
            break;
        }
    }
    index = (index + static_cast<int>(presses % kVrFreeCameraBoneOptionCount)) %
        kVrFreeCameraBoneOptionCount;
    value = kVrFreeCameraBoneOptions[index].humanBodyBoneValue;
    SetVrFreeCameraFollowBone(value);
    return value;
}

const char* VrFreeCameraBoneKey(int humanBodyBoneValue) noexcept {
    for (const auto& option : kVrFreeCameraBoneOptions) {
        if (option.humanBodyBoneValue == humanBodyBoneValue) {
            return option.i18nKey;
        }
    }
    return kVrFreeCameraBoneOptions[0].i18nKey;
}

const char* VrFreeCameraModeName(VrFreeCameraMode mode) noexcept {
    switch (mode) {
    case VrFreeCameraMode::Off:
        return "OFF";
    case VrFreeCameraMode::Free:
        return "FREE";
    case VrFreeCameraMode::Follow:
        return "FOLLOW";
    case VrFreeCameraMode::FirstPerson:
        return "FIRST_PERSON";
    default:
        return "UNKNOWN";
    }
}

void VrFreeCameraRig::ForceOff() noexcept {
    mode_ = VrFreeCameraMode::Off;
    followPreviousSample_ = {};
    snapEngaged_ = false;
    lastPoseValid_ = false;
    anchorSmoothedValid_ = false;
    followSeeded_ = false;
    freeWorldScale_ = 1.0F;
    PublishVrFreeCameraMode(mode_);
}

void VrFreeCameraRig::EnterMode(
    VrFreeCameraMode next,
    const pose::Pose& gamePose) noexcept {
    followPreviousSample_ = {};
    switch (next) {
    case VrFreeCameraMode::Free:
        // Seed at the current game camera pose so the composed output does
        // not jump at the moment of activation.
        freeWorldScale_ = 1.0F;
        if (lastPoseValid_) {
            freePosition_ = lastPose_.position;
            freeYawRadians_ = YawFromOrientation(
                lastPose_.orientation, freeYawRadians_);
        } else {
            freePosition_ = gamePose.position;
            freeYawRadians_ = YawFromOrientation(
                gamePose.orientation, 0.0F);
        }
        break;
    case VrFreeCameraMode::Follow:
        // Real seeding happens on the first valid anchor so the transition
        // keeps the user where they currently stand.
        followSeeded_ = false;
        break;
    case VrFreeCameraMode::FirstPerson:
        firstPersonOffset_ = {0.0F, kFirstPersonOffsetDefaultY, 0.0F};
        firstPersonYawRadians_ = lastPoseValid_
            ? YawFromOrientation(lastPose_.orientation, followYawRadians_ + kPi)
            : followYawRadians_ + kPi;
        fpOrientationValid_ = false;
        break;
    case VrFreeCameraMode::Off:
    default:
        break;
    }
    mode_ = next;
    snapEngaged_ = false;
}

void VrFreeCameraRig::ApplyReset(const pose::Pose& gamePose) noexcept {
    switch (mode_) {
    case VrFreeCameraMode::Free:
        freePosition_ = gamePose.position;
        freeYawRadians_ = YawFromOrientation(gamePose.orientation, 0.0F);
        freeWorldScale_ = 1.0F;
        break;
    case VrFreeCameraMode::Follow:
        followDistance_ = kFollowDistanceDefault;
        followHeight_ = 0.0F;
        // Canonical front view: the offset points along the character's
        // forward vector, so the camera faces the character head-on.
        followYawRadians_ = YawFromForward(anchorForward_, followYawRadians_);
        followSeeded_ = true;
        break;
    case VrFreeCameraMode::FirstPerson:
        firstPersonOffset_ = {0.0F, kFirstPersonOffsetDefaultY, 0.0F};
        break;
    case VrFreeCameraMode::Off:
    default:
        break;
    }
}

void VrFreeCameraRig::UpdateAnchorSmoothing(
    const VrFreeCameraAnchor& anchor,
    float dtSeconds,
    float horizontalTauSeconds,
    float verticalTauSeconds) noexcept {
    if (!anchor.valid || !pose::IsFinite(anchor.position)) {
        return;
    }
    if (!anchorSmoothedValid_) {
        anchorSmoothedPosition_ = anchor.position;
        anchorSmoothedValid_ = true;
    } else {
        const float horizontalAlpha = SmoothingAlpha(dtSeconds, horizontalTauSeconds);
        const float verticalAlpha = SmoothingAlpha(dtSeconds, verticalTauSeconds);
        const auto delta = Subtract(anchor.position, anchorSmoothedPosition_);
        anchorSmoothedPosition_ = Add(anchorSmoothedPosition_,
            {delta.x * horizontalAlpha, delta.y * verticalAlpha,
             delta.z * horizontalAlpha});
    }
    if (pose::IsFinite(anchor.forward)) {
        anchorForward_ = anchor.forward;
    }
}

bool VrFreeCameraRig::ConsumeSnapTurn(
    float rightStickX,
    float rightStickY,
    float& degrees) noexcept {
    const float magnitude = std::abs(rightStickX);
    if (snapEngaged_) {
        if (magnitude < kSnapReleaseThreshold) {
            snapEngaged_ = false;
        }
        return false;
    }
    if (magnitude >= kSnapEngageThreshold &&
        magnitude >= std::abs(rightStickY)) {
        snapEngaged_ = true;
        degrees = std::copysign(kSnapTurnDegrees, rightStickX);
        return true;
    }
    return false;
}

VrFreeCameraUpdateResult VrFreeCameraRig::Update(
    const VrFreeCameraCommands& commands,
    const VrFreeCameraAnchor& anchor,
    const pose::Pose& gamePose,
    bool headPoseValid,
    const pose::Pose& headPose) noexcept {
    VrFreeCameraUpdateResult result;

    const bool firstPersonEnabled =
        IsVrFirstPersonEnabled(commands.fpDirectionFollow);

    if (commands.hasModeRequest) {
        VrFreeCameraMode requested = commands.modeRequest;
        if (requested == VrFreeCameraMode::FirstPerson && !firstPersonEnabled) {
            requested = VrFreeCameraMode::Off;
        }
        if (requested != mode_) {
            EnterMode(requested, gamePose);
            result.modeChanged = true;
        }
    }

    if (mode_ == VrFreeCameraMode::FirstPerson && !firstPersonEnabled) {
        EnterMode(VrFreeCameraMode::Off, gamePose);
        result.modeChanged = true;
    }

    for (std::uint32_t press = 0; press < commands.modePresses; ++press) {
        EnterMode(NextVrFreeCameraMode(mode_, firstPersonEnabled), gamePose);
        result.modeChanged = true;
    }

    if (commands.resetPresses > 0 && mode_ != VrFreeCameraMode::Off) {
        followPreviousSample_ = {};
        ApplyReset(gamePose);
        result.resetApplied = true;
    }

    const float dt = std::clamp(commands.dtSeconds, 0.0F, 0.1F);
    const float leftX = ApplyDeadzone(commands.leftStickX, kStickDeadzone);
    const float leftY = ApplyDeadzone(commands.leftStickY, kStickDeadzone);
    // Vertical movement wants a mostly-vertical stick; a sideways snap flick
    // that drifts slightly off-axis must not also raise or lower the rig.
    const bool verticalDominant =
        std::abs(commands.rightStickY) >=
        std::abs(commands.rightStickX) * kVerticalDominanceRatio;
    const float rightY = verticalDominant
        ? ApplyDeadzone(commands.rightStickY, kStickDeadzone)
        : 0.0F;
    float turnDeltaRadians = 0.0F;
    if (commands.turnMode == static_cast<int>(VrFreeCameraTurnMode::Smooth)) {
        snapEngaged_ = false;
        // Turn horizontally only while the stick is not dominated by vertical input.
        const float rightX = !verticalDominant
            ? ApplyDeadzone(commands.rightStickX, kStickDeadzone)
            : 0.0F;
        if (rightX != 0.0F) {
            turnDeltaRadians =
                rightX * (commands.turnSpeed * kPi / 180.0F) * dt;
        }
    } else {
        float snapDegrees = 0.0F;
        if (ConsumeSnapTurn(
                commands.rightStickX, commands.rightStickY, snapDegrees)) {
            turnDeltaRadians = snapDegrees * kPi / 180.0F;
        }
    }

    const float locomotionScale = std::isfinite(commands.locomotionScale)
        ? std::clamp(commands.locomotionScale, 0.0F, 4.0F)
        : 1.0F;
    switch (mode_) {
    case VrFreeCameraMode::Off:
        lastPoseValid_ = false;
        anchorSmoothedValid_ = false;
        break;

    case VrFreeCameraMode::Free: {
        if (turnDeltaRadians != 0.0F) {
            freeYawRadians_ += turnDeltaRadians;
            // Pivot around the user's head so the view spins in place. The
            // bridge composes head = rig + R(rigYaw)*delta, so rotating the
            // rig position around the head keeps the head position fixed.
            const pose::Vector3 pivot =
                headPoseValid ? headPose.position : freePosition_;
            freePosition_ = Add(
                pivot,
                RotateAroundY(Subtract(freePosition_, pivot), turnDeltaRadians));
        }
        if (leftX != 0.0F || leftY != 0.0F) {
            const pose::Quaternion basis = headPoseValid
                ? headPose.orientation
                : QuaternionFromYaw(freeYawRadians_);
            const float moveYaw = YawFromOrientation(basis, freeYawRadians_);
            const pose::Vector3 forward{
                std::sin(moveYaw), 0.0F, std::cos(moveYaw)};
            const pose::Vector3 right{
                std::cos(moveYaw), 0.0F, -std::sin(moveYaw)};
            const float moveSpeed = kFreeMoveSpeed * locomotionScale *
                (commands.sprintHeld ? kFreeSprintMultiplier : 1.0F);
            freePosition_ = Add(
                freePosition_,
                Scale(
                    Add(Scale(forward, leftY), Scale(right, leftX)),
                    moveSpeed * dt));
        }
        const float verticalSpeed = kFreeVerticalSpeed * locomotionScale *
            (commands.sprintHeld ? kFreeSprintMultiplier : 1.0F);
        freePosition_.y += rightY * verticalSpeed * dt;
        if (pose::IsFinite(commands.worldGripLocalDelta) &&
            (commands.worldGripLocalDelta.x != 0.0F ||
             commands.worldGripLocalDelta.y != 0.0F ||
             commands.worldGripLocalDelta.z != 0.0F)) {
            freePosition_ = Add(
                freePosition_,
                RotateAroundY(commands.worldGripLocalDelta, freeYawRadians_));
        }
        const bool hasYawDelta =
            std::isfinite(commands.worldGripYawDeltaRadians) &&
            commands.worldGripYawDeltaRadians != 0.0F;
        const bool hasScaleDelta =
            std::isfinite(commands.worldGripLogScaleDelta) &&
            commands.worldGripLogScaleDelta != 0.0F;
        if (hasYawDelta || hasScaleDelta) {
            const pose::Vector3 rawAnchor =
                (commands.worldGripAnchorValid &&
                 pose::IsFinite(commands.worldGripAnchorLocal))
                    ? RotateAroundY(commands.worldGripAnchorLocal, freeYawRadians_)
                    : pose::Vector3{};
            const pose::Vector3 pivot =
                (commands.worldGripAnchorValid &&
                 pose::IsFinite(commands.worldGripAnchorLocal))
                    ? Add(freePosition_, rawAnchor)
                    : (headPoseValid ? headPose.position : freePosition_);
            const float oldScale = freeWorldScale_;
            if (hasScaleDelta) {
                const float factor = std::exp(
                    -std::clamp(commands.worldGripLogScaleDelta, -0.5F, 0.5F));
                if (std::isfinite(factor) && factor > 0.0F) {
                    freeWorldScale_ = std::clamp(
                        oldScale * factor,
                        kMinWorldGripScale,
                        kMaxWorldGripScale);
                }
            }
            const float appliedRatio =
                oldScale > 1.0e-5F ? (freeWorldScale_ / oldScale) : 1.0F;
            if (hasYawDelta) {
                freeYawRadians_ += commands.worldGripYawDeltaRadians;
            }
            if (commands.worldGripAnchorValid &&
                pose::IsFinite(commands.worldGripAnchorLocal)) {
                const pose::Vector3 scaledAnchorLocal =
                    Scale(commands.worldGripAnchorLocal, appliedRatio);
                freePosition_ = Subtract(
                    pivot,
                    RotateAroundY(scaledAnchorLocal, freeYawRadians_));
            } else if (hasYawDelta) {
                freePosition_ = Add(
                    pivot,
                    RotateAroundY(
                        Subtract(freePosition_, pivot),
                        commands.worldGripYawDeltaRadians));
            }
        }
        lastPose_ = {freePosition_, QuaternionFromYaw(freeYawRadians_)};
        lastPoseValid_ = true;
        result.poseValid = true;
        result.rigPose = lastPose_;
        result.worldGripScale = freeWorldScale_;
        break;
    }

    case VrFreeCameraMode::Follow: {
        const auto smoothing = ResolveFollowSmoothing(
            commands.followSmoothing.preset,
            static_cast<float>(commands.followSmoothing.horizontalMs),
            static_cast<float>(commands.followSmoothing.verticalMs));
        const bool identityRetarget =
            followIdentityRetarget.exchange(false, std::memory_order_acq_rel);
        const bool valid = anchor.valid && pose::IsFinite(anchor.position);
        // Seed once before deriving orbit offsets. Subsequent filtering happens
        // after distance/height input, so auto uses this frame's intended offset.
        if (!anchorSmoothedValid_) UpdateAnchorSmoothing(anchor, dt, 0, 0);
        if (!valid) followPreviousSample_ = {};
        else if (anchor.sampleNs != followPreviousSample_.sampleNs) {
            const auto& previous = followPreviousSample_;
            if (previous.valid && previous.sampleNs > 0 &&
                anchor.sampleNs > previous.sampleNs &&
                anchor.actorToken == previous.actorToken && anchor.actor == previous.actor &&
                anchor.bone == previous.bone) {
                const auto delta = Subtract(anchor.position, previous.position);
                result.followStep = std::sqrt(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z);
                result.followSampleDt = static_cast<float>(anchor.sampleNs - previous.sampleNs) * 1.0e-9F;
                // Conservative positional discontinuity heuristic, calibrated
                // against dev.454 capture. No claim to know animation semantics.
                result.followJumpDetected = result.followSampleDt <= 0.1F &&
                    result.followStep >= 0.35F &&
                    result.followStep / result.followSampleDt >= 12.0F;
            }
            followPreviousSample_ = anchor;
        }
        if (!followSeeded_ && anchorSmoothedValid_ && lastPoseValid_) {
            const pose::Vector3 delta =
                Subtract(lastPose_.position, anchorSmoothedPosition_);
            const float horizontal =
                std::sqrt(delta.x * delta.x + delta.z * delta.z);
            if (horizontal >= 1.0e-2F) {
                followYawRadians_ = std::atan2(delta.x, delta.z);
                followDistance_ = std::clamp(
                    horizontal, kFollowDistanceMinimum, kFollowDistanceMaximum);
            } else {
                followYawRadians_ =
                    YawFromForward(anchorForward_, followYawRadians_);
                followDistance_ = kFollowDistanceDefault;
            }
            followHeight_ = std::clamp(
                delta.y, kFollowHeightMinimum, kFollowHeightMaximum);
            followSeeded_ = true;
        } else if (!followSeeded_ && anchorSmoothedValid_) {
            // No previous rig pose (entered Follow as the first mode after a
            // rig reset): canonical front view.
            followYawRadians_ = YawFromForward(anchorForward_, 0.0F);
            followDistance_ = kFollowDistanceDefault;
            followHeight_ = 0.0F;
            followSeeded_ = true;
        }

        if (followSeeded_) {
            if (turnDeltaRadians != 0.0F) {
                followYawRadians_ += turnDeltaRadians;
            }
            // Stick right orbits the camera to the character's right side as
            // seen by the user (hardware feedback: += felt inverted).
            followYawRadians_ -=
                leftX * (kFollowOrbitDegreesPerSecond * kPi / 180.0F) * dt;
            const float distanceSpeed = kFollowDistanceSpeed *
                (commands.sprintHeld ? kFreeSprintMultiplier : 1.0F);
            const float heightSpeed = kFollowHeightSpeed *
                (commands.sprintHeld ? kFreeSprintMultiplier : 1.0F);
            followDistance_ = std::clamp(
                followDistance_ - leftY * distanceSpeed * dt,
                kFollowDistanceMinimum,
                kFollowDistanceMaximum);
            followHeight_ = std::clamp(
                followHeight_ + rightY * heightSpeed * dt,
                kFollowHeightMinimum,
                kFollowHeightMaximum);
        }

        if (followSeeded_ && anchorSmoothedValid_) {
            const pose::Vector3 offset{
                std::sin(followYawRadians_) * followDistance_,
                followHeight_,
                std::cos(followYawRadians_) * followDistance_,
            };
            // Include room-scale head displacement and vertical offset. Use the
            // intended relative offset, not old world head minus a teleported
            // target: that would mistake a jump/filter lag for backing away.
            auto viewOffset = offset;
            if (headPoseValid && lastPoseValid_ && pose::IsFinite(headPose.position)) {
                const float yawDelta = followYawRadians_ + kPi -
                    YawFromOrientation(lastPose_.orientation, followYawRadians_ + kPi);
                viewOffset = Add(viewOffset, RotateAroundY(
                    Subtract(headPose.position, lastPose_.position), yawDelta));
            }
            result.followDistance = std::sqrt(viewOffset.x * viewOffset.x +
                viewOffset.y * viewOffset.y + viewOffset.z * viewOffset.z);
            result.followHorizontalMs = smoothing.preset == 5
                ? static_cast<float>(smoothing.horizontalMs)
                : 50.0F * std::clamp(result.followDistance - 1.0F, 0.0F, 1.0F);
            result.followVerticalMs = static_cast<float>(smoothing.verticalMs);
            result.followTeleportApplied =
                (smoothing.preset == 0 && result.followJumpDetected) ||
                identityRetarget;
            if (result.followTeleportApplied) {
                result.followHorizontalMs = 0;
                result.followVerticalMs = 0;
            }
            UpdateAnchorSmoothing(anchor, dt,
                result.followHorizontalMs * 0.001F, result.followVerticalMs * 0.001F);
            result.followAnchorValid = valid;
            result.followSmoothedAnchor = anchorSmoothedPosition_;
            lastPose_ = {
                Add(anchorSmoothedPosition_, offset),
                QuaternionFromYaw(followYawRadians_ + kPi),
            };
            lastPoseValid_ = true;
        }
        // Anchor missing (scene change / bad chara index): hold the last
        // pose so the view freezes instead of snapping to the origin.
        result.poseValid = lastPoseValid_;
        result.rigPose = lastPose_;
        break;
    }

    case VrFreeCameraMode::FirstPerson: {
        UpdateAnchorSmoothing(anchor, dt,
            kFirstPersonSmoothingTau, kFirstPersonSmoothingTau);
        const auto directionFollow =
            static_cast<VrFpDirectionFollow>(commands.fpDirectionFollow);
        // Manual turns only when the bone does not own the yaw.
        if (turnDeltaRadians != 0.0F && directionFollow == VrFpDirectionFollow::None) {
            firstPersonYawRadians_ += turnDeltaRadians;
        }
        firstPersonOffset_.x = std::clamp(
            firstPersonOffset_.x + leftX * kFirstPersonOffsetSpeed * dt,
            -kFirstPersonOffsetLimit,
            kFirstPersonOffsetLimit);
        firstPersonOffset_.z = std::clamp(
            firstPersonOffset_.z + leftY * kFirstPersonOffsetSpeed * dt,
            -kFirstPersonOffsetLimit,
            kFirstPersonOffsetLimit);
        firstPersonOffset_.y = std::clamp(
            firstPersonOffset_.y + rightY * kFirstPersonOffsetSpeed * dt,
            -kFirstPersonOffsetLimit,
            kFirstPersonOffsetLimit);

        if (anchorSmoothedValid_) {
            // Optional direction follow (menu setting, defaults to none):
            // "turn" tracks the bone's facing yaw, "turn + tilt" tracks the
            // full bone rotation. Both are smoothed toward the target so a
            // dancing head never hard-locks the view.
            const float followAlpha = SmoothingAlpha(dt, kFpDirectionFollowTau);
            if (directionFollow == VrFpDirectionFollow::Turn) {
                const float targetYaw =
                    YawFromForward(anchorForward_, firstPersonYawRadians_);
                firstPersonYawRadians_ += WrapPi(
                    targetYaw - firstPersonYawRadians_) * followAlpha;
                fpOrientationValid_ = false;
            } else if (directionFollow == VrFpDirectionFollow::TurnAndTilt &&
                       anchor.rotationValid &&
                       pose::IsFinite(anchor.rotation)) {
                if (!fpOrientationValid_) {
                    fpOrientation_ = anchor.rotation;
                    fpOrientationValid_ = true;
                } else {
                    fpOrientation_ =
                        Nlerp(fpOrientation_, anchor.rotation, followAlpha);
                }
                // Keep the yaw state coherent for the local offset basis and
                // for a clean handoff when the setting changes back.
                firstPersonYawRadians_ = YawFromOrientation(
                    fpOrientation_, firstPersonYawRadians_);
            } else {
                fpOrientationValid_ = false;
            }

            const pose::Vector3 localOffset = RotateAroundY(
                {firstPersonOffset_.x, 0.0F, firstPersonOffset_.z},
                firstPersonYawRadians_);
            pose::Vector3 position = Add(anchorSmoothedPosition_, localOffset);
            position.y += firstPersonOffset_.y;
            // Default rotation is rig yaw + HMD only; bone tilt is applied
            // solely through the opt-in "turn + tilt" setting above.
            const pose::Quaternion orientation = fpOrientationValid_
                ? fpOrientation_
                : QuaternionFromYaw(firstPersonYawRadians_);
            lastPose_ = {position, orientation};
            lastPoseValid_ = true;
        }
        result.poseValid = lastPoseValid_;
        result.rigPose = lastPose_;
        break;
    }

    default:
        break;
    }

    result.mode = mode_;
    PublishVrFreeCameraMode(mode_);
    return result;
}

void WorldGripTracker::Update(
    bool allowed,
    float gripValue,
    bool positionValid,
    const pose::Vector3& positionOpenXr,
    std::int64_t sampleTimeNanoseconds,
    bool triggerHeld,
    bool orientationValid,
    const pose::Quaternion& orientationOpenXr,
    float leftGripValue,
    bool leftPositionValid,
    const pose::Vector3& leftPositionOpenXr) noexcept {
    if (!allowed || sampleTimeNanoseconds <= 0 || !std::isfinite(gripValue)) {
        Cancel();
        return;
    }
    if (lastSampleTimeNanoseconds_ != 0 &&
        (sampleTimeNanoseconds <= lastSampleTimeNanoseconds_ ||
         sampleTimeNanoseconds - lastSampleTimeNanoseconds_ > kMaximumAgeNanoseconds)) {
        Cancel();
    }
    lastSampleTimeNanoseconds_ = sampleTimeNanoseconds;

    if (!std::isfinite(leftGripValue) || leftGripValue <= kReleaseThreshold) {
        leftArmed_ = true;
        leftTwoHandLatch_ = false;
    }
    const bool leftActive =
        leftPositionValid && pose::IsFinite(leftPositionOpenXr) &&
        ((twoHandedActive_ && leftGripValue > kReleaseThreshold) ||
         (!twoHandedActive_ && leftArmed_ && leftGripValue >= kEngageThreshold));

    if (gripValue <= kReleaseThreshold) {
        hasPrevious_ = false;
        dragMoved_ = false;
        dragDistanceMeters_ = 0.0F;
        hasPreviousOrientation_ = false;
        previousOrientation_ = {};
        rotateDistanceRadians_ = 0.0F;
        twoHandedActive_ = false;
        hasPreviousSpan_ = false;
        previousSpan_ = {};
        previousSeparationMeters_ = 0.0F;
        anchorValid_ = false;
        anchorOpenXr_ = {};
        armed_ = true;
        return;
    }
    if (!hasPrevious_ && (!armed_ || gripValue < kEngageThreshold)) {
        return;
    }
    if (!positionValid || !pose::IsFinite(positionOpenXr)) {
        Cancel();
        return;
    }

    if (leftActive) {
        const pose::Vector3 midpoint = Scale(
            Add(positionOpenXr, leftPositionOpenXr), 0.5F);
        const pose::Vector3 span = Subtract(positionOpenXr, leftPositionOpenXr);
        const float separation = std::sqrt(
            span.x * span.x + span.y * span.y + span.z * span.z);
        leftTwoHandLatch_ = true;
        leftArmed_ = false;
        if (!twoHandedActive_) {
            previousPosition_ = midpoint;
            hasPrevious_ = true;
            twoHandedActive_ = true;
            previousSpan_ = span;
            previousSeparationMeters_ = separation;
            hasPreviousSpan_ =
                std::isfinite(separation) && separation >= kTwoHandMinSpanMeters;
            hasPreviousOrientation_ = false;
            previousOrientation_ = {};
            rotateDistanceRadians_ = 0.0F;
            anchorOpenXr_ = midpoint;
            anchorValid_ = true;
            armed_ = false;
            dragMoved_ = true;
            return;
        }

        const pose::Vector3 delta = Subtract(midpoint, previousPosition_);
        const float step = std::sqrt(
            delta.x * delta.x + delta.y * delta.y + delta.z * delta.z);
        if (std::isfinite(step)) {
            const pose::Vector3 nextAccum = Add(accumulatedOpenXr_, delta);
            if (pose::IsFinite(nextAccum)) {
                accumulatedOpenXr_ = nextAccum;
                dragDistanceMeters_ += step;
            }
        }
        if (hasPreviousSpan_ &&
            std::isfinite(separation) && separation >= kTwoHandMinSpanMeters) {
            float yawStep = 0.0F;
            if (pose::TryExtractTwoHandYawDeltaOpenXr(
                    previousSpan_, span, yawStep)) {
                const float nextYaw = accumulatedYawRadians_ + yawStep;
                if (std::isfinite(nextYaw)) {
                    accumulatedYawRadians_ = nextYaw;
                }
            }
            if (previousSeparationMeters_ >= kTwoHandMinSpanMeters) {
                const float ratio = std::clamp(
                    separation / previousSeparationMeters_, 0.85F, 1.15F);
                const float logStep = std::log(ratio);
                if (std::isfinite(logStep)) {
                    accumulatedLogScale_ += logStep;
                }
            }
        }
        previousPosition_ = midpoint;
        anchorOpenXr_ = midpoint;
        anchorValid_ = true;
        previousSpan_ = span;
        previousSeparationMeters_ = separation;
        hasPreviousSpan_ =
            std::isfinite(separation) && separation >= kTwoHandMinSpanMeters;
        hasPreviousOrientation_ = false;
        dragMoved_ = true;
        armed_ = false;
        return;
    }

    if (twoHandedActive_) {
        twoHandedActive_ = false;
        hasPreviousSpan_ = false;
        previousSpan_ = {};
        previousSeparationMeters_ = 0.0F;
        previousPosition_ = positionOpenXr;
        anchorOpenXr_ = positionOpenXr;
        anchorValid_ = true;
        hasPreviousOrientation_ = false;
        previousOrientation_ = {};
        rotateDistanceRadians_ = 0.0F;
        return;
    }

    if (hasPrevious_) {
        const pose::Vector3 delta = Subtract(positionOpenXr, previousPosition_);
        const float step = std::sqrt(
            delta.x * delta.x + delta.y * delta.y + delta.z * delta.z);
        if (!std::isfinite(step)) {
            Cancel();
            return;
        }
        const pose::Vector3 nextAccum = Add(accumulatedOpenXr_, delta);
        if (!pose::IsFinite(nextAccum)) {
            Cancel();
            return;
        }
        accumulatedOpenXr_ = nextAccum;
        dragDistanceMeters_ += step;
        if (dragDistanceMeters_ >= kDragActivationMeters) {
            dragMoved_ = true;
        }
    }
    previousPosition_ = positionOpenXr;
    hasPrevious_ = true;
    anchorOpenXr_ = positionOpenXr;
    anchorValid_ = true;
    armed_ = false;

    if (triggerHeld && orientationValid && pose::IsFinite(orientationOpenXr)) {
        if (hasPreviousOrientation_) {
            float yawStep = 0.0F;
            if (pose::TryExtractWorldGripYawDelta(
                    previousOrientation_, orientationOpenXr, yawStep)) {
                const float nextYaw = accumulatedYawRadians_ + yawStep;
                if (std::isfinite(nextYaw)) {
                    accumulatedYawRadians_ = nextYaw;
                    rotateDistanceRadians_ += std::abs(yawStep);
                    if (rotateDistanceRadians_ >= kRotateActivationRadians) {
                        dragMoved_ = true;
                    }
                }
            }
        }
        previousOrientation_ = orientationOpenXr;
        hasPreviousOrientation_ = true;
    } else {
        hasPreviousOrientation_ = false;
        previousOrientation_ = {};
        rotateDistanceRadians_ = 0.0F;
    }
}

void WorldGripTracker::Cancel() noexcept {
    armed_ = false;
    leftArmed_ = false;
    hasPrevious_ = false;
    dragMoved_ = false;
    dragDistanceMeters_ = 0.0F;
    hasPreviousOrientation_ = false;
    previousOrientation_ = {};
    rotateDistanceRadians_ = 0.0F;
    twoHandedActive_ = false;
    leftTwoHandLatch_ = false;
    hasPreviousSpan_ = false;
    previousSpan_ = {};
    previousSeparationMeters_ = 0.0F;
    anchorValid_ = false;
    anchorOpenXr_ = {};
    lastSampleTimeNanoseconds_ = 0;
    previousPosition_ = {};
}

void WorldGripTracker::Reset() noexcept {
    Cancel();
    accumulatedOpenXr_ = {};
    accumulatedYawRadians_ = 0.0F;
    accumulatedLogScale_ = 0.0F;
}

} // namespace gakumas::vr::camera
