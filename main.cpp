// SPDX-FileCopyrightText: 2026 Miteru
// SPDX-License-Identifier: GPL-2.0-or-later

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <d3dcompiler.h>
#include <dcomp.h>

#include <algorithm>
#include <cstdio>

// ---------------------------------------------------------------- shaders

static const char *kShaderSource = R"(
Texture2D    tex : register(t0);
SamplerState smp : register(s0);

cbuffer Params : register(b0)
{
    float2 blocks;
    float2 pad;
};

struct VSOut { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };

VSOut VSMain(uint id : SV_VertexID)
{
    VSOut o;
    // Fullscreen triangle: 3 verts covering the whole viewport.
    o.uv  = float2((id << 1) & 2, id & 2);
    o.pos = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}

float4 PSMain(VSOut i) : SV_TARGET
{
    float2 snapped = (floor(i.uv * blocks) + 0.5) / blocks;
    return tex.Sample(smp, snapped);
}
)";

struct alignas(16) Params { float blocksX, blocksY, pad0, pad1; };

// ---------------------------------------------------------------- globals

static ID3D11Device            *g_device   = nullptr;
static ID3D11DeviceContext     *g_ctx      = nullptr;
static IDXGISwapChain1         *g_swap     = nullptr;
static IDXGIOutputDuplication  *g_dupl     = nullptr;
static ID3D11VertexShader      *g_vs       = nullptr;
static ID3D11PixelShader       *g_ps       = nullptr;
static ID3D11SamplerState      *g_sampler  = nullptr;
static ID3D11Buffer            *g_cbuf     = nullptr;
static ID3D11RenderTargetView  *g_rtv      = nullptr;

static IDCompositionDevice *g_dcompDevice = nullptr;
static IDCompositionTarget *g_dcompTarget = nullptr;
static IDCompositionVisual *g_dcompVisual = nullptr;

static HWND g_hwnd  = nullptr;
static int  g_level = 0;
static int  g_w = 0, g_h = 0;

static const float kBlockTable[] = {
    1.f, 2.f, 3.f, 4.f, 6.f, 9.f, 13.f, 19.f, 28.f, 42.f, 64.f};
static const int kMaxLevel = 10;

static float blockSize()
{
    return kBlockTable[std::clamp(g_level, 0, kMaxLevel)];
}

// ---------------------------------------------------------------- helpers

#define HRCHECK(hr, what)                                                  \
    do {                                                                   \
        if (FAILED(hr)) {                                                  \
            char buf[256];                                                 \
            snprintf(buf, sizeof buf, "%s failed: 0x%08lX", what,          \
                     (unsigned long)(hr));                                 \
            MessageBoxA(nullptr, buf, "Yesod", MB_OK | MB_ICONERROR);      \
            return false;                                                  \
        }                                                                  \
    } while (0)

static bool initDuplication()
{
    IDXGIDevice *dxgiDevice = nullptr;
    HRESULT hr = g_device->QueryInterface(__uuidof(IDXGIDevice), (void **)&dxgiDevice);
    HRCHECK(hr, "QueryInterface(IDXGIDevice)");

    IDXGIAdapter *adapter = nullptr;
    hr = dxgiDevice->GetAdapter(&adapter);
    dxgiDevice->Release();
    HRCHECK(hr, "GetAdapter");

    IDXGIOutput *output = nullptr;
    hr = adapter->EnumOutputs(0, &output);
    adapter->Release();
    HRCHECK(hr, "EnumOutputs");

    IDXGIOutput1 *output1 = nullptr;
    hr = output->QueryInterface(__uuidof(IDXGIOutput1), (void **)&output1);
    output->Release();
    HRCHECK(hr, "QueryInterface(IDXGIOutput1)");

    hr = output1->DuplicateOutput(g_device, &g_dupl);
    output1->Release();
    HRCHECK(hr, "DuplicateOutput");

    return true;
}

