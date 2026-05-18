#pragma once
#include <cmath>
#include <cstring>
#include <chrono>
#include "types.h"
#include "memory/memory_dma.h"
#include "offsets.h"
#include "entity_utils.h"

inline float get_map_scale(const std::string& map_name) {
    if (map_name.find("ar_baggage")       != std::string::npos) return 2.539062f;
    if (map_name.find("ar_shoots")        != std::string::npos) return 2.687500f;
    if (map_name.find("cs_italy")         != std::string::npos) return 4.6f;
    if (map_name.find("cs_office")        != std::string::npos) return 4.1f;
    if (map_name.find("de_ancient")       != std::string::npos) return 5.0f;
    if (map_name.find("de_anubis")        != std::string::npos) return 5.220000f;
    if (map_name.find("de_dust2")         != std::string::npos) return 4.4f;
    if (map_name.find("de_dust")          != std::string::npos) return 6.0f;
    if (map_name.find("de_inferno")       != std::string::npos) return 4.9f;
    if (map_name.find("de_mirage")        != std::string::npos) return 5.0f;
    if (map_name.find("de_nuke")          != std::string::npos) return 7.0f;
    if (map_name.find("de_overpass")      != std::string::npos) return 5.2f;
    if (map_name.find("de_train")         != std::string::npos) return 4.082077f;
    if (map_name.find("de_vertigo")       != std::string::npos) return 4.0f;
    if (map_name.find("workshop_preview") != std::string::npos) return 1.699219f;
    return 5.0f;
}

struct WeaponInfo {
    uint16_t def_index;
    const char* name;
};

static constexpr WeaponInfo WEAPON_TABLE[] = {
    {1,   "Desert Eagle"},  {2,   "Dual Berettas"}, {3,   "Five-SeveN"},
    {4,   "Glock-18"},      {7,   "AK-47"},          {8,   "AUG"},
    {9,   "AWP"},           {10,  "FAMAS"},           {11,  "G3SG1"},
    {13,  "Galil AR"},      {14,  "M249"},            {16,  "M4A4"},
    {17,  "MAC-10"},        {19,  "P90"},             {23,  "MP5-SD"},
    {24,  "UMP-45"},        {25,  "XM1014"},          {26,  "PP-Bizon"},
    {27,  "MAG-7"},         {28,  "Negev"},            {29,  "Sawed-Off"},
    {30,  "Tec-9"},         {31,  "Zeus x27"},         {32,  "P2000"},
    {33,  "MP7"},           {34,  "MP9"},              {35,  "Nova"},
    {36,  "P250"},          {38,  "SCAR-20"},          {39,  "SG 553"},
    {40,  "SSG 08"},        {42,  "Knife"},            {43,  "Flashbang"},
    {44,  "HE Grenade"},    {45,  "Smoke"},            {46,  "Molotov"},
    {47,  "Decoy"},         {48,  "Incendiary"},       {49,  "C4"},
    {59,  "Knife"},         {60,  "M4A1-S"},           {61,  "USP-S"},
    {63,  "CZ75-Auto"},     {64,  "R8 Revolver"},
    {500, "Bayonet"},       {503, "Shadow Daggers"},   {505, "Flip Knife"},
    {506, "Gut Knife"},     {507, "Karambit"},         {508, "M9 Bayonet"},
    {509, "Huntsman Knife"},{512, "Falchion Knife"},   {514, "Bowie Knife"},
    {515, "Butterfly Knife"},{516,"Ursus Knife"},      {517, "Navaja Knife"},
    {518, "Stiletto Knife"},{519, "Talon Knife"},      {520, "Skeleton Knife"},
    {521, "Nomad Knife"},   {522, "Survival Knife"},   {523, "Paracord Knife"},
    {525, "Classic Knife"}, {526, "Kukri Knife"},
};
static constexpr int WEAPON_TABLE_SIZE = sizeof(WEAPON_TABLE) / sizeof(WEAPON_TABLE[0]);

