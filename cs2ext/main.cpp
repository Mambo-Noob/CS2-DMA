#include <Windows.h>
#include <cstdio>
#include <chrono>
#include <thread>
#include <mutex>
#include <imgui.h>

#include "aimbot.h"
#include "types.h"
#include "settings.h"
#include "utils.h"
#include "offsets.h"
#include "memory/imemory.h"
#include "memory/memory_dma.h"
#include "config.h"
#include "menu.h"
#include "crosshair.h"
#include "overlay.h"
#include "weapon_icons.h"
#include "entity_reader.h"
#include "visible_esp.h"
#include "spectators.h"
#include "radar.h"
#include "grenades.h"
#include "input/input_combined.h"

static const char* CONFIG_PATH = "cs2esp.ini";
static volatile bool g_running = true;

// ── Shared entity state ───────────────────────────────────────────────────
// Reader thread writes; render thread snapshots under mutex.
// The view matrix is NOT synced here — render thread reads it fresh each frame.
static FrameState        g_shared_frame{};
static std::mutex        g_frame_mutex;
static std::atomic<bool> g_reader_running{false};
static std::thread       g_reader_thread;

static void reader_thread_func() {
    EntityReader reader;
    std::string  last_map_name;
    int          spec_tick = 0;

    while (g_reader_running.load(std::memory_order_relaxed)) {
        if (!g_settings.master_switch) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }

        FrameState frame = reader.read_frame(g_overlay.width, g_overlay.height);

        // Map change → rebuild BVH
        if (frame.local.observer_pawn != 0 && frame.local.pawn != 0 &&
            !frame.map_name.empty() &&
            frame.map_name != "<empty>" && frame.map_name != last_map_name)
        {
            printf("[+] Map change: %s -> %s\n", last_map_name.data(), frame.map_name.data());
            last_map_name = frame.map_name;
            g_bvh.clear();
            printf("[+] Parsing bvh for %s\n", last_map_name.data());
            g_bvh.parse();
            printf("[+] Bvh parsed\n");
        }

        // Spectator list (every 15 entity reads ≈ same cadence as before)
        if (frame.entity_list && ++spec_tick >= 15) {
            spec_tick = 0;
            g_spectators.update(frame.entity_list,
                frame.local.pawn, frame.local.controller);
        }

        // Publish aimbot target data
        if (g_settings.aimbot_enabled || g_settings.triggerbot_enabled) {
            AimbotFrame af{};
            af.view_matrix = frame.view_matrix;
            af.local_x     = frame.local.x;
            af.local_y     = frame.local.y;
            af.local_z     = frame.local.z;
            af.local_team  = frame.local.team;
            af.local_pawn  = frame.local.pawn;
            af.screen_w    = g_overlay.width;
            af.screen_h    = g_overlay.height;

            if (frame.local.camera.valid) {
                af.eye_origin   = frame.local.camera.origin;
                af.view_angles  = frame.local.camera.angles;
                af.camera_fov   = frame.local.camera.fov;
                af.camera_valid = true;
            } else {
                af.eye_origin   = { frame.local.x, frame.local.y, frame.local.z + 64.0f };
                af.camera_fov   = 90.0f;
                af.camera_valid = false;
            }

            for (int i = 1; i < EntityList::MAX_PLAYERS; i++) {
                const auto& p      = frame.players[i];
                af.targets[i].valid      = p.valid;
                af.targets[i].team       = p.team;
                af.targets[i].health     = p.health;
                af.targets[i].head_pos   = p.head_world;
                af.targets[i].neck_pos   = p.neck_world;
                af.targets[i].chest_pos  = p.chest_world;
                af.targets[i].pelvis_pos = p.pelvis_world;
            }

            g_aimbot_data.publish(af);
        }

        // Make frame available to render thread
        {
            std::lock_guard<std::mutex> lk(g_frame_mutex);
            g_shared_frame = frame;
        }
    }
}

static void cleanup_on_exit() {
    stop_aimbot_thread();
    g_reader_running.store(false);
    if (g_reader_thread.joinable()) g_reader_thread.join();
    if (g_memory) {
        g_memory->close();
        g_memory.reset();
    }
    Config::save(CONFIG_PATH);
    printf("[+] Config saved\n");
}

static BOOL WINAPI console_handler(DWORD event) {
    if (event == CTRL_C_EVENT || event == CTRL_CLOSE_EVENT ||
        event == CTRL_BREAK_EVENT || event == CTRL_LOGOFF_EVENT ||
        event == CTRL_SHUTDOWN_EVENT)
    {
        g_aimbot_running.store(false, std::memory_order_relaxed);
        g_running = false;
        cleanup_on_exit();
        return TRUE;
    }
    return FALSE;
}

