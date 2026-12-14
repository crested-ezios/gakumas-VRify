// Compile the actual staged/source hosted DrawActorShadowPass hook helpers
// against a real RenderingData byte buffer and observable renderer double.
#include "GakuShadowPass.h"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

void Check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

struct FakeRenderingData {
    std::array<std::uint8_t, 64> header{};
    std::array<float, 16> viewMatrix{};
    std::array<std::uint8_t, 32> middle{};
    std::array<float, 3> worldPos{};
    std::array<std::uint8_t, 32> tail{};
};

FakeRenderingData MakeInitialRenderingData() {
    FakeRenderingData data{};
    for (std::size_t i = 0; i < data.header.size(); ++i) {
        data.header[i] = static_cast<std::uint8_t>(0x10U + i);
    }
    for (std::size_t i = 0; i < data.viewMatrix.size(); ++i) {
        data.viewMatrix[i] = 100.0F + static_cast<float>(i);
    }
    for (std::size_t i = 0; i < data.middle.size(); ++i) {
        data.middle[i] = static_cast<std::uint8_t>(0x50U + i);
    }
    data.worldPos = {1.25F, -2.5F, 3.75F};
    for (std::size_t i = 0; i < data.tail.size(); ++i) {
        data.tail[i] = static_cast<std::uint8_t>(0x90U + i);
    }
    return data;
}

bool gRuntimeEnabled = true;
std::vector<std::string> gEvents;
void* gLastCapturedPassSelf = nullptr;

struct FakeStereoRenderer {
    bool anchorShouldSucceed = true;
    bool viewPatchShouldSucceed = true;
    bool anchorActive = false;
    bool viewPatchActive = false;
    std::array<float, 16> savedView{};
    std::array<float, 3> savedPos{};
    void* lastEndViewPatchArg = nullptr;

    void Reset() {
        anchorShouldSucceed = true;
        viewPatchShouldSucceed = true;
        anchorActive = false;
        viewPatchActive = false;
        savedView.fill(0.0F);
        savedPos.fill(0.0F);
        lastEndViewPatchArg = nullptr;
    }

    bool BeginActorShadowSourceAnchor(const char* passName) noexcept {
        gEvents.emplace_back(std::string("begin-anchor:") + (passName ? passName : ""));
        if (!anchorShouldSucceed || anchorActive) {
            return false;
        }
        anchorActive = true;
        return true;
    }

    void EndActorShadowSourceAnchor() noexcept {
        gEvents.emplace_back("end-anchor");
        anchorActive = false;
    }

    bool BeginActorShadowViewPatch(void* renderingData) noexcept {
        gEvents.emplace_back("begin-view-patch");
        if (!viewPatchShouldSucceed || !anchorActive || !renderingData || viewPatchActive) {
            return false;
        }
        auto* data = static_cast<FakeRenderingData*>(renderingData);
        savedView = data->viewMatrix;
        savedPos = data->worldPos;
        for (std::size_t i = 0; i < data->viewMatrix.size(); ++i) {
            data->viewMatrix[i] = -500.0F - static_cast<float>(i);
        }
        data->worldPos = {-9.0F, 8.0F, -7.0F};
        viewPatchActive = true;
        return true;
    }

    void EndActorShadowViewPatch(void* renderingData) noexcept {
        lastEndViewPatchArg = renderingData;
        gEvents.emplace_back(renderingData != nullptr ? "end-view-patch:live" : "end-view-patch:null");
        if (!viewPatchActive) {
            return;
        }
        viewPatchActive = false;
        if (renderingData == nullptr) {
            return;
        }
        auto* data = static_cast<FakeRenderingData*>(renderingData);
        data->viewMatrix = savedView;
        data->worldPos = savedPos;
    }
} unityStereoRenderer;

bool IsVrUnityRuntimeEnabled() noexcept {
    return gRuntimeEnabled;
}

void PrepareActorShadowFeatureCall() noexcept {
    gEvents.emplace_back("prepare-feature");
}

void CaptureActorShadowLeftData(void* passSelf) noexcept {
    gLastCapturedPassSelf = passSelf;
    gEvents.emplace_back("capture-left-data");
}

void ReportVrUnityHookException() noexcept {
    gEvents.emplace_back("exception");
}

