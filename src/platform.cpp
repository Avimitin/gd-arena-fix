#include "mod.h"
#include "fast_login.h"
#include "frame_profile.h"
#include "guitar_two_player.h"
#include "inline_hook.h"
#include "navigation.h"
#include "routing_present.h"
#include "startup.h"
#include <algorithm>
#include <atomic>
#include <bcrypt.h>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <dxgi.h>
#include <filesystem>
#include <fstream>
#include <future>
#include <intrin.h>
#include <memory>
#include <mutex>
#include <pdh.h>
#include <pdhmsg.h>
#include <psapi.h>
#include <share.h>
#include <stdexcept>
#include <thread>
#include <wrl/client.h>

#define WHEN(c, ...) ((void)((c) && ((__VA_ARGS__), 1)))
#define FN(sig, ...)                                                                                                   \
    sig {                                                                                                              \
        __VA_ARGS__;                                                                                                   \
    }
#define HK(name, sig, ...) constexpr auto name = +[] sig { __VA_ARGS__; }

namespace gd {
Config config;
HMODULE self = nullptr, game = nullptr;
static std::mutex log_mutex;

FN(
    void log(const char* fmt, ...), char text[2048]; va_list args; va_start(args, fmt);
    vsnprintf_s(text, sizeof(text), _TRUNCATE, fmt, args); va_end(args); const double ts = seconds(); {
        std::lock_guard<std::mutex> g(log_mutex);
        static FILE* f = [] {
            wchar_t path[MAX_PATH];
            GetModuleFileNameW(self, path, MAX_PATH);
            auto* sl = wcsrchr(path, L'\\');
            return WHEN(sl, sl[1] = 0), wcscat_s(path, L"gd-arena-fix.log"), _wfsopen(path, L"w", _SH_DENYNO);
        }();
        WHEN(f, (fprintf(f, "[%.6f] %s\n", ts, text), fflush(f)));
    } OutputDebugStringA(text))
FN(
    double seconds(), static const double inv =
                          [] {
                              LARGE_INTEGER v;
                              return QueryPerformanceFrequency(&v), 1.0 / double(v.QuadPart);
                          }();
    LARGE_INTEGER v; QueryPerformanceCounter(&v); return double(v.QuadPart) * inv)
FN(bool write_memory(void* dst, const void* src, size_t sz), DWORD prot, ign;
   return VirtualProtect(dst, sz, PAGE_EXECUTE_READWRITE, &prot) &&
          (memcpy(dst, src, sz), FlushInstructionCache(GetCurrentProcess(), dst, sz),
           VirtualProtect(dst, sz, prot, &ign) != FALSE))
FN(
    static void** find_import(HMODULE mod, const char* name, const char* dll, unsigned ord),
    auto* base = reinterpret_cast<uint8_t*>(mod);
    if (!base || reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const auto dir = (nt->Signature == IMAGE_NT_SIGNATURE && nt->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC)
                         ? nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT]
                         : IMAGE_DATA_DIRECTORY{};
    for (auto* d = dir.VirtualAddress ? reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress) : nullptr;
         d && d->Name; ++d) {
        if ((dll && _stricmp(reinterpret_cast<const char*>(base + d->Name), dll)) || !d->OriginalFirstThunk)
            continue;
        auto *nms = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + d->OriginalFirstThunk),
             *sl = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + d->FirstThunk);
        for (; nms->u1.AddressOfData; ++nms, ++sl)
            if (IMAGE_SNAP_BY_ORDINAL64(nms->u1.Ordinal)
                    ? (!name && IMAGE_ORDINAL64(nms->u1.Ordinal) == ord)
                    : (name && !strcmp(reinterpret_cast<const char*>(
                                           reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + nms->u1.AddressOfData)->Name),
                                       name)))
                return reinterpret_cast<void**>(&sl->u1.Function);
    } return nullptr)
FN(void** import_slot(HMODULE mod, const char* name), return find_import(mod, name, nullptr, 0))
FN(void** import_ordinal(HMODULE mod, const char* dll, unsigned ord), return find_import(mod, nullptr, dll, ord))

FN(
    std::string sha256_file(const wchar_t* path),
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {}; BCRYPT_HASH_HANDLE h = nullptr; std::string res;
    if (BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &h, nullptr, 0, nullptr, 0, 0) >= 0) {
        uint8_t buf[65536], dig[32];
        DWORD rd = 0;
        bool ok = true;
        while ((ok = ReadFile(f, buf, sizeof(buf), &rd, nullptr) != FALSE) && rd)
            if (BCryptHashData(h, buf, rd, 0) < 0 && !(ok = false))
                break;
        if (ok && BCryptFinishHash(h, dig, sizeof(dig), 0) >= 0) {
            char hex[65];
            for (size_t i = 0; i < 32; ++i)
                sprintf_s(hex + i * 2, 3, "%02x", dig[i]);
            res = hex;
        }
        BCryptDestroyHash(h);
    } CloseHandle(f);
    return res)
FN(static bool read_meta(HMODULE mod, size_t off, auto& out), SIZE_T sz = 0;
   return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const uint8_t*>(mod) + off, &out, sizeof(out), &sz) &&
          sz == sizeof(out))
