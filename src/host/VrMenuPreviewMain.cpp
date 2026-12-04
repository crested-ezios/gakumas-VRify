// Offline Visual Studio / Desktop Win32 + D3D11 UI editor preview tool for
// PaintVrAaMenu and PaintVrPanelOverlay. Never loads the game or OpenXR runtime.

#include "host/localify/ConfigIntegration.hpp"
#include "host/localify/DesktopText.hpp"
#include "vr/VrAaMenu.hpp"
#include "vr/VrHandGlowSticks.hpp"
#include "vr/VrLog.hpp"
#include "vr/config/VrifyConfig.hpp"
#include "vr/i18n/VrI18n.hpp"
#include "vr/openxr/OpenXrContext.hpp"

#include "GakumasLocalify/Log.h"

#include <nlohmann/json.hpp>

#include <Windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>

std::filesystem::path gakumasLocalPath;
std::filesystem::path ProgramConfigJson;
std::filesystem::path ConfigJson;
std::filesystem::path VrConfigJson;

namespace GakumasLocal::Log {
std::string StringFormat(const char* fmt, ...) {
    return fmt != nullptr ? std::string(fmt) : std::string();
}
void LogUnityLog(int, const char*, ...) {}
void LogFmt(int, const char*, ...) {}
void Info(const char*) {}
void InfoFmt(const char*, ...) {}
void Error(const char* msg) {
    if (msg != nullptr) {
        std::cerr << "[vr-menu-preview] " << msg << '\n';
    }
}
void ErrorFmt(const char*, ...) {}
void Debug(const char*) {}
void DebugFmt(const char*, ...) {}
void ShowToast(const char*) {}
void ShowToastFmt(const char*, ...) {}
} // namespace GakumasLocal::Log

namespace GakumasLocal::Config {
bool enabled = true;
bool isConfigInit = true;
bool dbgMode = false;
void LoadConfig(const std::string&) {}
} // namespace GakumasLocal::Config

namespace GkmsGUII18n {
int SystemMenuLanguage() {
    switch (GetUserDefaultUILanguage() & 0x03FFU) {
    case LANG_CHINESE: {
        const WORD sub = SUBLANGID(GetUserDefaultUILanguage());
        return (sub == SUBLANG_CHINESE_TRADITIONAL ||
                sub == SUBLANG_CHINESE_HONGKONG ||
                sub == SUBLANG_CHINESE_MACAU)
            ? GakumasLocal::Config::kVrMenuLanguageZhTW
            : GakumasLocal::Config::kVrMenuLanguageZhCN;
    }
    case LANG_JAPANESE:
        return GakumasLocal::Config::kVrMenuLanguageJa;
    default:
        return GakumasLocal::Config::kVrMenuLanguageEn;
    }
}
} // namespace GkmsGUII18n

namespace gakumas::vr {
void CycleHandGlowStickColor() noexcept {}
} // namespace gakumas::vr

namespace {

using Microsoft::WRL::ComPtr;

constexpr std::uint32_t kMenuWidth = 1280U;
constexpr std::uint32_t kMenuHeight = 880U;
constexpr std::uint32_t kOverlayWidth = 1120U;
constexpr std::uint32_t kOverlayHeight = 512U;
constexpr DXGI_FORMAT kPreviewFormat = DXGI_FORMAT_B8G8R8A8_UNORM;

enum class PreviewMode {
    Menu = 0,
    PanelOverlay = 1,
};

enum MenuCommandId : UINT {
    kCmdSaveConfig = 1001,
    kCmdReloadDefaults = 1002,
    kCmdExit = 1003,
    kCmdModeMenu = 1101,
    kCmdModeOverlay = 1102,
    kCmdTab0 = 1200,
    kCmdTab1 = 1201,
    kCmdTab2 = 1202,
    kCmdTab3 = 1203,
    kCmdLangSystem = 1300,
    kCmdLangZhCn = 1301,
    kCmdLangZhTw = 1302,
    kCmdLangJa = 1303,
    kCmdLangEn = 1304,
    kCmdOverlayPin = 1401,
    kCmdOverlayToast = 1402,
};

struct PreviewState {
    PreviewMode mode = PreviewMode::Menu;
    int menuTab = 0;
    bool overlayPinned = false;
    int overlayToast = 0;
    int overlayActiveItem = 0;
    bool mouseInside = false;
    LONG mouseClientX = 0;
    LONG mouseClientY = 0;
    bool leftDown = false;
    bool leftPressedEdge = false;
    float pendingWheel = 0.0F;
    UINT clientWidth = kMenuWidth;
    UINT clientHeight = kMenuHeight;
    bool resizeRequested = false;
    bool quitRequested = false;

    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGISwapChain> swapChain;
    ComPtr<ID3D11RenderTargetView> backBufferRtv;
    ComPtr<ID3D11Texture2D> canvasTexture;
    ComPtr<ID3D11ShaderResourceView> canvasSrv;
    std::uint32_t canvasWidth = 0;
    std::uint32_t canvasHeight = 0;