#include "hosted_shadow_pass_actual.inc"

void ResetHarness(bool runtimeEnabled = true) {
    gRuntimeEnabled = runtimeEnabled;
    gEvents.clear();
    gLastCapturedPassSelf = nullptr;
    hostedShadowAddState = {};
    unityStereoRenderer.Reset();
}

void ExpectEvents(std::initializer_list<const char*> expected) {
    std::vector<std::string> target(expected.begin(), expected.end());
    if (gEvents != target) {
        std::string actual;
        for (const auto& e : gEvents) {
            if (!actual.empty()) actual += ", ";
            actual += e;
        }
        std::string want;
        for (const auto& e : target) {
            if (!want.empty()) want += ", ";
            want += e;
        }
        throw std::runtime_error("unexpected event sequence: got [" + actual + "], want [" + want + "]");
    }
}

void TestAfterMotionMode2PreBypass() {
    ResetHarness(true);
    const FakeRenderingData initial = MakeInitialRenderingData();
    FakeRenderingData renderingData = initial;
    void* passSelf = reinterpret_cast<void*>(std::uintptr_t{0x1234});
    void* renderer = reinterpret_cast<void*>(std::uintptr_t{0x5678});

    std::uint8_t bypass = 1;
    BeforeHostedDrawActorShadowAddRenderPasses(passSelf, renderer, &renderingData, &bypass);
    Check(std::memcmp(&renderingData, &initial, sizeof(initial)) == 0,
        "pre-bypassed pass mutated renderingData");
    Check(!unityStereoRenderer.anchorActive && !unityStereoRenderer.viewPatchActive,
        "pre-bypassed pass activated anchor or view patch");
    ExpectEvents({});

    AfterHostedDrawActorShadowAddRenderPasses(passSelf, renderer, &renderingData, 1);
    Check(std::memcmp(&renderingData, &initial, sizeof(initial)) == 0,
        "after-pass changed renderingData after pre-bypass");
    Check(gLastCapturedPassSelf == nullptr, "pre-bypassed pass captured left shadow data");
    ExpectEvents({});
}

void TestBeforeMotionMode2ThenBypassed() {
    ResetHarness(true);
    const FakeRenderingData initial = MakeInitialRenderingData();
    FakeRenderingData renderingData = initial;
    void* passSelf = reinterpret_cast<void*>(std::uintptr_t{0x2234});
    void* renderer = reinterpret_cast<void*>(std::uintptr_t{0x6678});

    std::uint8_t bypass = 0;
    BeforeHostedDrawActorShadowAddRenderPasses(passSelf, renderer, &renderingData, &bypass);
    Check(unityStereoRenderer.anchorActive && unityStereoRenderer.viewPatchActive,
        "before-pass did not activate anchor and view patch");
    Check(std::memcmp(&renderingData, &initial, sizeof(initial)) != 0,
        "before-pass did not patch renderingData");
    ExpectEvents({"prepare-feature", "begin-anchor:actor-shadow-add", "begin-view-patch"});

    gEvents.clear();
    // Motion Mode 2 runs next in onBeforeAddRenderPasses and sets bypass = 1.
    AfterHostedDrawActorShadowAddRenderPasses(passSelf, renderer, &renderingData, 1);
    Check(unityStereoRenderer.lastEndViewPatchArg == &renderingData,
        "bypassed after-pass did not pass live renderingData to EndActorShadowViewPatch");
    Check(!unityStereoRenderer.viewPatchActive && !unityStereoRenderer.anchorActive,
        "bypassed after-pass left view patch or anchor active");
    Check(std::memcmp(&renderingData, &initial, sizeof(initial)) == 0,
        "bypassed after-pass did not restore renderingData");
    Check(gLastCapturedPassSelf == nullptr,
        "bypassed after-pass must not call CaptureActorShadowLeftData");
    ExpectEvents({"end-view-patch:live", "end-anchor"});
}