FN(
    bool validate_game(HMODULE mod), target::selected = nullptr; IMAGE_DOS_HEADER dos{}; IMAGE_NT_HEADERS64 nt{};
    if (!mod || !read_meta(mod, 0, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < LONG(sizeof(dos)) ||
        dos.e_lfanew >= 4096 || !read_meta(mod, dos.e_lfanew, nt) || nt.Signature != IMAGE_NT_SIGNATURE ||
        nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 || !(nt.FileHeader.Characteristics & IMAGE_FILE_DLL) ||
        nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
        nt.FileHeader.SizeOfOptionalHeader != sizeof(IMAGE_OPTIONAL_HEADER64)) return false;
    const target::Profile* match = nullptr;
    for (const auto* p : target::supported) {
        const auto& b = p->build;
        const auto& opt = nt.OptionalHeader;
        size_t off = size_t(dos.e_lfanew) + sizeof(nt);
        if (opt.SizeOfCode != b.code_size || opt.AddressOfEntryPoint != b.entrypoint ||
            opt.SizeOfImage != b.image_size || nt.FileHeader.NumberOfSections != b.sections.size() ||
            off + b.sections.size() * sizeof(IMAGE_SECTION_HEADER) > opt.SizeOfHeaders ||
            opt.SizeOfHeaders > b.sections.front().rva)
            continue;
        bool ok = true;
        for (const auto& lay : b.sections) {
            IMAGE_SECTION_HEADER sec{};
            ok = ok && read_meta(mod, off, sec) && sec.VirtualAddress == lay.rva &&
                 sec.Misc.VirtualSize == lay.virtual_size && sec.Characteristics == lay.characteristics;
            off += sizeof(sec);
        }
        std::array<uint8_t, 24> cv{};
        const auto base = reinterpret_cast<uintptr_t>(mod);
        if (!ok || !read_meta(mod, b.codeview_rva, cv) || cv != b.codeview_id ||
            reinterpret_cast<uintptr_t>(GetProcAddress(mod, "dll_entry_init")) != base + b.avs_init ||
            reinterpret_cast<uintptr_t>(GetProcAddress(mod, "dll_entry_main")) != base + b.avs_main)
            continue;
        if (match)
            return false;
        match = p;
    } return (target::selected = match)
        ? (log("gdxg.dll loaded build: %s (PE layout, CodeView ID and AVS entry points verified)", match->name), true)
        : false)

struct Table {
    void** address;
    std::unique_ptr<void*[]> original;
    size_t count;
};
struct TableEntry {
    void **address = nullptr, **original = nullptr;
    size_t count = 0;
};
static std::vector<Table> tables;
static std::mutex tables_mutex;
static TableEntry fast_tables[8];
static std::atomic<size_t> fast_table_count{0};
static thread_local TableEntry tls_mru, tls_cache[8];
FN(static size_t cache_slot(void** p) noexcept, const auto v = reinterpret_cast<uintptr_t>(p);
   return ((v >> 6) ^ (v >> 11) ^ (v >> 16)) & 7)
FN(
    void hook_method(void* obj, size_t cnt, size_t idx, void* repl), std::lock_guard<std::mutex> g(tables_mutex);
    auto* cur = *reinterpret_cast<void***>(obj);
    if (std::none_of(tables.begin(), tables.end(), [=](auto& t) { return t.address == cur; })) {
        Table tbl{cur, std::make_unique<void*[]>(cnt), cnt};
        memcpy(tbl.original.get(), cur, cnt * sizeof(void*));
        const size_t n = fast_table_count.load(std::memory_order_relaxed);
        WHEN(n < 8, (fast_tables[n] = {cur, tbl.original.get(), cnt},
                     fast_table_count.store(n + 1, std::memory_order_release)));
        tables.push_back(std::move(tbl));
    } WHEN(!write_memory(cur + idx, &repl, sizeof(repl)), throw std::runtime_error("cannot write COM method slot")))
__declspec(noinline) static void* lookup_original_slow(void** cur, size_t idx) {
    for (size_t i = 0, n = fast_table_count.load(std::memory_order_acquire); i < n; ++i)
        if (fast_tables[i].address == cur)
            return idx >= fast_tables[i].count
                       ? cur[idx]
                       : (tls_mru = tls_cache[cache_slot(cur)] = fast_tables[i], fast_tables[i].original[idx]);
    std::lock_guard<std::mutex> g(tables_mutex);
    for (auto& t : tables)
        if (t.address == cur)
            return idx >= t.count ? cur[idx]
                                  : (tls_mru = tls_cache[cache_slot(cur)] = {t.address, t.original.get(), t.count},
                                     t.original[idx]);
    return cur[idx];
}
FN(void* original_method(void* obj, size_t idx), auto* cur = *reinterpret_cast<void***>(obj);
   if (tls_mru.address == cur && idx < tls_mru.count) return tls_mru.original[idx];
   const auto& sl = tls_cache[cache_slot(cur)];
   return (sl.address == cur && idx < sl.count) ? sl.original[idx] : lookup_original_slow(cur, idx))

FN(
    void require_disjoint_patches(std::vector<PatchRange> ranges),
    std::sort(ranges.begin(), ranges.end(), [](const auto& a, const auto& b) { return a.address < b.address; });
    for (size_t i = 0; i < ranges.size(); ++i) {
        WHEN(!ranges[i].size || ranges[i].size > UINTPTR_MAX - ranges[i].address,
             throw std::runtime_error("invalid patch range"));
        if (i && ranges[i].address - ranges[i - 1].address < ranges[i - 1].size) {
            char msg[128];
            snprintf(msg, sizeof(msg), "overlapping patches at %llX and %llX; no patches installed",
                     static_cast<unsigned long long>(ranges[i - 1].address),
                     static_cast<unsigned long long>(ranges[i].address));
            throw std::runtime_error(msg);
        }
    })
static_assert(offsetof(InlineContext, rax) == 104 && offsetof(InlineContext, ip) == 128);
extern "C" void gd_inline_shim();
FN(extern "C" void gd_inline_dispatch(InlineContext* ctx), const auto* d = reinterpret_cast<const uintptr_t*>(ctx->ip);
   ctx->ip = d[1]; current_inline_param = d[3]; reinterpret_cast<InlineHandler>(d[2])(*ctx))
namespace {
constexpr size_t slab_bytes = 65536, slot_bytes = 64;
struct BridgeSlab {
    uint8_t* base = nullptr;
    size_t used = 0, refs = 0;
};
std::mutex slab_mutex;
std::vector<BridgeSlab> slabs;
FN(
    uint8_t* alloc_near_page(uintptr_t center, size_t sz), SYSTEM_INFO si; GetSystemInfo(&si);
    const uintptr_t g = si.dwAllocationGranularity, lo = center > 0x70000000 ? center - 0x70000000 : g,
    hi = center + 0x70000000;
    MEMORY_BASIC_INFORMATION mbi{};
    for (uintptr_t cur = lo, next = 0; cur < hi && VirtualQuery(reinterpret_cast<void*>(cur), &mbi, sizeof(mbi));
         cur = next) {
        next = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        const uintptr_t al = (cur + g - 1) & ~(g - 1);
        if (mbi.State == MEM_FREE && al + sz <= next && al < hi)
            if (auto* p = static_cast<uint8_t*>(
                    VirtualAlloc(reinterpret_cast<void*>(al), sz, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READ)))
                return p;
        if (next <= cur)
            break;
    } return nullptr)
} // namespace

FN(
    void* allocate_code_near(void* tgt, const void* code, size_t bytes),
    WHEN(bytes > slot_bytes, throw std::runtime_error("bridge stub exceeds slot capacity"));
    const uintptr_t c = reinterpret_cast<uintptr_t>(tgt); std::lock_guard<std::mutex> g(slab_mutex);
    BridgeSlab* ch = nullptr; for (auto& s : slabs) if (!ch && s.used + slot_bytes <= slab_bytes) {
        const auto d = reinterpret_cast<intptr_t>(s.base + s.used) - static_cast<intptr_t>(c + 5);
        WHEN(d >= INT32_MIN && d <= INT32_MAX, ch = &s);
    } if (!ch) {
        auto* base = alloc_near_page(c, slab_bytes);
        WHEN(!base, throw std::runtime_error("cannot allocate inline bridge in branch range"));
        slabs.push_back({base, 0, 0}), ch = &slabs.back();
    } uint8_t* sl = ch->base + ch->used;
    WHEN(!write_memory(sl, code, bytes), throw std::runtime_error("cannot write inline bridge"));
    ch->used += slot_bytes; ++ch->refs; return sl)
FN(void FreeBridge::operator()(void* p) const, if (!p) return; std::lock_guard<std::mutex> g(slab_mutex);
   const auto a = reinterpret_cast<uintptr_t>(p);
   for (auto it = slabs.begin(); it != slabs.end();
        ++it) if (const auto b = reinterpret_cast<uintptr_t>(it->base);
                  a >= b && a < b + slab_bytes) return WHEN(it->refs && --it->refs == 0,
                                                            (VirtualFree(it->base, 0, MEM_RELEASE), slabs.erase(it)));
   VirtualFree(p, 0, MEM_RELEASE))
FN(InlineBridge prepare_inline_hook(const InlineHook& h), const auto& s = *h.site;
   WHEN(s.signature.length < 5,
        throw std::runtime_error("inline hook must cover complete instructions totaling at least five bytes"));
   void* tgt = at(s.address);
   WHEN(memcmp(tgt, s.signature.storage.data(), s.signature.length),
        throw std::runtime_error("inline hook instructions differ from selected game profile"));
   const uintptr_t c = reinterpret_cast<uintptr_t>(tgt); uint8_t code[38]{0xff, 0x15, 0, 0, 0, 0};
   const uintptr_t words[]{reinterpret_cast<uintptr_t>(&gd_inline_shim), c + s.signature.length,
                           reinterpret_cast<uintptr_t>(h.handler), h.param};
   memcpy(code + 6, words, sizeof(words)); InlineBridge br;
   br.memory.reset(allocate_code_near(tgt, code, sizeof(code))); br.replacement.assign(s.signature.length, 0x90);
   br.replacement[0] = 0xe9;
   const auto disp = reinterpret_cast<intptr_t>(br.memory.get()) - static_cast<intptr_t>(c + 5);
   WHEN(disp < INT32_MIN || disp > INT32_MAX, throw std::runtime_error("inline bridge outside branch range"));
   const auto rel = static_cast<int32_t>(disp); memcpy(br.replacement.data() + 1, &rel, 4); return br)

namespace profile {
namespace {
struct Event {
    const char* name;
    DWORD thread;
    double begin, end;
    uint64_t a, b;
    std::atomic<bool> ready;
} events[131072]{};
std::atomic<unsigned> count{};
std::atomic<DWORD> render_id{};
double origin;
FN(uint64_t micros(double s), return uint64_t(s * 1e6 + .5))
FN(uint64_t ticks(FILETIME t), return (uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime)
struct GpuCounters {
    PDH_HQUERY query{};
    PDH_HCOUNTER engines{}, mem{};
    wchar_t pfx[32]{};
    FN(GpuCounters(), swprintf_s(pfx, L"pid_%lu_", GetCurrentProcessId());
       WHEN(PdhOpenQueryW(nullptr, 0, &query) == ERROR_SUCCESS,
            (PdhAddEnglishCounterW(query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &engines),
             PdhAddEnglishCounterW(query, L"\\GPU Process Memory(*)\\Dedicated Usage", 0, &mem))))
    FN(~GpuCounters(), WHEN(query, PdhCloseQuery(query)))
    FN(
        void read(PDH_HCOUNTER ctr, bool usage), DWORD bytes = 0, items = 0;
        if (!ctr || PdhGetFormattedCounterArrayW(ctr, PDH_FMT_DOUBLE, &bytes, &items, nullptr) != PDH_MORE_DATA ||
            !bytes || bytes > 4 * 1024 * 1024) return;
        auto buf = std::unique_ptr<BYTE[]>(new (std::nothrow) BYTE[bytes]);
        auto* vals = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buf.get());
        if (!buf || PdhGetFormattedCounterArrayW(ctr, PDH_FMT_DOUBLE, &bytes, &items, vals) != ERROR_SUCCESS) return;
        double res = 0, dec = -1; bool found = false; const size_t plen = wcslen(pfx);
        for (DWORD i = 0; i < items; ++i) {
            const auto& v = vals[i].FmtValue;
            if (!vals[i].szName || wcsncmp(vals[i].szName, pfx, plen) ||
                (v.CStatus != PDH_CSTATUS_VALID_DATA && v.CStatus != PDH_CSTATUS_NEW_DATA))
                continue;
            found = true;
            usage ? (res = std::max(res, v.doubleValue),
                     WHEN(wcsstr(vals[i].szName, L"engtype_VideoDecode"), dec = std::max(dec, v.doubleValue)))
                  : (void)(res += v.doubleValue);
        } const auto now = found ? seconds() : 0.0;
        WHEN(found, (record(usage ? "GPU busy" : "GPU dedicated", now, now, uint64_t(usage ? res * 100 : res)),
                     WHEN(dec >= 0, record("GPU video decode", now, now, uint64_t(dec * 100))))))
};
FN(void sample_proc(HANDLE render), FILETIME cr, ex, kr, us; const auto proc = GetCurrentProcess();
   const auto now = seconds();
   WHEN(GetProcessTimes(proc, &cr, &ex, &kr, &us), record("Process CPU", now, now, ticks(kr), ticks(us)));
   WHEN(render && GetThreadTimes(render, &cr, &ex, &kr, &us), record("Render CPU", now, now, ticks(kr), ticks(us)));
   PROCESS_MEMORY_COUNTERS_EX mc{};
   WHEN(GetProcessMemoryInfo(proc, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&mc), sizeof(mc)),
        record("Memory", now, now, mc.WorkingSetSize, mc.PrivateUsage));
   IO_COUNTERS io{};
   WHEN(GetProcessIoCounters(proc, &io), record("Process IO", now, now, io.ReadTransferCount, io.WriteTransferCount)))
FN(
    void write_machine(FILE* f), auto safe =
                                     [](char* s) {
                                         for (; *s; ++s)
                                             *s = (*s < ' ' || *s > '~' || *s == ',' || *s == '"') ? ' ' : *s;
                                     };
    int regs[4]{}; char brand[49]{}, build[32]{}; __cpuid(regs, int(0x80000000u));
    for (unsigned i = 0; unsigned(regs[0]) >= 0x80000004u && i < 3; ++i) __cpuid(regs, int(0x80000002u + i)),
    memcpy(brand + 16 * i, regs, 16);
    safe(brand); MEMORYSTATUSEX ram{sizeof(ram)}; GlobalMemoryStatusEx(&ram);
    fprintf(f, "0,0,0,CPU %s,%lu,%llu\n", brand, GetActiveProcessorCount(ALL_PROCESSOR_GROUPS), ram.ullTotalPhys >> 20);
    DWORD sz = sizeof(build);
    WHEN(RegGetValueA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", "CurrentBuildNumber",
                      RRF_RT_REG_SZ, nullptr, build, &sz) == ERROR_SUCCESS,
         (safe(build), fprintf(f, "0,0,0,Windows build %s,0,0\n", build)));
    fprintf(f, "0,0,0,Output,%u,%u\n0,0,0,Animation and smoothing,%u,%u\n", config.width, config.height,
            config.animation_timing, unsigned(config.note_smoothing));
    Microsoft::WRL::ComPtr<IDXGIFactory1> fac; Microsoft::WRL::ComPtr<IDXGIAdapter1> ad;
    for (UINT i = 0; SUCCEEDED(i ? S_OK : CreateDXGIFactory1(IID_PPV_ARGS(&fac))) && fac && i < 16 &&
                     SUCCEEDED(fac->EnumAdapters1(i, &ad));
         ++i, ad.Reset()) {
        DXGI_ADAPTER_DESC1 d{};
        if (SUCCEEDED(ad->GetDesc1(&d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
            char nm[256]{};
            WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, nm, sizeof(nm), nullptr, nullptr), safe(nm);
            LARGE_INTEGER drv{};
            ad->CheckInterfaceSupport(__uuidof(IDXGIDevice), &drv);
            fprintf(f, "0,0,0,GPU %s,%llu,%llu\n", nm, uint64_t(d.DedicatedVideoMemory >> 20), uint64_t(drv.QuadPart));
        }
    })
FN(
    void collect(std::filesystem::path marker, std::filesystem::path out, unsigned dur_ms),
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    GpuCounters gpu; while (!render_id.load()) Sleep(50); const auto tid = render_id.load();
    const HANDLE render = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, tid);
    const auto dl = origin + dur_ms / 1000.; FILETIME utc{}; GetSystemTimePreciseAsFileTime(&utc);
    const auto anc = seconds(); record("UTC", anc, anc, ticks(utc));
    for (unsigned s = 0; seconds() < dl && count.load() < std::size(events); Sleep(250)) sample_proc(render),
    WHEN(s++ % 4 == 0 && gpu.query && PdhCollectQueryData(gpu.query) == ERROR_SUCCESS,
         (gpu.read(gpu.engines, true), gpu.read(gpu.mem, false)));
    sample_proc(render); WHEN(render, CloseHandle(render)); mode.store(Mode::Off); const unsigned n = count.load();
    FILE* f = nullptr; if (_wfopen_s(&f, out.c_str(), L"wbx") ||
                           !f) return log("Frame profile: cannot create output, leaving marker for retry");
    unsigned saved = 0; fprintf(f, "start_us,end_us,tid,event,a,b\n%llu,%llu,%lu,Session,%lu,%u\n", micros(origin),
                                micros(seconds()), tid, GetCurrentProcessId(), config.refresh);
    write_machine(f); for (unsigned i = 0; i < std::min<size_t>(n, std::size(events)); ++i) {
        const auto& e = events[i];
        WHEN(e.ready.load(),
             (fprintf(f, "%llu,%llu,%lu,%s,%llu,%llu\n", micros(e.begin), micros(e.end), e.thread, e.name, e.a, e.b),
              ++saved));
    } fprintf(f, "0,0,0,End,%u,%u\n", saved, n - saved);
    const bool err = ferror(f) != 0;
    if (fclose(f) != 0 || err) return log("Frame profile: write failed, leaving marker for retry");
    WIN32_FILE_ATTRIBUTE_DATA info{}; WHEN(GetFileAttributesExW(marker.c_str(), GetFileExInfoStandard, &info) &&
                                               !info.nFileSizeLow && !info.nFileSizeHigh,
                                           DeleteFileW(marker.c_str()));
    log("Frame profile: %u events, %u dropped, %ls", saved, n - saved, out.c_str()))
} // namespace

