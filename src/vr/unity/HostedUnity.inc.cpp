// Included once at the end of the patched upstream Hook translation unit.
#ifdef GAKU_VRIFY_HOSTED
#include "host/GakuVrifyUnity.hpp"
#include "hooks/HookManager.hpp"
#include "GakuCamera.h"
#include "GakuCameraAuthority.h"
#include "GakuRenderCoordination.h"
#include <algorithm>
#include <mutex>
#include <vector>

namespace GakumasVR::Hosted {
namespace {
std::atomic<bool> unityReady{false};
std::atomic<bool> unityAttempted{false};
std::atomic<bool> unityAccepting{true};
GakuHostApi cameraHost{};
GakuLocalifyCameraRenderService sharedCamera{};
bool sharedCameraSelected = false;
bool sharedCameraValid = false;
bool sharedCameraTargetMismatch = false;
bool sharedCameraTargets[GAKULOCALIFY_CAMERA_RENDER_COUNT]{};
std::atomic<bool> sharedCameraConnected{false};
unsigned char sharedCameraUser{};

bool hostServicesQueried = false;
GakuRenderFrameService hostRenderFrame{};
bool hostRenderFrameValid = false;
std::atomic<bool> hostRenderFrameConnected{false};
unsigned char hostRenderFrameUser{};

GakuRenderCoordinationServiceV1 renderCoord{};
bool renderCoordValid = false;
uint32_t renderCoordCaps = 0;
std::atomic<bool> renderCoordConnected{false};
unsigned char renderCoordUser{};
std::mutex registeredRolesMutex{};
std::vector<void*> registeredRoleCameras{};

GakuCameraServiceV1 cameraService{};
bool cameraServiceValid = false;
GakuCameraAuthorityServiceV1 cameraAuthority{};
bool cameraAuthorityValid = false;

void QueryHostRenderServices() {
    if (hostServicesQueried || !cameraHost.queryService) return;
    hostServicesQueried = true;

    GakuRenderFrameService rf{};
    if (cameraHost.queryService(cameraHost.hostContext, GAKU_SERVICE_RENDER_FRAME,
            GAKU_SERVICE_VERSION, sizeof(rf), &rf) == GAKU_OK &&
        rf.abiVersion == GAKU_SERVICE_VERSION && rf.structSize >= sizeof(rf) &&
        rf.context && rf.registerObserver && rf.unregisterObserver) {
        hostRenderFrame = rf;
        hostRenderFrameValid = true;
    }

    GakuRenderCoordinationServiceV1 rc{};
    if (cameraHost.queryService(cameraHost.hostContext, GAKU_SERVICE_RENDER_COORDINATION,
            GAKU_RENDER_COORDINATION_VERSION, sizeof(rc), &rc) == GAKU_OK &&
        rc.abiVersion == GAKU_RENDER_COORDINATION_VERSION && rc.structSize >= sizeof(rc) &&
        rc.context && rc.getCapabilities && rc.registerCameraRole && rc.unregisterCameraRole &&
        rc.getCameraRole && rc.registerObserver && rc.unregisterObserver && rc.getEffectiveBaseView) {
        renderCoord = rc;
        renderCoordValid = true;
        renderCoordCaps = renderCoord.getCapabilities(renderCoord.context);
    }

    GakuCameraServiceV1 cam{};
    if (cameraHost.queryService(cameraHost.hostContext, GAKU_SERVICE_CAMERA,
            GAKU_CAMERA_VERSION, sizeof(cam), &cam) == GAKU_OK &&
        cam.abiVersion == GAKU_CAMERA_VERSION && cam.structSize >= sizeof(cam)) {
        cameraService = cam;
        cameraServiceValid = true;
    }

    GakuCameraAuthorityServiceV1 auth{};
    if (cameraHost.queryService(cameraHost.hostContext, GAKU_SERVICE_CAMERA_AUTHORITY,
            GAKU_CAMERA_AUTHORITY_VERSION, sizeof(auth), &auth) == GAKU_OK &&
        auth.abiVersion == GAKU_CAMERA_AUTHORITY_VERSION && auth.structSize >= sizeof(auth)) {
        cameraAuthority = auth;
        cameraAuthorityValid = true;
    }
}

void QuerySharedCamera() {
    if (!cameraHost.queryService) return;
    QueryHostRenderServices();
    if (renderCoordValid) {
        renderCoordCaps = renderCoord.getCapabilities(renderCoord.context);
        GakumasLocal::Log::InfoFmt("VRIFY_RENDER_COORD ready=1 caps=0x%x renderFrame=%d",
            renderCoordCaps, hostRenderFrameValid ? 1 : 0);
        return;
    }
    GakuLocalifyCameraRenderService candidate{};
    const auto status = cameraHost.queryService(cameraHost.hostContext,
        GAKULOCALIFY_SERVICE_CAMERA_RENDER, GAKULOCALIFY_CAMERA_RENDER_VERSION,
        sizeof(candidate), &candidate);
    if (status == GAKU_E_UNAVAILABLE) return;
    sharedCameraSelected = true;
    if (status != GAKU_OK || candidate.abiVersion != GAKULOCALIFY_CAMERA_RENDER_VERSION ||
        candidate.structSize < sizeof(candidate) || !candidate.context ||
        !candidate.getTarget || !candidate.subscribe || !candidate.unsubscribe) {
        GakumasLocal::Log::ErrorFmt("VRIFY_SHARED_CAMERA incompatible service status=%d", status);
        return;
    }
    sharedCamera = candidate;
    sharedCameraValid = true;
}

void ConnectHostCoordination() {
    if (hostRenderFrameValid && !hostRenderFrameConnected.load(std::memory_order_acquire)) {
        const GakuRenderFrameBinding binding{
            GAKU_SERVICE_VERSION,
            sizeof(GakuRenderFrameBinding),
            "gaku.vrify",
            [](void*, int isNormalOuterFrame) {
                if (!IsUnityAccepting() || !unityReady.load(std::memory_order_acquire)) return;
                GakumasLocal::HookMain::BeforeHostedRenderLoop(isNormalOuterFrame != 0);
            },
            [](void*, int isNormalOuterFrame) {
                if (!IsUnityAccepting() || !unityReady.load(std::memory_order_acquire)) return;
                GakumasLocal::HookMain::AfterHostedRenderLoop(isNormalOuterFrame != 0);
            },
            &hostRenderFrameUser
        };
        const auto st = hostRenderFrame.registerObserver(hostRenderFrame.context, &binding);
        hostRenderFrameConnected.store(st == GAKU_OK, std::memory_order_release);
        GakumasLocal::Log::InfoFmt("VRIFY_RENDER_FRAME register status=%d", st);
    }

    if (renderCoordValid && !renderCoordConnected.load(std::memory_order_acquire)) {
        renderCoordCaps = renderCoord.getCapabilities(renderCoord.context);
        const GakuRenderCoordinationCallbacksV1 callbacks{
            GAKU_RENDER_COORDINATION_VERSION,
            sizeof(GakuRenderCoordinationCallbacksV1),
            "gaku.vrify",
            &renderCoordUser,
            [](void*, void* camera, uint32_t) {
                if (!IsUnityAccepting() || !unityReady.load(std::memory_order_acquire)) return;
                GakumasLocal::HookMain::BeforeBeginCamera(camera);
            },
            [](void*, void* camera, uint32_t) {
                if (!IsUnityAccepting() || !unityReady.load(std::memory_order_acquire)) return;
                cameraBeginProvider.Dispatch(camera,
                    GakumasLocal::HookMain::unityStereoRenderer.IsEyeCamera(camera));
            },
            [](void*, void* camera, uint32_t) {
                if (!IsUnityAccepting() || !unityReady.load(std::memory_order_acquire)) return;
                (void)GakumasLocal::HookMain::AfterEndCamera(camera);
            },
            [](void*, void* brain, void* cameraState, const GakuCameraStateV1*) {
                if (!IsUnityAccepting() || !unityReady.load(std::memory_order_acquire)) return;
                GakumasLocal::HookMain::BeforeCameraState(brain, cameraState);
            },
            [](void*, void* brain, void*) {
                if (!IsUnityAccepting() || !unityReady.load(std::memory_order_acquire)) return;
                GakumasLocal::HookMain::AfterCameraState(brain);
            }
        };
        const auto st = renderCoord.registerObserver(renderCoord.context, &callbacks);
        renderCoordConnected.store(st == GAKU_OK, std::memory_order_release);
        GakumasLocal::Log::InfoFmt("VRIFY_RENDER_COORD observer status=%d caps=0x%x", st, renderCoordCaps);
    }
}

class HostedHookInstaller final : public GakumasLocal::HookInstaller {
public:
    HostedHookInstaller() { m_il2cppLibraryPath = "GameAssembly.dll"; }

