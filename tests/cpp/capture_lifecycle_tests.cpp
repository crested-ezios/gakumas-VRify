// Synthetic Win32/D3D11 test. The registrar records function pointers only,
// and forwards every Present to a stub. No game, hook engine or HMD needed.
#include "vr/d3d11/D3D11Capture.cpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>
#include <thread>
#include <wrl/client.h>

namespace GakumasLocal::Config { bool vrDiagnosticsStartupEnabled = false; }
namespace gakumas::vr {
VrRuntime& VrRuntime::Instance() { std::terminate(); }
bool VrRuntime::WriteVrLog(std::string_view) noexcept { return false; }
void FrameLoopDriverOnPresent() noexcept {}
}

namespace {
using namespace std::chrono_literals;
using namespace gakumas::vr;
using Capture = d3d11::D3D11Capture;
using Microsoft::WRL::ComPtr;
using Present = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using Present1 = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
Present present;
Present1 present1;
unsigned forwards;

void Check(bool value, const char* name) {
    if (!value) {
        std::fprintf(stderr, "FAILED %s, winerr=%lu\n", name, GetLastError());
        std::exit(1);
    }
}
HRESULT STDMETHODCALLTYPE Forward(IDXGISwapChain*, UINT, UINT) { ++forwards; return S_OK; }
HRESULT STDMETHODCALLTYPE Forward1(IDXGISwapChain*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*) {
    ++forwards; return S_OK;
}

bool Record(void*, void* target, void* callback, void** original, const char* name) {
    *original = target;
    if (std::strcmp(name, "IDXGISwapChain::Present") == 0) {
        present = reinterpret_cast<Present>(callback);
        *original = reinterpret_cast<void*>(Forward);
    } else if (std::strcmp(name, "IDXGISwapChain1::Present1") == 0) {
        present1 = reinterpret_cast<Present1>(callback);
        *original = reinterpret_cast<void*>(Forward1);
    }
    return true;
}

void Test(HWND window) {
    DXGI_SWAP_CHAIN_DESC d{};
    d.BufferDesc.Width = 80;
    d.BufferDesc.Height = 100;
    d.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.BufferCount = 1;
    d.OutputWindow = window;
    d.Windowed = TRUE;
    ComPtr<IDXGISwapChain> swap;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    Check(SUCCEEDED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
        0, nullptr, 0, D3D11_SDK_VERSION, &d, &swap, &device, nullptr, &context)), "WARP");
    Capture capture;
    Check(capture.InstallHooks({nullptr, Record}) == Capture::HookInstallResult::Installed &&
        present && present1, "registrar");
    const auto frames = [&](int count) {
        for (int i = 0; i < count; ++i)
            Check((i % 2 ? present(swap.Get(), 0, 0) :
                present1(swap.Get(), 0, 0, nullptr)) == S_OK, "forward");
    };
    Capture::FrameSnapshot frame;
    ComPtr<ID3D11Multithread> protection;
    Check(SUCCEEDED(context.As(&protection)), "multi-thread interface");
    protection->SetMultithreadProtected(FALSE);
    frames(64);
    Check(!protection->GetMultithreadProtected(), "idle must leave the host context unchanged");
    Check(capture.CopyCount() == 0 && !capture.GetLatestFrame(frame), "no headset");
    Capture::Snapshot snapshot;
    std::uint64_t generation = 0;
    protection->SetMultithreadProtected(TRUE); // host already protects the device
    capture.BeginCapture();
    auto waiting = std::async(std::launch::async, [&] {
        return capture.WaitForSnapshot(generation, snapshot, 5s);
    });
    std::this_thread::sleep_for(25ms);
    capture.WakeWorker();
    Check(waiting.wait_for(1s) == std::future_status::ready && !waiting.get(), "cancel wait");
    capture.WakeWorker();
    const auto before = std::chrono::steady_clock::now();
    Check(!capture.WaitForSnapshot(generation, snapshot, 5s) &&
        std::chrono::steady_clock::now() - before < 1s, "cancel before wait");
    frames(7);
    Check(capture.CopyCount() == 0, "warmup preserved");
    frames(3);
    Check(capture.CopyCount() == 3 && capture.WaitForSnapshot(generation, snapshot, 0ms) &&
        snapshot.IsComplete() && snapshot.multithreadProtected, "capture on attach");
    capture.Detach();
    Check(snapshot.IsComplete(), "reader retains its own COM references");
    snapshot.Reset();
    frames(16);
    Check(capture.CopyCount() == 3 && !capture.GetLatestFrame(frame), "detached");
    protection->SetMultithreadProtected(FALSE); // older host
    capture.BeginCapture();
    frames(10);
    Check(capture.CopyCount() == 6 && capture.GetLatestFrame(frame), "reconnect");
    frame.Reset();
    capture.Detach();
    capture.Detach();
    Check(protection->GetMultithreadProtected() && forwards == 100 && !capture.GetLatestFrame(frame), "idempotent shutdown");
    swap->AddRef();
    Check(swap->Release() == 1, "no retained swapchain");
    std::puts("PASS: 0 idle copies, 3 + 3 active copies, 100 forwards, host and fallback protection, wake, detach, reconnect");
}

void TestDispatchDrain() {
    frame::FrameEndDispatch dispatch;
    frame::FrameIdentity ticket{};
    ticket.frameId = 7;
    Check(dispatch.Publish(1, ticket), "publish before close");
    dispatch.Close();
    Check(!dispatch.Publish(2, ticket) && !dispatch.Reset(), "ticket retained");
    Check(!dispatch.WaitForIdle(1ms), "busy callback cannot be retired");
    frame::FrameIdentity pending{};
    Check(dispatch.Take(1, pending) && pending.frameId == 7, "late callback accepted");
    dispatch.CompleteSubmission();
    Check(!dispatch.WaitForIdle(0ms), "submission alone cannot retire callback");
    dispatch.CompleteCallback();
    Check(dispatch.WaitForIdle(0ms) && dispatch.Reset(), "retire after completion");
}
} // namespace

int main() {
    TestDispatchDrain();
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = DefWindowProcW;
    wc.lpszClassName = L"UnityWndClass";
    Check(RegisterClassW(&wc) != 0, "test class");
    HWND window = CreateWindowW(wc.lpszClassName, L"", WS_OVERLAPPED,
        0, 0, 80, 100, nullptr, nullptr, wc.hInstance, nullptr);
    Check(window != nullptr, "hidden window");
    Test(window);
    DestroyWindow(window);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
}