FN(
    bool requested(const wchar_t* ini) noexcept,
    try {
        WIN32_FILE_ATTRIBUTE_DATA info{};
        const auto m = std::filesystem::path(ini).replace_extension(L".profile-once");
        return GetFileAttributesExW(m.c_str(), GetFileExInfoStandard, &info) &&
               !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
               !info.nFileSizeLow && !info.nFileSizeHigh;
    } catch (...) { return false; })
FN(
    void arm(const wchar_t* ini, unsigned dur_ms) noexcept, if (!requested(ini)) return; try {
        auto p = std::filesystem::path(ini);
        std::thread(collect, p.replace_extension(L".profile-once"),
                    std::filesystem::path(ini).replace_extension(L".profile-" + std::to_wstring(GetCurrentProcessId()) +
                                                                 L"-" + std::to_wstring(GetTickCount64()) + L".csv"),
                    dur_ms)
            .detach();
        mode.store(Mode::Armed), log("Frame profile: armed for %u ms at gameplay entry", dur_ms);
    } catch (...) { log("Frame profile: could not start collector"); })
FN(void gameplay(), WHEN(mode.load() == Mode::Armed,
                         (origin = seconds(), mode.store(Mode::Recording), render_id.store(GetCurrentThreadId()))))
FN(
    void record(const char* name, double b, double e, uint64_t a, uint64_t arg_b),
    if (recording() && b) if (const auto idx = count.fetch_add(1, std::memory_order_relaxed); idx < std::size(events)) {
        auto& ev = events[idx];
        ev.name = name, ev.thread = GetCurrentThreadId(), ev.begin = b, ev.end = e, ev.a = a, ev.b = arg_b;
        ev.ready.store(true);
    })
