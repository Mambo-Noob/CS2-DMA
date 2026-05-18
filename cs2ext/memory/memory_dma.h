#pragma once
#include <Windows.h>
// vmmdll.h uses NTSTATUS but Windows.h alone doesn't define it.
// winternl.h conflicts with DMALibrary's nt/structs.h, so define it here only if needed.
#ifndef _WINTERNL_
typedef LONG NTSTATUS;
#endif
#include <string>
#include "imemory.h"
#include "Memory/Memory.h"

// IMemory implementation wrapping the metics DMA library (vmmdll/FPGA).
// Exposes scatter_* helpers so entity_reader can batch reads per frame.
class MemoryDMA : public IMemory {
public:
    bool attach(const wchar_t* process_name) override {
        int n = WideCharToMultiByte(CP_UTF8, 0, process_name, -1, nullptr, 0, nullptr, nullptr);
        std::string name(static_cast<size_t>(n - 1), '\0');
        WideCharToMultiByte(CP_UTF8, 0, process_name, -1, name.data(), n, nullptr, nullptr);

        if (!mem.Init(name, true)) {
            printf("[-] DMA init failed for '%s'\n", name.c_str());
            return false;
        }
        m_pid = mem.GetPidFromName(name);
        if (!m_pid) {
            printf("[-] DMA: process '%s' not found\n", name.c_str());
            return false;
        }

        m_modules.client           = mem.GetBaseDaddy("client.dll");
        m_modules.client_size      = mem.GetBaseSize("client.dll");
        m_modules.engine2          = mem.GetBaseDaddy("engine2.dll");
        m_modules.engine2_size     = mem.GetBaseSize("engine2.dll");
        m_modules.tier0            = mem.GetBaseDaddy("tier0.dll");
        m_modules.tier0_size       = mem.GetBaseSize("tier0.dll");
        m_modules.schemasystem      = mem.GetBaseDaddy("schemasystem.dll");
        m_modules.schemasystem_size = mem.GetBaseSize("schemasystem.dll");
        m_modules.vphysics2         = mem.GetBaseDaddy("vphysics2.dll");
        m_modules.vphysics2_size    = mem.GetBaseSize("vphysics2.dll");

        if (!m_modules.client) {
            printf("[-] client.dll not found in process\n");
            return false;
        }
        return true;
    }

    void close() override {}

    bool read_raw(uintptr_t address, void* buffer, size_t size) const override {
        return mem.Read(address, buffer, size);
    }

    uintptr_t get_client_base() const override { return m_modules.client; }
    DWORD     get_pid()         const override { return static_cast<DWORD>(m_pid); }

    // ---- Scatter read API ----
    VMMDLL_SCATTER_HANDLE scatter_create() const {
        return mem.CreateScatterHandle();
    }
    void scatter_close(VMMDLL_SCATTER_HANDLE h) const {
        mem.CloseScatterHandle(h);
    }
    void scatter_exec(VMMDLL_SCATTER_HANDLE h) const {
        mem.ExecuteReadScatter(h);
    }
    void scatter_prep(VMMDLL_SCATTER_HANDLE h, uint64_t addr, void* buf, size_t sz) const {
        mem.AddScatterReadRequest(h, addr, buf, sz);
    }
    template<typename T>
    void scatter_prep(VMMDLL_SCATTER_HANDLE h, uint64_t addr, T* out) const {
        mem.AddScatterReadRequest<T>(h, addr, out);
    }

private:
    int m_pid = 0;
};