    ComPtr<ID3D11VertexShader> blitVs;
    ComPtr<ID3D11PixelShader> blitPs;
    ComPtr<ID3D11SamplerState> linearSampler;
};

struct CanvasRect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 1.0F;
    float height = 1.0F;
};

CanvasRect ComputeFittedCanvasRect(
    UINT clientW,
    UINT clientH,
    std::uint32_t texW,
    std::uint32_t texH) noexcept {
    const float cw = static_cast<float>(std::max<UINT>(clientW, 1U));
    const float ch = static_cast<float>(std::max<UINT>(clientH, 1U));
    const float tw = static_cast<float>(std::max<std::uint32_t>(texW, 1U));
    const float th = static_cast<float>(std::max<std::uint32_t>(texH, 1U));
    const float scale = (std::min)(cw / tw, ch / th);
    const float w = tw * scale;
    const float h = th * scale;
    return {(cw - w) * 0.5F, (ch - h) * 0.5F, w, h};
}

const char* LanguageTag(int lang) noexcept {
    switch (lang) {
    case GakumasLocal::Config::kVrMenuLanguageZhCN:
        return "zh-CN";
    case GakumasLocal::Config::kVrMenuLanguageZhTW:
        return "zh-TW";
    case GakumasLocal::Config::kVrMenuLanguageJa:
        return "ja";
    case GakumasLocal::Config::kVrMenuLanguageEn:
        return "en";
    default:
        return "system";
    }
}

bool EnsureCanvasTexture(
    ID3D11Device* device,
    std::uint32_t width,
    std::uint32_t height,
    ComPtr<ID3D11Texture2D>& texture,
    ComPtr<ID3D11ShaderResourceView>* srvOut) noexcept {
    if (texture != nullptr) {
        D3D11_TEXTURE2D_DESC existing{};
        texture->GetDesc(&existing);
        if (existing.Width == width && existing.Height == height) {
            return true;
        }
        if (srvOut != nullptr) {
            srvOut->Reset();
        }
        texture.Reset();
    }

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = kPreviewFormat;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET |
        (srvOut != nullptr ? D3D11_BIND_SHADER_RESOURCE : 0U);
    if (FAILED(device->CreateTexture2D(&desc, nullptr, &texture))) {
        return false;
    }
    if (srvOut != nullptr &&
        FAILED(device->CreateShaderResourceView(texture.Get(), nullptr, srvOut->GetAddressOf()))) {
        texture.Reset();
        return false;
    }
    return true;
}

bool CreateBlitShaders(PreviewState& state) noexcept {
    static constexpr const char* kVsSource = R"(
struct VsOut {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};
VsOut main(uint id : SV_VertexID) {
    VsOut o;
    float2 pos = float2((id == 1) ? 3.0 : -1.0, (id == 2) ? -3.0 : 1.0);
    float2 uv  = float2((id == 1) ? 2.0 :  0.0, (id == 2) ?  2.0 : 0.0);
    o.pos = float4(pos, 0.0, 1.0);
    o.uv = uv;
    return o;
}
)";
    static constexpr const char* kPsSource = R"(
Texture2D tex0 : register(t0);
SamplerState samp0 : register(s0);
float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
    return float4(tex0.Sample(samp0, uv).rgb, 1.0);
}
)";
    ComPtr<ID3DBlob> vsBlob;
    ComPtr<ID3DBlob> psBlob;
    if (FAILED(D3DCompile(
            kVsSource, std::strlen(kVsSource), nullptr, nullptr, nullptr,
            "main", "vs_4_0", 0, 0, &vsBlob, nullptr)) ||
        FAILED(D3DCompile(
            kPsSource, std::strlen(kPsSource), nullptr, nullptr, nullptr,
            "main", "ps_4_0", 0, 0, &psBlob, nullptr))) {
        return false;
    }
    if (FAILED(state.device->CreateVertexShader(
            vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &state.blitVs)) ||
        FAILED(state.device->CreatePixelShader(
            psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &state.blitPs))) {
        return false;
    }

    D3D11_SAMPLER_DESC samp{};
    samp.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    samp.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    samp.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    samp.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    return SUCCEEDED(state.device->CreateSamplerState(&samp, &state.linearSampler));
}