FN(void presented(double done), ULONG64 cyc{};
   WHEN(recording(), (QueryThreadCycleTime(GetCurrentThread(), &cyc), record("Presented", done, done, cyc))))
} // namespace profile

namespace startup {
namespace {
namespace LS = target::layout::startup;
namespace fs = std::filesystem;
using Digest = std::array<uint8_t, 32>;
FN(bool valid_glyph(const Glyph& g), const auto& m = g.metrics;
   return g.font && g.character <= 65535 && m.gmBlackBoxX <= 512 && m.gmBlackBoxY <= 512 &&
          m.gmptGlyphOrigin.x >= -512 && m.gmptGlyphOrigin.x <= 512 && m.gmptGlyphOrigin.y >= -512 &&
          m.gmptGlyphOrigin.y <= 512 && m.gmCellIncX >= -512 && m.gmCellIncX <= 512 && m.gmCellIncY >= -512 &&
          m.gmCellIncY <= 512 && g.bytes == ((m.gmBlackBoxX + 3u) & ~3u) * m.gmBlackBoxY)
FN(bool digest(std::span<const uint8_t> d, Digest& out),
   return BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, const_cast<PUCHAR>(d.data()), ULONG(d.size()), out.data(),
                     ULONG(out.size())) >= 0)
struct Cache {
    struct FaceSlot {
        HDC dc{};
        HGDIOBJ face{};
        uint64_t font{};
    };
    Glyphs glyphs;
    fs::path path;
    std::array<FaceSlot, 4> faces{};
    size_t next_face{};
    unsigned hits{}, added{}, misses{};
    bool disabled{};
    FN(void open(), wchar_t root[MAX_PATH]; const auto len = GetEnvironmentVariableW(L"LOCALAPPDATA", root, MAX_PATH);
       if (!len || len >= MAX_PATH || !fs::path(root).is_absolute()) return;
       path = fs::path(root) / L"gd-arena-fix" / L"glyphs-v1.bin";
       std::ifstream f(path, std::ios::binary | std::ios::ate); const auto sz = f ? std::streamoff(f.tellg()) : 0;
       Digest saved{}, actual{};
       if (sz <= std::streamoff(saved.size()) || sz > std::streamoff(Glyphs::limit + saved.size())) return;
       std::vector<uint8_t> buf(size_t(sz) - saved.size()); f.seekg(0);
       WHEN(f.read(reinterpret_cast<char*>(saved.data()), saved.size()) &&
                f.read(reinterpret_cast<char*>(buf.data()), buf.size()) && digest(buf, actual) && saved == actual,
            glyphs.decode(std::move(buf))))
    FN(void save(), Digest hash{};
       auto buf = (!disabled && added && !path.empty()) ? glyphs.bytes() : std::span<const uint8_t>{};
       if (buf.empty() || !digest(buf, hash)) return; fs::create_directories(path.parent_path());
       const auto tmp = path.wstring() + L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
       const HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
       if (f == INVALID_HANDLE_VALUE) return; DWORD wr = 0;
       const bool ok = WriteFile(f, hash.data(), DWORD(hash.size()), &wr, nullptr) && wr == hash.size() &&
                       WriteFile(f, buf.data(), DWORD(buf.size()), &wr, nullptr) && wr == buf.size();
       CloseHandle(f);
       WHEN(!ok || !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING), DeleteFileW(tmp.c_str())))
    FN(
        uint64_t identify(HDC hdc), const auto cur = GetCurrentObject(hdc, OBJ_FONT); if (!cur) return 0;
        for (const auto& s : faces) if (s.dc == hdc && s.face == cur) return s.font; struct {
            LOGFONTW desc;
            UINT cp;
            int dx, dy;
            BYTE head[54];
        } id{};
        uint64_t font = 0; Digest hash{};
        WHEN(GetObjectW(cur, sizeof(id.desc), &id.desc) == sizeof(id.desc) &&
                 GetFontData(hdc, 0x64616568, 0, id.head, sizeof(id.head)) == sizeof(id.head),
             (id.cp = GetACP(), id.dx = GetDeviceCaps(hdc, LOGPIXELSX), id.dy = GetDeviceCaps(hdc, LOGPIXELSY),
              WHEN(digest({reinterpret_cast<const uint8_t*>(&id), sizeof(id)}, hash),
                   memcpy(&font, hash.data(), sizeof(font)))));
        faces[next_face++ & 3] = {hdc, cur, font}; return font)
};
void*(__fastcall* original_fonts)();
thread_local Cache* active_cache{};
using Prepare = std::packaged_task<Cache()>;
thread_local std::future<Cache> prepared;
FN(void CALLBACK prepare_cache(PTP_CALLBACK_INSTANCE, void* ctx),
   (*std::unique_ptr<Prepare>(static_cast<Prepare*>(ctx)))())
FN(
    void prefetch_fonts(), if (original_fonts && !prepared.valid()) try {
        auto task = std::make_unique<Prepare>([] {
            Cache c;
            c.open();
            return c;
        });
        auto fut = task->get_future();
        WHEN(TrySubmitThreadpoolCallback(prepare_cache, task.get(), nullptr),
             (task.release(), prepared = std::move(fut)));
    } catch (...){})
HK(
    init_fonts, ()->void*,
    if (active_cache || *static_cast<int*>(at(target::get().startup_machine_stage)) != 8) return original_fonts();
    Cache cache; const auto t0 = seconds(); try {
        prepared.valid() ? (void)(cache = prepared.get()) : cache.open();
    } catch (...) { cache.disabled = true; } struct Scope{FN(~Scope(), active_cache = nullptr)} scope;
    active_cache = &cache; auto* res = original_fonts(); active_cache = nullptr; try { cache.save(); } catch (...) {
        log("Font cache write failed, keeping native glyphs");
    } log("Startup fonts: %u cached calls, %u native calls, %u new glyphs, %zu bytes, %.3f s", cache.hits, cache.misses,
          cache.added, cache.glyphs.bytes().size(), seconds() - t0);
    return res);