inline const WeaponInfo* lookup_weapon(uint16_t def_index) {
    for (int i = 0; i < WEAPON_TABLE_SIZE; i++)
        if (WEAPON_TABLE[i].def_index == def_index)
            return &WEAPON_TABLE[i];
    return nullptr;
}

struct CameraState {
    Vec3  origin{};
    Vec3  angles{};
    float fov   = 90.0f;
    bool  valid = false;
};

struct LocalPlayerState {
    uintptr_t pawn = 0;
    uintptr_t observer_pawn = 0;
    uintptr_t controller = 0;
    int team = 0;
    int slot = 0;  // entity list index (1-63)
    float x = 0, y = 0, z = 0, yaw = 0;
    bool is_scoped = false;
    CameraState camera;
};

struct FrameState {
    Matrix4x4 view_matrix{};
    LocalPlayerState local;
    PlayerVisuals players[64];
    RadarPlayer radar_players[64];
    uintptr_t entity_list = 0;
    std::string map_name;
    float map_scale = 5.0f;
};

struct PawnSnapshot {
    static constexpr size_t SIZE = 0x800;
    uint8_t buf[SIZE];

    template<typename T>
    T get(uint32_t offset) const {
        if (offset + sizeof(T) > SIZE) return T{};
        T val;
        memcpy(&val, buf + offset, sizeof(T));
        return val;
    }
};

// Valid user-mode pointer range for CS2 on Windows
static inline bool is_valid_ptr(uintptr_t p) {
    return p > 0x10000ULL && p < 0x7FFFFFFFFFFFULL;
}

