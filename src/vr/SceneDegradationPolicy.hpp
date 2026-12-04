#pragma once

// Scene eligibility classification, startup stability gating, and fallback fuse
// policy adapted from deadpixel134/gakumas-vr (GPL-3.0-only).

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace gakumas::vr {

enum class SceneDegradationReason : std::uint8_t {
    Eligible = 0,
    PanelOnlyScene = 1,
    VideoOrWebView2D = 2,
    AspectMismatch2D = 3,
    StartupUnstable = 4,
    FallbackFused2D = 5,
};

[[nodiscard]] inline const char* SceneDegradationReasonName(
    SceneDegradationReason reason) noexcept {
    switch (reason) {
    case SceneDegradationReason::Eligible:
        return "eligible";
    case SceneDegradationReason::PanelOnlyScene:
        return "panel-only-scene";
    case SceneDegradationReason::VideoOrWebView2D:
        return "video-or-webview-2d";
    case SceneDegradationReason::AspectMismatch2D:
        return "aspect-mismatch-2d";
    case SceneDegradationReason::StartupUnstable:
        return "startup-unstable";
    case SceneDegradationReason::FallbackFused2D:
        return "fallback-fused-2d";
    default:
        return "unknown";
    }
}

struct SceneStereoObservation {
    std::string_view sceneName{};
    bool isLiveScene = false;
    bool hasFullscreenVideo = false;
    bool hasActiveWebView = false;
    bool hasSourceTarget = false;
    std::uint32_t targetWidth = 0;
    std::uint32_t targetHeight = 0;
    std::uint32_t screenWidth = 0;
    std::uint32_t screenHeight = 0;
};

[[nodiscard]] inline bool CaseInsensitiveEquals(
    std::string_view a,
    std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        const unsigned char ca = static_cast<unsigned char>(a[i]);
        const unsigned char cb = static_cast<unsigned char>(b[i]);
        const unsigned char la =
            (ca >= 'A' && ca <= 'Z') ? static_cast<unsigned char>(ca + 32) : ca;
        const unsigned char lb =
            (cb >= 'A' && cb <= 'Z') ? static_cast<unsigned char>(cb + 32) : cb;
        if (la != lb) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] inline bool IsPanelOnlySceneName(std::string_view sceneName) noexcept {
    return CaseInsensitiveEquals(sceneName, "Splash") ||
        CaseInsensitiveEquals(sceneName, "Title");
}

// Non-live 3D world target dimensions must share screen orientation and match
// screen aspect ratio within 2% (matches gakumas-vr M6 geometry contract).
[[nodiscard]] inline bool WorldTargetGeometryMatchesScreen(
    std::uint32_t screenWidth,
    std::uint32_t screenHeight,
    std::uint32_t targetWidth,
    std::uint32_t targetHeight,
    double maxRelativeDifference = 0.02) noexcept {
    if (screenWidth == 0U || screenHeight == 0U ||
        targetWidth == 0U || targetHeight == 0U) {
        return false;
    }
    const bool screenLandscape = screenWidth > screenHeight;
    const bool targetLandscape = targetWidth > targetHeight;
    if (screenLandscape != targetLandscape) {
        return false;
    }
    const double screenAspect =
        static_cast<double>(screenWidth) / static_cast<double>(screenHeight);
    const double targetAspect =
        static_cast<double>(targetWidth) / static_cast<double>(targetHeight);
    const double relativeDifference =
        std::abs(screenAspect - targetAspect) /
        (std::max)(screenAspect, targetAspect);
    return relativeDifference <= maxRelativeDifference;
}

[[nodiscard]] inline SceneDegradationReason ClassifySceneStereoEligibility(
    const SceneStereoObservation& observation) noexcept {
    if (IsPanelOnlySceneName(observation.sceneName)) {
        return SceneDegradationReason::PanelOnlyScene;
    }
    if (observation.hasFullscreenVideo || observation.hasActiveWebView) {
        return SceneDegradationReason::VideoOrWebView2D;
    }
    if (!observation.isLiveScene && observation.hasSourceTarget &&
        observation.screenWidth > 0U && observation.screenHeight > 0U &&
        !WorldTargetGeometryMatchesScreen(
            observation.screenWidth,
            observation.screenHeight,
            observation.targetWidth,
            observation.targetHeight)) {
        return SceneDegradationReason::AspectMismatch2D;
    }
    return SceneDegradationReason::Eligible;
}

// Requires N consecutive matching samples on a scene/target boundary before
// arming stereo eyes so transient orientation/layout flips fall back cleanly.
class StereoStartupStabilityGate final {
public:
    explicit StereoStartupStabilityGate(std::uint32_t requiredStableSamples = 2U) noexcept
        : requiredStableSamples_(requiredStableSamples < 1U ? 1U : requiredStableSamples) {}

    [[nodiscard]] bool Observe(
        int sceneHandle,
        const void* sourceCamera,
        const void* sourceTarget,
        std::uint32_t screenWidth,
        std::uint32_t screenHeight) noexcept {
        const bool same = initialized_ &&
            sceneHandle_ == sceneHandle &&
            sourceCamera_ == sourceCamera &&
            sourceTarget_ == sourceTarget &&
            screenWidth_ == screenWidth &&
            screenHeight_ == screenHeight;
        if (!same) {
            initialized_ = true;
            sceneHandle_ = sceneHandle;
            sourceCamera_ = sourceCamera;
            sourceTarget_ = sourceTarget;
            screenWidth_ = screenWidth;
            screenHeight_ = screenHeight;
            stableCount_ = 1U;
        } else if (stableCount_ < requiredStableSamples_) {
            ++stableCount_;
        }
        return stableCount_ >= requiredStableSamples_;
    }

    void Reset() noexcept {
        initialized_ = false;
        sceneHandle_ = 0;
        sourceCamera_ = nullptr;
        sourceTarget_ = nullptr;
        screenWidth_ = 0U;
        screenHeight_ = 0U;
        stableCount_ = 0U;
    }

    [[nodiscard]] std::uint32_t StableCount() const noexcept { return stableCount_; }

private:
    std::uint32_t requiredStableSamples_ = 2U;
    bool initialized_ = false;
    int sceneHandle_ = 0;
    const void* sourceCamera_ = nullptr;
    const void* sourceTarget_ = nullptr;
    std::uint32_t screenWidth_ = 0U;
    std::uint32_t screenHeight_ = 0U;
    std::uint32_t stableCount_ = 0U;
};

// Trips to 2D panel fallback after sustained missing/stalled stereo frames
// (default: 20 attempts or 2.0 seconds), and remains latched until Reset() is
// called at a scene/source boundary.
class StereoFallbackFuse final {
public:
    StereoFallbackFuse(
        std::uint32_t maximumAttempts = 20U,
        std::int64_t timeoutNanoseconds = 2'000'000'000LL) noexcept
        : maximumAttempts_(maximumAttempts < 1U ? 1U : maximumAttempts),
          timeoutNanoseconds_(timeoutNanoseconds < 1LL ? 1LL : timeoutNanoseconds) {}

    // Returns true on the exact call that trips the fuse.
    bool ObserveMissing(std::int64_t nowNanoseconds) noexcept {
        if (fused_) {
            return false;
        }
        if (attemptCount_ == 0U) {
            firstAttemptNanoseconds_ = nowNanoseconds;
        }
        ++attemptCount_;
        const bool timedOut =
            nowNanoseconds > firstAttemptNanoseconds_ &&
            (nowNanoseconds - firstAttemptNanoseconds_) >= timeoutNanoseconds_;
        if (attemptCount_ >= maximumAttempts_ && timedOut) {
            fused_ = true;
            return true;
        }
        // Also trip if timeout alone is exceeded after at least a few frames
        // (e.g., low framerate) or if attempts exceed a hard ceiling (2x).
        if (timedOut && attemptCount_ >= 5U) {
            fused_ = true;
            return true;
        }
        if (attemptCount_ >= maximumAttempts_ * 2U) {
            fused_ = true;
            return true;
        }
        return false;
    }

    void ObserveHealthy() noexcept {
        if (!fused_) {
            attemptCount_ = 0U;
            firstAttemptNanoseconds_ = 0;
        }
    }

    void Reset() noexcept {
        attemptCount_ = 0U;
        firstAttemptNanoseconds_ = 0;
        fused_ = false;
    }

    [[nodiscard]] bool IsFused() const noexcept { return fused_; }
    [[nodiscard]] std::uint32_t AttemptCount() const noexcept { return attemptCount_; }

private:
    std::uint32_t maximumAttempts_ = 20U;
    std::int64_t timeoutNanoseconds_ = 2'000'000'000LL;
    std::uint32_t attemptCount_ = 0U;
    std::int64_t firstAttemptNanoseconds_ = 0;
    bool fused_ = false;
};

namespace detail {
struct StereoDegradationFlags {
    std::atomic<bool> stereoExpectedByRenderer{false};
    std::atomic<bool> stereoFallbackFused{false};
    std::atomic<bool> stereoFallbackFuseResetRequested{false};
};

[[nodiscard]] inline StereoDegradationFlags& GetStereoDegradationFlags() noexcept {
    static StereoDegradationFlags flags{};
    return flags;
}
} // namespace detail

inline void SetStereoExpectedByRenderer(bool expected) noexcept {
    detail::GetStereoDegradationFlags().stereoExpectedByRenderer.store(
        expected, std::memory_order_release);
}

[[nodiscard]] inline bool IsStereoExpectedByRenderer() noexcept {
    return detail::GetStereoDegradationFlags().stereoExpectedByRenderer.load(
        std::memory_order_acquire);
}

inline void SetStereoFallbackFused(bool fused) noexcept {
    detail::GetStereoDegradationFlags().stereoFallbackFused.store(
        fused, std::memory_order_release);
}

[[nodiscard]] inline bool IsStereoFallbackFused() noexcept {
    return detail::GetStereoDegradationFlags().stereoFallbackFused.load(
        std::memory_order_acquire);
}

inline void RequestStereoFallbackFuseReset() noexcept {
    detail::GetStereoDegradationFlags().stereoFallbackFused.store(
        false, std::memory_order_release);
    detail::GetStereoDegradationFlags().stereoFallbackFuseResetRequested.store(
        true, std::memory_order_release);
}

[[nodiscard]] inline bool ConsumeStereoFallbackFuseReset() noexcept {
    return detail::GetStereoDegradationFlags()
        .stereoFallbackFuseResetRequested.exchange(false, std::memory_order_acq_rel);
}

} // namespace gakumas::vr
