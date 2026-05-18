#pragma once
#include <d3d11.h>
#include <dxgi1_3.h>
#include <dwmapi.h>
#include <dcomp.h>
#include <imgui.h>
#include <imgui_impl_win32.h>
#include <imgui_impl_dx11.h>
#include <cstdio>
#include <conio.h>
#include <string>
#include <vector>
#include <algorithm>
#include "settings.h"

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "dcomp.lib")

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

struct FontEntry {
    std::string display_name;
    std::string path;
};

class Overlay {
public:
    HWND overlay_hwnd = nullptr;
    int  width = 0, height = 0;

    ImFont* default_font     = nullptr;
    ImFont* esp_font         = nullptr;
    ImFont* esp_font_name    = nullptr;
    ImFont* esp_font_hp      = nullptr;
    ImFont* esp_font_weapon  = nullptr;
    ImFont* esp_font_nade    = nullptr;
    ImFont* spec_font        = nullptr;
    ImFont* menu_font        = nullptr;
    ImFont* menu_title_font  = nullptr;

    std::vector<FontEntry> available_fonts;
    std::vector<FontEntry> menu_fonts;
    bool font_rebuild_needed = false;

    ID3D11Device* get_device() const { return device; }

    // -------------------------------------------------------------------------
    bool init() {
        // Enumerate all monitors and let the user pick one.
        std::vector<RECT> monitors;
        EnumDisplayMonitors(nullptr, nullptr,
            [](HMONITOR hmon, HDC, LPRECT, LPARAM lp) -> BOOL {
                MONITORINFOEX mi{}; mi.cbSize = sizeof(mi);
                GetMonitorInfoW(hmon, &mi);
                reinterpret_cast<std::vector<RECT>*>(lp)->push_back(mi.rcMonitor);
                return TRUE;
            }, reinterpret_cast<LPARAM>(&monitors));

        if (monitors.empty()) {
            printf("[-] Overlay: no monitors found\n");
            return false;
        }

        int choice = 0;
        if (monitors.size() == 1) {
            printf("[*] One monitor detected — using it for ESP.\n");
        } else {
            printf("\n[*] Select monitor for ESP overlay:\n");
            for (int i = 0; i < (int)monitors.size(); i++) {
                const auto& r = monitors[i];
                printf("    [%d] %dx%d  at (%d, %d)\n",
                    i + 1,
                    r.right  - r.left,
                    r.bottom - r.top,
                    r.left, r.top);
            }
            printf("    Press 1-%d: ", (int)monitors.size());
            fflush(stdout);
            while (true) {
                int ch = _getch();
                int idx = ch - '1';
                if (idx >= 0 && idx < (int)monitors.size()) {
                    choice = idx;
                    printf("%d\n", choice + 1);
                    break;
                }
            }
        }

        m_monitor_rect = monitors[choice];
        width  = m_monitor_rect.right  - m_monitor_rect.left;
        height = m_monitor_rect.bottom - m_monitor_rect.top;
        printf("[+] Overlay: using monitor %d  (%dx%d at %d,%d)\n",
               choice + 1, width, height, m_monitor_rect.left, m_monitor_rect.top);

        // Create transparent topmost window covering the chosen monitor.
        wchar_t class_name[16];
        srand(static_cast<unsigned>(GetTickCount64()));
        for (int i = 0; i < 12; i++)
            class_name[i] = L'a' + (rand() % 26);
        class_name[12] = 0;

        WNDCLASSEXW wc{};
        wc.cbSize        = sizeof(wc);
        wc.style         = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc   = wnd_proc;
        wc.hInstance     = GetModuleHandle(nullptr);
        wc.lpszClassName = class_name;
        RegisterClassExW(&wc);

        overlay_hwnd = CreateWindowExW(
            WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_LAYERED | WS_EX_APPWINDOW,
            wc.lpszClassName, L"CS2 ESP", WS_POPUP,
            m_monitor_rect.left, m_monitor_rect.top, width, height,
            nullptr, nullptr, wc.hInstance, nullptr);

        if (!overlay_hwnd) {
            printf("[-] Overlay: CreateWindowExW failed (err=%lu)\n", GetLastError());
            return false;
        }

        SetLayeredWindowAttributes(overlay_hwnd, 0, 255, LWA_ALPHA);
        MARGINS margins = {-1};
        DwmExtendFrameIntoClientArea(overlay_hwnd, &margins);
        SetWindowPos(overlay_hwnd, HWND_TOPMOST,
                     m_monitor_rect.left, m_monitor_rect.top, width, height,
                     SWP_SHOWWINDOW);

        HRESULT hr = init_dx11();
        if (FAILED(hr)) {
            printf("[-] Overlay: D3D11 init failed (0x%08lX)\n", hr);
            return false;
        }
        printf("[+] Overlay: D3D11 ready\n");

        scan_fonts();
        init_imgui();

        return true;
    }

