#pragma once

// Spatial scale profile math adapted from deadpixel134/gakumas-vr (GPL-3.0-only).

#include <algorithm>
#include <cmath>

namespace gakumas::vr::pose {

struct SpatialScaleProfile {
    float perceivedScale = 1.0F;
    float ipdScale = 1.0F;
    bool autoLink = true;
    float headScale = 1.0F;
    float locomotionScale = 1.0F;
};

struct ResolvedSpatialScale {
    float eyeOffsetScale = 1.0F;
    float headTranslationScale = 1.0F;
    float locomotionScale = 1.0F;
};

inline constexpr float kMinSpatialPerceivedScale = 0.25F;
inline constexpr float kMaxSpatialPerceivedScale = 4.00F;
inline constexpr float kMinSpatialIpdScale = 0.00F;
inline constexpr float kMaxSpatialIpdScale = 2.50F;
inline constexpr float kMinSpatialManualScale = 0.00F;
inline constexpr float kMaxSpatialManualScale = 4.00F;

[[nodiscard]] inline ResolvedSpatialScale ResolveSpatialScale(
    const SpatialScaleProfile& profile,
    float legacyWorldScale = 1.0F) noexcept {
    const auto safeClamp = [](float value, float lo, float hi, float fallback) {
        if (!std::isfinite(value)) {
            return fallback;
        }
        return std::clamp(value, lo, hi);
    };

    const float legacy = safeClamp(
        legacyWorldScale, kMinSpatialPerceivedScale, kMaxSpatialPerceivedScale, 1.0F);
    const float perceived = safeClamp(
        profile.perceivedScale, kMinSpatialPerceivedScale, kMaxSpatialPerceivedScale, 1.0F);
    const float ipd = safeClamp(
        profile.ipdScale, kMinSpatialIpdScale, kMaxSpatialIpdScale, 1.0F);
    const float autoBase = legacy / perceived;

    ResolvedSpatialScale resolved{};
    resolved.eyeOffsetScale = (profile.autoLink ? autoBase : legacy) * ipd;
    resolved.headTranslationScale = profile.autoLink
        ? autoBase
        : safeClamp(profile.headScale, kMinSpatialManualScale, kMaxSpatialManualScale, 1.0F) *
              legacy;
    resolved.locomotionScale = profile.autoLink
        ? autoBase
        : safeClamp(profile.locomotionScale, kMinSpatialManualScale, kMaxSpatialManualScale, 1.0F) *
              legacy;
    return resolved;
}

} // namespace gakumas::vr::pose