void TestBypassedWhenRuntimeDisabledMidFrame() {
    ResetHarness(true);
    const FakeRenderingData initial = MakeInitialRenderingData();
    FakeRenderingData renderingData = initial;
    void* passSelf = reinterpret_cast<void*>(std::uintptr_t{0x3234});
    void* renderer = reinterpret_cast<void*>(std::uintptr_t{0x7678});

    std::uint8_t bypass = 0;
    BeforeHostedDrawActorShadowAddRenderPasses(passSelf, renderer, &renderingData, &bypass);
    Check(std::memcmp(&renderingData, &initial, sizeof(initial)) != 0,
        "before-pass did not patch renderingData");

    gEvents.clear();
    gRuntimeEnabled = false;
    AfterHostedDrawActorShadowAddRenderPasses(passSelf, renderer, &renderingData, 1);
    Check(unityStereoRenderer.lastEndViewPatchArg == &renderingData,
        "runtime-disabled bypassed after-pass did not restore with live renderingData");
    Check(!unityStereoRenderer.viewPatchActive && !unityStereoRenderer.anchorActive,
        "runtime-disabled bypassed after-pass left state active");
    Check(std::memcmp(&renderingData, &initial, sizeof(initial)) == 0,
        "runtime-disabled bypassed after-pass did not restore renderingData");
    Check(gLastCapturedPassSelf == nullptr,
        "runtime-disabled bypassed after-pass called CaptureActorShadowLeftData");
    ExpectEvents({"end-view-patch:live", "end-anchor"});
}

void TestUnbypassedNormalPass() {
    ResetHarness(true);
    const FakeRenderingData initial = MakeInitialRenderingData();
    FakeRenderingData renderingData = initial;
    void* passSelf = reinterpret_cast<void*>(std::uintptr_t{0x4234});
    void* renderer = reinterpret_cast<void*>(std::uintptr_t{0x8678});

    std::uint8_t bypass = 0;
    BeforeHostedDrawActorShadowAddRenderPasses(passSelf, renderer, &renderingData, &bypass);
    Check(std::memcmp(&renderingData, &initial, sizeof(initial)) != 0,
        "before-pass did not patch renderingData");

    gEvents.clear();
    AfterHostedDrawActorShadowAddRenderPasses(passSelf, renderer, &renderingData, 0);
    Check(std::memcmp(&renderingData, &initial, sizeof(initial)) == 0,
        "normal after-pass did not restore renderingData");
    Check(!unityStereoRenderer.viewPatchActive && !unityStereoRenderer.anchorActive,
        "normal after-pass left state active");
    Check(gLastCapturedPassSelf == passSelf,
        "normal after-pass did not capture left shadow data");
    ExpectEvents({"end-view-patch:live", "capture-left-data", "end-anchor"});
}

void TestUnbypassedRuntimeDisabledMidFrame() {
    ResetHarness(true);
    const FakeRenderingData initial = MakeInitialRenderingData();
    FakeRenderingData renderingData = initial;
    void* passSelf = reinterpret_cast<void*>(std::uintptr_t{0x5234});
    void* renderer = reinterpret_cast<void*>(std::uintptr_t{0x9678});

    std::uint8_t bypass = 0;
    BeforeHostedDrawActorShadowAddRenderPasses(passSelf, renderer, &renderingData, &bypass);
    Check(std::memcmp(&renderingData, &initial, sizeof(initial)) != 0,
        "before-pass did not patch renderingData");

    gEvents.clear();
    gRuntimeEnabled = false;
    AfterHostedDrawActorShadowAddRenderPasses(passSelf, renderer, &renderingData, 0);
    Check(std::memcmp(&renderingData, &initial, sizeof(initial)) == 0,
        "runtime-disabled unbypassed after-pass did not restore renderingData");
    Check(!unityStereoRenderer.viewPatchActive && !unityStereoRenderer.anchorActive,
        "runtime-disabled unbypassed after-pass left state active");
    Check(gLastCapturedPassSelf == nullptr,
        "runtime-disabled unbypassed after-pass captured left shadow data");
    ExpectEvents({"end-view-patch:live", "end-anchor"});
}