static bool initD3D()
{
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    D3D_FEATURE_LEVEL got;

    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                   flags, nullptr, 0, D3D11_SDK_VERSION,
                                   &g_device, &got, &g_ctx);
    HRCHECK(hr, "D3D11CreateDevice");

    IDXGIDevice *dxgiDevice = nullptr;
    hr = g_device->QueryInterface(__uuidof(IDXGIDevice), (void **)&dxgiDevice);
    HRCHECK(hr, "QueryInterface(IDXGIDevice)");

    IDXGIAdapter *adapter = nullptr;
    dxgiDevice->GetAdapter(&adapter);
    IDXGIFactory2 *factory = nullptr;
    hr = adapter->GetParent(__uuidof(IDXGIFactory2), (void **)&factory);
    adapter->Release();
    HRCHECK(hr, "GetParent(IDXGIFactory2)");

    DXGI_SWAP_CHAIN_DESC1 sd = {};
    sd.Width       = g_w;
    sd.Height      = g_h;
    sd.Format      = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.SwapEffect  = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    sd.AlphaMode   = DXGI_ALPHA_MODE_PREMULTIPLIED;

    hr = factory->CreateSwapChainForComposition(g_device, &sd, nullptr, &g_swap);
    factory->Release();
    HRCHECK(hr, "CreateSwapChainForComposition");

    // DirectComposition binds the swapchain to our layered window.
    hr = DCompositionCreateDevice(dxgiDevice, __uuidof(IDCompositionDevice),
                                  (void **)&g_dcompDevice);
    dxgiDevice->Release();
    HRCHECK(hr, "DCompositionCreateDevice");

    hr = g_dcompDevice->CreateTargetForHwnd(g_hwnd, TRUE, &g_dcompTarget);
    HRCHECK(hr, "CreateTargetForHwnd");
    hr = g_dcompDevice->CreateVisual(&g_dcompVisual);
    HRCHECK(hr, "CreateVisual");
    g_dcompVisual->SetContent(g_swap);
    g_dcompTarget->SetRoot(g_dcompVisual);
    g_dcompDevice->Commit();

    return true;
}

static bool initShaders()
{
    ID3DBlob *vsBlob = nullptr, *psBlob = nullptr, *err = nullptr;

    HRESULT hr = D3DCompile(kShaderSource, strlen(kShaderSource), nullptr,
                            nullptr, nullptr, "VSMain", "vs_4_0", 0, 0,
                            &vsBlob, &err);
    if (FAILED(hr)) {
        MessageBoxA(nullptr, err ? (char *)err->GetBufferPointer() : "vs compile failed",
                    "Yesod", MB_OK | MB_ICONERROR);
        return false;
    }

    hr = D3DCompile(kShaderSource, strlen(kShaderSource), nullptr, nullptr,
                    nullptr, "PSMain", "ps_4_0", 0, 0, &psBlob, &err);
    if (FAILED(hr)) {
        MessageBoxA(nullptr, err ? (char *)err->GetBufferPointer() : "ps compile failed",
                    "Yesod", MB_OK | MB_ICONERROR);
        return false;
    }

    hr = g_device->CreateVertexShader(vsBlob->GetBufferPointer(),
                                      vsBlob->GetBufferSize(), nullptr, &g_vs);
    HRCHECK(hr, "CreateVertexShader");
    hr = g_device->CreatePixelShader(psBlob->GetBufferPointer(),
                                     psBlob->GetBufferSize(), nullptr, &g_ps);
    HRCHECK(hr, "CreatePixelShader");

    vsBlob->Release();
    psBlob->Release();

    D3D11_SAMPLER_DESC smp = {};
    smp.Filter   = D3D11_FILTER_MIN_MAG_MIP_POINT;   // hard blocks, no blur
    smp.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    smp.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    smp.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    hr = g_device->CreateSamplerState(&smp, &g_sampler);
    HRCHECK(hr, "CreateSamplerState");

    D3D11_BUFFER_DESC cb = {};
    cb.ByteWidth      = sizeof(Params);
    cb.Usage          = D3D11_USAGE_DYNAMIC;
    cb.BindFlags      = D3D11_BIND_CONSTANT_BUFFER;
    cb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = g_device->CreateBuffer(&cb, nullptr, &g_cbuf);
    HRCHECK(hr, "CreateBuffer");

    ID3D11Texture2D *back = nullptr;
    hr = g_swap->GetBuffer(0, __uuidof(ID3D11Texture2D), (void **)&back);
    HRCHECK(hr, "GetBuffer");
    hr = g_device->CreateRenderTargetView(back, nullptr, &g_rtv);
    back->Release();
    HRCHECK(hr, "CreateRenderTargetView");

    return true;
}

// ---------------------------------------------------------------- frame