bool RecreateSwapChainBackBuffer(PreviewState& state) noexcept {
    state.backBufferRtv.Reset();
    if (FAILED(state.swapChain->ResizeBuffers(
            0, state.clientWidth, state.clientHeight, kPreviewFormat, 0))) {
        return false;
    }
    ComPtr<ID3D11Texture2D> backBuffer;
    if (FAILED(state.swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer)))) {
        return false;
    }
    return SUCCEEDED(state.device->CreateRenderTargetView(
        backBuffer.Get(), nullptr, &state.backBufferRtv));
}

HMENU BuildPreviewMenuBar() {
    HMENU bar = CreateMenu();

    HMENU fileMenu = CreatePopupMenu();
    AppendMenuW(fileMenu, MF_STRING, kCmdSaveConfig, L"&Save Preview Config\tCtrl+S");
    AppendMenuW(fileMenu, MF_STRING, kCmdReloadDefaults, L"&Reset Defaults\tCtrl+R");
    AppendMenuW(fileMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(fileMenu, MF_STRING, kCmdExit, L"E&xit\tAlt+F4");
    AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(fileMenu), L"&File");

    HMENU viewMenu = CreatePopupMenu();
    AppendMenuW(viewMenu, MF_STRING, kCmdModeMenu, L"VR Settings &Menu (1280x880)\tF1");
    AppendMenuW(viewMenu, MF_STRING, kCmdModeOverlay, L"Panel Adjust &Overlay (1120x512)\tF2");
    AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(viewMenu), L"&View");

    HMENU tabMenu = CreatePopupMenu();
    AppendMenuW(tabMenu, MF_STRING, kCmdTab0, L"Tab &1: General");
    AppendMenuW(tabMenu, MF_STRING, kCmdTab1, L"Tab &2: Picture / AA");
    AppendMenuW(tabMenu, MF_STRING, kCmdTab2, L"Tab &3: Camera");
    AppendMenuW(tabMenu, MF_STRING, kCmdTab3, L"Tab &4: Experimental");
    AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(tabMenu), L"&Tab");

    HMENU langMenu = CreatePopupMenu();
    AppendMenuW(langMenu, MF_STRING, kCmdLangSystem, L"&System Default");
    AppendMenuW(langMenu, MF_STRING, kCmdLangZhCn, L"简体中文 (&zh-CN)");
    AppendMenuW(langMenu, MF_STRING, kCmdLangZhTw, L"繁體中文 (zh-&TW)");
    AppendMenuW(langMenu, MF_STRING, kCmdLangJa, L"日本語 (&ja)");
    AppendMenuW(langMenu, MF_STRING, kCmdLangEn, L"&English (en)");
    AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(langMenu), L"&Language");

    HMENU overlayMenu = CreatePopupMenu();
    AppendMenuW(overlayMenu, MF_STRING, kCmdOverlayPin, L"Toggle &Pinned\tP");
    AppendMenuW(overlayMenu, MF_STRING, kCmdOverlayToast, L"Cycle &Toast Banner\tT");
    AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(overlayMenu), L"&Overlay");

    return bar;
}

void HandleMenuCommand(UINT id, PreviewState& state, gakumas::vr::VrLog& log) {
    namespace Config = GakumasLocal::Config;
    switch (id) {
    case kCmdSaveConfig:
        gakumas::vr::FlushVrAaMenuConfigSave(log);
        Config::SaveVrConfig(VrConfigJson);
        break;
    case kCmdReloadDefaults: {
        std::error_code ec;
        std::filesystem::remove(VrConfigJson, ec);
        Config::LoadVrConfig(VrConfigJson, std::filesystem::path{});
        Config::SaveVrConfig(VrConfigJson);
        break;
    }
    case kCmdExit:
        state.quitRequested = true;
        break;
    case kCmdModeMenu:
        state.mode = PreviewMode::Menu;
        break;
    case kCmdModeOverlay:
        state.mode = PreviewMode::PanelOverlay;
        break;
    case kCmdTab0:
    case kCmdTab1:
    case kCmdTab2:
    case kCmdTab3:
        state.mode = PreviewMode::Menu;
        state.menuTab = static_cast<int>(id - kCmdTab0);
        gakumas::vr::SetVrAaMenuTabForTest(state.menuTab);
        break;
    case kCmdLangSystem:
    case kCmdLangZhCn:
    case kCmdLangZhTw:
    case kCmdLangJa:
    case kCmdLangEn:
        Config::vrMenuLanguage = static_cast<int>(id - kCmdLangSystem);
        Config::SaveVrConfig(VrConfigJson);
        break;
    case kCmdOverlayPin:
        state.overlayPinned = !state.overlayPinned;
        break;
    case kCmdOverlayToast:
        state.overlayToast = (state.overlayToast + 1) % 4;
        break;
    default:
        break;
    }
}