int main() {
    // Always resolve relative paths from the exe's own directory.
    {
        char exe_path[MAX_PATH];
        GetModuleFileNameA(nullptr, exe_path, MAX_PATH);
        char* last_slash = strrchr(exe_path, '\\');
        if (last_slash) { *last_slash = '\0'; SetCurrentDirectoryA(exe_path); }
    }

    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ImGui_ImplWin32_EnableDpiAwareness();

    SetConsoleCtrlHandler(console_handler, TRUE);

    if (Config::load(CONFIG_PATH))
        printf("[+] Config loaded\n");

    g_grenades.init("grenades.json");

    printf("[*] Initializing DMA (FPGA)...\n");
    printf("    vmm.dll, FTD3XX.dll and leechcore.dll must be next to this .exe\n\n");

    g_memory = std::make_unique<MemoryDMA>();

    if (!g_memory->attach(L"cs2.exe")) {
        printf("[-] Failed to attach to cs2.exe via DMA\n");
        CoUninitialize();
        return 1;
    }

    printf("[+] Attached to cs2.exe (PID: %lu)\n", g_memory->get_pid());
    printf("[+] client.dll base: 0x%llX\n", (unsigned long long)g_memory->get_client_base());

    if (!g_offsets.load("offsets/offsets.json", "offsets/client_dll.json")) {
        printf("[-] Failed to load offsets\n");
        cleanup_on_exit();
        CoUninitialize();
        return 1;
    }

    if (!g_overlay.init()) {
        printf("[-] ESP overlay failed to init\n");
        cleanup_on_exit();
        CoUninitialize();
        return 1;
    }

    if (!g_input.initialize()) {
        printf("[-] Input init failed (check makcu device)\n");
        cleanup_on_exit();
        CoUninitialize();
        return 1;
    }

    if (g_settings.aimbot_enabled || g_settings.triggerbot_enabled)
        start_aimbot_thread();

    g_weapon_icons.init(g_overlay.get_device());

    printf("[+] %s = menu | %s = master toggle | %s = exit\n",
           vk_name(g_settings.key_menu),
           vk_name(g_settings.key_master),
           vk_name(g_settings.key_exit));

    // Start background entity reader — decoupled from render loop so the
    // render thread is never blocked by DMA scatter pipelines.
    g_reader_running.store(true);
    g_reader_thread = std::thread(reader_thread_func);

    bool prev_menu        = g_settings.menu_open;
    bool was_aimbot_enabled = false;

    g_overlay.set_interactive(g_settings.menu_open);

    // FPS tracking (rolling average over last 60 rendered frames)
    static constexpr int FPS_SAMPLES = 60;
    float fps_buf[FPS_SAMPLES]{};
    int   fps_idx  = 0;
    auto  fps_prev = std::chrono::high_resolution_clock::now();

    while (g_running) {
        auto frame_start = std::chrono::high_resolution_clock::now();

        // Rolling FPS
        {
            auto  now = std::chrono::high_resolution_clock::now();
            float dt  = std::chrono::duration<float>(now - fps_prev).count();
            fps_prev  = now;
            fps_buf[fps_idx % FPS_SAMPLES] = (dt > 0.0f) ? 1.0f / dt : 0.0f;
            ++fps_idx;
        }
        float avg_fps = 0.0f;
        for (float f : fps_buf) avg_fps += f;
        avg_fps /= static_cast<float>(FPS_SAMPLES);

        if (g_input.is_key_pressed(g_settings.key_exit)) break;

        if (g_input.is_key_pressed(g_settings.key_menu))
            g_menu.toggle();
        if (g_input.is_key_pressed(g_settings.key_master))
            g_settings.master_switch = !g_settings.master_switch;

        if (g_settings.menu_open != prev_menu) {
            g_overlay.set_interactive(g_settings.menu_open);
            if (!g_settings.menu_open)          // menu just closed — persist changes
                Config::save(CONFIG_PATH);
            prev_menu = g_settings.menu_open;
        }

        bool want_aimbot = (g_settings.aimbot_enabled || g_settings.triggerbot_enabled)
                         && g_settings.master_switch;
        if (want_aimbot && !was_aimbot_enabled)       start_aimbot_thread();
        else if (!want_aimbot && was_aimbot_enabled)  stop_aimbot_thread();
        was_aimbot_enabled = want_aimbot;

        if (!g_overlay.begin_frame()) break;
        g_menu.render();

        if (!g_settings.master_switch) {
            static constexpr int IDLE_FPS_CAP = 20;
            g_overlay.end_frame(0);
            limit_frame(frame_start, IDLE_FPS_CAP);
            continue;
        }

        // ── Snapshot latest entity state from reader thread ───────────
        FrameState state;
        {
            std::lock_guard<std::mutex> lk(g_frame_mutex);
            state = g_shared_frame;
        }

        // ── Fresh view matrix — single DMA read, ~1 ms ────────────────
        // The reader thread is never awaited here; we just read 64 bytes
        // of camera matrix right before drawing, so screen projections
        // are at most ~1 ms stale regardless of how long entity reads take.
        {
            const uintptr_t client_base = g_memory->get_client_base();
            g_memory->read_raw(client_base + g_offsets.client.dwViewMatrix,
                               &state.view_matrix, sizeof(state.view_matrix));
        }

        // ── Re-project all bones with the fresh matrix ────────────────
        for (int i = 1; i < EntityList::MAX_PLAYERS; i++) {
            auto& p = state.players[i];
            if (!p.valid) continue;
            for (int b = 0; b < MAX_BONE; b++)
                p.visible[b] = w2s_depth(p.bone_world[b], state.view_matrix,
                                         g_overlay.width, g_overlay.height,
                                         p.screens[b], p.depths[b]);
        }

        // ── Recompute yaw and grenade angles from fresh matrix ─────────
        state.local.yaw = atan2f(state.view_matrix.m[0][1], state.view_matrix.m[0][0])
                          * 180.0f / 3.14159265f - 90.0f;

        float fwd_x = state.view_matrix.m[2][0];
        float fwd_y = state.view_matrix.m[2][1];
        float fwd_z = state.view_matrix.m[2][2];
        float view_pitch_deg = -asinf(std::clamp(fwd_z, -1.0f, 1.0f)) * 180.0f / 3.14159265f;
        float view_yaw_deg   =  atan2f(fwd_y, fwd_x)                  * 180.0f / 3.14159265f;

        g_grenades.set_view_matrix(state.view_matrix);
        g_grenades.update(state.local.x, state.local.y, state.local.z,
                          view_pitch_deg, view_yaw_deg, state.map_name);

        // ── Draw ──────────────────────────────────────────────────────
        ImDrawList* draw = ImGui::GetBackgroundDrawList();

        for (int i = 1; i < EntityList::MAX_PLAYERS; i++) {
            g_esp.draw_player(draw, state.players[i], state.local.team,
                g_overlay.width, g_overlay.height, i, state.local.is_scoped);
        }

        g_grenades.render_popups();
        g_grenades.draw(draw,
                        state.local.x, state.local.y, state.local.z,
                        g_overlay.width, g_overlay.height);

        g_radar.draw(draw, state.radar_players, EntityList::MAX_PLAYERS,
            state.local.x, state.local.y, state.local.yaw, state.local.team,
            state.map_scale, g_overlay.width, g_overlay.height);

        g_spectators.draw(g_overlay.width);

        ImDrawList* fg = ImGui::GetForegroundDrawList();

        Crosshair::Config xhair_cfg = {
            g_settings.crosshair_enabled && g_settings.master_switch,
            g_settings.crosshair_shape,
            g_settings.crosshair_size,
            g_settings.crosshair_gap,
            g_settings.crosshair_thickness,
            float4_to_col(g_settings.crosshair_color),
            g_settings.crosshair_outline,
            g_settings.crosshair_outline_thickness,
            float4_to_col(g_settings.crosshair_outline_color),
            g_settings.crosshair_dot,
            g_settings.crosshair_dot_size,
        };
        g_crosshair.draw(fg, g_overlay.width, g_overlay.height, xhair_cfg);

        // ── FPS counter (top-left corner) ─────────────────────────────
        {
            char fps_text[32];
            snprintf(fps_text, sizeof(fps_text), "ESP  %.0f fps", avg_fps);
            // Shadow
            fg->AddText({11.0f, 11.0f}, IM_COL32(0, 0, 0, 160), fps_text);
            fg->AddText({10.0f, 10.0f}, IM_COL32(0, 220, 160, 220), fps_text);
        }

        g_overlay.end_frame(g_settings.use_vsync ? 1 : 0);

        if (!g_settings.use_vsync)
            limit_frame(frame_start, g_settings.target_fps);
    }

    printf("\n[*] Shutting down...\n");
    g_weapon_icons.shutdown();
    g_overlay.shutdown();
    cleanup_on_exit();
    CoUninitialize();
    return 0;
}