static void renderFrame()
{
    if (!g_dupl) {
        return;
    }

    DXGI_OUTDUPL_FRAME_INFO info = {};
    IDXGIResource *res = nullptr;
    HRESULT hr = g_dupl->AcquireNextFrame(16, &info, &res);

    if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
        return;                     // nothing changed; keep last frame
    }
    if (hr == DXGI_ERROR_ACCESS_LOST) {
        g_dupl->Release();
        g_dupl = nullptr;
        initDuplication();          // resolution change, UAC, etc.
        return;
    }
    if (FAILED(hr)) {
        return;
    }

    ID3D11Texture2D *desktop = nullptr;
    res->QueryInterface(__uuidof(ID3D11Texture2D), (void **)&desktop);
    res->Release();

    ID3D11ShaderResourceView *srv = nullptr;
    g_device->CreateShaderResourceView(desktop, nullptr, &srv);

    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(g_ctx->Map(g_cbuf, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        Params *p = (Params *)m.pData;
        const float bs = blockSize();
        p->blocksX = std::max(1.f, g_w / bs);
        p->blocksY = std::max(1.f, g_h / bs);
        g_ctx->Unmap(g_cbuf, 0);
    }

    D3D11_VIEWPORT vp = {0, 0, (float)g_w, (float)g_h, 0, 1};
    g_ctx->RSSetViewports(1, &vp);
    g_ctx->OMSetRenderTargets(1, &g_rtv, nullptr);

    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_ctx->VSSetShader(g_vs, nullptr, 0);
    g_ctx->PSSetShader(g_ps, nullptr, 0);
    g_ctx->PSSetShaderResources(0, 1, &srv);
    g_ctx->PSSetSamplers(0, 1, &g_sampler);
    g_ctx->PSSetConstantBuffers(0, 1, &g_cbuf);
    g_ctx->Draw(3, 0);

    g_swap->Present(1, 0);

    srv->Release();
    desktop->Release();
    g_dupl->ReleaseFrame();
}

// ---------------------------------------------------------------- window

enum { HOTKEY_UP = 1, HOTKEY_DOWN = 2, HOTKEY_RESET = 3, HOTKEY_QUIT = 4 };

static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_HOTKEY:
        if (wp == HOTKEY_UP) {
            g_level = std::min(g_level + 1, kMaxLevel);
        } else if (wp == HOTKEY_DOWN) {
            g_level = std::max(g_level - 1, 0);
        } else if (wp == HOTKEY_RESET) {
            g_level = 0;
        } else if (wp == HOTKEY_QUIT) {
	    PostQuitMessage(0);
	    return 0;
	}
        ShowWindow(hwnd, g_level > 0 ? SW_SHOWNA : SW_HIDE);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPSTR, int)
{
    SetProcessDPIAware();

    g_w = GetSystemMetrics(SM_CXSCREEN);
    g_h = GetSystemMetrics(SM_CYSCREEN);

    WNDCLASSA wc = {};
    wc.lpfnWndProc   = wndProc;
    wc.hInstance     = inst;
    wc.lpszClassName = "YesodOverlay";
    RegisterClassA(&wc);

    g_hwnd = CreateWindowExA(
        WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE |
            WS_EX_TOOLWINDOW,
        "YesodOverlay", "Yesod", WS_POPUP,
        0, 0, g_w, g_h, nullptr, nullptr, inst, nullptr);

    if (!g_hwnd) {
        MessageBoxA(nullptr, "CreateWindowEx failed", "Yesod", MB_OK);
        return 1;
    }

    // The critical call: exclude ourselves from all screen capture,
    // so we never capture our own output.
    if (!SetWindowDisplayAffinity(g_hwnd, WDA_EXCLUDEFROMCAPTURE)) {
        MessageBoxA(nullptr, "SetWindowDisplayAffinity failed", "Yesod", MB_OK);
    }

    if (!initD3D() || !initShaders() || !initDuplication()) {
        return 1;
    }

    RegisterHotKey(g_hwnd, HOTKEY_UP,    MOD_CONTROL | MOD_WIN, VK_OEM_PLUS);
    RegisterHotKey(g_hwnd, HOTKEY_DOWN,  MOD_CONTROL | MOD_WIN, VK_OEM_MINUS);
    RegisterHotKey(g_hwnd, HOTKEY_RESET, MOD_CONTROL | MOD_WIN, '0');
    RegisterHotKey(g_hwnd, HOTKEY_QUIT, MOD_CONTROL | MOD_WIN , VK_ESCAPE);
    // Start visible at level 3 so the first run obviously does something.
    g_level = 3;
    ShowWindow(g_hwnd, SW_SHOWNA);

    MSG msg;
    for (;;) {
        while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                return 0;
            }
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        if (g_level > 0) {
            renderFrame();
        } else {
            Sleep(50);
        }
    }
}
