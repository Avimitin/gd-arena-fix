#include "frame_profile.h"
#include <psapi.h>
#include <dxgi.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <intrin.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <thread>

namespace gd::profile {
namespace {
struct Event {
    const char* name;
    DWORD thread;
    double begin, end;
    uint64_t a, b;
    std::atomic<bool> ready;
};
// Zero-initialized, stable addresses for the lifetime of the pinned plugin.
// No heap allocation, file I/O, or waiting for the collector in a frame.
Event events[131072]{};
std::atomic<unsigned> count{};
std::atomic<DWORD> render_id{};
double origin;

uint64_t micros(double stamp) {
    return uint64_t(stamp * 1e6 + .5);
}
uint64_t ticks(FILETIME time) {
    return (uint64_t(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}
// Keep only this process's engine statistics and dedicated bytes.
struct GpuCounters {
    PDH_HQUERY query{};
    PDH_HCOUNTER engines{}, memory{};
    wchar_t prefix[32]{};
    GpuCounters() {
        swprintf_s(prefix, L"pid_%lu_", GetCurrentProcessId());
        if (PdhOpenQueryW(nullptr, 0, &query) != ERROR_SUCCESS)
            return;
        PdhAddEnglishCounterW(query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &engines);
        PdhAddEnglishCounterW(query, L"\\GPU Process Memory(*)\\Dedicated Usage", 0, &memory);
    }
    ~GpuCounters() {
        if (query)
            PdhCloseQuery(query);
    }
    void read(PDH_HCOUNTER counter, bool usage) {
        DWORD bytes = 0, items = 0;
        if (!counter ||
            PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bytes, &items, nullptr) != PDH_MORE_DATA || !bytes ||
            bytes > 4 * 1024 * 1024)
            return;
        auto storage = std::unique_ptr<BYTE[]>(new (std::nothrow) BYTE[bytes]);
        auto* values = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(storage.get());
        if (!storage || PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bytes, &items, values) != ERROR_SUCCESS)
            return;
        double result = 0, decode = -1;
        bool found = false;
        for (DWORD i = 0; i < items; ++i) {
            const auto& value = values[i].FmtValue;
            if (!values[i].szName || wcsncmp(values[i].szName, prefix, wcslen(prefix)) ||
                (value.CStatus != PDH_CSTATUS_VALID_DATA && value.CStatus != PDH_CSTATUS_NEW_DATA))
                continue;
            found = true;
            if (usage) {
                result = std::max(result, value.doubleValue);
                if (wcsstr(values[i].szName, L"engtype_VideoDecode"))
                    decode = std::max(decode, value.doubleValue);
            } else
                result += value.doubleValue;
        }
        if (found) {
            const auto now = seconds();
            record(usage ? "GPU busy" : "GPU dedicated", now, now, uint64_t(usage ? result * 100 : result));
            if (decode >= 0)
                record("GPU video decode", now, now, uint64_t(decode * 100));
        }
    }
    void sample() {
        if (query && PdhCollectQueryData(query) == ERROR_SUCCESS) {
            read(engines, true);
            read(memory, false);
        }
    }
};
void sample(HANDLE render) {
    FILETIME created, exited, kernel, user;
    const auto process = GetCurrentProcess();
    const auto now = seconds();
    if (GetProcessTimes(process, &created, &exited, &kernel, &user))
        record("Process CPU", now, now, ticks(kernel), ticks(user));
    if (render && GetThreadTimes(render, &created, &exited, &kernel, &user))
        record("Render CPU", now, now, ticks(kernel), ticks(user));
    PROCESS_MEMORY_COUNTERS_EX memory{};
    if (GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory)))
        record("Memory", now, now, memory.WorkingSetSize, memory.PrivateUsage);
    IO_COUNTERS io{};
    if (GetProcessIoCounters(process, &io))
        record("Process IO", now, now, io.ReadTransferCount, io.WriteTransferCount);
}
void machine(FILE* file) {
    // Only fixed hardware fields. No account, computer name or launch arguments.
    auto safe = [](char* text) {
        for (; *text; ++text)
            if (*text < ' ' || *text > '~' || *text == ',' || *text == '"')
                *text = ' ';
    };
    int regs[4]{};
    char brand[49]{};
    __cpuid(regs, int(0x80000000u));
    if (unsigned(regs[0]) >= 0x80000004u)
        for (unsigned i = 0; i < 3; ++i) {
            __cpuid(regs, int(0x80000002u + i));
            memcpy(brand + 16 * i, regs, sizeof(regs));
        }
    safe(brand);
    MEMORYSTATUSEX ram{};
    ram.dwLength = sizeof(ram);
    GlobalMemoryStatusEx(&ram);
    fprintf(file, "0,0,0,CPU %s,%lu,%llu\n", brand, GetActiveProcessorCount(ALL_PROCESSOR_GROUPS),
            ram.ullTotalPhys >> 20);
    char build[32]{};
    DWORD size = sizeof(build);
    if (RegGetValueA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", "CurrentBuildNumber",
                     RRF_RT_REG_SZ, nullptr, build, &size) == ERROR_SUCCESS) {
        safe(build);
        fprintf(file, "0,0,0,Windows build %s,0,0\n", build);
    }
    fprintf(file, "0,0,0,Output,%u,%u\n0,0,0,Animation and smoothing,%u,%u\n", config.width, config.height,
            config.animation_timing, unsigned(config.note_smoothing));
    using Microsoft::WRL::ComPtr;
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
        return;
    for (UINT i = 0; i < 16; ++i) {
        ComPtr<IDXGIAdapter1> adapter;
        if (FAILED(factory->EnumAdapters1(i, &adapter)))
            break;
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter->GetDesc1(&desc)) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE))
            continue;
        char name[256]{};
        WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, name, sizeof(name), nullptr, nullptr);
        safe(name);
        LARGE_INTEGER driver{};
        adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &driver);
        fprintf(file, "0,0,0,GPU %s,%llu,%llu\n", name, uint64_t(desc.DedicatedVideoMemory >> 20),
                uint64_t(driver.QuadPart));
    }
}
void collect(std::filesystem::path marker, std::filesystem::path output, unsigned duration_ms) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    GpuCounters gpu;
    while (!render_id.load())
        Sleep(50);
    const auto tid = render_id.load();
    const HANDLE render = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, tid);
    const auto deadline = origin + duration_ms / 1000.;
    FILETIME utc{};
    GetSystemTimePreciseAsFileTime(&utc);
    const auto anchor = seconds();
    record("UTC", anchor, anchor, ticks(utc));
    unsigned samples = 0;
    while (seconds() < deadline && count.load() < std::size(events)) {
        sample(render);
        if (samples++ % 4 == 0)
            gpu.sample();
        Sleep(250);
    }
    sample(render);
    if (render)
        CloseHandle(render);
    mode.store(Mode::Off);
    const unsigned n = count.load();
    FILE* file = nullptr;
    if (_wfopen_s(&file, output.c_str(), L"wbx") || !file) {
        log("Frame profile: cannot create output, leaving marker for retry");
        return;
    }
    unsigned saved = 0;
    fprintf(file, "start_us,end_us,tid,event,a,b\n%llu,%llu,%lu,Session,%lu,%u\n", micros(origin), micros(seconds()),
            tid, GetCurrentProcessId(), config.refresh);
    machine(file);
    for (unsigned i = 0; i < std::min<size_t>(n, std::size(events)); ++i) {
        const auto& e = events[i];
        // A producer preempted at cutoff may still be filling its own slot.
        if (!e.ready.load())
            continue;
        fprintf(file, "%llu,%llu,%lu,%s,%llu,%llu\n", micros(e.begin), micros(e.end), e.thread, e.name, e.a, e.b);
        ++saved;
    }
    fprintf(file, "0,0,0,End,%u,%u\n", saved, n - saved);
    const bool failed = ferror(file) != 0;
    if (fclose(file) != 0 || failed) {
        log("Frame profile: write failed, leaving marker for retry");
        return;
    }
    // Consume only the empty request file. A nonempty file is never a request.
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (GetFileAttributesExW(marker.c_str(), GetFileExInfoStandard, &info) && !info.nFileSizeLow && !info.nFileSizeHigh)
        DeleteFileW(marker.c_str());
    log("Frame profile: %u events, %u dropped, %ls", saved, n - saved, output.c_str());
}
} // namespace