    // Menu key is always usable — no game-window check needed.
    bool is_game_window() const { return true; }

    // -------------------------------------------------------------------------
    void set_interactive(bool interactive) {
        LONG_PTR ex = GetWindowLongPtrW(overlay_hwnd, GWL_EXSTYLE);

        if (interactive) {
            if (ex & WS_EX_TRANSPARENT)
                SetWindowLongPtrW(overlay_hwnd, GWL_EXSTYLE, ex & ~WS_EX_TRANSPARENT);

            SetWindowPos(overlay_hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
            force_foreground(overlay_hwnd);
        } else {
            if (!(ex & WS_EX_TRANSPARENT))
                SetWindowLongPtrW(overlay_hwnd, GWL_EXSTYLE, ex | WS_EX_TRANSPARENT);

            SetWindowPos(overlay_hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        }
    }

    // -------------------------------------------------------------------------
    void rebuild_fonts() {
        auto& io = ImGui::GetIO();
        ImGui_ImplDX11_InvalidateDeviceObjects();
        io.Fonts->Clear();

        const char* mf_path = get_menu_font_path();
        float       mf_size = g_settings.menu_font_size;

        auto make_cfg = [](int oversample_h = 2, int oversample_v = 1) {
            ImFontConfig cfg;
            cfg.OversampleH = oversample_h;
            cfg.OversampleV = oversample_v;
            cfg.PixelSnapH  = true;
            return cfg;
        };

        if (mf_path) {
            auto cfg = make_cfg();
            default_font = io.Fonts->AddFontFromFileTTF(
                mf_path, mf_size, &cfg, io.Fonts->GetGlyphRangesDefault());
            cfg = make_cfg();
            menu_font = io.Fonts->AddFontFromFileTTF(
                mf_path, mf_size, &cfg, io.Fonts->GetGlyphRangesDefault());
            cfg = make_cfg();
            menu_title_font = io.Fonts->AddFontFromFileTTF(
                mf_path, mf_size, &cfg, io.Fonts->GetGlyphRangesDefault());
        }
        if (!default_font)    default_font    = io.Fonts->AddFontDefault();
        if (!menu_font)       menu_font       = default_font;
        if (!menu_title_font) menu_title_font = default_font;

        if (mf_path) {
            auto cfg = make_cfg();
            spec_font = io.Fonts->AddFontFromFileTTF(
                mf_path, 13.0f, &cfg, get_glyph_ranges());
        }
        if (!spec_font) spec_font = io.Fonts->AddFontDefault();

        const char* esp_path = get_esp_font_path();
        const char* esp_fb   = find_system_font("tahoma.ttf");

        auto build_esp_font = [&](float size) -> ImFont* {
            size = std::roundf(std::max(size, 8.0f));
            auto c = make_cfg();
            ImFont* f = nullptr;
            if (esp_path)
                f = io.Fonts->AddFontFromFileTTF(esp_path, size, &c, get_glyph_ranges());
            if (!f && esp_fb)
                f = io.Fonts->AddFontFromFileTTF(esp_fb, size, &c, get_glyph_ranges());
            return f;
        };

        esp_font_name   = build_esp_font(g_settings.name_font_size);
        esp_font_hp     = build_esp_font(g_settings.hp_font_size);
        esp_font_weapon = build_esp_font(g_settings.weapon_font_size);
        esp_font_nade   = build_esp_font(g_settings.grenade_text_font_size);

        esp_font = esp_font_name;
        if (!esp_font)        esp_font        = io.Fonts->AddFontDefault();
        if (!esp_font_hp)     esp_font_hp     = esp_font;
        if (!esp_font_weapon) esp_font_weapon = esp_font;
        if (!esp_font_nade)   esp_font_nade   = esp_font;

        g_settings.esp_font_atlas_size = std::max(g_settings.name_font_size, 8.0f);

        io.Fonts->Build();
        ImGui_ImplDX11_CreateDeviceObjects();
        font_rebuild_needed = false;
    }

    // -------------------------------------------------------------------------
    bool begin_frame() {
        MSG msg;
        while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) return false;
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        if (font_rebuild_needed) rebuild_fonts();

        static int check_tick = 0;
        if (++check_tick >= 10) {
            check_tick = 0;
            update_window_tracking();
        }

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        return true;
    }

    // -------------------------------------------------------------------------
    void end_frame(int sync_interval) {
        ImGui::Render();
        const float clear[4] = {0, 0, 0, 0};
        context->OMSetRenderTargets(1, &rtv, nullptr);
        context->ClearRenderTargetView(rtv, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        swap_chain->Present(sync_interval, 0);
    }

    void shutdown() {
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();

        if (rtv)        { rtv->Release();        rtv = nullptr; }
        if (swap_chain) { swap_chain->Release();  swap_chain = nullptr; }
        if (context)    { context->Release();     context = nullptr; }
        if (device)     { device->Release();      device = nullptr; }

        DestroyWindow(overlay_hwnd);
    }

    // -------------------------------------------------------------------------
    void apply_menu_style() {
        auto& s = ImGui::GetStyle();
        ImVec4* colors = s.Colors;

        ImVec4 accent = { g_settings.menu_accent_color[0], g_settings.menu_accent_color[1],
                          g_settings.menu_accent_color[2], g_settings.menu_accent_color[3] };
        ImVec4 accent_dim = { accent.x * 0.6f, accent.y * 0.6f,
                              accent.z * 0.6f, accent.w * 0.7f };
        ImVec4 border = { g_settings.menu_border_color[0], g_settings.menu_border_color[1],
                          g_settings.menu_border_color[2], g_settings.menu_border_color[3] };
        float bg_a = g_settings.menu_bg_alpha;

        colors[ImGuiCol_WindowBg]             = { 0.06f, 0.06f, 0.08f, bg_a };
        colors[ImGuiCol_ChildBg]              = { 0.07f, 0.07f, 0.09f, bg_a * 0.5f };
        colors[ImGuiCol_PopupBg]              = { 0.08f, 0.08f, 0.10f, bg_a };
        colors[ImGuiCol_Border]               = border;
        colors[ImGuiCol_BorderShadow]         = { 0, 0, 0, 0 };
        colors[ImGuiCol_FrameBg]              = { 0.10f, 0.10f, 0.12f, 0.8f };
        colors[ImGuiCol_FrameBgHovered]       = { accent.x*0.2f, accent.y*0.2f, accent.z*0.2f, 0.6f };
        colors[ImGuiCol_FrameBgActive]        = { accent.x*0.3f, accent.y*0.3f, accent.z*0.3f, 0.8f };
        colors[ImGuiCol_TitleBg]              = { 0.04f, 0.04f, 0.06f, bg_a };
        colors[ImGuiCol_TitleBgActive]        = { accent.x*0.1f, accent.y*0.1f, accent.z*0.1f, bg_a };
        colors[ImGuiCol_TitleBgCollapsed]     = { 0.04f, 0.04f, 0.06f, 0.5f };
        colors[ImGuiCol_Tab]                  = { 0.08f, 0.08f, 0.10f, 0.8f };
        colors[ImGuiCol_TabHovered]           = { accent.x*0.4f, accent.y*0.4f, accent.z*0.4f, 0.8f };
        colors[ImGuiCol_TabActive]            = { accent.x*0.2f, accent.y*0.2f, accent.z*0.2f, 1.0f };
        colors[ImGuiCol_TabUnfocused]         = { 0.06f, 0.06f, 0.08f, 0.8f };
        colors[ImGuiCol_TabUnfocusedActive]   = { accent.x*0.15f, accent.y*0.15f, accent.z*0.15f, 0.9f };
        colors[ImGuiCol_Button]               = { 0.12f, 0.12f, 0.14f, 0.8f };
        colors[ImGuiCol_ButtonHovered]        = { accent.x*0.3f, accent.y*0.3f, accent.z*0.3f, 0.8f };
        colors[ImGuiCol_ButtonActive]         = { accent.x*0.5f, accent.y*0.5f, accent.z*0.5f, 1.0f };
        colors[ImGuiCol_Header]               = { accent.x*0.15f, accent.y*0.15f, accent.z*0.15f, 0.6f };
        colors[ImGuiCol_HeaderHovered]        = { accent.x*0.25f, accent.y*0.25f, accent.z*0.25f, 0.8f };
        colors[ImGuiCol_HeaderActive]         = { accent.x*0.3f, accent.y*0.3f, accent.z*0.3f, 1.0f };
        colors[ImGuiCol_SliderGrab]           = accent_dim;
        colors[ImGuiCol_SliderGrabActive]     = accent;
        colors[ImGuiCol_CheckMark]            = accent;
        colors[ImGuiCol_Separator]            = { accent.x*0.3f, accent.y*0.3f, accent.z*0.3f, 0.5f };
        colors[ImGuiCol_SeparatorHovered]     = accent_dim;
        colors[ImGuiCol_SeparatorActive]      = accent;
        colors[ImGuiCol_ScrollbarBg]          = { 0.05f, 0.05f, 0.07f, 0.5f };
        colors[ImGuiCol_ScrollbarGrab]        = { 0.15f, 0.15f, 0.18f, 0.8f };
        colors[ImGuiCol_ScrollbarGrabHovered] = accent_dim;
        colors[ImGuiCol_ScrollbarGrabActive]  = accent;
        colors[ImGuiCol_Text]                 = { 0.85f, 0.90f, 0.88f, 1.0f };
        colors[ImGuiCol_TextDisabled]         = { 0.40f, 0.45f, 0.43f, 1.0f };
        colors[ImGuiCol_ResizeGrip]           = { accent.x*0.2f, accent.y*0.2f, accent.z*0.2f, 0.3f };
        colors[ImGuiCol_ResizeGripHovered]    = accent_dim;
        colors[ImGuiCol_ResizeGripActive]     = accent;

        s.WindowRounding   = 4.0f;
        s.FrameRounding    = 3.0f;
        s.GrabRounding     = 2.0f;
        s.TabRounding      = 3.0f;
        s.ScrollbarRounding= 2.0f;
        s.WindowBorderSize = 1.0f;
        s.FrameBorderSize  = 0.0f;
        s.PopupBorderSize  = 1.0f;
        s.WindowPadding    = { 10, 10 };
        s.FramePadding     = { 6,  4  };
        s.ItemSpacing      = { 8,  6  };
        s.ItemInnerSpacing = { 6,  4  };
        s.Alpha            = 1.0f;
    }

// =============================================================================
private:
// =============================================================================
    ID3D11Device*           device     = nullptr;
    ID3D11DeviceContext*    context    = nullptr;
    IDXGISwapChain*         swap_chain = nullptr;
    ID3D11RenderTargetView* rtv        = nullptr;

    RECT m_monitor_rect{};

    // -------------------------------------------------------------------------
    void update_window_tracking() {
        // Keep the overlay pinned to the chosen monitor, always on top.
        SetWindowPos(overlay_hwnd, HWND_TOPMOST,
                     m_monitor_rect.left, m_monitor_rect.top, width, height,
                     SWP_NOACTIVATE | SWP_NOSENDCHANGING | SWP_NOREDRAW);
    }

    HRESULT init_dx11() {
        DXGI_SWAP_CHAIN_DESC sd{};
        sd.BufferCount = 2;
        sd.BufferDesc.Width  = width;
        sd.BufferDesc.Height = height;
        sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        sd.BufferDesc.RefreshRate = {0, 1};
        sd.BufferUsage  = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.OutputWindow = overlay_hwnd;
        sd.SampleDesc.Count = 1;
        sd.Windowed  = TRUE;
        sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        sd.Flags      = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;

        D3D_FEATURE_LEVEL level;
        HRESULT hr = D3D11CreateDeviceAndSwapChain(
                nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
                nullptr, 0, D3D11_SDK_VERSION,
                &sd, &swap_chain, &device, &level, &context);
        if (FAILED(hr)) return hr;

        ID3D11Texture2D* bb;
        swap_chain->GetBuffer(0, IID_PPV_ARGS(&bb));
        device->CreateRenderTargetView(bb, nullptr, &rtv);
        bb->Release();
        return S_OK;
    }

    void init_imgui() {
        ImGui::CreateContext();
        auto& io    = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;

        ImGui_ImplWin32_Init(overlay_hwnd);
        ImGui_ImplDX11_Init(device, context);

        rebuild_fonts();
        apply_menu_style();
    }

    // -------------------------------------------------------------------------
    void scan_fonts() {
        available_fonts.clear();
        menu_fonts.clear();

        char font_dir[MAX_PATH];
        GetWindowsDirectoryA(font_dir, MAX_PATH);
        std::string fd = std::string(font_dir) + "\\Fonts\\";

        struct SysFont { const char* display; const char* filename; };

        static const SysFont menu_sys[] = {
            { "Tahoma",      "tahoma.ttf"   },
            { "Tahoma Bold", "tahomabd.ttf" },
            { "Verdana",     "verdana.ttf"  },
            { "Arial",       "arial.ttf"    },
        };
        for (const auto& ms : menu_sys) {
            std::string full = fd + ms.filename;
            if (file_exists(full.c_str())) menu_fonts.push_back({ ms.display, full });
        }
        if (menu_fonts.empty()) menu_fonts.push_back({ "Default (ImGui)", "" });

        // Resolve menu font index from saved name (name is authoritative)
        g_settings.menu_font_index = 0;
        {
            const std::string& want = g_settings.menu_font_name;
            bool found = false;
            if (!want.empty()) {
                for (int i = 0; i < (int)menu_fonts.size(); i++) {
                    if (menu_fonts[i].display_name == want) {
                        g_settings.menu_font_index = i;
                        found = true;
                        break;
                    }
                }
            }
            if (!found) {
                for (int i = 0; i < (int)menu_fonts.size(); i++) {
                    if (menu_fonts[i].display_name == "Tahoma") {
                        g_settings.menu_font_index = i;
                        break;
                    }
                }
            }
        }
        g_settings.menu_font_name = menu_fonts[g_settings.menu_font_index].display_name;

        static const SysFont esp_sys[] = {
            { "Tahoma",           "tahoma.ttf"    },
            { "Tahoma Bold",      "tahomabd.ttf"  },
            { "Arial",            "arial.ttf"      },
            { "Arial Bold",       "arialbd.ttf"   },
            { "Arial Unicode MS", "ARIALUNI.TTF"  },
            { "Calibri",          "calibri.ttf"   },
            { "Calibri Bold",     "calibrib.ttf"  },
            { "Consolas",         "consola.ttf"   },
            { "Consolas Bold",    "consolab.ttf"  },
            { "Courier New",      "cour.ttf"       },
            { "Lucida Console",   "lucon.ttf"      },
            { "Malgun Gothic",    "malgun.ttf"     },
            { "Microsoft YaHei",  "msyh.ttc"       },
            { "Segoe UI",         "segoeui.ttf"   },
            { "Segoe UI Bold",    "seguisb.ttf"   },
            { "Trebuchet MS",     "trebuc.ttf"    },
            { "Verdana",          "verdana.ttf"   },
            { "Verdana Bold",     "verdanab.ttf"  },
        };
        for (const auto& es : esp_sys) {
            std::string full = fd + es.filename;
            if (file_exists(full.c_str())) available_fonts.push_back({ es.display, full });
        }
        if (available_fonts.empty()) available_fonts.push_back({ "Default (ImGui)", "" });

        // Resolve ESP font index from saved name (name is authoritative)
        g_settings.esp_font_index = 0;
        {
            const std::string& want = g_settings.esp_font_name;
            bool found = false;
            if (!want.empty()) {
                for (int i = 0; i < (int)available_fonts.size(); i++) {
                    if (available_fonts[i].display_name == want) {
                        g_settings.esp_font_index = i;
                        found = true;
                        break;
                    }
                }
            }
            if (!found) {
                for (int i = 0; i < (int)available_fonts.size(); i++) {
                    if (available_fonts[i].display_name == "Tahoma") {
                        g_settings.esp_font_index = i;
                        break;
                    }
                }
            }
        }
        g_settings.esp_font_name = available_fonts[g_settings.esp_font_index].display_name;
    }

    const char* get_esp_font_path() {
        if (g_settings.esp_font_index >= 0 &&
            g_settings.esp_font_index < (int)available_fonts.size() &&
            !available_fonts[g_settings.esp_font_index].path.empty())
            return available_fonts[g_settings.esp_font_index].path.c_str();
        return nullptr;
    }

    const char* get_menu_font_path() {
        if (g_settings.menu_font_index >= 0 &&
            g_settings.menu_font_index < (int)menu_fonts.size() &&
            !menu_fonts[g_settings.menu_font_index].path.empty())
            return menu_fonts[g_settings.menu_font_index].path.c_str();
        return nullptr;
    }

    void force_foreground(HWND hwnd) {
        HWND  fg_hwnd    = GetForegroundWindow();
        DWORD fg_thread  = GetWindowThreadProcessId(fg_hwnd, nullptr);
        DWORD our_thread = GetCurrentThreadId();

        if (fg_thread != our_thread) {
            AttachThreadInput(our_thread, fg_thread, TRUE);
            SetForegroundWindow(hwnd);
            SetFocus(hwnd);
            AttachThreadInput(our_thread, fg_thread, FALSE);
        } else {
            SetForegroundWindow(hwnd);
            SetFocus(hwnd);
        }
    }

    static const ImWchar* get_glyph_ranges() {
        static const ImWchar ranges[] = {
            0x0020, 0x00FF,
            0x0100, 0x024F,
            0x0370, 0x03FF,
            0x0400, 0x052F,
            0x0600, 0x06FF,
            0x0E00, 0x0E7F,
            0x1100, 0x11FF,
            0x2000, 0x206F,
            0x2100, 0x214F,
            0x3000, 0x30FF,
            0x3130, 0x318F,
            0x4E00, 0x9FAF,
            0xAC00, 0xD7A3,
            0xFF00, 0xFFEF,
            0,
        };
        return ranges;
    }

    static const char* find_system_font(const char* filename) {
        static std::string path;
        char font_dir[MAX_PATH];
        GetWindowsDirectoryA(font_dir, MAX_PATH);
        path = std::string(font_dir) + "\\Fonts\\" + filename;
        FILE* f = fopen(path.c_str(), "rb");
        if (f) { fclose(f); return path.c_str(); }
        return nullptr;
    }

    static bool file_exists(const char* p) {
        FILE* f = fopen(p, "rb");
        if (f) { fclose(f); return true; }
        return false;
    }

    static LRESULT WINAPI wnd_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
        if (ImGui_ImplWin32_WndProcHandler(h, m, w, l)) return 0;
        if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
        return DefWindowProcW(h, m, w, l);
    }
};

inline Overlay g_overlay;