    void* InstallHook(void* target, void* detour, void** original) override {
        const bool installed = GakumasVR::Hooks::CreateAndEnable(
            target, detour, original, "vrify.unity");
        return installed ? nullptr : reinterpret_cast<void*>(std::intptr_t{-1});
    }

    GakumasLocal::OpaqueFunctionPointer LookupSymbol(const char* name) override {
        const auto module = GetModuleHandleW(L"GameAssembly.dll");
        return module && name ? reinterpret_cast<GakumasLocal::OpaqueFunctionPointer>(
            GetProcAddress(module, name)) : nullptr;
    }
};
} // namespace

void ConfigureSharedCameraHost(const GakuHostApi* host) noexcept {
    if (host) cameraHost = *host;
}

void PrewarmRenderCoordinationHost() noexcept {
    QueryHostRenderServices();
}

bool UseHostRenderFrame() {
    return hostRenderFrameConnected.load(std::memory_order_acquire);
}

bool HostRenderFrameConnected() noexcept {
    return hostRenderFrameConnected.load(std::memory_order_acquire);
}

bool UseRenderCoordPushState() noexcept {
    return renderCoordConnected.load(std::memory_order_acquire) &&
        (renderCoordCaps & GAKU_RENDER_COORD_CAP_PUSH_STATE) != 0u;
}

bool UseRenderCoordCameraEvents() noexcept {
    return renderCoordConnected.load(std::memory_order_acquire) &&
        (renderCoordCaps & GAKU_RENDER_COORD_CAP_CAMERA_EVENTS) != 0u;
}

void RegisterCameraRole(void* camera, uint32_t role) noexcept {
    if (!camera || !renderCoordValid || !renderCoord.registerCameraRole) return;
    if (renderCoord.registerCameraRole(renderCoord.context, camera, role) == GAKU_OK) {
        std::lock_guard lock(registeredRolesMutex);
        if (std::find(registeredRoleCameras.begin(), registeredRoleCameras.end(), camera) ==
            registeredRoleCameras.end()) {
            registeredRoleCameras.push_back(camera);
        }
    }
}

void UnregisterCameraRole(void* camera) noexcept {
    if (!camera || !renderCoordValid || !renderCoord.unregisterCameraRole) return;
    (void)renderCoord.unregisterCameraRole(renderCoord.context, camera);
    std::lock_guard lock(registeredRolesMutex);
    registeredRoleCameras.erase(
        std::remove(registeredRoleCameras.begin(), registeredRoleCameras.end(), camera),
        registeredRoleCameras.end());
}

bool UseSharedCameraTarget(uint32_t kind, void* resolvedTarget) {
    if (!sharedCameraSelected) return false;
    if (kind >= GAKULOCALIFY_CAMERA_RENDER_COUNT) return true;
    // A published service need not own every target (e.g. Localify camera
    // hooks disabled). Only non-null exact targets waive our exclusive lease.
    if (!sharedCameraValid) return true;
    const auto installed = sharedCamera.getTarget(sharedCamera.context, kind);
    sharedCameraTargets[kind] = resolvedTarget && installed == resolvedTarget;
    GakumasLocal::Log::InfoFmt("VRIFY_SHARED_CAMERA target kind=%u ready=%d provider=%p expected=%p",
        kind, sharedCameraTargets[kind], installed, resolvedTarget);
    if (!installed) return false;
    if (!sharedCameraTargets[kind]) sharedCameraTargetMismatch = true;
    // Non-null mismatches remain fail-closed; never acquire a competing lease.
    return true;
}

bool ConnectSharedCameraRender() {
    if (!sharedCameraSelected) return true;
    if (!sharedCameraValid || sharedCameraTargetMismatch) return false;
    bool anyShared = false;
    for (const auto ready : sharedCameraTargets) anyShared |= ready;
    if (!anyShared) return true;
    const GakuLocalifyCameraRenderCallbacks callbacks{
        GAKULOCALIFY_CAMERA_RENDER_VERSION, sizeof(GakuLocalifyCameraRenderCallbacks), &sharedCameraUser,
        [](void*) -> uint32_t {
            return sharedCameraConnected.load(std::memory_order_acquire) &&
                unityReady.load(std::memory_order_acquire) && IsUnityAccepting() &&
                (gakumas::vr::VrRuntime::Instance().State() == gakumas::vr::VrRuntimeState::SessionRunning ||
                 gakumas::vr::VrRuntime::Instance().State() == gakumas::vr::VrRuntimeState::PoseReady);
        },
        [](void*, void** output) {
            if (!output) return;
            auto* camera = static_cast<UnityResolve::UnityType::Camera*>(*output);
            GakumasLocal::HookMain::ObserveMainCamera(camera);
            *output = camera;
        },
        [](void*, void* self, void* state) { GakumasLocal::HookMain::BeforeCameraState(self, state); },
        [](void*, void* self) { GakumasLocal::HookMain::AfterCameraState(self); },
        [](void*, void* camera) { (void)GakumasLocal::HookMain::AfterEndCamera(camera); }};
    const auto status = sharedCamera.subscribe(sharedCamera.context, &callbacks);
    sharedCameraConnected.store(status == GAKU_OK, std::memory_order_release);
    GakumasLocal::Log::InfoFmt("VRIFY_SHARED_CAMERA subscribe status=%d", status);
    return status == GAKU_OK;
}

bool SharedCameraTargetReady(uint32_t kind) noexcept {
    return kind < GAKULOCALIFY_CAMERA_RENDER_COUNT &&
        sharedCameraConnected.load(std::memory_order_acquire) && sharedCameraTargets[kind];
}

bool IsUnityAccepting() noexcept {
    return unityAccepting.load(std::memory_order_acquire);
}

void CloseUnityAdmission() noexcept {
    cameraBeginProvider.Close();
    unityAccepting.store(false, std::memory_order_release);
    unityReady.store(false, std::memory_order_release);
    if (renderCoordValid && renderCoord.unregisterCameraRole) {
        std::vector<void*> toRemove;
        {
            std::lock_guard lock(registeredRolesMutex);
            toRemove.swap(registeredRoleCameras);
        }
        for (void* cam : toRemove) {
            try { (void)renderCoord.unregisterCameraRole(renderCoord.context, cam); } catch (...) {}
        }
    }
    if (renderCoordConnected.exchange(false, std::memory_order_acq_rel) && renderCoord.unregisterObserver) {
        try { (void)renderCoord.unregisterObserver(renderCoord.context); } catch (...) {}
    }
    if (hostRenderFrameConnected.exchange(false, std::memory_order_acq_rel) && hostRenderFrame.unregisterObserver) {
        try { (void)hostRenderFrame.unregisterObserver(hostRenderFrame.context); } catch (...) {}
    }
    if (sharedCameraConnected.exchange(false, std::memory_order_acq_rel)) {
        try {
            const auto status = sharedCamera.unsubscribe(sharedCamera.context, &sharedCameraUser);
            if (status != GAKU_OK) GakumasLocal::Log::ErrorFmt(
                "VRIFY_SHARED_CAMERA unsubscribe status=%d", status);
        } catch (...) { OutputDebugStringA("VRify shared camera unsubscribe failed"); }
    }
}

bool InitializeUnity() {
    using namespace GakumasLocal;
    if (!Config::vrRuntimeStartupEnabled || Config::vrNativeOnly) return true;
    if (unityAttempted.exchange(true, std::memory_order_acq_rel)) {
        return unityReady.load(std::memory_order_acquire);
    }
    // Hosted builds never load the old Localify business layer. The supported
    // configuration remains VR-only even if an old JSON enabled that layer.
    Config::enabled = false;
    Config::vrLocalizeText = false;
    if (!Config::isConfigInit || !GetModuleHandleW(L"GameAssembly.dll")) {
        Log::Error("VRIFY_HOSTED_UNITY unavailable=config-or-assembly");
        return false;
    }
    QuerySharedCamera();
    ConnectHostCoordination();
    Plugin::GetInstance().InstallHook(std::make_unique<HostedHookInstaller>());
    const bool mainReady = HookMain::Camera_get_main_Orig ||
        SharedCameraTargetReady(GAKULOCALIFY_CAMERA_RENDER_MAIN);
    const bool pushReady = HookMain::CinemachineBrain_PushStateToUnityCamera_Orig ||
        SharedCameraTargetReady(GAKULOCALIFY_CAMERA_RENDER_PUSH) ||
        UseRenderCoordPushState();
    const bool endReady = HookMain::EndCameraRendering_Orig ||
        SharedCameraTargetReady(GAKULOCALIFY_CAMERA_RENDER_END) ||
        UseRenderCoordCameraEvents();
    const bool renderLoopReady = HookMain::DoRenderLoopInternal_Orig != nullptr ||
        HostRenderFrameConnected();
    const bool ready = mainReady && pushReady && endReady && renderLoopReady;
    unityReady.store(ready, std::memory_order_release);
    Log::InfoFmt("VRIFY_HOSTED_UNITY ready=%d cameraMain=%d cinemachine=%d endCamera=%d renderLoop=%d renderCoord=%d renderFrame=%d",
        ready, mainReady, pushReady, endReady, renderLoopReady,
        renderCoordConnected.load(std::memory_order_acquire) ? 1 : 0,
        hostRenderFrameConnected.load(std::memory_order_acquire) ? 1 : 0);
    return ready;
}

void ActorBefore(void* actor) noexcept {
    if (!actor || !IsUnityAccepting() || !unityReady.load(std::memory_order_acquire)) return;
    try {
        gakumas::vr::TraceLiveGazeStage(actor, nullptr, "actor-late-before");
        GakumasLocal::HookMain::SampleVrActor(actor);
    } catch (...) {
        GakumasLocal::Log::Error("VRIFY_HOSTED_ACTOR failed=before");
    }
}

void ActorAfter(void* actor) noexcept {
    if (!actor || !IsUnityAccepting() || !unityReady.load(std::memory_order_acquire)) return;
    try {
        gakumas::vr::TickNaturalLiveGaze(actor);
        gakumas::vr::TraceLiveGazeStage(actor, nullptr, "actor-late-after");
    } catch (...) {
        GakumasLocal::Log::Error("VRIFY_HOSTED_ACTOR failed=after");
    }
}
} // namespace GakumasVR::Hosted
#endif