void TestSdkCallbackSignatureMatch() {
    static_assert(GAKU_SHADOW_PASS_VERSION == 2u, "GakuShadowPass ABI v2 required");
    ResetHarness(true);
    const FakeRenderingData initial = MakeInitialRenderingData();
    FakeRenderingData renderingData = initial;
    void* passSelf = reinterpret_cast<void*>(std::uintptr_t{0x6234});
    void* renderer = reinterpret_cast<void*>(std::uintptr_t{0xA678});

    struct FakeShadowPassHost {
        GakuShadowPassCallbacksV2 registered{};
        bool isRegistered = false;
    } host{};

    GakuShadowPassServiceV2 service{};
    service.abiVersion = GAKU_SHADOW_PASS_VERSION;
    service.structSize = sizeof(service);
    service.context = &host;
    service.registerObserver = [](void* ctx, const GakuShadowPassCallbacksV2* cb) -> GakuStatus {
        auto* h = static_cast<FakeShadowPassHost*>(ctx);
        if (!h || !cb || cb->abiVersion != GAKU_SHADOW_PASS_VERSION ||
            cb->structSize != sizeof(GakuShadowPassCallbacksV2)) {
            return GAKU_E_VERSION;
        }
        h->registered = *cb;
        h->isRegistered = true;
        return GAKU_OK;
    };
    service.unregisterObserver = [](void* ctx) -> GakuStatus {
        auto* h = static_cast<FakeShadowPassHost*>(ctx);
        if (!h || !h->isRegistered) return GAKU_E_UNAVAILABLE;
        h->isRegistered = false;
        h->registered = {};
        return GAKU_OK;
    };

    GakuShadowPassCallbacksV2 callbacks{};
    callbacks.abiVersion = GAKU_SHADOW_PASS_VERSION;
    callbacks.structSize = sizeof(callbacks);
    callbacks.onBeforeAddRenderPasses = [](void*, void* p, void* r, void* rd, uint8_t* outBypass) {
        BeforeHostedDrawActorShadowAddRenderPasses(p, r, rd, outBypass);
    };
    callbacks.onAfterAddRenderPasses = [](void*, void* p, void* r, void* rd, uint8_t bypassed) {
        AfterHostedDrawActorShadowAddRenderPasses(p, r, rd, bypassed);
    };

    Check(service.registerObserver(service.context, &callbacks) == GAKU_OK && host.isRegistered,
        "GakuShadowPassServiceV2 registerObserver failed");

    std::uint8_t bypass = 0;
    host.registered.onBeforeAddRenderPasses(nullptr, passSelf, renderer, &renderingData, &bypass);
    Check(std::memcmp(&renderingData, &initial, sizeof(initial)) != 0,
        "SDK v2 before-pass did not patch renderingData");
    bypass = 1;
    host.registered.onAfterAddRenderPasses(nullptr, passSelf, renderer, &renderingData, bypass);
    Check(std::memcmp(&renderingData, &initial, sizeof(initial)) == 0,
        "SDK v2 callback round-trip with bypassed=1 failed to restore renderingData");
    Check(!unityStereoRenderer.viewPatchActive && !unityStereoRenderer.anchorActive,
        "SDK v2 callback round-trip with bypassed=1 left view patch or anchor active");
    Check(gLastCapturedPassSelf == nullptr,
        "SDK v2 callback round-trip with bypassed=1 captured left shadow data");

    ResetHarness(true);
    bypass = 0;
    host.registered.onBeforeAddRenderPasses(nullptr, passSelf, renderer, &renderingData, &bypass);
    host.registered.onAfterAddRenderPasses(nullptr, passSelf, renderer, &renderingData, 0);
    Check(std::memcmp(&renderingData, &initial, sizeof(initial)) == 0,
        "SDK v2 callback round-trip with bypassed=0 failed to restore renderingData");
    Check(gLastCapturedPassSelf == passSelf,
        "SDK v2 callback round-trip with bypassed=0 did not capture left shadow data");

    Check(service.unregisterObserver(service.context) == GAKU_OK && !host.isRegistered,
        "GakuShadowPassServiceV2 unregisterObserver failed");
}

} // namespace

int main() {
    try {
        TestAfterMotionMode2PreBypass();
        TestBeforeMotionMode2ThenBypassed();
        TestBypassedWhenRuntimeDisabledMidFrame();
        TestUnbypassedNormalPass();
        TestUnbypassedRuntimeDisabledMidFrame();
        TestSdkCallbackSignatureMatch();
        std::puts("PASS: hosted DrawActorShadowPass before/after bypass contract and live renderingData restoration");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "FAIL: %s\n", error.what());
        return 1;
    }
}