HK(
    outline, (InlineContext & c), const auto* stk = reinterpret_cast<const uintptr_t*>(c.native_rsp());
    auto dc = reinterpret_cast<HDC>(c.rcx); auto* met = reinterpret_cast<GLYPHMETRICS*>(c.r9);
    const DWORD sz = DWORD(stk[4]); auto* px = reinterpret_cast<void*>(stk[5]);
    const auto* mat = reinterpret_cast<const MAT2*>(stk[6]); static constexpr MAT2 id{{0, 1}, {0, 0}, {0, 0}, {0, 1}};
    auto* cache = active_cache; GlyphKey key{}; DWORD res = 0;
    if (cache && !cache->disabled && met && c.r8 == GGO_GRAY8_BITMAP && mat && !memcmp(mat, &id, sizeof(id))) {
        key = {cache->identify(dc), uint32_t(c.rdx)};
        if (key.font && cache->glyphs.get(key, *met, sz, px, res))
            return ++cache->hits, (void)(c.rax = res);
    } c.rax = res = (*static_cast<decltype(&GetGlyphOutlineA)*>(at(target::get().glyph_import)))(dc, UINT(c.rdx),
                                                                                                 UINT(c.r8), met, sz,
                                                                                                 px, mat);
    if (cache && (++cache->misses, key.font&& res != GDI_ERROR && res <= sz && (px || !res))) try {
        cache->added += cache->glyphs.put({key.font, key.character, res, *met}, px);
    } catch (...) { cache->disabled = true; });
char(__fastcall* original_texture)(void*, const uint8_t*);
int64_t(__fastcall* original_dispatch)(void*, int, uintptr_t);
int64_t(__fastcall* original_session)(void*, int, uintptr_t);
int64_t(__fastcall* original_data)(void*, int, uintptr_t);
int64_t(__fastcall* original_network)(void*, int, uintptr_t);
int64_t(__fastcall* original_machine)(void*);
bool pump_enabled, early_pump_enabled, clock_enabled;
FN(int num(uintptr_t va), return *static_cast<int*>(at(va)))
template <class T>
FN(T rd(const uint8_t* p, size_t off), T v; memcpy(&v, p + off, sizeof(v)); return v)
HK(
    machine, (void* own)->int64_t, const auto stg = target::get().startup_machine_stage; for (;;) {
        const int bef = num(stg);
        const auto act = original_machine(own);
        const int aft = num(stg);
        if (!act || !machine_ready(bef, aft))
            return act;
        WHEN(aft == 5, prefetch_fonts());
    });
struct {
    void* owner;
    uintptr_t arg;
    double start;
} thread_local pending{};
FN(bool linked(), return reinterpret_cast<unsigned char(__fastcall*)()>(at(target::get().session_peer.address))() != 0)
HK(session, (void* own, int mode, uintptr_t arg)->int64_t, const auto& p = target::get();
   const int bef = num(p.boot_session_state); const auto act = original_session(own, mode, arg);
   return (act && own && bef == 1 && can_overlap(mode, num(p.boot_index), bef, num(p.boot_session_state), linked()))
              ? (pending = {own, arg, seconds()}, log("Fast startup: session settings sent, overlapping local boot"),
                 int64_t(0))
              : act);
FN(
    void service_resources(const target::Profile& p, bool early), const int ph = early ? 0 : num(p.startup_group_phase);
    auto* q = static_cast<const uint8_t**>(at(p.startup_queue)); const auto* init = *q; if (!init) return;
    auto inspect = [&]() -> QueueState {
        const bool chg = early ? (num(p.eamuse_phase) != 0 || num(p.boot_index) != 2)
                               : (num(p.startup_phase) != 3 || num(p.startup_group_phase) != ph);
        if (*q != init || chg || init[0] || rd<int>(init, LS::queue_error))
            return {.blocked = true};
        const auto hd = rd<uint16_t>(init, LS::queue_head), tl = rd<uint16_t>(init, LS::queue_tail),
                   stp = rd<uint16_t>(init, LS::queue_step);
        return {hd,
                tl,
                stp,
                rd<int16_t>(init, LS::queue_index),
                num(p.group_state),
                num(p.group_index),
                hd >= 32 || tl >= 32 || stp > 5 || (hd == tl && *static_cast<uint8_t*>(at(p.queue_events_busy)) != 0)};
    };
    using Work = int64_t(__fastcall*)(); pump(
        ph, inspect,
        [&] {
            reinterpret_cast<Work>(at(p.queue_service.address))(), reinterpret_cast<Work>(at(p.queue_events.address))();
        },
        reinterpret_cast<Work>(at(p.group_update.address)), [] { Sleep(1); }, seconds))
HK(
    dispatch, (void* own, int mode, uintptr_t arg)->int64_t, const auto& p = target::get(); if (pending.owner) {
        if (const int idx = num(p.boot_index); mode != 1 || idx < 5 || idx > 8)
            pending = {};
        else {
            WHEN(clock_enabled && num(p.boot_session_state) == 3,
                 *static_cast<int*>(at(p.boot_session_age)) = session_age(seconds() - pending.start));
            auto sa = original_session(pending.owner, mode, pending.arg);
            WHEN(sa && num(p.boot_session_state) == 4, sa = original_session(pending.owner, mode, pending.arg));
            if (!sa)
                log("Fast startup: session wait finished after %.3f s", seconds() - pending.start), pending = {};
            else if (linked())
                return 1;
        }
    } const auto act = original_dispatch(own, mode, arg);
    WHEN(act && mode == 1 && early_pump_enabled && num(p.boot_index) == 2 && !num(p.eamuse_phase),
         service_resources(p, true));
    return act);
HK(
    network, (void* own, int mode, uintptr_t arg)->int64_t, const auto& p = target::get();
    if (mode != 1 || num(p.boot_index) != 6) return original_network(own, mode, arg); for (;;) {
        const int bef = num(p.network_phase);
        const auto act = original_network(own, mode, arg);
        if (!act || !network_ready(bef, num(p.network_phase)))
            return act;
    });
HK(data, (void* own, int mode, uintptr_t arg)->int64_t, const auto& p = target::get();
   if (mode != 1 || num(p.boot_index) != 8) return original_data(own, mode, arg); const int bef = num(p.startup_phase);
   if (pending.owner && bef == 8) return 1; auto act = original_data(own, mode, arg);
   if (!act || !pump_enabled) return act; const int aft = num(p.startup_phase);
   WHEN((bef == 1 && aft == 2) || (bef == 3 && aft == 6), act = original_data(own, mode, arg));
   WHEN(act && num(p.startup_phase) == 3, service_resources(p, false)); return act);
HK(
    load_texture, (void* ctx, const uint8_t* item)->char, const auto& p = target::get();
    auto load = [&] { return original_texture(ctx, item); };
    const auto* nm = item ? reinterpret_cast<const char*>(item + LS::group_name) : nullptr;
    if (!nm || !batch_group(num(p.startup_phase), num(p.startup_group_phase), num(p.attract_state),
                            {nm, strnlen(nm, 32)})) return load();
    auto* q = static_cast<const uint8_t**>(at(p.startup_queue)); const auto* init = *q;
    auto valid = [&] { return *q == init && rd<int16_t>(init, LS::queue_step) == 4; };
    return (!init || !valid() || !rd<uintptr_t>(item, LS::texture_table))
               ? load()
               : batch(load, [&] { return rd<int16_t>(init, LS::queue_index); }, valid, seconds));
HK(file_retry, (InlineContext & c), const auto* path = reinterpret_cast<const char*>(c.native_rsp() + LS::probe_path);
   c.rcx = retry_delay(*static_cast<int*>(at(target::get().startup_machine_stage)), uint32_t(c.rax),
                       {path, strnlen(path, 256)});
   c.step32(uint32_t(c.rbx = uint32_t(c.rbx) + 1u)));
} // namespace