LRESULT CALLBACK PreviewWindowProc(
    HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<PreviewState*>(
        GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (message) {
    case WM_NCCREATE: {
        auto* createStruct = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(
            hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(createStruct->lpCreateParams));
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
    case WM_SIZE:
        if (state != nullptr && wParam != SIZE_MINIMIZED) {
            state->clientWidth = (std::max)(1U, static_cast<UINT>(LOWORD(lParam)));
            state->clientHeight = (std::max)(1U, static_cast<UINT>(HIWORD(lParam)));
            state->resizeRequested = true;
        }
        return 0;
    case WM_MOUSEMOVE:
        if (state != nullptr) {
            state->mouseInside = true;
            state->mouseClientX = static_cast<LONG>(static_cast<short>(LOWORD(lParam)));
            state->mouseClientY = static_cast<LONG>(static_cast<short>(HIWORD(lParam)));
        }
        return 0;
    case WM_LBUTTONDOWN:
        if (state != nullptr) {
            SetCapture(hwnd);
            state->mouseInside = true;
            state->mouseClientX = static_cast<LONG>(static_cast<short>(LOWORD(lParam)));
            state->mouseClientY = static_cast<LONG>(static_cast<short>(HIWORD(lParam)));
            if (!state->leftDown) {
                state->leftPressedEdge = true;
            }
            state->leftDown = true;
        }
        return 0;
    case WM_LBUTTONUP:
        if (state != nullptr) {
            ReleaseCapture();
            state->leftDown = false;
        }
        return 0;
    case WM_MOUSEWHEEL:
        if (state != nullptr) {
            state->pendingWheel +=
                static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) /
                static_cast<float>(WHEEL_DELTA);
        }
        return 0;
    case WM_KEYDOWN:
        if (state != nullptr) {
            const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            if (ctrl && wParam == 'S') {
                PostMessageW(hwnd, WM_COMMAND, kCmdSaveConfig, 0);
            } else if (ctrl && wParam == 'R') {
                PostMessageW(hwnd, WM_COMMAND, kCmdReloadDefaults, 0);
            } else if (!shift && wParam == VK_F1) {
                PostMessageW(hwnd, WM_COMMAND, kCmdModeMenu, 0);
            } else if (!shift && wParam == VK_F2) {
                PostMessageW(hwnd, WM_COMMAND, kCmdModeOverlay, 0);
            } else if (shift && wParam >= VK_F1 && wParam <= VK_F5) {
                PostMessageW(hwnd, WM_COMMAND, kCmdLangSystem + (wParam - VK_F1), 0);
            } else if (wParam >= '1' && wParam <= '4') {
                PostMessageW(hwnd, WM_COMMAND, kCmdTab0 + (wParam - '1'), 0);
            } else if (wParam == 'P') {
                PostMessageW(hwnd, WM_COMMAND, kCmdOverlayPin, 0);
            } else if (wParam == 'T') {
                PostMessageW(hwnd, WM_COMMAND, kCmdOverlayToast, 0);
            } else if (wParam == VK_ESCAPE) {
                state->overlayActiveItem = 0;
            }
        }
        return 0;
    case WM_CLOSE:
        if (state != nullptr) {
            state->quitRequested = true;
        }
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
}

bool SaveBgraTextureAsBmp(
    ID3D11Device* device,
    ID3D11DeviceContext* context,
    ID3D11Texture2D* source,
    const std::filesystem::path& outputPath) noexcept {
    if (device == nullptr || context == nullptr || source == nullptr) {
        return false;
    }
    D3D11_TEXTURE2D_DESC desc{};
    source->GetDesc(&desc);
    if (desc.Width == 0U || desc.Height == 0U || desc.Format != kPreviewFormat) {
        return false;
    }
    D3D11_TEXTURE2D_DESC stagingDesc = desc;
    stagingDesc.MipLevels = 1;
    stagingDesc.ArraySize = 1;
    stagingDesc.SampleDesc.Count = 1;
    stagingDesc.SampleDesc.Quality = 0;
    stagingDesc.Usage = D3D11_USAGE_STAGING;
    stagingDesc.BindFlags = 0;
    stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    stagingDesc.MiscFlags = 0;

    ComPtr<ID3D11Texture2D> staging;
    if (FAILED(device->CreateTexture2D(&stagingDesc, nullptr, &staging))) {
        return false;
    }
    context->CopyResource(staging.Get(), source);

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped))) {
        return false;
    }

    const std::uint32_t rowBytes = desc.Width * 4U;
    const std::uint32_t imageBytes = rowBytes * desc.Height;
    BITMAPFILEHEADER bfh{};
    bfh.bfType = 0x4D42; // 'BM'
    bfh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    bfh.bfSize = bfh.bfOffBits + imageBytes;

    BITMAPINFOHEADER bih{};
    bih.biSize = sizeof(BITMAPINFOHEADER);
    bih.biWidth = static_cast<LONG>(desc.Width);
    bih.biHeight = -static_cast<LONG>(desc.Height); // top-down BGRA
    bih.biPlanes = 1;
    bih.biBitCount = 32;
    bih.biCompression = BI_RGB;
    bih.biSizeImage = imageBytes;

    std::error_code ec;
    std::filesystem::create_directories(outputPath.parent_path(), ec);
    std::ofstream out(outputPath, std::ios::binary | std::ios::trunc);
    if (!out) {
        context->Unmap(staging.Get(), 0);
        return false;
    }
    out.write(reinterpret_cast<const char*>(&bfh), sizeof(bfh));
    out.write(reinterpret_cast<const char*>(&bih), sizeof(bih));
    const auto* srcBytes = static_cast<const std::uint8_t*>(mapped.pData);
    for (std::uint32_t y = 0; y < desc.Height; ++y) {
        out.write(
            reinterpret_cast<const char*>(srcBytes + static_cast<std::size_t>(y) * mapped.RowPitch),
            rowBytes);
    }
    context->Unmap(staging.Get(), 0);
    return out.good();
}

