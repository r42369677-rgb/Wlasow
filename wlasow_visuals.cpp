// wlasow squad visuals — GTA SA 1.0 US + SA-MP. Build: x86, .asi
// Needs: Dear ImGui (core + imgui_impl_dx9 + imgui_impl_win32) and MinHook
#include <windows.h>
#include <d3d9.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include "MinHook.h"
#include "imgui.h"
#include "imgui_impl_dx9.h"
#include "imgui_impl_win32.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

struct Vec3 { float x, y, z; };
struct Cfg {
    bool hat = true, halo = false, trail = false;
    bool watermark = true, info = true, cross = false;
    float hatColor[4]   = { 0.55f, 0.35f, 1.0f, 0.55f };
    float haloColor[4]  = { 1.0f, 0.85f, 0.2f, 1.0f };
    float trailColor[4] = { 0.3f, 0.8f, 1.0f, 0.9f };
    float crossColor[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
} cfg;

static bool g_menu = false, g_init = false;
static HWND g_hwnd;
static WNDPROC g_oldProc;
using PresentFn = HRESULT(__stdcall*)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
using ResetFn = HRESULT(__stdcall*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
static PresentFn oPresent;
static ResetFn oReset;

static void Patch(uintptr_t addr, const void* data, size_t n) {
    DWORD old;
    VirtualProtect((void*)addr, n, PAGE_EXECUTE_READWRITE, &old);
    memcpy((void*)addr, data, n);
    VirtualProtect((void*)addr, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void*)addr, n);
}

// Freeze the game camera while the menu is open
static void SetMenu(bool open) {
    static BYTE savedCall[5], savedSetPos;
    if (open == g_menu) return;
    g_menu = open;
    if (open) {
        memcpy(savedCall, (void*)0x541DD7, 5);
        savedSetPos = *(BYTE*)0x6194A0;
        BYTE nops[5] = { 0x90, 0x90, 0x90, 0x90, 0x90 }, ret = 0xC3;
        Patch(0x541DD7, nops, 5);
        Patch(0x6194A0, &ret, 1);
    } else {
        Patch(0x541DD7, savedCall, 5);
        Patch(0x6194A0, &savedSetPos, 1);
    }
}

static bool ToScreen(const Vec3& w, ImVec2& out) {
    const float* m = (const float*)0xB6FA2C; // view matrix 4x4
    float x = w.x * m[0] + w.y * m[4] + w.z * m[8]  + m[12];
    float y = w.x * m[1] + w.y * m[5] + w.z * m[9]  + m[13];
    float z = w.x * m[2] + w.y * m[6] + w.z * m[10] + m[14];
    if (z < 1.0f) return false;
    ImVec2 size = ImGui::GetIO().DisplaySize;
    out = ImVec2(x / z * size.x, y / z * size.y);
    return true;
}

static void DrawWorld() {
    void* ped = *(void**)0xB6F5F0; // local player
    if (!ped) return;
    Vec3 head{};
    using BoneFn = void(__thiscall*)(void*, Vec3*, unsigned, bool);
    ((BoneFn)0x5E4280)(ped, &head, 8, false);
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const float TAU = 6.2831853f;
    const int N = 32;

    auto ring = [&](float radius, float z, int i) {
        float a = TAU * i / N;
        return Vec3{ head.x + cosf(a) * radius, head.y + sinf(a) * radius, z };
    };

    ImVec2 a, b, top;
    if (cfg.hat && ToScreen({ head.x, head.y, head.z + 0.38f }, top)) {
        ImU32 fill = ImGui::ColorConvertFloat4ToU32(*(ImVec4*)cfg.hatColor);
        ImU32 edge = fill | IM_COL32_A_MASK;
        for (int i = 0; i < N; i++) {
            if (!ToScreen(ring(0.36f, head.z + 0.17f, i), a) ||
                !ToScreen(ring(0.36f, head.z + 0.17f, i + 1), b)) continue;
            dl->AddTriangleFilled(top, a, b, fill);
            dl->AddLine(a, b, edge, 2.0f);
        }
    }

    if (cfg.halo) {
        float z = head.z + 0.55f + sinf((float)ImGui::GetTime() * 2.0f) * 0.03f;
        ImU32 col = ImGui::ColorConvertFloat4ToU32(*(ImVec4*)cfg.haloColor);
        for (int i = 0; i < N; i++)
            if (ToScreen(ring(0.22f, z, i), a) && ToScreen(ring(0.22f, z, i + 1), b))
                dl->AddLine(a, b, col, 3.0f);
    }

    static std::deque<Vec3> path;
    if (!cfg.trail) { path.clear(); return; }
    Vec3 pos{ head.x, head.y, head.z - 0.7f };
    if (!path.empty()) {
        float dx = pos.x - path.back().x, dy = pos.y - path.back().y;
        if (dx * dx + dy * dy > 25.0f) path.clear(); // teleport
    }
    path.push_back(pos);
    if (path.size() > 90) path.pop_front();
    for (size_t i = 1; i < path.size(); i++) {
        ImVec4 c = *(ImVec4*)cfg.trailColor;
        c.w *= (float)i / path.size();
        if (ToScreen(path[i - 1], a) && ToScreen(path[i], b))
            dl->AddLine(a, b, ImGui::ColorConvertFloat4ToU32(c), 4.0f);
    }
}

static void DrawHud() {
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImVec2 size = ImGui::GetIO().DisplaySize;
    char text[160] = "";
    if (cfg.watermark) strcpy_s(text, "wlasow squad");
    if (cfg.info) {
        SYSTEMTIME t; GetLocalTime(&t);
        char more[96];
        sprintf_s(more, "%s%.0f FPS  |  %02d:%02d", text[0] ? "  |  " : "",
                  ImGui::GetIO().Framerate, t.wHour, t.wMinute);
        strcat_s(text, more);
    }
    if (text[0]) {
        ImVec2 ts = ImGui::CalcTextSize(text);
        dl->AddRectFilled(ImVec2(10, 10), ImVec2(30 + ts.x, 22 + ts.y), IM_COL32(20, 18, 32, 210), 8);
        dl->AddText(ImVec2(20, 16), IM_COL32_WHITE, text);
    }
    if (cfg.cross) {
        ImVec2 c(size.x * 0.5f, size.y * 0.5f);
        ImU32 col = ImGui::ColorConvertFloat4ToU32(*(ImVec4*)cfg.crossColor);
        dl->AddLine(ImVec2(c.x - 8, c.y), ImVec2(c.x + 8, c.y), col, 2);
        dl->AddLine(ImVec2(c.x, c.y - 8), ImVec2(c.x, c.y + 8), col, 2);
    }
}

static void Item(const char* name, bool* value, float* color = nullptr) {
    ImGui::PushID(name);
    ImGui::Selectable(name, value, ImGuiSelectableFlags_None, ImVec2(color ? 130.0f : 160.0f, 0));
    if (color) {
        ImGui::SameLine();
        ImGui::ColorEdit4("##c", color, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel);
    }
    ImGui::PopID();
}

static void Column(const char* title, int index) {
    ImGui::SetNextWindowPos(ImVec2(80.0f + index * 190.0f, 180.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(180, 0));
    ImGui::Begin(title, nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                                 ImGuiWindowFlags_NoSavedSettings);
}

static void DrawMenu() {
    Column("Accessories", 0);
    Item("China Hat", &cfg.hat, cfg.hatColor);
    Item("Halo", &cfg.halo, cfg.haloColor);
    ImGui::End();
    Column("Visuals", 1);
    Item("Trail", &cfg.trail, cfg.trailColor);
    Item("Crosshair", &cfg.cross, cfg.crossColor);
    ImGui::End();
    Column("Interface", 2);
    Item("Watermark", &cfg.watermark);
    Item("FPS and time", &cfg.info);
    ImGui::End();
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_KEYDOWN && wp == VK_INSERT && !(lp & (1 << 30))) SetMenu(!g_menu);
    if (g_menu) {
        ImGui_ImplWin32_WndProcHandler(h, msg, wp, lp);
        if ((msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) || msg == WM_CHAR) return 0;
    }
    return CallWindowProcA(g_oldProc, h, msg, wp, lp);
}

static HRESULT __stdcall hkReset(IDirect3DDevice9* dev, D3DPRESENT_PARAMETERS* pp) {
    if (g_init) ImGui_ImplDX9_InvalidateDeviceObjects();
    return oReset(dev, pp);
}

static HRESULT __stdcall hkPresent(IDirect3DDevice9* dev, const RECT* s, const RECT* d,
                                   HWND w, const RGNDATA* r) {
    if (!g_init) {
        D3DDEVICE_CREATION_PARAMETERS cp;
        dev->GetCreationParameters(&cp);
        g_hwnd = cp.hFocusWindow;
        ImGui::CreateContext();
        ImGui::GetIO().IniFilename = nullptr;
        ImGuiStyle& st = ImGui::GetStyle();
        st.WindowRounding = 12; st.FrameRounding = 6; st.WindowTitleAlign = ImVec2(0.5f, 0.5f);
        st.ItemSpacing = ImVec2(8, 10);
        st.Colors[ImGuiCol_WindowBg] = ImVec4(0.08f, 0.07f, 0.13f, 0.90f);
        st.Colors[ImGuiCol_TitleBg] = st.Colors[ImGuiCol_TitleBgActive] = st.Colors[ImGuiCol_WindowBg];
        st.Colors[ImGuiCol_Header] = ImVec4(0.45f, 0.30f, 0.85f, 0.70f);
        ImGui_ImplWin32_Init(g_hwnd);
        ImGui_ImplDX9_Init(dev);
        g_oldProc = (WNDPROC)SetWindowLongPtrA(g_hwnd, GWLP_WNDPROC, (LONG_PTR)WndProc);
        g_init = true;
    }
    ImGui_ImplDX9_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::GetIO().MouseDrawCursor = g_menu;
    ImGui::NewFrame();
    DrawWorld();
    DrawHud();
    if (g_menu) DrawMenu();
    ImGui::EndFrame();
    ImGui::Render();
    if (SUCCEEDED(dev->BeginScene())) {
        ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
        dev->EndScene();
    }
    return oPresent(dev, s, d, w, r);
}

static DWORD WINAPI Init(LPVOID) {
    IDirect3DDevice9** device = (IDirect3DDevice9**)0xC97C28; // game device
    while (!*device) Sleep(100);
    void** vtable = *(void***)*device;
    if (MH_Initialize() != MH_OK) return 0;
    MH_CreateHook(vtable[16], (void*)hkReset, (void**)&oReset);
    MH_CreateHook(vtable[17], (void*)hkPresent, (void**)&oPresent);
    MH_EnableHook(MH_ALL_HOOKS);
    return 0;
}

BOOL WINAPI DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        CloseHandle(CreateThread(nullptr, 0, Init, nullptr, 0, nullptr));
    }
    return TRUE;
}