FN(
    bool Glyphs::decode(std::vector<uint8_t> bytes), if (bytes.empty() || bytes.size() > limit) return false;
    decltype(index) entries; entries.reserve(bytes.size() / 900 + 32); for (size_t pos = 0; pos < bytes.size();) {
        Glyph g;
        if (bytes.size() - pos < sizeof(g))
            return false;
        memcpy(&g, bytes.data() + pos, sizeof(g));
        if (!valid_glyph(g) || g.bytes > bytes.size() - pos - sizeof(g) || entries.size() >= 250000 ||
            !entries.emplace(GlyphKey{g.font, g.character}, pos).second)
            return false;
        pos += sizeof(g) + g.bytes;
    } data = std::move(bytes);
    index = std::move(entries); return true)
FN(bool Glyphs::put(const Glyph& g, const void* px),
   if (!valid_glyph(g) || (g.bytes && !px) || index.size() >= 250000 || limit - data.size() < sizeof(g) + g.bytes ||
       index.contains({g.font, g.character})) return false;
   const auto pos = data.size(); data.resize(pos + sizeof(g) + g.bytes); memcpy(data.data() + pos, &g, sizeof(g));
   WHEN(g.bytes, memcpy(data.data() + pos + sizeof(g), px, g.bytes)); index.emplace(GlyphKey{g.font, g.character}, pos);
   return true)
FN(bool Glyphs::get(GlyphKey key, GLYPHMETRICS& met, DWORD cap, void* px, DWORD& res) const,
   const auto* off = index.find_ptr(key);
   Glyph g; if (!off || (memcpy(&g, data.data() + *off, sizeof(g)), px&& cap < g.bytes)) return false; met = g.metrics;
   res = g.bytes; WHEN(px && g.bytes, memcpy(px, data.data() + *off + sizeof(g), g.bytes)); return true)
FN(
    bool configure(const target::Profile& p, std::vector<DiagnosticHook>& hooks, std::vector<InlineHook>& inline_hooks,
                   std::vector<const target::Patch*>& patches),
    auto ms =
        [](const target::Site& s) { return !memcmp(at(s.address), s.signature.storage.data(), s.signature.length); };
    auto mp =
        [](const target::Patch& pt) { return !memcmp(at(pt.address), pt.before.storage.data(), pt.before.length); };
    if (!ms(p.startup_texture) || !ms(p.startup_probe_path) || !ms(p.startup_retry) || !mp(p.startup_reader_success) ||
        !mp(p.startup_coin_delay)) return false;
    auto hk =
        [&](const target::Site& s, auto* fn, auto** orig) {
            hooks.push_back(bind_hook(s, reinterpret_cast<void*>(fn), reinterpret_cast<void**>(orig)));
        };
    hk(p.startup_texture, load_texture, &original_texture); inline_hooks.push_back({&p.startup_retry, file_retry});
    patches.push_back(&p.startup_reader_success); patches.push_back(&p.startup_coin_delay);
    (ms(p.boot_machine) && mp(p.machine_delay))
        ? (hk(p.boot_machine, machine, &original_machine), patches.push_back(&p.machine_delay))
        : log("Fast startup: native machine timing retained (signature mismatch)");
    if (ms(p.boot_dispatch) && ms(p.boot_session) && ms(p.boot_data) && ms(p.session_peer)) {
        clock_enabled = ms(p.boot_session_clock);
        pump_enabled = ms(p.queue_service) && ms(p.queue_events) && ms(p.group_update);
        early_pump_enabled = pump_enabled && ms(p.boot_eamuse);
        const bool reqs = ms(p.boot_network);
        log("Fast startup: resource pump=%d early assets=%d elapsed session=%d network transitions=%d", pump_enabled,
            early_pump_enabled, clock_enabled, reqs);
        WHEN(reqs, hk(p.boot_network, network, &original_network));
        hk(p.boot_dispatch, dispatch, &original_dispatch), hk(p.boot_session, session, &original_session),
            hk(p.boot_data, data, &original_data);
    } else log("Fast startup: native session order retained (signature mismatch)");
    (ms(p.startup_fonts) && ms(p.glyph_measure) && ms(p.glyph_draw) &&
     import_slot(game, "GetGlyphOutlineA") == at(p.glyph_import))
        ? (hk(p.startup_fonts, init_fonts, &original_fonts), inline_hooks.push_back({&p.glyph_measure, outline}),
           inline_hooks.push_back({&p.glyph_draw, outline}))
        : log("Fast startup: glyph cache disabled (signature mismatch)");
    return true)
} // namespace startup

