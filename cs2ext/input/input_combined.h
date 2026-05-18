#pragma once
#include <Windows.h>
#include <cstdio>
#include <array>
#include "Memory/Memory.h"
#include "makcu.h"

// Combined input:
//   - Keyboard state read via DMA (c_keys from metics) with GetAsyncKeyState fallback.
//   - Mouse movement and clicks via makcu hardware device.
class InputCombined {
public:
    bool initialize() {
        if (mem.GetKeyboard()->InitKeyboard()) {
            m_dma_keys = true;
            printf("[+] DMA keyboard reader initialized\n");
        } else {
            printf("[!] DMA keyboard init failed - falling back to GetAsyncKeyState\n");
        }

        std::string port = makcu::Device::findFirstDevice();
        if (port.empty()) {
            printf("[!] No makcu device found\n");
            return false;
        }
        if (!m_mouse.connect(port, true)) {
            printf("[!] Makcu connect failed on %s\n", port.c_str());
            return false;
        }
        printf("[+] Makcu connected on %s\n", port.c_str());
        return true;
    }

    // True while the key is held.
    bool is_key_down(int vk) const {
        if (vk <= 0 || vk > 254) return false;
        if (m_dma_keys)
            return mem.GetKeyboard()->IsKeyDown(static_cast<uint32_t>(vk));
        return (GetAsyncKeyState(vk) & 0x8000) != 0;
    }

    // True on the first frame the key transitions from up to down.
    // Call once per frame per key.
    bool is_key_pressed(int vk) {
        if (vk <= 0 || vk > 254) return false;
        bool down = is_key_down(vk);
        bool pressed = down && !m_prev[vk];
        m_prev[vk] = down;
        return pressed;
    }

    void mouse_move(int dx, int dy) { m_mouse.mouseMove(dx, dy); }
    void mouse_down()  { m_mouse.mouseDown(makcu::MouseButton::LEFT); }
    void mouse_up()    { m_mouse.mouseUp(makcu::MouseButton::LEFT); }

private:
    makcu::Device      m_mouse;
    bool               m_dma_keys = false;
    std::array<bool, 255> m_prev{};
};

inline InputCombined g_input;
