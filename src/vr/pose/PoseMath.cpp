#include "PoseMath.hpp"

#include <algorithm>
#include <cmath>

namespace gakumas::vr::pose {
namespace {

constexpr float kPi = 3.14159265358979323846F;
constexpr float kMaxPitchRadians = 89.1F * kPi / 180.0F;

[[nodiscard]] float WrapPi(float radians) noexcept {
    while (radians > kPi) {
        radians -= 2.0F * kPi;
    }
    while (radians < -kPi) {
        radians += 2.0F * kPi;
    }
    return radians;
}

Vector3 Add(const Vector3& left, const Vector3& right) noexcept {
    return {left.x + right.x, left.y + right.y, left.z + right.z};
}

Vector3 Subtract(const Vector3& left, const Vector3& right) noexcept {
    return {left.x - right.x, left.y - right.y, left.z - right.z};
}

Vector3 Scale(const Vector3& value, float scale) noexcept {
    return {value.x * scale, value.y * scale, value.z * scale};
}

float Dot(const Quaternion& left, const Quaternion& right) noexcept {
    return left.x * right.x + left.y * right.y +
        left.z * right.z + left.w * right.w;
}

} // namespace

bool IsFinite(const Vector3& value) noexcept {
    return std::isfinite(value.x) && std::isfinite(value.y) &&
        std::isfinite(value.z);
}

bool IsFinite(const Quaternion& value) noexcept {
    return std::isfinite(value.x) && std::isfinite(value.y) &&
        std::isfinite(value.z) && std::isfinite(value.w);
}

bool TryNormalize(Quaternion value, Quaternion& normalized) noexcept {
    if (!IsFinite(value)) {
        return false;
    }
    const float normSquared = Dot(value, value);
    if (!std::isfinite(normSquared) || normSquared < 1.0e-8F) {
        return false;
    }
    const float inverseNorm = 1.0F / std::sqrt(normSquared);
    normalized = {
        value.x * inverseNorm,
        value.y * inverseNorm,
        value.z * inverseNorm,
        value.w * inverseNorm,
    };
    return IsFinite(normalized);
}

Quaternion Conjugate(const Quaternion& value) noexcept {
    return {-value.x, -value.y, -value.z, value.w};
}

Quaternion Multiply(const Quaternion& left, const Quaternion& right) noexcept {
    return {
        left.w * right.x + left.x * right.w +
            left.y * right.z - left.z * right.y,
        left.w * right.y - left.x * right.z +
            left.y * right.w + left.z * right.x,
        left.w * right.z + left.x * right.y -
            left.y * right.x + left.z * right.w,
        left.w * right.w - left.x * right.x -
            left.y * right.y - left.z * right.z,
    };
}

Vector3 Rotate(const Quaternion& rotation, const Vector3& value) noexcept {
    Quaternion normalized{};
    if (!TryNormalize(rotation, normalized) || !IsFinite(value)) {
        return {};
    }
    const Quaternion vector{value.x, value.y, value.z, 0.0F};
    const Quaternion rotated = Multiply(
        Multiply(normalized, vector),
        Conjugate(normalized));
    return {rotated.x, rotated.y, rotated.z};
}

Pose OpenXrToUnity(const Pose& openXrPose) noexcept {
    return {
        {
            openXrPose.position.x,
            openXrPose.position.y,
            -openXrPose.position.z,
        },
        {
            -openXrPose.orientation.x,
            -openXrPose.orientation.y,
            openXrPose.orientation.z,
            openXrPose.orientation.w,
        },
    };
}

bool TryCenterStereoPose(
    const std::array<Pose, 2>& eyes,
    Pose& center) noexcept {
    if (!IsFinite(eyes[0].position) || !IsFinite(eyes[1].position)) {
        return false;
    }
    Quaternion left{};
    Quaternion right{};
    if (!TryNormalize(eyes[0].orientation, left) ||
        !TryNormalize(eyes[1].orientation, right)) {
        return false;
    }
    if (Dot(left, right) < 0.0F) {
        right = {-right.x, -right.y, -right.z, -right.w};
    }
    Quaternion averaged{
        left.x + right.x,
        left.y + right.y,
        left.z + right.z,
        left.w + right.w,
    };
    if (!TryNormalize(averaged, center.orientation)) {
        return false;
    }
    center.position = Scale(Add(eyes[0].position, eyes[1].position), 0.5F);
    return true;
}

bool TryLookRotation(
    const Vector3& forward,
    Quaternion& out) noexcept {
    if (!IsFinite(forward)) {
        return false;
    }
    const float mag = std::sqrt(
        forward.x * forward.x + forward.y * forward.y +
        forward.z * forward.z);
    if (!std::isfinite(mag) || mag < 1.0e-6F) {
        return false;
    }
    const Vector3 f{
        forward.x / mag,
        forward.y / mag,
        forward.z / mag,
    };
    Vector3 worldUp{0.0F, 1.0F, 0.0F};
    Vector3 right{
        worldUp.y * f.z - worldUp.z * f.y,
        worldUp.z * f.x - worldUp.x * f.z,
        worldUp.x * f.y - worldUp.y * f.x,
    };
    float rightMag = std::sqrt(
        right.x * right.x + right.y * right.y + right.z * right.z);
    if (!std::isfinite(rightMag) || rightMag < 1.0e-5F) {
        worldUp = {0.0F, 0.0F, f.y >= 0.0F ? -1.0F : 1.0F};
        right = {
            worldUp.y * f.z - worldUp.z * f.y,
            worldUp.z * f.x - worldUp.x * f.z,
            worldUp.x * f.y - worldUp.y * f.x,
        };
        rightMag = std::sqrt(
            right.x * right.x + right.y * right.y + right.z * right.z);
        if (!std::isfinite(rightMag) || rightMag < 1.0e-5F) {
            return false;
        }
    }
    right = {
        right.x / rightMag,
        right.y / rightMag,
        right.z / rightMag,
    };
    const Vector3 up{
        f.y * right.z - f.z * right.y,
        f.z * right.x - f.x * right.z,
        f.x * right.y - f.y * right.x,
    };
    const float m00 = right.x;
    const float m01 = up.x;
    const float m02 = f.x;
    const float m10 = right.y;
    const float m11 = up.y;
    const float m12 = f.y;
    const float m20 = right.z;
    const float m21 = up.z;
    const float m22 = f.z;
    const float trace = m00 + m11 + m22;
    Quaternion raw{};
    if (trace > 0.0F) {
        const float s = 0.5F / std::sqrt(trace + 1.0F);
        raw.w = 0.25F / s;
        raw.x = (m21 - m12) * s;
        raw.y = (m02 - m20) * s;
        raw.z = (m10 - m01) * s;
    } else if (m00 > m11 && m00 > m22) {
        const float s = 2.0F * std::sqrt(1.0F + m00 - m11 - m22);
        raw.w = (m21 - m12) / s;
        raw.x = 0.25F * s;
        raw.y = (m01 + m10) / s;
        raw.z = (m02 + m20) / s;
    } else if (m11 > m22) {
        const float s = 2.0F * std::sqrt(1.0F + m11 - m00 - m22);
        raw.w = (m02 - m20) / s;
        raw.x = (m01 + m10) / s;
        raw.y = 0.25F * s;
        raw.z = (m12 + m21) / s;
    } else {
        const float s = 2.0F * std::sqrt(1.0F + m22 - m00 - m11);
        raw.w = (m10 - m01) / s;
        raw.x = (m02 + m20) / s;
        raw.y = (m12 + m21) / s;
        raw.z = 0.25F * s;
    }
    return TryNormalize(raw, out);
}

bool TryYawPitchOrientation(
    float yawRadians,
    float pitchRadians,
    Quaternion& out) noexcept {
    if (!std::isfinite(yawRadians) || !std::isfinite(pitchRadians)) {
        return false;
    }
    const float cp = std::cos(pitchRadians);
    const float sp = std::sin(pitchRadians);
    return TryLookRotation(
        {std::sin(yawRadians) * cp, sp, std::cos(yawRadians) * cp},
        out);
}

bool TryOffsetPoseOnLocalX(
    const Pose& center,
    float localX,
    Pose& out) noexcept {
    if (!IsFinite(center.position) || !std::isfinite(localX)) {
        return false;
    }
    Quaternion orientation{};
    if (!TryNormalize(center.orientation, orientation)) {
        return false;
    }
    const Vector3 offset = Rotate(orientation, {localX, 0.0F, 0.0F});
    if (!IsFinite(offset)) {
        return false;
    }
    out.orientation = orientation;
    out.position = Add(center.position, offset);
    return IsFinite(out.position);
}

bool TryComposeGamePose(
    const Pose& gameRequested,
    const Pose& openXrBaseline,
    const Pose& openXrCurrent,
    float worldScale,
    Pose& composed) noexcept {
    if (!IsFinite(gameRequested.position) || !IsFinite(openXrBaseline.position) ||
        !IsFinite(openXrCurrent.position) || !std::isfinite(worldScale) ||
        worldScale < 0.0F) {
        return false;
    }

    Quaternion gameRotation{};
    Quaternion baselineRotation{};
    Quaternion currentRotation{};
    if (!TryNormalize(gameRequested.orientation, gameRotation) ||
        !TryNormalize(openXrBaseline.orientation, baselineRotation) ||
        !TryNormalize(openXrCurrent.orientation, currentRotation)) {
        return false;
    }

    const Quaternion inverseBaseline = Conjugate(baselineRotation);
    const Quaternion relativeOpenXrRotation = Multiply(
        inverseBaseline,
        currentRotation);
    const Vector3 relativeOpenXrPosition = Rotate(
        inverseBaseline,
        Subtract(openXrCurrent.position, openXrBaseline.position));
    const Pose relativeUnity = OpenXrToUnity(
        {relativeOpenXrPosition, relativeOpenXrRotation});

    Quaternion composedRotation{};
    if (!TryNormalize(
            Multiply(gameRotation, relativeUnity.orientation),
            composedRotation)) {
        return false;
    }
    const Vector3 cameraLocalOffset = Scale(relativeUnity.position, worldScale);
    const Vector3 worldOffset = Rotate(gameRotation, cameraLocalOffset);
    composed = {
        Add(gameRequested.position, worldOffset),
        composedRotation,
    };
    return IsFinite(composed.position) && IsFinite(composed.orientation);
}

bool TryDecomposeUnityYawPitchRoll(
    const Quaternion& rotation,
    float& yawRadians,
    float& pitchRadians,
    float& rollRadians) noexcept {
    Quaternion normalized{};
    if (!TryNormalize(rotation, normalized)) {
        return false;
    }
    const Vector3 forward = Rotate(normalized, {0.0F, 0.0F, 1.0F});
    const Vector3 right = Rotate(normalized, {1.0F, 0.0F, 0.0F});
    const Vector3 up = Rotate(normalized, {0.0F, 1.0F, 0.0F});
    const float horizontalLength = std::sqrt(
        forward.x * forward.x + forward.z * forward.z);
    yawRadians = horizontalLength > 1.0e-4F
        ? std::atan2(forward.x, forward.z)
        : std::atan2(-right.z, right.x);
    pitchRadians = std::atan2(-forward.y, horizontalLength);
    rollRadians = std::atan2(right.y, up.y);
    return std::isfinite(yawRadians) && std::isfinite(pitchRadians) &&
        std::isfinite(rollRadians);
}

bool TryFromYawPitchRoll(
    float yawRadians,
    float pitchRadians,
    float rollRadians,
    Quaternion& out) noexcept {
    if (!std::isfinite(yawRadians) || !std::isfinite(pitchRadians) ||
        !std::isfinite(rollRadians)) {
        return false;
    }
    const float hy = yawRadians * 0.5F;
    const float hp = pitchRadians * 0.5F;
    const float hr = rollRadians * 0.5F;
    const Quaternion qYaw{0.0F, std::sin(hy), 0.0F, std::cos(hy)};
    const Quaternion qPitch{std::sin(hp), 0.0F, 0.0F, std::cos(hp)};
    const Quaternion qRoll{0.0F, 0.0F, std::sin(hr), std::cos(hr)};
    return TryNormalize(Multiply(Multiply(qYaw, qPitch), qRoll), out);
}

bool TryComposeGamePoseRollIsolated(
    const Pose& gameRequested,
    const Pose& openXrBaseline,
    const Pose& openXrCurrent,
    float headTranslationScale,
    Pose& composed,
    bool stripGameRoll,
    float eyeOffsetScale) noexcept {
    const float resolvedEyeScale =
        eyeOffsetScale >= 0.0F ? eyeOffsetScale : headTranslationScale;
    if (!IsFinite(gameRequested.position) || !IsFinite(openXrBaseline.position) ||
        !IsFinite(openXrCurrent.position) ||
        !std::isfinite(headTranslationScale) || headTranslationScale < 0.0F ||
        !std::isfinite(resolvedEyeScale) || resolvedEyeScale < 0.0F) {
        return false;
    }

    Quaternion gameRotation{};
    Quaternion baselineRotation{};
    Quaternion currentRotation{};
    if (!TryNormalize(gameRequested.orientation, gameRotation) ||
        !TryNormalize(openXrBaseline.orientation, baselineRotation) ||
        !TryNormalize(openXrCurrent.orientation, currentRotation)) {
        return false;
    }

    const Pose originUnity = OpenXrToUnity({{}, baselineRotation});
    const Pose currentUnity = OpenXrToUnity({{}, currentRotation});
    float originYaw = 0.0F;
    float originPitch = 0.0F;
    float originRoll = 0.0F;
    float currentYaw = 0.0F;
    float currentPitch = 0.0F;
    float currentRoll = 0.0F;
    float gameYaw = 0.0F;
    float gamePitch = 0.0F;
    float gameRoll = 0.0F;
    if (!TryDecomposeUnityYawPitchRoll(
            originUnity.orientation, originYaw, originPitch, originRoll) ||
        !TryDecomposeUnityYawPitchRoll(
            currentUnity.orientation, currentYaw, currentPitch, currentRoll) ||
        !TryDecomposeUnityYawPitchRoll(
            gameRotation, gameYaw, gamePitch, gameRoll)) {
        return false;
    }

    const float yawDelta = WrapPi(currentYaw - originYaw);
    const float pitchDelta = currentPitch - originPitch;
    const float rollDelta = WrapPi(currentRoll - originRoll);
    const float finalYaw = gameYaw + yawDelta;
    const float finalPitch = std::clamp(
        gamePitch + pitchDelta, -kMaxPitchRadians, kMaxPitchRadians);
    const float finalRoll =
        stripGameRoll ? rollDelta : WrapPi(gameRoll + rollDelta);

    Quaternion composedRotation{};
    if (!TryFromYawPitchRoll(finalYaw, finalPitch, finalRoll, composedRotation)) {
        return false;
    }

    Quaternion translationBasis = gameRotation;
    if (stripGameRoll &&
        !TryFromYawPitchRoll(gameYaw, gamePitch, 0.0F, translationBasis)) {
        return false;
    }

    const Quaternion inverseBaseline = Conjugate(baselineRotation);
    const Vector3 relativeOpenXrPosition = Rotate(
        inverseBaseline,
        Subtract(openXrCurrent.position, openXrBaseline.position));
    const Pose relativeUnity = OpenXrToUnity({relativeOpenXrPosition, {}});
    const Vector3 cameraLocalOffset = Scale(relativeUnity.position, resolvedEyeScale);
    const Vector3 worldOffset = Rotate(translationBasis, cameraLocalOffset);
    composed = {
        Add(gameRequested.position, worldOffset),
        composedRotation,
    };
    return IsFinite(composed.position) && IsFinite(composed.orientation);
}

bool TryComposeGamePoseScaled(
    const Pose& gameRequested,
    const Pose& openXrBaseline,
    const Vector3& openXrHeadCenterPosition,
    const Pose& openXrCurrent,
    float headTranslationScale,
    float eyeOffsetScale,
    Pose& composed,
    bool isolateRoll,
    bool stripGameRoll) noexcept {
    if (!IsFinite(gameRequested.position) || !IsFinite(openXrBaseline.position) ||
        !IsFinite(openXrHeadCenterPosition) || !IsFinite(openXrCurrent.position) ||
        !std::isfinite(headTranslationScale) || headTranslationScale < 0.0F ||
        !std::isfinite(eyeOffsetScale) || eyeOffsetScale < 0.0F) {
        return false;
    }

    Quaternion gameRotation{};
    Quaternion baselineRotation{};
    Quaternion currentRotation{};
    if (!TryNormalize(gameRequested.orientation, gameRotation) ||
        !TryNormalize(openXrBaseline.orientation, baselineRotation) ||
        !TryNormalize(openXrCurrent.orientation, currentRotation)) {
        return false;
    }

    Quaternion composedRotation{};
    Quaternion translationBasis = gameRotation;
    if (isolateRoll) {
        const Pose originUnity = OpenXrToUnity({{}, baselineRotation});
        const Pose currentUnity = OpenXrToUnity({{}, currentRotation});
        float originYaw = 0.0F;
        float originPitch = 0.0F;
        float originRoll = 0.0F;
        float currentYaw = 0.0F;
        float currentPitch = 0.0F;
        float currentRoll = 0.0F;
        float gameYaw = 0.0F;
        float gamePitch = 0.0F;
        float gameRoll = 0.0F;
        if (!TryDecomposeUnityYawPitchRoll(
                originUnity.orientation, originYaw, originPitch, originRoll) ||
            !TryDecomposeUnityYawPitchRoll(
                currentUnity.orientation, currentYaw, currentPitch, currentRoll) ||
            !TryDecomposeUnityYawPitchRoll(
                gameRotation, gameYaw, gamePitch, gameRoll)) {
            return false;
        }
        const float yawDelta = WrapPi(currentYaw - originYaw);
        const float pitchDelta = currentPitch - originPitch;
        const float rollDelta = WrapPi(currentRoll - originRoll);
        const float finalYaw = gameYaw + yawDelta;
        const float finalPitch = std::clamp(
            gamePitch + pitchDelta, -kMaxPitchRadians, kMaxPitchRadians);
        const float finalRoll =
            stripGameRoll ? rollDelta : WrapPi(gameRoll + rollDelta);
        if (!TryFromYawPitchRoll(finalYaw, finalPitch, finalRoll, composedRotation)) {
            return false;
        }
        if (stripGameRoll &&
            !TryFromYawPitchRoll(gameYaw, gamePitch, 0.0F, translationBasis)) {
            return false;
        }
    } else {
        const Quaternion inverseBaseline = Conjugate(baselineRotation);
        const Quaternion relativeOpenXrRotation = Multiply(
            inverseBaseline, currentRotation);
        const Pose relativeUnityRot = OpenXrToUnity({{}, relativeOpenXrRotation});
        if (!TryNormalize(
                Multiply(gameRotation, relativeUnityRot.orientation),
                composedRotation)) {
            return false;
        }
    }

    const Quaternion inverseBaseline = Conjugate(baselineRotation);
    const Vector3 headDeltaOpenXr = Rotate(
        inverseBaseline,
        Subtract(openXrHeadCenterPosition, openXrBaseline.position));
    const Vector3 eyeOffsetOpenXr = Rotate(
        inverseBaseline,
        Subtract(openXrCurrent.position, openXrHeadCenterPosition));
    const Vector3 combinedOpenXr = Add(
        Scale(headDeltaOpenXr, headTranslationScale),
        Scale(eyeOffsetOpenXr, eyeOffsetScale));
    const Pose localUnity = OpenXrToUnity({combinedOpenXr, {}});
    const Vector3 worldOffset = Rotate(translationBasis, localUnity.position);
    composed = {
        Add(gameRequested.position, worldOffset),
        composedRotation,
    };
    return IsFinite(composed.position) && IsFinite(composed.orientation);
}

bool TryMapWorldGripDelta(
    const Vector3& handDeltaOpenXr,
    const Quaternion& openXrBaselineOrientation,
    float headTranslationScale,
    Vector3& unityCameraLocalDelta) noexcept {
    if (!IsFinite(handDeltaOpenXr) || !std::isfinite(headTranslationScale) ||
        headTranslationScale < 0.0F) {
        return false;
    }
    Quaternion baselineRotation{};
    if (!TryNormalize(openXrBaselineOrientation, baselineRotation)) {
        return false;
    }
    const Vector3 localOpenXr = Rotate(
        Conjugate(baselineRotation), handDeltaOpenXr);
    const Pose localUnity = OpenXrToUnity({localOpenXr, {}});
    unityCameraLocalDelta = Scale(localUnity.position, -headTranslationScale);
    return IsFinite(unityCameraLocalDelta);
}

bool TryMapOpenXrPointToUnityLocal(
    const Vector3& pointOpenXr,
    const Pose& openXrBaseline,
    float headTranslationScale,
    Vector3& unityLocalPoint) noexcept {
    if (!IsFinite(pointOpenXr) || !IsFinite(openXrBaseline.position) ||
        !std::isfinite(headTranslationScale) || headTranslationScale < 0.0F) {
        return false;
    }
    Quaternion baselineRotation{};
    if (!TryNormalize(openXrBaseline.orientation, baselineRotation)) {
        return false;
    }
    const Vector3 localOpenXr = Rotate(
        Conjugate(baselineRotation),
        Subtract(pointOpenXr, openXrBaseline.position));
    const Pose localUnity = OpenXrToUnity({localOpenXr, {}});
    unityLocalPoint = Scale(localUnity.position, headTranslationScale);
    return IsFinite(unityLocalPoint);
}

bool TryExtractWorldGripYawDelta(
    const Quaternion& previousOrientationOpenXr,
    const Quaternion& currentOrientationOpenXr,
    float& handYawDeltaUnityRadians) noexcept {
    Quaternion previousNorm{};
    Quaternion currentNorm{};
    if (!TryNormalize(previousOrientationOpenXr, previousNorm) ||
        !TryNormalize(currentOrientationOpenXr, currentNorm)) {
        return false;
    }
    const Quaternion deltaOpenXr = Multiply(currentNorm, Conjugate(previousNorm));
    Pose deltaUnity = OpenXrToUnity({{}, deltaOpenXr});
    if (deltaUnity.orientation.w < 0.0F) {
        deltaUnity.orientation = {
            -deltaUnity.orientation.x,
            -deltaUnity.orientation.y,
            -deltaUnity.orientation.z,
            -deltaUnity.orientation.w,
        };
    }
    const float yawDelta = 2.0F * std::atan2(
        deltaUnity.orientation.y, deltaUnity.orientation.w);
    if (!std::isfinite(yawDelta)) {
        return false;
    }
    // Reject single-frame tracking glitches/flips above ~45 degrees.
    constexpr float kMaxStepRadians = 0.80F;
    if (std::abs(yawDelta) > kMaxStepRadians) {
        return false;
    }
    handYawDeltaUnityRadians = yawDelta;
    return true;
}

bool TryExtractTwoHandYawDeltaOpenXr(
    const Vector3& previousSpanOpenXr,
    const Vector3& currentSpanOpenXr,
    float& handYawDeltaUnityRadians) noexcept {
    if (!IsFinite(previousSpanOpenXr) || !IsFinite(currentSpanOpenXr)) {
        return false;
    }
    const Pose prevUnity = OpenXrToUnity({previousSpanOpenXr, {}});
    const Pose currUnity = OpenXrToUnity({currentSpanOpenXr, {}});
    const float prevLenSq =
        prevUnity.position.x * prevUnity.position.x +
        prevUnity.position.z * prevUnity.position.z;
    const float currLenSq =
        currUnity.position.x * currUnity.position.x +
        currUnity.position.z * currUnity.position.z;
    constexpr float kMinHorizontalSpanMeters = 0.06F;
    constexpr float kMinHorizontalSpanSq =
        kMinHorizontalSpanMeters * kMinHorizontalSpanMeters;
    if (prevLenSq < kMinHorizontalSpanSq || currLenSq < kMinHorizontalSpanSq) {
        return false;
    }
    const float prevYaw = std::atan2(prevUnity.position.x, prevUnity.position.z);
    const float currYaw = std::atan2(currUnity.position.x, currUnity.position.z);
    const float yawDelta = WrapPi(currYaw - prevYaw);
    constexpr float kMaxStepRadians = 0.80F;
    if (!std::isfinite(yawDelta) || std::abs(yawDelta) > kMaxStepRadians) {
        return false;
    }
    handYawDeltaUnityRadians = yawDelta;
    return true;
}

} // namespace gakumas::vr::pose