class EntityReader {
public:
    FrameState read_frame(int screen_w, int screen_h) {
        FrameState state{};
        auto& dma    = *static_cast<MemoryDMA*>(g_memory.get());
        const uintptr_t client = g_memory->get_client_base();

        // ==============================================================
        // PHASE 1 scatter: all frame-level globals from client.dll
        // ==============================================================
        uintptr_t global_vars_ptr = 0;
        uintptr_t view_render_ptr = 0;
        {
            auto h = dma.scatter_create();
            dma.scatter_prep(h, client + g_offsets.client.dwViewMatrix,
                             &state.view_matrix);
            dma.scatter_prep(h, client + g_offsets.client.dwLocalPlayerPawn,
                             &state.local.pawn);
            dma.scatter_prep(h, client + g_offsets.client.dwLocalPlayerController,
                             &state.local.controller);
            dma.scatter_prep(h, client + g_offsets.client.dwEntityList,
                             &state.entity_list);
            dma.scatter_prep(h, client + g_offsets.client.dwViewRender,
                             &view_render_ptr);
            dma.scatter_prep(h, client + g_offsets.client.dwGlobalVars,
                             &global_vars_ptr);
            dma.scatter_exec(h);
            dma.scatter_close(h);
        }

        // Map name (cached by pointer — single read only on map change)
        if (global_vars_ptr) {
            uintptr_t map_ptr = g_memory->read<uintptr_t>(global_vars_ptr + 0x188);
            if (map_ptr && map_ptr != m_cached_map_ptr) {
                char map_name[64] = {};
                if (g_memory->read_raw(map_ptr, map_name, sizeof(map_name))) {
                    m_cached_map_scale = get_map_scale(map_name);
                    m_cached_map_ptr   = map_ptr;
                    m_cached_map_name  = map_name;
                }
            }
        }
        state.map_scale = m_cached_map_scale;
        state.map_name  = m_cached_map_name;

        // ==============================================================
        // PHASE 2 scatter: local player data + entity page ptr + camera
        // ==============================================================
        uintptr_t first_page = 0;
        PawnSnapshot local_snap{};
        struct ViewData { Vec3 origin; Vec3 angles; float fov; } cam{};
        {
            auto h = dma.scatter_create();
            if (state.local.controller)
                dma.scatter_prep(h,
                    state.local.controller + g_offsets.CCSPlayerController.m_hObserverPawn,
                    &state.local.observer_pawn);
            if (state.local.pawn)
                dma.scatter_prep(h, state.local.pawn, local_snap.buf, PawnSnapshot::SIZE);
            if (state.entity_list)
                dma.scatter_prep(h, state.entity_list + EntityList::PAGE_HEADER, &first_page);
            if (view_render_ptr)
                dma.scatter_prep(h, view_render_ptr + 0x10, &cam);
            dma.scatter_exec(h);
            dma.scatter_close(h);
        }

        // Unpack local player snapshot
        if (state.local.pawn) {
            state.local.team      = local_snap.get<int>(g_offsets.C_BaseEntity.m_iTeamNum);
            state.local.is_scoped = local_snap.get<bool>(g_offsets.C_CSPlayerPawn.m_bIsScoped);

            uintptr_t scene = local_snap.get<uintptr_t>(g_offsets.C_BaseEntity.m_pGameSceneNode);
            if (scene) {
                Vec3 orig = g_memory->read<Vec3>(scene + g_offsets.CGameSceneNode.m_vecAbsOrigin);
                state.local.x = orig.x;
                state.local.y = orig.y;
                state.local.z = orig.z;
            }
            state.local.yaw = atan2f(state.view_matrix.m[0][1], state.view_matrix.m[0][0])
                              * 180.0f / 3.14159265f - 90.0f;
        }

        // Unpack camera
        if (view_render_ptr) {
            float fov = (cam.fov > 0.0f && cam.fov <= 170.0f) ? cam.fov : 90.0f;
            state.local.camera = { cam.origin, cam.angles, fov,
                                   (cam.fov > 0.0f && cam.fov <= 170.0f) };
        }

        if (!state.entity_list || !first_page) return state;

        // ==============================================================
        // Bulk read entity page (existing optimization — one large read)
        // ==============================================================
        static constexpr size_t PAGE_BUF_SIZE = EntityList::ENTRY_STRIDE * 512;
        static uint8_t page_buf[PAGE_BUF_SIZE];
        if (!g_memory->read_raw(first_page, page_buf, PAGE_BUF_SIZE))
            return state;

        // Gather controller pointers; also find local player's slot index
        int active = 0;
        for (int i = 1; i < EntityList::MAX_PLAYERS; i++) {
            reset_player(i);
            memcpy(&m_pl[i].controller,
                   page_buf + EntityList::ENTRY_STRIDE * (i & EntityList::INDEX_MASK),
                   sizeof(uintptr_t));
            if (m_pl[i].controller) {
                active++;
                if (m_pl[i].controller == state.local.controller)
                    state.local.slot = i;
            }
        }
        if (!active) return state;

        // ==============================================================
        // PHASE 3 scatter: pawn handles + name ptrs (all 63 in parallel)
        // ==============================================================
        {
            auto h = dma.scatter_create();
            for (int i = 1; i < EntityList::MAX_PLAYERS; i++) {
                auto& p = m_pl[i];
                if (!is_valid_ptr(p.controller)) continue;
                dma.scatter_prep(h, p.controller + g_offsets.CCSPlayerController.m_hPawn,       &p.pawn_handle);
                dma.scatter_prep(h, p.controller + g_offsets.CCSPlayerController.m_hPlayerPawn, &p.pawn_handle2);
                dma.scatter_prep(h, p.controller + g_offsets.CCSPlayerController.m_sSanitizedPlayerName, &p.name_ptr);
            }
            dma.scatter_exec(h);
            dma.scatter_close(h);
        }

        // Resolve pawn handles → pawn pointers
        for (int i = 1; i < EntityList::MAX_PLAYERS; i++) {
            auto& p = m_pl[i];
            if (!is_valid_ptr(p.controller)) continue;
            uint32_t handle = p.pawn_handle ? p.pawn_handle : p.pawn_handle2;
            if (!handle) continue;
            p.pawn = EntityList::resolve_handle(state.entity_list, handle);
            if (!is_valid_ptr(p.pawn) || p.pawn == state.local.pawn) continue;
            p.phase3_ok = true;
        }

        // ==============================================================
        // PHASE 4 scatter: pawn snapshots + name strings
        // ==============================================================
        {
            auto h = dma.scatter_create();
            for (int i = 1; i < EntityList::MAX_PLAYERS; i++) {
                auto& p = m_pl[i];
                if (!p.phase3_ok) continue;
                dma.scatter_prep(h, p.pawn, p.snap.buf, PawnSnapshot::SIZE);
                if (p.name_ptr)
                    dma.scatter_prep(h, p.name_ptr, p.name_buf, sizeof(p.name_buf) - 1);
            }
            dma.scatter_exec(h);
            dma.scatter_close(h);
        }

        // Validate health + extract scene nodes
        for (int i = 1; i < EntityList::MAX_PLAYERS; i++) {
            auto& p = m_pl[i];
            if (!p.phase3_ok) continue;
            if (p.snap.get<int>(g_offsets.C_BaseEntity.m_iHealth) <= 0) continue;
            p.scene_node = p.snap.get<uintptr_t>(g_offsets.C_BaseEntity.m_pGameSceneNode);
            if (!is_valid_ptr(p.scene_node)) continue;
            p.phase4_ok = true;
        }

        // ==============================================================
        // PHASE 5 scatter: scene origin + bone_array ptr
        // ==============================================================
        {
            auto h = dma.scatter_create();
            for (int i = 1; i < EntityList::MAX_PLAYERS; i++) {
                auto& p = m_pl[i];
                if (!p.phase4_ok) continue;
                dma.scatter_prep(h, p.scene_node + g_offsets.CGameSceneNode.m_vecAbsOrigin,          &p.origin);
                dma.scatter_prep(h, p.scene_node + g_offsets.CSkeletonInstance.m_modelState + 0x80,  &p.bone_array);
            }
            dma.scatter_exec(h);
            dma.scatter_close(h);
        }

        for (int i = 1; i < EntityList::MAX_PLAYERS; i++) {
            auto& p = m_pl[i];
            if (p.phase4_ok && is_valid_ptr(p.bone_array)) p.phase5_ok = true;
        }

        // ==============================================================
        // PHASE 6 scatter: bone data
        // ==============================================================
        {
            auto h = dma.scatter_create();
            for (int i = 1; i < EntityList::MAX_PLAYERS; i++) {
                auto& p = m_pl[i];
                if (!p.phase5_ok) continue;
                dma.scatter_prep(h, p.bone_array, p.bones, sizeof(p.bones));
            }
            dma.scatter_exec(h);
            dma.scatter_close(h);
        }

        // ==============================================================
        // Build final FrameState
        // ==============================================================
        auto now = std::chrono::steady_clock::now();

        for (int i = 1; i < EntityList::MAX_PLAYERS; i++) {
            auto& p = m_pl[i];
            if (!p.phase5_ok) continue;

            int health = p.snap.get<int>(g_offsets.C_BaseEntity.m_iHealth);
            int team   = p.snap.get<int>(g_offsets.C_BaseEntity.m_iTeamNum);

            auto& vis        = state.players[i];
            vis.valid        = true;
            vis.team         = team;
            vis.health       = health;
            vis.origin       = p.origin;
            vis.head_world   = p.bones[BONE_HEAD].pos;
            vis.neck_world   = p.bones[BONE_NECK].pos;
            vis.chest_world  = p.bones[BONE_CHEST].pos;
            vis.pelvis_world = p.bones[BONE_PELVIS].pos;

            memcpy(vis.name, p.name_buf, 128);
            for (int c = 0; vis.name[c]; c++)
                if ((unsigned char)vis.name[c] < 0x20) vis.name[c] = ' ';

            read_weapon(p.pawn, state.entity_list,
                        vis.weapon, sizeof(vis.weapon), vis.weapon_def_index);

            // Store world positions; render thread re-projects with a fresh
            // view matrix so screen coords are never stale.
            for (int b = 0; b < MAX_BONE; b++)
                vis.bone_world[b] = p.bones[b].pos;

            struct { uint8_t is_spotted; uint8_t pad[3]; uint32_t mask; } sd{};
            g_memory->read_raw(
                p.pawn + g_offsets.C_CSPlayerPawn.m_entitySpottedState
                       + g_offsets.EntitySpottedState_t.m_bSpotted,
                &sd, sizeof(sd));
            bool spotted_any = (sd.is_spotted != 0);
            bool spotted_local = (state.local.slot > 0 &&
                                  (sd.mask & (1u << (state.local.slot - 1)))) != 0;
            vis.spotted = g_settings.esp_spotted_by_local_only ? spotted_local : spotted_any;
            if (spotted_any) m_last_spotted[i] = now;

            auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                now - m_last_spotted[i]).count();

            auto& rp      = state.radar_players[i];
            rp.x          = p.origin.x;
            rp.y          = p.origin.y;
            rp.z          = p.origin.z;
            rp.team       = team;
            rp.health     = health;
            rp.valid      = true;
            rp.is_spotted = (ms < 1000);
            memcpy(rp.name, p.name_buf, 128);
        }

