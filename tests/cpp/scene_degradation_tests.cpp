#include "../../src/vr/SceneDegradationPolicy.hpp"

#include <cstdlib>
#include <iostream>
#include <string_view>

namespace {

using namespace gakumas::vr;

void Require(bool condition, std::string_view message) {
    if (!condition) {
        std::cerr << "Scene degradation test failed: " << message << '\n';
        std::exit(1);
    }
}

void TestPanelOnlyScenes() {
    Require(IsPanelOnlySceneName("Splash"), "Splash must be panel-only");
    Require(IsPanelOnlySceneName("splash"), "splash case-insensitive check failed");
    Require(IsPanelOnlySceneName("Title"), "Title must be panel-only");
    Require(IsPanelOnlySceneName("TITLE"), "TITLE case-insensitive check failed");
    Require(!IsPanelOnlySceneName("Home"), "Home must not be panel-only");
    Require(!IsPanelOnlySceneName("Live"), "Live must not be panel-only");

    SceneStereoObservation obs{};
    obs.sceneName = "Title";
    Require(
        ClassifySceneStereoEligibility(obs) == SceneDegradationReason::PanelOnlyScene,
        "Title scene must classify as PanelOnlyScene");
}

void TestWorldTargetGeometry() {
    Require(
        WorldTargetGeometryMatchesScreen(1920U, 1080U, 1920U, 1080U),
        "Exact match failed");
    Require(
        WorldTargetGeometryMatchesScreen(1920U, 1080U, 1920U, 1100U),
        "Within 2% tolerance match failed");
    Require(
        !WorldTargetGeometryMatchesScreen(1920U, 1080U, 1600U, 1200U),
        "Aspect mismatch (>2%) must be rejected");
    Require(
        !WorldTargetGeometryMatchesScreen(1920U, 1080U, 1080U, 1920U),
        "Orientation flip must be rejected");
    Require(
        !WorldTargetGeometryMatchesScreen(1920U, 1080U, 0U, 1080U),
        "Zero dimension must be rejected");
}

void TestClassificationPolicy() {
    SceneStereoObservation videoObs{};
    videoObs.sceneName = "Home";
    videoObs.isLiveScene = false;
    videoObs.hasFullscreenVideo = true;
    Require(
        ClassifySceneStereoEligibility(videoObs) == SceneDegradationReason::VideoOrWebView2D,
        "Fullscreen video must degrade to 2D");

    SceneStereoObservation webViewObs{};
    webViewObs.sceneName = "Home";
    webViewObs.isLiveScene = false;
    webViewObs.hasActiveWebView = true;
    Require(
        ClassifySceneStereoEligibility(webViewObs) == SceneDegradationReason::VideoOrWebView2D,
        "Active WebView must degrade to 2D");

    SceneStereoObservation nonLiveMismatch{};
    nonLiveMismatch.sceneName = "ProduceLobby";
    nonLiveMismatch.isLiveScene = false;
    nonLiveMismatch.hasSourceTarget = true;
    nonLiveMismatch.screenWidth = 1920U;
    nonLiveMismatch.screenHeight = 1080U;
    nonLiveMismatch.targetWidth = 1080U;
    nonLiveMismatch.targetHeight = 1920U;
    Require(
        ClassifySceneStereoEligibility(nonLiveMismatch) ==
            SceneDegradationReason::AspectMismatch2D,
        "Non-live scene with mismatched world target must degrade");

    SceneStereoObservation liveMismatch = nonLiveMismatch;
    liveMismatch.sceneName = "env_3d_live_01";
    liveMismatch.isLiveScene = true;
    Require(
        ClassifySceneStereoEligibility(liveMismatch) ==
            SceneDegradationReason::Eligible,
        "Live scene should not degrade via non-live aspect check");

    SceneStereoObservation nonLiveOk{};
    nonLiveOk.sceneName = "ProduceLobby";
    nonLiveOk.isLiveScene = false;
    nonLiveOk.hasSourceTarget = true;
    nonLiveOk.screenWidth = 1920U;
    nonLiveOk.screenHeight = 1080U;
    nonLiveOk.targetWidth = 2560U;
    nonLiveOk.targetHeight = 1440U;
    Require(
        ClassifySceneStereoEligibility(nonLiveOk) ==
            SceneDegradationReason::Eligible,
        "Non-live 3D scene matching screen aspect must stay eligible");
}

void TestStartupStabilityGate() {
    StereoStartupStabilityGate gate(2U);
    int camA = 1;
    int camB = 2;
    int rtA = 3;

    Require(!gate.Observe(10, &camA, &rtA, 1920U, 1080U), "First sample must wait");
    Require(gate.Observe(10, &camA, &rtA, 1920U, 1080U), "Second matching sample must pass");
    Require(!gate.Observe(10, &camB, &rtA, 1920U, 1080U), "Camera change must reset gate");
    Require(gate.Observe(10, &camB, &rtA, 1920U, 1080U), "Second sample after camera change must pass");
    Require(!gate.Observe(10, &camB, &rtA, 1080U, 1920U), "Screen orientation change must reset gate");
    gate.Reset();
    Require(!gate.Observe(10, &camB, &rtA, 1080U, 1920U), "Manual reset must require re-stabilization");
}

void TestFallbackFuseAndFlags() {
    StereoFallbackFuse fuse(20U, 2'000'000'000LL);
    std::int64_t t = 1'000'000'000LL;
    for (int i = 0; i < 4; ++i) {
        Require(!fuse.ObserveMissing(t + i * 100'000'000LL), "Early misses must not trip fuse");
    }
    fuse.ObserveHealthy();
    Require(fuse.AttemptCount() == 0U && !fuse.IsFused(), "ObserveHealthy must clear miss count");

    for (std::uint32_t i = 0; i < 19U; ++i) {
        Require(
            !fuse.ObserveMissing(t + static_cast<std::int64_t>(i) * 50'000'000LL),
            "Sub-threshold misses under 2s must not trip fuse");
    }
    Require(
        fuse.ObserveMissing(t + 2'100'000'000LL),
        "Fuse must trip once attempts and timeout are reached");
    Require(fuse.IsFused(), "Fuse must remain latched");
    fuse.ObserveHealthy();
    Require(fuse.IsFused(), "ObserveHealthy must not unlatch already tripped fuse");
    fuse.Reset();
    Require(!fuse.IsFused() && fuse.AttemptCount() == 0U, "Reset must clear fuse");

    SetStereoExpectedByRenderer(true);
    Require(IsStereoExpectedByRenderer(), "Expected stereo flag mismatch");
    SetStereoExpectedByRenderer(false);
    SetStereoFallbackFused(true);
    Require(IsStereoFallbackFused(), "Fallback fused flag mismatch");
    RequestStereoFallbackFuseReset();
    Require(!IsStereoFallbackFused(), "Fuse reset request must clear fused flag");
    Require(ConsumeStereoFallbackFuseReset(), "Fuse reset request must be consumable once");
    Require(!ConsumeStereoFallbackFuseReset(), "Fuse reset request must clear after consume");
}

} // namespace

int main() {
    TestPanelOnlyScenes();
    TestWorldTargetGeometry();
    TestClassificationPolicy();
    TestStartupStabilityGate();
    TestFallbackFuseAndFlags();
    std::cout << "Scene degradation tests passed.\n";
    return 0;
}