int RunSmokeTest(
    gakumas::vr::VrLog& log,
    const std::filesystem::path& dumpDir) {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    constexpr D3D_FEATURE_LEVEL kLevels[] = {D3D_FEATURE_LEVEL_11_0};
    HRESULT hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, kLevels, 1,
        D3D11_SDK_VERSION, &device, nullptr, &context);
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, kLevels, 1,
            D3D11_SDK_VERSION, &device, nullptr, &context);
    }
    if (FAILED(hr) || !device || !context) {
        std::cerr << "Failed to create D3D11 device for UI smoke test.\n";
        return 1;
    }

    ComPtr<ID3D11Texture2D> menuTex;
    ComPtr<ID3D11Texture2D> overlayTex;
    if (!EnsureCanvasTexture(device.Get(), kMenuWidth, kMenuHeight, menuTex, nullptr) ||
        !EnsureCanvasTexture(device.Get(), kOverlayWidth, kOverlayHeight, overlayTex, nullptr)) {
        std::cerr << "Failed to create offscreen preview textures.\n";
        return 1;
    }

    for (int lang = 1; lang <= 4; ++lang) {
        GakumasLocal::Config::vrMenuLanguage = lang;
        for (int tab = 0; tab < 4; ++tab) {
            gakumas::vr::SetVrAaMenuTabForTest(tab);
            gakumas::vr::openxr::OpenXrContext::AaMenuInput input{};
            gakumas::vr::openxr::OpenXrContext::AaMenuOutput output{};
            if (!gakumas::vr::PaintVrAaMenu(
                    device.Get(), context.Get(), menuTex.Get(),
                    kMenuWidth, kMenuHeight, input, output, log)) {
                std::cerr << "PaintVrAaMenu failed for lang=" << lang << " tab=" << tab << '\n';
                return 1;
            }
            if (!dumpDir.empty() && lang == GakumasLocal::Config::kVrMenuLanguageZhCN) {
                SaveBgraTextureAsBmp(
                    device.Get(), context.Get(), menuTex.Get(),
                    dumpDir / ("menu-zh-cn-tab" + std::to_string(tab) + ".bmp"));
            }
        }
        for (int toast = 0; toast < 4; ++toast) {
            gakumas::vr::openxr::OpenXrContext::PanelOverlayInput overlayIn{};
            overlayIn.adjustMode = true;
            overlayIn.pinned = (toast % 2) == 1;
            overlayIn.toast = toast;
            gakumas::vr::openxr::OpenXrContext::PanelOverlayOutput overlayOut{};
            if (!gakumas::vr::PaintVrPanelOverlay(
                    device.Get(), context.Get(), overlayTex.Get(),
                    kOverlayWidth, kOverlayHeight, overlayIn, overlayOut, log)) {
                std::cerr << "PaintVrPanelOverlay failed for lang=" << lang << " toast=" << toast << '\n';
                return 1;
            }
            if (!dumpDir.empty() && lang == GakumasLocal::Config::kVrMenuLanguageZhCN &&
                toast == 0) {
                SaveBgraTextureAsBmp(
                    device.Get(), context.Get(), overlayTex.Get(),
                    dumpDir / "overlay-zh-cn.bmp");
            }
        }
    }

    const std::uint32_t missing = gakumas::vr::VrAaMenuMissingGlyphCount();
    gakumas::vr::ShutdownVrAaMenu();
    if (missing != 0U) {
        std::cerr << "Missing glyphs in menu font atlas: " << missing << '\n';
        return 1;
    }
    std::cout << "PASS: vr-menu-preview rendered all 4 menu tabs x 4 languages + panel overlay (missingGlyphs=0)\n";
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    bool smokeOnly = false;
    std::filesystem::path customConfigPath;
    std::filesystem::path dumpDir;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--smoke") {
            smokeOnly = true;
        } else if (arg == "--dump" && i + 1 < argc) {
            dumpDir = std::filesystem::path(argv[++i]);
        } else if (arg == "--config" && i + 1 < argc) {
            customConfigPath = std::filesystem::path(argv[++i]);
        } else if (arg == "--help" || arg == "-h") {
            std::cout
                << "Usage: vr-menu-preview.exe [--smoke] [--dump <dir>] [--config <VrConfig.json>]\n"
                << "Shortcuts:\n"
                << "  F1 / F2       Switch between VR Settings Menu and Panel Overlay\n"
                << "  1..4          Switch Settings Tab\n"
                << "  Shift+F1..F5  Switch Language (System/zh-CN/zh-TW/ja/en)\n"
                << "  Arrow Keys    Nudge active slider (Left/Right) or Scroll (Up/Down)\n"
                << "  P / T         Toggle Pinned / Cycle Toast (Overlay preview)\n"
                << "  Ctrl+S / R    Save / Reset Preview Config\n";
            return 0;
        }
    }

    if (!customConfigPath.empty()) {
        VrConfigJson = customConfigPath;
    } else {
        std::error_code ec;
        VrConfigJson = std::filesystem::temp_directory_path(ec) /
            "gakuvrify-ui-preview.json";
    }
    gakumasLocalPath = VrConfigJson.parent_path();
    ConfigJson = gakumasLocalPath / "config.json";
    ProgramConfigJson = gakumasLocalPath / "program.json";
    GakumasLocal::Config::LoadVrConfig(VrConfigJson, std::filesystem::path{});

    gakumas::vr::VrLog log;
    static_cast<void>(log.Open(VrConfigJson.parent_path(), false));

    if (smokeOnly) {
        return RunSmokeTest(log, dumpDir);
    }

    SetProcessDPIAware();
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_CLASSDC;
    wc.lpfnWndProc = PreviewWindowProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.lpszClassName = L"GakuVRifyUiPreviewWindow";
    RegisterClassExW(&wc);

    RECT desiredRect{0, 0, static_cast<LONG>(kMenuWidth), static_cast<LONG>(kMenuHeight)};
    constexpr DWORD kWindowStyle = WS_OVERLAPPEDWINDOW;
    AdjustWindowRect(&desiredRect, kWindowStyle, TRUE);

    PreviewState state{};
    HMENU menuBar = BuildPreviewMenuBar();
    HWND hwnd = CreateWindowExW(
        0,
        wc.lpszClassName,
        L"GakuVRify UI Preview",
        kWindowStyle,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        desiredRect.right - desiredRect.left,
        desiredRect.bottom - desiredRect.top,
        nullptr,
        menuBar,
        wc.hInstance,
        &state);
    if (hwnd == nullptr) {
        std::cerr << "Failed to create preview window.\n";
        return 1;
    }

    DXGI_SWAP_CHAIN_DESC scDesc{};
    scDesc.BufferCount = 2;
    scDesc.BufferDesc.Width = kMenuWidth;
    scDesc.BufferDesc.Height = kMenuHeight;
    scDesc.BufferDesc.Format = kPreviewFormat;
    scDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scDesc.OutputWindow = hwnd;
    scDesc.SampleDesc.Count = 1;
    scDesc.Windowed = TRUE;
    scDesc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    D3D_FEATURE_LEVEL featureLevel{};
    constexpr D3D_FEATURE_LEVEL kLevels[] = {D3D_FEATURE_LEVEL_11_0};
    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, kLevels, 1,
        D3D11_SDK_VERSION, &scDesc, &state.swapChain, &state.device,
        &featureLevel, &state.context);
    if (FAILED(hr)) {
        hr = D3D11CreateDeviceAndSwapChain(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, kLevels, 1,
            D3D11_SDK_VERSION, &scDesc, &state.swapChain, &state.device,
            &featureLevel, &state.context);
    }
    if (FAILED(hr) || !RecreateSwapChainBackBuffer(state) || !CreateBlitShaders(state)) {
        std::cerr << "Failed to initialize D3D11 swapchain.\n";
        DestroyWindow(hwnd);
        return 1;
    }

    ShowWindow(hwnd, SW_SHOWDEFAULT);
    UpdateWindow(hwnd);

    auto lastTitleUpdate = std::chrono::steady_clock::now();
    while (!state.quitRequested) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                state.quitRequested = true;
                break;
            }
            if (msg.message == WM_COMMAND) {
                HandleMenuCommand(LOWORD(msg.wParam), state, log);
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (state.quitRequested) {
            break;
        }
        if (state.resizeRequested) {
            state.resizeRequested = false;
            RecreateSwapChainBackBuffer(state);
        }

        const std::uint32_t targetW =
            state.mode == PreviewMode::Menu ? kMenuWidth : kOverlayWidth;
        const std::uint32_t targetH =
            state.mode == PreviewMode::Menu ? kMenuHeight : kOverlayHeight;
        if (state.canvasWidth != targetW || state.canvasHeight != targetH ||
            state.canvasTexture == nullptr) {
            if (EnsureCanvasTexture(
                    state.device.Get(), targetW, targetH,
                    state.canvasTexture, &state.canvasSrv)) {
                state.canvasWidth = targetW;
                state.canvasHeight = targetH;
            }
        }

        const CanvasRect fitted = ComputeFittedCanvasRect(
            state.clientWidth, state.clientHeight, targetW, targetH);
        const float u = fitted.width > 1.0F
            ? (static_cast<float>(state.mouseClientX) - fitted.x) / fitted.width
            : -1.0F;
        const float v = fitted.height > 1.0F
            ? (static_cast<float>(state.mouseClientY) - fitted.y) / fitted.height
            : -1.0F;
        const bool hovering = state.mouseInside && u >= 0.0F && u <= 1.0F && v >= 0.0F && v <= 1.0F;

        float stickX = 0.0F;
        float stickY = 0.0F;
        if ((GetAsyncKeyState(VK_RIGHT) & 0x8000) != 0) stickX += 0.65F;
        if ((GetAsyncKeyState(VK_LEFT) & 0x8000) != 0) stickX -= 0.65F;
        if ((GetAsyncKeyState(VK_UP) & 0x8000) != 0) stickY += 1.0F;
        if ((GetAsyncKeyState(VK_DOWN) & 0x8000) != 0) stickY -= 1.0F;
        if (std::abs(state.pendingWheel) > 0.001F) {
            stickY = std::clamp(state.pendingWheel * 2.5F, -1.0F, 1.0F);
            state.pendingWheel *= 0.6F;
            if (std::abs(state.pendingWheel) < 0.05F) {
                state.pendingWheel = 0.0F;
            }
        }

        if (state.mode == PreviewMode::Menu) {
            gakumas::vr::openxr::OpenXrContext::AaMenuInput input{};
            input.hovering = hovering;
            input.triggerHeld = state.leftDown;
            input.triggerPressed = state.leftPressedEdge;
            input.u = std::clamp(u, 0.0F, 1.0F);
            input.v = std::clamp(v, 0.0F, 1.0F);
            input.thumbstickActive = stickX != 0.0F || stickY != 0.0F;
            input.thumbstickX = stickX;
            input.thumbstickY = stickY;
            input.cursors[1] = {
                input.hovering,
                input.u,
                input.v,
                {0.008F, 0.011F},
            };
            gakumas::vr::openxr::OpenXrContext::AaMenuOutput output{};
            gakumas::vr::PaintVrAaMenu(
                state.device.Get(), state.context.Get(),
                state.canvasTexture.Get(), targetW, targetH, input, output, log);
            if (output.requestClose) {
                state.mode = PreviewMode::PanelOverlay;
            }
            if (output.requestRenderScale) {
                GakumasLocal::Config::vrStereoRenderScale = output.renderScale;
            }
            if (output.requestQuit) {
                state.quitRequested = true;
            }
        } else {
            gakumas::vr::openxr::OpenXrContext::PanelOverlayInput input{};
            input.adjustMode = true;
            input.pinned = state.overlayPinned;
            input.activeItem = state.overlayActiveItem;
            input.toast = state.overlayToast;
            input.hovering = hovering;
            input.triggerHeld = state.leftDown;
            input.triggerPressed = state.leftPressedEdge;
            input.u = std::clamp(u, 0.0F, 1.0F);
            input.v = std::clamp(v, 0.0F, 1.0F);
            input.cursorRadius = {0.008F, 0.011F};
            gakumas::vr::openxr::OpenXrContext::PanelOverlayOutput output{};
            gakumas::vr::PaintVrPanelOverlay(
                state.device.Get(), state.context.Get(),
                state.canvasTexture.Get(), targetW, targetH, input, output, log);
            if (output.pinClicked) {
                state.overlayPinned = !state.overlayPinned;
            }
            if (output.clickedItem >= 1 && output.clickedItem <= 3) {
                state.overlayActiveItem =
                    state.overlayActiveItem == output.clickedItem ? 0 : output.clickedItem;
            }
        }
        state.leftPressedEdge = false;

        const float clearColor[4] = {0.04F, 0.05F, 0.07F, 1.0F};
        ID3D11RenderTargetView* rtv = state.backBufferRtv.Get();
        state.context->OMSetRenderTargets(1, &rtv, nullptr);
        state.context->ClearRenderTargetView(rtv, clearColor);

        D3D11_VIEWPORT vp{};
        vp.TopLeftX = fitted.x;
        vp.TopLeftY = fitted.y;
        vp.Width = fitted.width;
        vp.Height = fitted.height;
        vp.MinDepth = 0.0F;
        vp.MaxDepth = 1.0F;
        state.context->RSSetViewports(1, &vp);
        state.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        state.context->IASetInputLayout(nullptr);
        state.context->VSSetShader(state.blitVs.Get(), nullptr, 0);
        state.context->PSSetShader(state.blitPs.Get(), nullptr, 0);
        ID3D11ShaderResourceView* srv = state.canvasSrv.Get();
        ID3D11SamplerState* sampler = state.linearSampler.Get();
        state.context->PSSetShaderResources(0, 1, &srv);
        state.context->PSSetSamplers(0, 1, &sampler);
        state.context->Draw(3, 0);
        ID3D11ShaderResourceView* nullSrv = nullptr;
        state.context->PSSetShaderResources(0, 1, &nullSrv);
        state.swapChain->Present(1, 0);

        const auto now = std::chrono::steady_clock::now();
        if (now - lastTitleUpdate > std::chrono::milliseconds(250)) {
            lastTitleUpdate = now;
            std::wostringstream title;
            title << L"GakuVRify UI Preview - "
                  << (state.mode == PreviewMode::Menu
                          ? L"Settings Menu (1280x880)"
                          : L"Panel Overlay (1120x512)")
                  << L" | Lang: "
                  << LanguageTag(GakumasVrI18n::ResolvedMenuLanguage())
                  << L" | MissingGlyphs: "
                  << gakumas::vr::VrAaMenuMissingGlyphCount();
            SetWindowTextW(hwnd, title.str().c_str());
        }
    }

    gakumas::vr::FlushVrAaMenuConfigSave(log);
    gakumas::vr::ShutdownVrAaMenu();
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    return 0;
}