bool requested(const wchar_t* ini) noexcept {
    try {
        const auto marker = std::filesystem::path(ini).replace_extension(L".profile-once");
        WIN32_FILE_ATTRIBUTE_DATA info{};
        return GetFileAttributesExW(marker.c_str(), GetFileExInfoStandard, &info) &&
               !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
               !info.nFileSizeLow && !info.nFileSizeHigh;
    } catch (...) {
        return false;
    }
}
void arm(const wchar_t* ini, unsigned duration_ms) noexcept {
    if (!requested(ini))
        return;
    try {
        auto marker = std::filesystem::path(ini).replace_extension(L".profile-once");
        auto output = std::filesystem::path(ini).replace_extension(
            L".profile-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()) + L".csv");
        std::thread(collect, marker, output, duration_ms).detach();
        mode.store(Mode::Armed);
        log("Frame profile: armed for %u ms at gameplay entry", duration_ms);
    } catch (...) {
        log("Frame profile: could not start collector");
    }
}
void gameplay() {
    if (mode.load() != Mode::Armed)
        return;
    origin = seconds();
    mode.store(Mode::Recording);
    render_id.store(GetCurrentThreadId());
}
void record(const char* name, double begin, double end, uint64_t a, uint64_t b) {
    if (!recording() || !begin)
        return;
    const auto index = count.fetch_add(1, std::memory_order_relaxed);
    if (index >= std::size(events))
        return;
    auto& e = events[index];
    e.name = name;
    e.thread = GetCurrentThreadId();
    e.begin = begin;
    e.end = end;
    e.a = a;
    e.b = b;
    e.ready.store(true);
}
void presented(double done) {
    if (!recording())
        return;
    ULONG64 cycles{};
    QueryThreadCycleTime(GetCurrentThread(), &cycles);
    record("Presented", done, done, cycles);
}
} // namespace gd::profile
