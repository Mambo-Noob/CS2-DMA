# cs2ext — CS2 External ESP / Cheat
Big Thanks to the creator that posted this CS2 External source, I just converted it to DMA and added few changes. [Source](https://www.unknowncheats.me/forum/counter-strike-2-releases/743542-cs2ext-external-read-kernel-esp-radar-source.html)
A Windows external overlay for Counter-Strike 2 built on FPGA DMA (metics / PCILeech), a hardware HID mouse (makcu), and a Win32 DirectX 11 overlay rendered with Dear ImGui.

> **For educational and research purposes only.**

---

## Architecture

```
┌─────────────────────────────────────────────────────┐
│                   cs2ext.exe                        │
│                                                     │
│  Reader thread (DMA, ~full speed)                   │
│    Phase 1 – frame globals (view matrix, entity list│
│              local player ptr, camera)              │
│    Phase 2 – local player snapshot + first page     │
│    Phase 3 – pawn handles + name pointers (×63)     │
│    Phase 4 – pawn snapshots + name strings (×63)    │
│    Phase 5 – scene origin + bone array ptr (×63)    │
│    Phase 6 – bone positions (×63)                   │
│    → publishes FrameState under mutex               │
│                                                     │
│  Render thread (vsync / target fps)                 │
│    1. Snapshot FrameState (mutex, ~1 µs copy)       │
│    2. Fresh 64-byte DMA read of view matrix (~1 ms) │
│    3. Re-project bone_world[] → screen coords       │
│    4. Draw ESP, radar, menu, crosshair, FPS counter │
│    5. Autosave config on menu close                 │
└─────────────────────────────────────────────────────┘
```

The reader and render threads are fully decoupled — entity data has ~30 ms read latency (6 scatter phases), while the camera is always frame-fresh (~1 ms) so there is no visual lag when the player moves or pans.

---

## Features

### ESP
- **Chams** — Filled / Wireframe / Glow / Skeleton styles
- **Bounding box** — Corners, Full, or Dashed; configurable thickness and padding
- **Health bar** — Gradient (green→red) or solid themed color
- **Health text** — Shown when HP < 100, with shadow
- **Player name** — Top or bottom position, configurable offset
- **Weapon** — Icon (PNG atlas) + text label with distance-based size dropoff
- **Head dot**
- **Teammate ESP** (toggleable)
- **Theme system** — single accent color automatically derives all element colors (enemy = raw hue, team = blue-shifted tint)
- **Visible color** — separate outline color for spotted enemies
- **Unspotted shade** — RGB-darkens unspotted enemies without changing alpha (solid colors throughout, no depth-opacity)

### Visibility filter (`m_bSpotted`)
| Setting | Behavior |
|---|---|
| Off | All enemies drawn at full color |
| Spotted only | Hide enemies no teammate has LoS to |
| Spotted only + Local only | Hide enemies *you* specifically don't have LoS to (reads `m_bSpottedByMask` bit for local slot) |
| Spotted only (off) + Shade | Draw unspotted at darkened RGB |
| Visible color | Different box outline when enemy is spotted |

### Radar
- Rotates with view; circle or square shape
- Range rings, player names, configurable zoom / size / position
- Per-team colors; semi-transparent background

### Aimbot (makcu hardware mouse)
- Key-hold activation; configurable FOV cone
- Correct CS2 formula: `yaw_per_count = sensitivity × 0.022`  
  (matches the engine's `m_yaw` scale exactly — no pixel-based approximation)
- Smoothing factor + per-tick max-move clamp to prevent runaway
- Head-only or full-body target
- Fractional error accumulation between ticks

### Triggerbot
- Key-hold; configurable delay (ms); head-only mode

### Crosshair overlay
- Shapes: `+`, `T`, `O`, Dot, `+O`
- Configurable size, gap, thickness, outline, center dot
- Live preview in menu

### Grenade Helper
- Record / replay grenade lineup spots per map
- Shows circle at spot + aim-line to correct angle
- Per-type filters (smoke, molotov, frag, flash)
- Spots persisted to `grenades.json`

### Spectator list
- Lists players spectating you; configurable screen position

### FPS counter
- Live ESP render rate displayed top-left of overlay

---

## Configuration

Config is saved to `cs2ext.cfg` (INI format) automatically when the menu is closed and on application exit. All ~85 settings are persisted including colors, font indices, key binds, and aimbot parameters.

**Key binds (defaults):**

| Key | Action |
|---|---|
| F1 | Toggle menu |
| F2 | Toggle master switch |
| Insert | Exit |
| X | Aimbot hold (while menu shows selected key) |

---

## Dependencies / Third-party

| Component | Purpose |
|---|---|
| `vmm.dll` / `leechcore.dll` | metics PCILeech DMA read via FPGA |
| `DMALibrary-Master/` | C++ wrapper around metics (scatter read API) |
| `lib/DMALibrary.lib` | Precompiled DMALibrary static lib |
| `makcu-cpp-main/` | C++ driver for makcu USB HID mouse emulator |
| `vendor/imgui/` | Dear ImGui (DirectX 11 + Win32 backend) |
| `vendor/json/` | nlohmann/json — offset file parsing |
| `Dll/` | Runtime DLLs: FTD3XX, leechcore, vmm, vcruntime |

---

## Building

Requires Visual Studio 2022 with MSVC, Windows SDK, and the FPGA DMA hardware + makcu device connected.

```
# Open solution
cs2ext.sln

# Or CMake
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

Output binary needs `Dll/` contents and `cs2ext/icons/` in the same directory as the exe.

---

## Project layout

```
cs2ext-src/
├── cs2ext/                  ← main source
│   ├── main.cpp             — reader thread, render loop, overlay init
│   ├── entity_reader.h      — 6-phase DMA scatter pipeline
│   ├── visible_esp.h        — per-player draw dispatch
│   ├── chams_renderer.h     — filled/wire/glow/skeleton draw + ColorSet
│   ├── box_renderer.h       — box, healthbar, name, weapon label draw
│   ├── radar.h              — minimap radar
│   ├── aimbot.h             — makcu mouse move calculation
│   ├── triggerbot           — trigger logic
│   ├── crosshair.h          — overlay crosshair shapes
│   ├── grenades.h           — grenade helper spots
│   ├── spectators.h         — spectator list
│   ├── menu.h               — Dear ImGui menu (tabbed)
│   ├── settings.h           — MenuSettings struct + EspTheme helpers
│   ├── config.h             — INI save / load (all ~85 fields)
│   ├── offsets.h            — cs2-dumper offset struct + loader
│   ├── types.h              — PlayerVisuals, FrameState, Vec3, Matrix4x4
│   ├── overlay.h            — Win32/DX11 window + font management
│   ├── memory/              — memory backends: DMA, WinAPI, syscall, driver
│   ├── input/               — keyboard/mouse input polling
│   ├── systems/bvh.h        — BVH for grenade helper map geometry
│   └── icons/               — weapon PNG icons (100+ files)
├── DMALibrary-Master/       — metics DMA C++ wrapper source
├── makcu-cpp-main/          — makcu HID library source
├── vendor/
│   ├── imgui/               — Dear ImGui (DX11 + Win32 backends only)
│   └── json/                — nlohmann/json single-include
├── lib/                     — DMALibrary.lib (precompiled)
├── Dll/                     — runtime DLLs (vmm, leechcore, FTD3XX…)
├── cs2ext.sln
└── CMakeLists.txt
```

---

## Technical notes

### Why background reader thread?
Scatter-reading 63 players across 6 phases takes ~20–40 ms over DMA. Running that inside the render loop caused visible lag whenever the player moved (stale view matrix). The fix: reader thread runs independently and stores world-space bone positions. The render thread does a single fresh 64-byte read of the view matrix (< 1 ms) and re-projects all bones right before drawing — camera is always current-frame accurate.

### Aimbot formula
CS2 uses `m_yaw = 0.022°/unit` internally. Hardware mice send raw HID counts. The correct conversion is:

```
yaw_per_count  = sensitivity × 0.022
pitch_per_count = sensitivity × 0.022

mouse_x = -delta_yaw   / yaw_per_count
mouse_y =  delta_pitch / pitch_per_count
```

Fractional counts accumulate between ticks and a per-tick clamp (`aimbot_max_move`) prevents runaway.

### Scatter read safety
All DMA scatter batches guard every pointer with `is_valid_ptr()` (user-mode range `0x10000 – 0x7FFFFFFFFFFF`) before submission to prevent `VMMDLL_Scatter_ExecuteRead` failures from garbage/null entity list entries.

### Spotted visibility
`m_bSpotted` (offset +8 from `EntitySpottedState_t`) is a bool set by the server when any teammate has LoS. `m_bSpottedByMask` (offset +12) is a 32-bit bitmask — bit N is set when player slot N has LoS. Reading both in one 8-byte DMA read; local player slot is detected by matching the local controller pointer against the entity list during the Phase 3 gather loop.