namespace navigation {
namespace {
namespace LN = target::layout::navigation;
Navigator nav;
bool volume_available = false;
int(__fastcall* original_keypad)(unsigned);
thread_local Numpad numpad;
Microsoft::WRL::ComPtr<IDirect3DSurface9> arrows;
double next_sample = 0;
template <class T>
FN(T field(const void* base, size_t off = 0),
   return *reinterpret_cast<const T*>(static_cast<const uint8_t*>(base) + off))
FN(Instrument cabinet_instrument(), return field<Instrument>(at(target::get().cabinet_instrument))) FN(
    Prompt detect(), const auto& p = target::get(); const auto attract = field<int>(at(p.attract_state));
    const auto* act = at(p.common_action);
    const bool en = field<uint8_t>(act) && field<uint8_t>(act, LN::action_active) &&
                    field<int>(act, LN::action_state) == 2;
    volume_available = field<uint8_t>(at(p.volume_visible)) && field<uint8_t>(at(p.volume_enabled));
    if (volume_available && field<uint8_t>(at(p.volume_open))) return {Screen::Volume};
    if ((field<uint8_t>(at(p.volume_visible)) && field<uint8_t>(at(p.volume_blocking))) ||
        attract != 0) return (attract >= 0x16 && attract <= 0x1c && en &&
                              !(field<uint8_t>(at(p.volume_visible)) && field<uint8_t>(at(p.volume_blocking))))
        ? Prompt{Screen::Start}
        : Prompt{};
    const int entry = field<int>(at(p.entry_panel));
    if (field<uint8_t>(at(p.entry_touch_enabled)) && field<uint8_t>(at(p.entry_gate))) {
        const int stp =
            (entry == 0 && field<void*>(at(p.entry_owner)))
                ? field<int>(at(p.entry_step_p1), guitar::p2_controls() ? target::layout::login::payment_stride : 0)
                : -1;
        return (config.fast_login && (entry == 4 || entry == 7 || entry == 9 || entry == 11)) ? Prompt{}
               : entry == 1                                                                   ? Prompt{Screen::Guest}
               : (entry == 3 || entry == 11) ? Prompt{Screen::EntryChoice, entry}
               : entry == 2                  ? Prompt{Screen::Status, entry}
               : (entry >= 4 && entry <= 8)  ? Prompt{Screen::Card, entry}
               : entry == 9                  ? Prompt{Screen::Board}
               : stp == 18                   ? Prompt{Screen::Plan}
               : (stp >= 23 && stp <= 25)    ? Prompt{Screen::Status, stp}
                                             : Prompt{};
    } if (entry != 0) return {};
    const auto* owner = field<void*>(at(p.selection_owner));
    if (!owner) {
        static uint32_t last_frame = 0;
        static double active_until = 0;
        const auto fr = field<uint32_t>(at(p.play_frame));
        const double now = seconds();
        WHEN(fr != last_frame, (last_frame = fr, active_until = now + .1));
        const auto* rules =
            (now < active_until && field<int>(at(p.play_sequence)) == 5 && field<uint8_t>(at(p.play_panel)))
                ? field<void*>(at(p.play_rules))
                : nullptr;
        const bool timed = rules && field<uint8_t>(rules, LN::timed_mode) != 0,
                   rst = timed && field<uint8_t>(rules, LN::can_restart) && field<int>(at(p.play_ticks)) > 0 &&
                         !field<uint8_t>(at(p.restart_blocked));
        return rules ? Prompt{Screen::Playing, rst ? 2 : timed ? 1 : 0} : Prompt{};
    } const int mode = field<int>(owner, target::layout::selection::input_mode),
    stage = field<int>(owner, target::layout::selection::stage);
    if (stage == 7 && mode == 2) {
        const auto* ctrl = field<void*>(owner, LN::touch_controller);
        const int st = (ctrl && field<void*>(ctrl, LN::touch_receiver)) ? field<int>(ctrl, LN::touch_state) : 0;
        return st == 10 ? Prompt{Screen::Settings} : (st >= 1 && st <= 9) ? Prompt{Screen::Songs, st} : Prompt{};
    } if (mode != 7) return {};
    if (stage == 3) {
        const auto* st = field<void*>(owner, LN::style);
        const int ph = (st && !field<uint8_t>(st, LN::style_busy)) ? field<int>(st, LN::style_phase) : -1;
        return (ph == 0 && field<uint8_t>(st, LN::touch_ready)) ? Prompt{Screen::Style}
               : (ph == 1 && en) ? Prompt{Screen::Tutorial, field<int>(st, LN::tutorial_page)}
                                 : Prompt{};
    } const auto* ln = stage == 4 ? field<void*>(owner, LN::lane) : nullptr;
    return (ln && !field<uint8_t>(ln, LN::lane_busy) && !field<int>(ln, LN::lane_phase) &&
            field<uint8_t>(ln, LN::touch_ready))
               ? Prompt{Screen::Lane}
               : Prompt{}) FN(bool focused(), DWORD pid = 0; GetWindowThreadProcessId(GetForegroundWindow(), &pid);
                              return pid == GetCurrentProcessId() && !(GetAsyncKeyState(VK_MENU) & 0x8000) &&
                                     !(GetAsyncKeyState(VK_CONTROL) & 0x8000))
    HK(poll_keypad, (unsigned player)->int, const int nat = original_keypad(player);
       if (player != unsigned(guitar::p2_controls())) return nat; const auto& p = target::get();
       const auto pg = field<int>(at(p.entry_panel));
       if ((pg != 6 && pg != 8) || !field<uint8_t>(at(p.entry_touch_enabled)) || !field<uint8_t>(at(p.entry_gate)) ||
           !focused()) return numpad = {},
       nat;
       unsigned held = 0;
       for (unsigned d = 0; d < 10; ++d) held |= (GetAsyncKeyState(VK_NUMPAD0 + d) & 0x8000) ? (1u << d) : 0u;
       return numpad.poll(pg, held, nat));
struct Main {
    IDirect3DDevice9* device;
    IDirect3DSurface9* image;
    int width, height;
    FN(RECT pixels(RECT r) const, return {MulDiv(r.left, width, 1920), MulDiv(r.top, height, 1080),
                                          MulDiv(r.right, width, 1920), MulDiv(r.bottom, height, 1080)})
    FN(void fill(RECT r, D3DCOLOR c) const, auto d = pixels(r);
       WHEN(d.left < d.right && d.top < d.bottom, SUCCEEDED(device->ColorFill(image, &d, c))))
    FN(void border(RECT r, LONG t, D3DCOLOR c) const, const auto [l, y, b, d] = r; fill({l, y, b, y + t}, c);
       fill({l, d - t, b, d}, c); fill({l, y + t, l + t, d - t}, c); fill({b - t, y + t, b, d - t}, c))
    FN(void focus(RECT r, int th = 5) const, InflateRect(&r, th + 2, th + 2);
       border(r, th + 2, D3DCOLOR_XRGB(35, 11, 74)); InflateRect(&r, -2, -2);
       border(r, th, nav.pressed ? D3DCOLOR_XRGB(105, 255, 243) : D3DCOLOR_XRGB(255, 222, 15));
       InflateRect(&r, -th, -th); border(r, 2, D3DCOLOR_XRGB(255, 255, 255)))
    FN(bool copy(IDirect3DSurface9* touch, RECT src, RECT dst) const, RECT sc = pixels(dst);
       return SUCCEEDED(device->StretchRect(touch, &src, image, &sc, D3DTEXF_LINEAR)))
    FN(void progress(RECT r, double ratio) const, fill(r, D3DCOLOR_XRGB(28, 19, 61));
       r.right = r.left + LONG((r.right - r.left) * std::clamp(ratio, 0., 1.)); fill(r, D3DCOLOR_XRGB(255, 211, 0)))
};
FN(
    bool capture_arrows(const Main& main), constexpr int side = 68, stride = 90; D3DSURFACE_DESC desc{};
    if (FAILED(main.image->GetDesc(&desc)) ||
        (desc.Format != D3DFMT_X8R8G8B8 && desc.Format != D3DFMT_A8R8G8B8)) return false;
    Microsoft::WRL::ComPtr<IDirect3DSurface9> src, stg, res; const RECT crop = main.pixels({98, 936, 177, 970});
    D3DLOCKED_RECT ls{}, ld{};
    if (FAILED(main.device->CreateRenderTarget(side + stride, side, desc.Format, D3DMULTISAMPLE_NONE, 0, TRUE, &src,
                                               nullptr)) ||
        FAILED(main.device->StretchRect(main.image, &crop, src.Get(), nullptr, D3DTEXF_LINEAR)) ||
        FAILED(main.device->CreateOffscreenPlainSurface(side * 2, side, desc.Format, D3DPOOL_SYSTEMMEM, &stg,
                                                        nullptr)) ||
        FAILED(src->LockRect(&ls, nullptr, D3DLOCK_READONLY))) return false;
    if (FAILED(stg->LockRect(&ld, nullptr, 0))) return src->UnlockRect(), false; int acc[2]{};
    for (int i = 0; i < 2; ++i) for (int y = 0; y < side; ++y) {
        const auto* row = reinterpret_cast<const DWORD*>(static_cast<BYTE*>(ls.pBits) + y * ls.Pitch) + i * stride;
        for (int x = 0; x < side; ++x) {
            DWORD px = row[x];
            const int r = (px >> 16) & 255, g = (px >> 8) & 255, b = px & 255;
            (!i && r > g + 12 && r > b + 12)  ? (px = D3DCOLOR_XRGB(b, g, r), ++acc[0])
            : (i && g > r + 12 && g > b + 12) ? (px = D3DCOLOR_XRGB(g, g, b), ++acc[1])
                                              : 0;
            reinterpret_cast<DWORD*>(static_cast<BYTE*>(ld.pBits) + (side - 1 - x) * ld.Pitch)[i * side + y] = px;
        }
    } stg->UnlockRect();
    src->UnlockRect();
    return acc[0] >= 60 && acc[1] >= 60 &&
           SUCCEEDED(main.device->CreateRenderTarget(side * 2, side, desc.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &res,
                                                     nullptr)) &&
           SUCCEEDED(main.device->UpdateSurface(stg.Get(), nullptr, res.Get(), nullptr)) &&
           (arrows = std::move(res), true))
FN(
    RECT map_rect(RECT r, RECT s, RECT d),
    auto mx = [&](LONG u) { return d.left + MulDiv(u - s.left, d.right - d.left, s.right - s.left); };
    auto my = [&](LONG v) { return d.top + MulDiv(v - s.top, d.bottom - d.top, s.bottom - s.top); };
    return {mx(r.left), my(r.top), mx(r.right), my(r.bottom)})
FN(RECT control_bounds(Prompt p, POINT c), const auto [x, y] = c; const bool lg = p.page == 8;
   return p.screen == Screen::Plan                                    ? RECT{83, y - 68, 710, y + 68}
          : (p.screen == Screen::Guest && y > 1178)                   ? RECT{x - 64, 1190, x + 64, 1269}
          : (p.screen == Screen::Guest || p.page == 4 || p.page == 7) ? RECT{268, 1046, 528, 1144}
          : p.page == 5                                               ? RECT{x - 128, 1046, x + 128, 1144}
          : y > 1000                                                  ? RECT{268, y - 50, 528, y + 50}
          : (y == (lg ? 752 : 923) && x > (lg ? 439 : 282)) ? RECT{lg ? 506 : 348, y - 49, lg ? 720 : 562, y + 49}
                                                            : RECT{x - 49, y - 49, x + 49, y + 49})
FN(
    bool draw_original(const Main& main), std::array<IDirect3DSurface9*, routing::role_count> sources{};
    std::string err; if (!routing::detail::read_game_sources(sources, err)) return false;
    auto* touch = sources[size_t(routing::Role::Touch)]; D3DSURFACE_DESC desc{};
    if (!touch || FAILED(touch->GetDesc(&desc)) || desc.Width != 800 || desc.Height != 1280) return false;
    const auto scr = nav.prompt.screen;
    if (scr == Screen::Playing) {
        const LONG x = nav.hold == Navigator::Hold::Retry ? 600 : nav.prompt.page ? 200 : 400;
        return main.copy(touch, {x - 180, 80, x + 180, 252}, {1480, 840, 1840, 1012}) &&
               (main.progress({1480, 1012, 1840, 1024}, nav.progress), true);
    } if (scr == Screen::Settings || scr == Screen::Volume || scr == Screen::EntryChoice) {
        const bool full = scr != Screen::Volume;
        const RECT src = full ? RECT{0, 0, 800, 1280} : RECT{0, 800, 540, 1280},
                   dst = full ? RECT{1290, 65, 1890, 1025} : RECT{40, 555, 580, 1035};
        if (!main.copy(touch, src, dst))
            return false;
        const auto [x, y] = nav.popup.cursor;
        const LONG r = full ? 18 : 32;
        WHEN(!(scr == Screen::Settings && cabinet_instrument() == Instrument::Guitar),
             main.focus(map_rect({x - r, y - r, x + r, y + r}, src, dst), 3));
        return true;
    } if (scr == Screen::Tutorial) return main.copy(touch, {200, 500, 600, 775}, {1630, 745, 1870, 910}) &&
    (WHEN(nav.prompt.page, main.copy(touch, {268, 862, 528, 962}, {1659, 920, 1841, 990})), true);
    if (scr == Screen::Board) return main.copy(touch, {268, 604, 528, 704}, {830, 866, 1090, 966});
    const bool lg = scr == Screen::Card && nav.prompt.page == 8,
    kp = lg || (scr == Screen::Card && nav.prompt.page == 6);
    main.fill({535, 65, 1385, 1015}, D3DCOLOR_XRGB(24, 20, 49));
    main.border({535, 65, 1385, 1015}, 4, D3DCOLOR_XRGB(119, 79, 226));
    RECT src = scr == Screen::Guest ? RECT{48, 144, 752, 1280} : RECT{48, 144, 752, 1178},
    dst = scr == Screen::Guest ? RECT{672, 74, 1248, 1005} : RECT{644, 74, 1276, 1005};
    if (kp) {
        src = {58, 150, 742, lg ? 820 : 995};
        const int w = lg ? 800 : 662, h = MulDiv(src.bottom - src.top, w, 684);
        dst = {960 - w / 2, 87, 960 + w / 2, 87 + h};
        const RECT csrc = lg ? RECT{268, 1060, 528, 1160} : RECT{268, 1045, 528, 1145}, cdst{830, 896, 1090, 996};
        if (!main.copy(touch, src, dst) || !main.copy(touch, csrc, cdst))
            return false;
        if (nav.popup.cursor.y > 1000)
            return main.focus(cdst, 4), true;
    } else if (!main.copy(touch, src, dst)) return false;
    if (scr == Screen::Status) return true;
    const auto box = map_rect(control_bounds(nav.prompt, nav.popup.cursor), src, dst); main.focus(box, 4);
    WHEN(nav.hold == Navigator::Hold::Plan || nav.drum_plan_until > 0,
         main.progress({box.left, box.bottom - 8, box.right, box.bottom},
                       nav.hold == Navigator::Hold::Plan ? nav.progress : .5));
    return true)
} // namespace

FN(ExtraHook keypad_hook(), return {at(target::get().keypad_poll.address), reinterpret_cast<void*>(poll_keypad),
                                    reinterpret_cast<void**>(&original_keypad)})
FN(void update_login(), const auto& p = target::get(); auto* owner = field<uint8_t*>(at(p.entry_owner));
   WHEN(owner, fast_login::update(owner, p, at)))
FN(void update(), const bool focus = focused();
   unsigned keys = focus ? config.keys.sample([](int k) { return (GetAsyncKeyState(k) & 0x8000) != 0; }) : ~0u;
   const auto next = detect(); WHEN(!focus || next.screen != Screen::Card, numpad = {});
   const auto* ctrls = at(target::get().p1_instrument_input + (guitar::p2_controls(next.screen == Screen::Settings)
                                                                   ? target::layout::guitar_input_stride
                                                                   : 0));
   const CabinetInput inp{cabinet_instrument(), field<unsigned>(ctrls), field<unsigned>(ctrls, LN::instrument_presses)};
   const unsigned h = guitar::player.previous;
   WHEN(focus && inp.instrument == Instrument::Guitar && config.guitar_two_player && guitar::admitted &&
            (next.screen == Screen::Style || next.screen == Screen::Lane || next.screen == Screen::Tutorial),
        keys |=
        (h & CabinetInput::red ? Left : 0u) | (h & CabinetInput::green ? Right : 0u) | (h & 0x80 ? Accept : 0u));
   WHEN(inp.instrument == Instrument::Guitar && next.screen == Screen::Settings &&
            nav.prompt.screen != Screen::Settings,
        next_sample = seconds() + .4);
   const auto* tmr = at(target::get().premium_timer);
   const bool prem = next.screen == Screen::Songs && field<uint8_t>(tmr) && field<uint8_t>(tmr, LN::action_active) &&
                     field<int>(tmr, LN::action_state) == 3 && field<int>(tmr, LN::premium_progress) < 60;
   routing::send_native_pointer(nav.step(next, keys, focus, seconds(), prem, volume_available, inp)))
FN(
    void draw(IDirect3DDevice9* device, IDirect3DSurface9* dst), const auto scr = nav.prompt.screen;
    nav.popup.drawn = false; D3DSURFACE_DESC desc{};
    if (scr == Screen::Hidden || scr == Screen::Start ||
        (scr == Screen::Playing && nav.hold == Navigator::Hold::None) ||
        (scr == Screen::Songs && nav.hold != Navigator::Hold::Exit && !nav.exiting) ||
        FAILED(dst->GetDesc(&desc))) return;
    const Main main{device, dst, int(desc.Width), int(desc.Height)};
    if (scr == Screen::Style || scr == Screen::Lane) {
        const LONG x = scr == Screen::Style ? (nav.choice ? 974 : 404) : (135 + nav.choice * 554);
        main.focus(scr == Screen::Style ? RECT{x, 311, x + 543, 786} : RECT{x, 299, x + 539, 817},
                   scr == Screen::Style ? 8 : 7);
    } else if (scr == Screen::Songs)
        main.progress({1700, 112, 1900, 126},
                      nav.exiting ? .5 + field<int>(at(target::get().premium_timer), LN::premium_progress) / 120.
                                  : .5 * nav.progress);
    else if ((nav.popup.drawn = draw_original(main)) && scr == Screen::Settings &&
             cabinet_instrument() == Instrument::Guitar &&
             (arrows || (seconds() >= next_sample && (next_sample = seconds() + .5, capture_arrows(main)))))
        main.copy(arrows.Get(), {0, 0, 68, 68}, {187, 936, 221, 970}),
    main.copy(arrows.Get(), {68, 0, 136, 68}, {232, 936, 266, 970}))
FN(void reset(), arrows.Reset(); numpad = {};
   WHEN(nav.pressed, routing::send_native_pointer({routing::InputEvent::Up, nav.point})); nav = {})
} // namespace navigation
} // namespace gd
#undef HK
#undef FN
#undef WHEN