        return state;
    }

private:
    // Per-player pipeline state — kept as member to avoid large stack allocs
    struct PlayerSlot {
        uintptr_t  controller  = 0;
        uint32_t   pawn_handle  = 0;
        uint32_t   pawn_handle2 = 0;
        uintptr_t  name_ptr     = 0;
        uintptr_t  pawn         = 0;
        uintptr_t  scene_node   = 0;
        PawnSnapshot snap{};
        char       name_buf[128]{};
        Vec3       origin{};
        uintptr_t  bone_array   = 0;
        CBoneData  bones[MAX_BONE]{};

        bool phase3_ok = false;
        bool phase4_ok = false;
        bool phase5_ok = false;
    };

    PlayerSlot m_pl[EntityList::MAX_PLAYERS]{};
    std::chrono::steady_clock::time_point m_last_spotted[EntityList::MAX_PLAYERS]{};

    uintptr_t   m_cached_map_ptr   = 0;
    float       m_cached_map_scale = 5.0f;
    std::string m_cached_map_name;

    void reset_player(int i) {
        auto& p      = m_pl[i];
        p.controller  = 0;
        p.pawn_handle = p.pawn_handle2 = 0;
        p.name_ptr    = 0;
        p.pawn        = p.scene_node = p.bone_array = 0;
        p.phase3_ok   = p.phase4_ok = p.phase5_ok = false;
        p.name_buf[0] = 0;
    }

    void read_weapon(uintptr_t pawn, uintptr_t entity_list,
                     char* out_name, size_t max_len, uint16_t& out_def_index) {
        out_name[0]   = 0;
        out_def_index = 0;

        uintptr_t weapon_services = g_memory->read<uintptr_t>(
            pawn + g_offsets.C_CSPlayerPawnBase.m_pWeaponServices);
        if (!weapon_services) return;

        uint32_t handle = g_memory->read<uint32_t>(
            weapon_services + g_offsets.CPlayer_WeaponServices.m_hActiveWeapon);
        if ((handle & 0xFFFFFF) == 0xFFFFFF) return;

        uintptr_t weapon = EntityList::resolve_handle(entity_list, handle);
        if (!weapon) return;

        uint16_t def_index = g_memory->read<uint16_t>(
            weapon + g_offsets.C_EconEntity.m_AttributeManager
                   + g_offsets.C_AttributeContainer.m_Item
                   + g_offsets.C_EconItemView.m_iItemDefinitionIndex);
        if (!def_index) return;

        out_def_index = def_index;
        const WeaponInfo* info = lookup_weapon(def_index);
        if (info) snprintf(out_name, max_len, "%s", info->name);
        else      snprintf(out_name, max_len, "Weapon %d", def_index);
    }
};
