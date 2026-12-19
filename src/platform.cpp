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
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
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
int64_t(__fastcall* original_jacket_prewarm)(const char*);
HK(jacket_prewarm, (const char*)->int64_t, static std::atomic<bool> logged{false};
   if (!logged.exchange(true)) log("Fast startup: skipping jacket IFS pre-warm"); return 0);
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
    if (ms(p.startup_jacket_prewarm)) hk(p.startup_jacket_prewarm, jacket_prewarm, &original_jacket_prewarm);
    else log("Fast startup: jacket pre-warm signature mismatch; retaining native pre-warm"); return true)
} // namespace startup

namespace navigation {
namespace {
namespace LN = target::layout::navigation;
Navigator nav;
bool volume_available = false;
int(__fastcall* original_keypad)(unsigned);
thread_local Numpad numpad, split_numpad;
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
    HK(
        poll_keypad, (unsigned player)->int, const int nat = original_keypad(player);
        if (const int gkey = guitar::entry_ui.pop_keypad(player); gkey >= 0) return gkey; const auto& p = target::get();
        if (config.guitar_two_player && guitar::admitted && guitar::login.phase == guitar::LoginPhase::Active) {
            const auto* owner = p.entry_owner ? field<const uint8_t*>(at(p.entry_owner)) : nullptr;
            auto slot_disp = [&](unsigned s) -> uint8_t {
                return (owner && s < 2)
                           ? owner[size_t(s) * target::layout::login::player_stride + target::layout::login::dispatcher]
                           : 0;
            };
            auto slot_in_pin = [&](unsigned s) {
                if (!owner || s >= 2)
                    return false;
                const auto disp = slot_disp(s);
                const int pin_st =
                    p.pin_step ? field<int>(at(p.pin_step + size_t(s) * target::layout::login::pin_stride)) : 0;
                const int reg_st =
                    p.registration_step
                        ? field<int>(at(p.registration_step + size_t(s) * target::layout::login::registration_stride))
                        : 0;
                return (disp == 8 && pin_st == 1) || (disp == 7 && (reg_st == 1 || reg_st == 3));
            };
            const bool p0 = slot_in_pin(0), p1 = slot_in_pin(1);
            if (!p0 && !p1)
                return split_numpad = {}, nat;
            const unsigned target_player = p0 ? 0u : 1u;
            if (player != target_player)
                return nat;
            if (!focused())
                return split_numpad = {}, nat;
            unsigned held = 0;
            for (unsigned d = 0; d < 10; ++d)
                held |= (GetAsyncKeyState(VK_NUMPAD0 + d) & 0x8000) ? (1u << d) : 0u;
            const int pg = (slot_disp(target_player) == 7) ? 6 : 8;
            return split_numpad.poll(pg + 16 * int(target_player), held, nat);
        } if (player != unsigned(guitar::p2_controls())) return nat;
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
    D3DFORMAT format;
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
FN(void fill_rect_buf(uint32_t* bits, int w, int h, RECT r, uint32_t rgb), const int x0 = std::max(0, int(r.left)),
   y0 = std::max(0, int(r.top));
   const int x1 = std::min(w, int(r.right)), y1 = std::min(h, int(r.bottom)); if (x0 >= x1 || y0 >= y1) return;
   const uint32_t px = 0xFF000000u | (rgb & 0xFFFFFFu);
   for (int y = y0; y < y1; ++y) std::fill_n(bits + size_t(y) * size_t(w) + x0, size_t(x1 - x0), px))
FN(
    void fill_vgrad_buf(uint32_t* bits, int w, int h, RECT r, uint32_t top_rgb, uint32_t bot_rgb),
    const int x0 = std::max(0, int(r.left)), y0 = std::max(0, int(r.top));
    const int x1 = std::min(w, int(r.right)), y1 = std::min(h, int(r.bottom)); if (x0 >= x1 || y0 >= y1) return;
    const int denom = std::max(1, int(r.bottom - r.top) - 1);
    const int tr = int((top_rgb >> 16) & 255), tg = int((top_rgb >> 8) & 255), tb = int(top_rgb & 255);
    const int br = int((bot_rgb >> 16) & 255), bg = int((bot_rgb >> 8) & 255), bb = int(bot_rgb & 255);
    for (int y = y0; y < y1; ++y) {
        const int num = std::clamp(y - int(r.top), 0, denom);
        const uint32_t rr = uint32_t(tr + ((br - tr) * num) / denom);
        const uint32_t gg = uint32_t(tg + ((bg - tg) * num) / denom);
        const uint32_t bb_ = uint32_t(tb + ((bb - tb) * num) / denom);
        const uint32_t px = 0xFF000000u | (rr << 16) | (gg << 8) | bb_;
        std::fill_n(bits + size_t(y) * size_t(w) + x0, size_t(x1 - x0), px);
    })
FN(void stroke_rect_buf(uint32_t* bits, int w, int h, RECT r, int t, uint32_t rgb),
   fill_rect_buf(bits, w, h, {r.left, r.top, r.right, r.top + t}, rgb);
   fill_rect_buf(bits, w, h, {r.left, r.bottom - t, r.right, r.bottom}, rgb);
   fill_rect_buf(bits, w, h, {r.left, r.top + t, r.left + t, r.bottom - t}, rgb);
   fill_rect_buf(bits, w, h, {r.right - t, r.top + t, r.right, r.bottom - t}, rgb))
FN(HFONT make_ui_font(int px, int weight),
   return CreateFontW(-px, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                      CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Meiryo UI"))
struct FontGuard {
    HFONT f = nullptr;
    explicit FontGuard(HFONT font) noexcept : f(font) {}
    ~FontGuard() {
        if (f)
            DeleteObject(f);
    }
};
FN(
    void draw_outlined_text(HDC hdc, HFONT font, RECT rc, const wchar_t* text, COLORREF fill, COLORREF stroke,
                            UINT flags),
    if (!font || !text) return;
    SetBkMode(hdc, TRANSPARENT); HGDIOBJ old_font = SelectObject(hdc, font); SetTextColor(hdc, stroke); RECT sh = rc;
    OffsetRect(&sh, 3, 3); DrawTextW(hdc, text, -1, &sh, flags);
    for (int dy : {-2, 0, 2}) for (int dx : {-2, 0, 2}) if (dx || dy) {
        RECT out = rc;
        OffsetRect(&out, dx, dy);
        DrawTextW(hdc, text, -1, &out, flags);
    } SetTextColor(hdc, fill);
    DrawTextW(hdc, text, -1, &rc, flags); SelectObject(hdc, old_font))
struct UiCache {
    IDirect3DDevice9* owner_device = nullptr;
    D3DFORMAT owner_format = D3DFMT_UNKNOWN;
    std::unordered_map<std::string, Microsoft::WRL::ComPtr<IDirect3DSurface9>> cards;
    std::unordered_map<std::string, Microsoft::WRL::ComPtr<IDirect3DTexture9>> textures;

    void clear() noexcept {
        cards.clear();
        textures.clear();
        owner_device = nullptr;
        owner_format = D3DFMT_UNKNOWN;
    }

    template <class PaintFn>
    IDirect3DSurface9* get_or_create(const Main& main, const char* key, int w, int h, PaintFn&& paint) {
        if (!main.device || w <= 0 || h <= 0 || (main.format != D3DFMT_X8R8G8B8 && main.format != D3DFMT_A8R8G8B8))
            return nullptr;
        if (owner_device != main.device || owner_format != main.format)
            clear(), owner_device = main.device, owner_format = main.format;
        if (auto it = cards.find(key); it != cards.end())
            return it->second.Get();

        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = w;
        bmi.bmiHeader.biHeight = -h;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        HDC hdc = CreateCompatibleDC(nullptr);
        if (!hdc)
            return nullptr;
        void* raw_bits = nullptr;
        HBITMAP dib = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &raw_bits, nullptr, 0);
        if (!dib || !raw_bits) {
            if (dib)
                DeleteObject(dib);
            DeleteDC(hdc);
            return nullptr;
        }
        HGDIOBJ old_bmp = SelectObject(hdc, dib);
        auto* bits = static_cast<uint32_t*>(raw_bits);
        std::fill_n(bits, size_t(w) * size_t(h), 0xFF000000u);
        paint(hdc, bits, w, h);
        GdiFlush();
        for (size_t i = 0, n = size_t(w) * size_t(h); i < n; ++i)
            bits[i] |= 0xFF000000u;

        Microsoft::WRL::ComPtr<IDirect3DSurface9> sys, rt;
        D3DLOCKED_RECT lr{};
        const bool copied = SUCCEEDED(main.device->CreateOffscreenPlainSurface(UINT(w), UINT(h), main.format,
                                                                               D3DPOOL_SYSTEMMEM, &sys, nullptr)) &&
                            SUCCEEDED(sys->LockRect(&lr, nullptr, 0));
        if (copied) {
            for (int y = 0; y < h; ++y)
                memcpy(static_cast<uint8_t*>(lr.pBits) + size_t(y) * size_t(lr.Pitch), bits + size_t(y) * size_t(w),
                       size_t(w) * 4);
            sys->UnlockRect();
        }
        SelectObject(hdc, old_bmp);
        DeleteObject(dib);
        DeleteDC(hdc);

        if (!copied ||
            FAILED(main.device->CreateRenderTarget(UINT(w), UINT(h), main.format, D3DMULTISAMPLE_NONE, 0, FALSE, &rt,
                                                   nullptr)) ||
            FAILED(main.device->UpdateSurface(sys.Get(), nullptr, rt.Get(), nullptr)))
            return nullptr;
        return cards.emplace(key, rt).first->second.Get();
    }

    template <class PaintFn>
    IDirect3DTexture9* get_or_create_tex(const Main& main, const char* key, int w, int h, PaintFn&& paint) {
        if (!main.device || w <= 0 || h <= 0)
            return nullptr;
        if (owner_device != main.device || owner_format != main.format)
            clear(), owner_device = main.device, owner_format = main.format;
        if (auto it = textures.find(key); it != textures.end())
            return it->second.Get();
        if (textures.size() >= 128)
            textures.clear();

        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = w;
        bmi.bmiHeader.biHeight = -h;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        HDC hdc = CreateCompatibleDC(nullptr);
        if (!hdc)
            return nullptr;
        void* raw_bits = nullptr;
        HBITMAP dib = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &raw_bits, nullptr, 0);
        if (!dib || !raw_bits) {
            if (dib)
                DeleteObject(dib);
            DeleteDC(hdc);
            return nullptr;
        }
        HGDIOBJ old_bmp = SelectObject(hdc, dib);
        auto* bits = static_cast<uint32_t*>(raw_bits);
        const size_t n = size_t(w) * size_t(h);

        std::fill_n(bits, n, 0x00000000u);
        paint(hdc, w, h);
        GdiFlush();
        std::vector<uint32_t> black(bits, bits + n);

        std::fill_n(bits, n, 0x00FFFFFFu);
        paint(hdc, w, h);
        GdiFlush();

        for (size_t i = 0; i < n; ++i) {
            const uint32_t cb = black[i], cw = bits[i];
            const int rb = int((cb >> 16) & 255), gb = int((cb >> 8) & 255), bb = int(cb & 255);
            const int rw = int((cw >> 16) & 255), gw = int((cw >> 8) & 255), bw = int(cw & 255);
            const int diff = ((rw - rb) + (gw - gb) + (bw - bb) + 1) / 3;
            const int a = std::clamp(255 - diff, 0, 255);
            if (a == 0) {
                black[i] = 0;
            } else {
                const int r = std::clamp((rb * 255 + a / 2) / a, 0, 255);
                const int g = std::clamp((gb * 255 + a / 2) / a, 0, 255);
                const int b = std::clamp((bb * 255 + a / 2) / a, 0, 255);
                black[i] = (uint32_t(a) << 24) | (uint32_t(r) << 16) | (uint32_t(g) << 8) | uint32_t(b);
            }
        }

        SelectObject(hdc, old_bmp);
        DeleteObject(dib);
        DeleteDC(hdc);

        Microsoft::WRL::ComPtr<IDirect3DTexture9> sys, tex;
        D3DLOCKED_RECT lr{};
        const bool copied = SUCCEEDED(main.device->CreateTexture(UINT(w), UINT(h), 1, 0, D3DFMT_A8R8G8B8,
                                                                 D3DPOOL_SYSTEMMEM, &sys, nullptr)) &&
                            SUCCEEDED(sys->LockRect(0, &lr, nullptr, 0));
        if (copied) {
            for (int y = 0; y < h; ++y)
                memcpy(static_cast<uint8_t*>(lr.pBits) + size_t(y) * size_t(lr.Pitch),
                       black.data() + size_t(y) * size_t(w), size_t(w) * 4);
            sys->UnlockRect(0);
        }
        if (!copied ||
            FAILED(
                main.device->CreateTexture(UINT(w), UINT(h), 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &tex, nullptr)) ||
            FAILED(main.device->UpdateTexture(sys.Get(), tex.Get())))
            return nullptr;
        return textures.emplace(key, tex).first->second.Get();
    }
};
UiCache ui_cache;

struct D3D9OverlayPass {
    IDirect3DDevice9* owner_device = nullptr;
    Microsoft::WRL::ComPtr<IDirect3DStateBlock9> saved_state;

    void reset() noexcept {
        saved_state.Reset();
        owner_device = nullptr;
    }
    struct Pt {
        float x, y;
    };
    struct Vertex {
        float x, y, z, rhw;
        D3DCOLOR color;
        float u, v;
    };
    static constexpr DWORD fvf = D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1;

    struct Scope {
        IDirect3DDevice9* dev = nullptr;
        IDirect3DStateBlock9* sb = nullptr;
        Microsoft::WRL::ComPtr<IDirect3DSurface9> prev_rt;
        int width = 1920, height = 1080;
        bool active = false, in_scene = false;

        Scope(D3D9OverlayPass& pass, const Main& main)
            : dev(main.device), width(std::max(1, main.width)), height(std::max(1, main.height)) {
            if (!dev || !main.image)
                return;
            if (pass.owner_device != dev) {
                pass.reset();
                pass.owner_device = dev;
            }
            if (!pass.saved_state)
                dev->CreateStateBlock(D3DSBT_ALL, &pass.saved_state);
            sb = pass.saved_state.Get();
            if (sb)
                sb->Capture();
            dev->GetRenderTarget(0, &prev_rt);
            if (FAILED(dev->SetRenderTarget(0, main.image))) {
                if (sb)
                    sb->Apply();
                return;
            }
            D3DVIEWPORT9 vp{0, 0, UINT(width), UINT(height), 0.0f, 1.0f};
            dev->SetViewport(&vp);
            in_scene = SUCCEEDED(dev->BeginScene());
            dev->SetVertexShader(nullptr);
            dev->SetPixelShader(nullptr);
            dev->SetFVF(fvf);
            dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
            dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
            dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
            dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
            dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
            dev->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
            dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
            dev->SetRenderState(D3DRS_LIGHTING, FALSE);
            dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
            dev->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
            dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
            dev->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
            dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0x0Fu);
            dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
            dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
            dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
            dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
            dev->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
            dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
            dev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
            active = true;
        }
        ~Scope() {
            if (!active || !dev)
                return;
            dev->SetTexture(0, nullptr);
            if (in_scene)
                dev->EndScene();
            if (prev_rt)
                dev->SetRenderTarget(0, prev_rt.Get());
            if (sb)
                sb->Apply();
        }
        float sx(float x) const noexcept {
            return x * (float(width) / 1920.0f) - 0.5f;
        }
        float sy(float y) const noexcept {
            return y * (float(height) / 1080.0f) - 0.5f;
        }

        void draw_quad(Pt p0, Pt p1, Pt p2, Pt p3, D3DCOLOR c_top, D3DCOLOR c_bot,
                       IDirect3DTexture9* tex = nullptr) const {
            if (!active)
                return;
            if (tex) {
                dev->SetTexture(0, tex);
                dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
                dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
                dev->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
                dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
                dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
                dev->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
            } else {
                dev->SetTexture(0, nullptr);
                dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
                dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
                dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
                dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
            }
            const Vertex verts[4]{
                {sx(p0.x), sy(p0.y), 0.0f, 1.0f, c_top, 0.0f, 0.0f},
                {sx(p1.x), sy(p1.y), 0.0f, 1.0f, c_top, 1.0f, 0.0f},
                {sx(p2.x), sy(p2.y), 0.0f, 1.0f, c_bot, 0.0f, 1.0f},
                {sx(p3.x), sy(p3.y), 0.0f, 1.0f, c_bot, 1.0f, 1.0f},
            };
            dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, verts, sizeof(Vertex));
        }
        void draw_rect(float x, float y, float w, float h, D3DCOLOR c_top, D3DCOLOR c_bot,
                       IDirect3DTexture9* tex = nullptr) const {
            draw_quad({x, y}, {x + w, y}, {x, y + h}, {x + w, y + h}, c_top, c_bot, tex);
        }
        void draw_tex_rect(float x, float y, float w, float h, IDirect3DTexture9* tex,
                           D3DCOLOR tint = 0xFFFFFFFFu) const {
            if (tex)
                draw_rect(x, y, w, h, tint, tint, tex);
        }
    };
};
D3D9OverlayPass overlay_pass;

FN(IDirect3DTexture9* lookup_native_texture(const char* name), using namespace target::layout;
   const auto& p = target::get();
   if (!name || !p.texture_names || !p.texture_lookup || !p.texture_regions || !p.texture_handles) return nullptr;
   auto* nms = field<void*>(at(p.texture_names)); if (!nms) return nullptr;
   auto* rec = reinterpret_cast<const uint8_t**(__fastcall*)(void*, const char*)>(at(p.texture_lookup))(nms, name);
   const auto id = (rec && *rec) ? *reinterpret_cast<const uint64_t*>(*rec + region_index) : 0;
   const auto* reg = id ? static_cast<const uint16_t*>(at(p.texture_regions + id % region_count * region_stride))
                        : nullptr;
   const auto* h = (reg && *reg && *reg != 0xffff) ? field<const uint8_t*>(at(p.texture_handles + *reg * sizeof(void*)))
                                                   : nullptr;
   const auto* own = h ? *reinterpret_cast<const uint8_t* const*>(h + texture_owner) : nullptr;
   auto* base_tex = own ? *reinterpret_cast<IDirect3DBaseTexture9* const*>(own + texture_object) : nullptr;
   return (base_tex && base_tex->GetType() == D3DRTYPE_TEXTURE) ? static_cast<IDirect3DTexture9*>(base_tex) : nullptr)

Microsoft::WRL::ComPtr<IDirect3DSurface9> pin_buttons;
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
// The shared touch page can advance while either guitar is still entering
// a PIN. Keep its empty cabinet frame and normalized keys together. Leave
// out the prompt, account information and input field, which belong to one side.
inline int pin_source_page = -1;
inline double pin_source_since = 0;
void capture_pin_keys(const Main& main, IDirect3DSurface9* touch, int page) {
    if (pin_buttons)
        return;
    if (!touch || (page != 6 && page != 8)) {
        pin_source_page = -1;
        return;
    }
    if (page != pin_source_page) {
        pin_source_since = seconds();
        pin_source_page = page;
    }
    // The page number changes before the native touch animation finishes.
    if (seconds() - pin_source_since >= .35) {
        const auto* digits = field<const int*>(at(target::get().entry_panel + sizeof(uintptr_t)));
        std::array<int, 10> by_digit{};
        if (digits && guitar::pin_button_indices(digits, by_digit)) {
            D3DSURFACE_DESC desc{};
            if (FAILED(touch->GetDesc(&desc)) ||
                FAILED(main.device->CreateRenderTarget(636, 920, desc.Format, D3DMULTISAMPLE_NONE, 0, FALSE,
                                                       pin_buttons.GetAddressOf(), nullptr)))
                return;
            auto copy = [&](RECT from, RECT to) {
                return SUCCEEDED(main.device->StretchRect(touch, &from, pin_buttons.Get(), &to, D3DTEXF_LINEAR));
            };
            // Use the clean bands above and below the native caption.
            // Stretch the empty margin behind the keypad, preserving both rails.
            bool ok = copy({38, 134, 762, 216}, {0, 0, 636, 72}) && copy({38, 191, 762, 215}, {0, 72, 636, 93}) &&
                      copy({38, 191, 762, 215}, {0, 93, 636, 114}) && copy({38, 272, 762, 336}, {0, 114, 636, 170}) &&
                      copy({38, 156, 762, 166}, {0, 170, 636, 906}) && copy({38, 1172, 762, 1188}, {0, 906, 636, 920});
            for (int c = 0; c < 12 && ok; ++c) {
                constexpr LONG login_x[]{439, 555, 670}, login_y[]{403, 519, 635, 752};
                constexpr LONG signup_x[]{282, 397, 513}, signup_y[]{577, 692, 808, 923};
                const auto* xs = page == 8 ? login_x : signup_x;
                const auto* ys = page == 8 ? login_y : signup_y;
                const LONG dx = 144 + c % 3 * 116, dy = 233 + c / 3 * 116;
                const RECT dst{dx, dy, dx + 116, dy + 116};
                if (c == 9) {
                    ok = copy({xs[1] - 58, ys[3] - 58, xs[2] + 58, ys[3] + 58}, dst);
                    continue;
                }
                const int j = by_digit[c < 9 ? c + 1 : 0];
                const LONG x = xs[j == 0 ? 0 : (j - 1) % 3], y = ys[j == 0 ? 3 : 2 - (j - 1) / 3];
                if (c == 11) {
                    // Join two copies of the native zero inside one button for the guitar's double-zero shortcut.
                    ok = copy({x - 58, y - 58, x + 26, y + 58}, {dx, dy, dx + 58, dy + 116}) &&
                         copy({x - 26, y - 58, x + 58, y + 58}, {dx + 58, dy, dx + 116, dy + 116});
                } else {
                    ok = copy({x - 58, y - 58, x + 58, y + 58}, dst);
                }
            }
            if (!ok)
                pin_buttons.Reset();
        }
    }
}
bool draw_pin_keys(const Main& main, int cx, int cell, D3DCOLOR accent) {
    if (pin_buttons && main.copy(pin_buttons.Get(), {0, 0, 636, 920}, {cx - 252, 175, cx + 252, 905})) {
        const RECT tile{cell % 3 * 92 + 1 + cx - 138, cell / 3 * 92 + 1 + 360, cell % 3 * 92 + 91 + cx - 138,
                        cell / 3 * 92 + 91 + 360};
        main.border(tile, 7, D3DCOLOR_XRGB(10, 8, 22));
        main.border(tile, 5, accent);
        main.border({tile.left + 5, tile.top + 5, tile.right - 5, tile.bottom - 5}, 1, D3DCOLOR_XRGB(255, 255, 255));
        return true;
    }
    return false;
}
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
        const bool split_settings = (scr == Screen::Settings && config.guitar_two_player && guitar::admitted);
        const bool p2_side = split_settings && guitar::p2_controls(true);
        const RECT src = full ? RECT{0, 0, 800, 1280} : RECT{0, 800, 540, 1280}, dst = !full ? RECT{40, 555, 580, 1035}
                                                                                       : (split_settings && !p2_side)
                                                                                           ? RECT{30, 65, 630, 1025}
                                                                                           : RECT{1290, 65, 1890, 1025};
        if (!main.copy(touch, src, dst))
            return false;
        if (split_settings) {
            const D3DCOLOR col = p2_side ? D3DCOLOR_XRGB(185, 95, 255) : D3DCOLOR_XRGB(255, 145, 0);
            RECT outer = dst;
            InflateRect(&outer, 2, 2);
            main.border(outer, 2, D3DCOLOR_XRGB(10, 8, 22));
            main.border(dst, 6, col);
            RECT inner = dst;
            InflateRect(&inner, -6, -6);
            main.border(inner, 2, D3DCOLOR_XRGB(255, 255, 255));
        }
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
FN(
    void update(), const bool focus = focused();
    unsigned keys = focus ? config.keys.sample([](int k) { return (GetAsyncKeyState(k) & 0x8000) != 0; }) : ~0u;
    const auto next = detect(); WHEN(!focus || next.screen != Screen::Card, numpad = {});
    const auto* ctrls = at(target::get().p1_instrument_input + (guitar::p2_controls(next.screen == Screen::Settings)
                                                                    ? target::layout::guitar_input_stride
                                                                    : 0));
    const CabinetInput inp{cabinet_instrument(), field<unsigned>(ctrls),
                           field<unsigned>(ctrls, LN::instrument_presses)};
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
    const bool entry_overlay_handles = guitar::login_overlay_visible();
    WHEN(!focus || !entry_overlay_handles, split_numpad = {}); if (entry_overlay_handles) {
        numpad = {};
        WHEN(nav.pressed, routing::send_native_pointer({routing::InputEvent::Up, nav.point}));
        nav = {};
        return;
    } routing::send_native_pointer(nav.step(next, keys, focus, seconds(), prem, volume_available, inp)))
// Copy only the native art for this slot. The shared touch screen may already
// belong to the other player. Never copy its PIN boxes or typed digits.
void draw_entry_indicators(const Main& main) {
    namespace LL = target::layout::login;
    const auto& p = target::get();
    const auto* owner = p.entry_owner ? field<const uint8_t*>(at(p.entry_owner)) : nullptr;
    const bool claim = guitar::login.phase == guitar::LoginPhase::ClaimingSide;
    if (!claim && !owner)
        return;
    const bool dm =
        !claim &&
        (owner[LL::session_connected] || (p.session_board_count && field<int>(at(p.session_board_count)) >= 3) ||
         (p.session_boards && field<uint8_t>(at(p.session_boards + 2 * LL::session_board_stride))) ||
         (p.session_peer.address && reinterpret_cast<unsigned char(__fastcall*)()>(at(p.session_peer.address))()));
    struct Side {
        int cx = 0;
        const wchar_t* status = nullptr;
        const wchar_t* hint = nullptr;
        bool ready = false;
        bool copied = false;
        const wchar_t* mask = nullptr;
    } sides[3];
    const int page = !claim && p.entry_panel ? field<int>(at(p.entry_panel)) : -1;
    std::array<IDirect3DSurface9*, routing::role_count> sources{};
    IDirect3DSurface9* touch = nullptr;
    std::string error;
    if (page >= 0 && routing::detail::read_game_sources(sources, error)) {
        auto* surface = sources[size_t(routing::Role::Touch)];
        D3DSURFACE_DESC desc{};
        if (surface && SUCCEEDED(surface->GetDesc(&desc)) && desc.Width == 800 && desc.Height == 1280)
            touch = surface;
    }
    capture_pin_keys(main, touch, page);
    constexpr D3DCOLOR accents[]{D3DCOLOR_XRGB(255, 155, 32), D3DCOLOR_XRGB(185, 95, 255)};
    constexpr const wchar_t* plans[]{L"STANDARD",         L"LIGHT (PASELI)",   L"STANDARD", L"PREMIUM FREE 10m",
                                     L"PREMIUM FREE 15m", L"LIGHT (1 CREDIT)", L"CANCEL"};
    constexpr const wchar_t* keys[]{L"1", L"2", L"3", L"4", L"5", L"6", L"7", L"8", L"9", L"CLR", L"0", L"00"};
    wchar_t pin_hint[2][64]{};
    bool pin_owner_available = true;
    for (int slot = 0; slot < 2; ++slot) {
        auto& side = sides[slot];
        const int cx = side.cx = dm ? 330 + 610 * slot : 480 + 960 * slot;
        if (claim) {
            side.status = L"PURPLE + PICK TO JOIN";
            continue;
        }
        const auto* pl = owner + LL::player_stride * slot;
        const int d = pl[LL::dispatcher];
        if (d <= 1) {
            side.status = L"TAP CARD / PRESS START";
            continue;
        }
        if (d >= 15) {
            side.ready = true;
            side.status =
                owner[LL::player_stride * (1 - slot) + LL::dispatcher] >= 15 ? L"READY" : L"WAITING FOR PARTNER";
            if (owner[LL::player_stride * (1 - slot) + LL::dispatcher] <= 1)
                side.hint = L"START TO PLAY SOLO";
            continue;
        }
        const auto card = p.card_check_step ? p.card_check_step + slot * LL::card_stride : 0;
        const auto reg = p.registration_step ? p.registration_step + slot * LL::registration_stride : 0;
        const auto pin = p.pin_step ? p.pin_step + slot * LL::pin_stride : 0;
        const int card_st = card ? field<int>(at(card)) : 0;
        const int reg_st = reg ? field<int>(at(reg)) : 0;
        const int pin_st = pin ? field<int>(at(pin)) : 0;
        const int pay = p.entry_step_p1 ? field<int>(at(p.entry_step_p1 + slot * LL::payment_stride)) : 0;
        const auto* plan = pl + LL::plan;
        const int expected = guitar::native_entry_page(d, card_st, reg_st, pin_st, pay,
                                                       *reinterpret_cast<const int*>(plan + LL::plan_step));
        // StretchRect must precede the overlay's BeginScene. Preserve the source aspect.
        auto show = [&](RECT src, int width, RECT focus = {}) {
            if (!touch || expected < 0 || expected != page)
                return false;
            const int height = MulDiv(src.bottom - src.top, width, src.right - src.left);
            const RECT dst{cx - width / 2, 540 - height / 2, cx + width / 2, 540 - height / 2 + height};
            if (!main.copy(touch, src, dst))
                return false;
            if (focus.right > focus.left)
                main.border(map_rect(focus, src, dst), 4, accents[slot]);
            side.copied = true;
            return true;
        };
        if (expected == 0) {
            const auto* ids = reinterpret_cast<const int*>(plan + LL::plan_option_ids);
            int indices[6];
            const int count =
                guitar::plan_rows(ids, *reinterpret_cast<const int*>(plan + LL::plan_option_count), indices);
            if (count == 0) {
                side.status = L"INSERT COINS";
                continue;
            }
            const int index = indices[std::clamp(guitar::entry_ui.plan_cursor[slot], 0, count - 1)];
            const int id = ids[index];
            const int y = guitar::plan_touch_y(index);
            if (!show({48, 144, 752, 1178}, 504, control_bounds({Screen::Plan}, {400, y})))
                side.status = id >= 0 && id <= 6 ? plans[id] : L"SELECT PLAY MODE";
            const auto coin = [&](size_t offset) { return *reinterpret_cast<const int*>(plan + offset); };
            const bool enabled = guitar::plan_option_enabled(
                id, plan[LL::checked_in] != 0, plan[LL::plan_multiplayer] != 0, coin(LL::plan_coin_light),
                coin(LL::plan_coin_std), coin(LL::plan_coin_pf10), coin(LL::plan_coin_pf15));
            side.hint = enabled ? L"RED / GREEN  |  PURPLE TO SELECT" : L"UNAVAILABLE  |  RED / GREEN TO MOVE";
        } else if (expected == 6 || expected == 8) {
            const int cell = std::clamp(guitar::entry_ui.pin_cursor[slot], 0, 11);
            side.copied = draw_pin_keys(main, cx, cell, accents[slot]);
            side.status = expected == 8 ? L"ENTER PIN" : reg_st == 3 ? L"CONFIRM PIN" : L"SET PIN";
            const int digits =
                expected == 8 ? field<int>(at(pin + LL::pin_digit_count)) : field<int>(at(reg + LL::reg_digit_count));
            constexpr const wchar_t* masks[]{L"_ _ _ _", L"* _ _ _", L"* * _ _", L"* * * _", L"* * * *"};
            side.mask = masks[std::clamp(digits, 0, 4)];
            swprintf_s(pin_hint[slot], L"%lsKEY %ls + PURPLE", pin_owner_available ? L"NUMPAD OR " : L"", keys[cell]);
            pin_owner_available = false;
            side.hint = pin_hint[slot];
        } else if (expected == 5) {
            const bool yes = field<int>(at(card + LL::card_choice)) == 0;
            if (!show({48, 144, 752, 1178}, 504, control_bounds({Screen::Card, 5}, {yes ? 235 : 565, 1095})))
                side.status = yes ? L"CREATE NEW DATA?   YES" : L"CREATE NEW DATA?   NO";
            side.hint = L"PICK TO MOVE  |  PURPLE + PICK TO SELECT";
        } else if (expected == 4 || d == 10) {
            if (!show({48, 144, 752, 1178}, 504))
                side.status = d == 10 ? L"PIN REGISTERED" : L"NEW CARD";
            side.hint = L"PURPLE + PICK TO CONTINUE";
        } else if (d == 11) {
            side.status = L"CARD ERROR";
        } else if (d == 8 && pin_st == 12) {
            side.status = L"CONFIRM LOGIN";
            side.hint = L"CHECK TOUCH / START";
        } else {
            side.status = L"PLEASE WAIT";
        }
    }
    if (dm) {
        const bool ready = p.session_boards && field<uint8_t>(at(p.session_boards + 2 * LL::session_board_stride));
        sides[2] = {1550, ready ? L"READY" : L"WAITING", nullptr, ready};
    }

    D3D9OverlayPass::Scope scope(overlay_pass, main);
    if (!scope.active)
        return;
    constexpr const char* boards[]{"PBD_PBOARD00", "PBD_PBOARD01", "PBD_PBOARD02"};
    constexpr const wchar_t* names[]{L"P1", L"P2", L"DRUMMANIA"};
    constexpr COLORREF colors[]{RGB(255, 180, 65), RGB(210, 145, 255), RGB(105, 245, 160)};
    for (int slot = 0; slot < (dm ? 3 : 2); ++slot) {
        const auto& side = sides[slot];
        const float cx = float(side.cx);
        auto label = [&](const wchar_t* text, float y, int size, COLORREF color) {
            if (!text)
                return;
            const auto key = "entry_" + std::to_string(slot) + "_" + std::to_string(size) + "_" +
                             std::to_string(std::hash<std::wstring_view>{}(text));
            if (auto *tex = ui_cache.get_or_create_tex(main, key.c_str(), 560, 48, [&](HDC dc, int w, int h) {
                    FontGuard font(make_ui_font(size, FW_HEAVY));
                    draw_outlined_text(dc, font.f, {2, 0, w - 2, h}, text, color, RGB(10, 8, 22),
                                       DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                }))
                scope.draw_tex_rect(cx - 280, y, 560, 48, tex);
        };
        if (side.ready) {
            if (auto* tex = lookup_native_texture(boards[slot])) {
                D3DSURFACE_DESC td{};
                if (SUCCEEDED(tex->GetLevelDesc(0, &td)) && td.Width && td.Height) {
                    const float scale = std::min(500.0f / td.Width, 620.0f / td.Height);
                    const float w = td.Width * scale, h = td.Height * scale;
                    scope.draw_tex_rect(cx - w / 2, 530 - h / 2, w, h, tex);
                    if (slot < 2 && guitar::entry_ui.player_info[slot].valid) {
                        auto& info = guitar::entry_ui.player_info[slot];
                        const auto key = "board_" + std::to_string(slot) + "_" + std::to_string(info.skill) + "_" +
                                         std::to_string(std::hash<std::string_view>{}(info.title) ^
                                                        (std::hash<std::string_view>{}(info.name) << 1));
                        if (auto *header =
                                ui_cache.get_or_create_tex(main, key.c_str(), 356, 48, [&](HDC dc, int, int) {
                                    auto wide = [](const char* text) {
                                        std::wstring out(64, L'\0');
                                        int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, out.data(),
                                                                    64);
                                        if (n <= 0)
                                            n = MultiByteToWideChar(932, 0, text, -1, out.data(), 64);
                                        out.resize(n > 0 ? size_t(n - 1) : 0);
                                        return out;
                                    };
                                    const auto title = wide(info.title), name = wide(info.name);
                                    const auto field = [&](const wchar_t* text, RECT r, int size, DWORD align) {
                                        FontGuard font(make_ui_font(size, FW_HEAVY));
                                        draw_outlined_text(dc, font.f, r, text, RGB(255, 255, 255), RGB(10, 8, 22),
                                                           align | DT_END_ELLIPSIS | DT_NOPREFIX | DT_VCENTER |
                                                               DT_SINGLELINE);
                                    };
                                    field(title.c_str(), {11, 6, 262, 23}, 14, DT_LEFT);
                                    field(name.c_str(), {11, 21, 262, 46}, 21, DT_LEFT);
                                    wchar_t skill[32];
                                    swprintf_s(skill, L"%.2f", info.skill / 100.0);
                                    field(skill, {274, 21, 347, 46}, 19, DT_RIGHT);
                                }))
                            scope.draw_tex_rect(cx - w / 2, 530 - h / 2, w, 48.f * w / 356, header);
                    }
                }
            }
        }
        const bool panel = side.ready || side.copied;
        label(names[slot], panel ? 110.f : 430.f, 34, colors[slot]);
        if (side.mask && panel) {
            label(side.status, 230.f, 34, RGB(255, 255, 255));
            label(side.mask, 753.f, 40, colors[slot]);
            label(side.hint, 821.f, 23, RGB(255, 255, 255));
            continue;
        }
        label(side.status, panel ? 920.f : 490.f, 30, RGB(255, 255, 255));
        label(side.hint, panel ? 970.f : 544.f, 23, RGB(255, 255, 255));
        label(side.mask, 598.f, 40, colors[slot]);
    }
}

// Reuse the game's rendered chart tile, before the selection outlines
// are added. Keep the original art at canvas resolution between scenes.
struct ChartTile {
    Microsoft::WRL::ComPtr<IDirect3DSurface9> surface;
    RECT source{};
    int chart = -1;
    bool on_grid = false;

    void update(const Main& main) {
        const auto grid = guitar::query_diff_grid();
        if (grid.visible) {
            if (!on_grid) {
                chart = -1;
                guitar::transition::selected = -1;
            }
            on_grid = true;
            const int current = guitar::transition::tile(grid.p2_part, grid.p2_diff);
            if (current == chart && grid.p2_confirmed)
                return;
            auto cell = grid.cells[grid.p2_part][grid.p2_diff];
            InflateRect(&cell, -3, -3);
            const RECT area = main.pixels(cell);
            const RECT dst{0, 0, area.right - area.left, area.bottom - area.top};
            if (!surface &&
                FAILED(main.device->CreateRenderTarget(main.width / 6, main.height / 5, main.format,
                                                       D3DMULTISAMPLE_NONE, 0, FALSE, surface.GetAddressOf(), nullptr)))
                return;
            if (SUCCEEDED(main.device->StretchRect(main.image, &area, surface.Get(), &dst, D3DTEXF_NONE))) {
                source = dst;
                chart = current;
            }
            return;
        }
        on_grid = false;
        if (surface && chart >= 0 && guitar::transition::visible() && chart == guitar::transition::selected)
            main.copy(surface.Get(), source, {1206, 205, 1474, 379});
    }
};
ChartTile chart_tile;
FN(
    void draw_diff_grid(const Main& main), const auto snap = guitar::query_diff_grid(); if (!snap.visible) return;
    const bool same = snap.p1_part == snap.p2_part && snap.p1_diff == snap.p2_diff;
    const RECT p1_cell = snap.cells[snap.p1_part][snap.p1_diff];
    const RECT p2_cell = snap.cells[snap.p2_part][snap.p2_diff];
    const auto rects = guitar::compute_diff_cell_rects(p1_cell, same); const RECT r1 = same ? rects.p1 : p1_cell;
    const RECT r2 = same ? rects.p2 : p2_cell;
    const D3DCOLOR orange = D3DCOLOR_XRGB(255, 145, 0), purple = D3DCOLOR_XRGB(185, 95, 255),
    halo = D3DCOLOR_XRGB(10, 8, 22), white = D3DCOLOR_XRGB(255, 255, 255);
    RECT r1_outer = r1; InflateRect(&r1_outer, 2, 2); main.border(r1_outer, 2, halo); main.border(r1, 6, orange);
    if (!same) {
        RECT r1_inner = r1;
        InflateRect(&r1_inner, -6, -6);
        main.border(r1_inner, 2, white);
        RECT r2_outer = r2;
        InflateRect(&r2_outer, 2, 2);
        main.border(r2_outer, 2, halo);
    } main.border(r2, 6, purple);
    RECT r2_inner = r2; InflateRect(&r2_inner, -6, -6); main.border(r2_inner, 2, white);
    constexpr int badge_h = 30, badge_gap = 8, badge_inset = 6;
    auto draw_diff_badge =
        [&](const char* key, const wchar_t* label, int bw, bool is_p2, int x, int y) {
            if (auto *surf = ui_cache.get_or_create(main, key, bw, badge_h, [&](HDC hdc, uint32_t* bits, int w, int h) {
                    const uint32_t top = is_p2 ? 0xC06EFFu : 0xFF9E1Bu;
                    const uint32_t bot = is_p2 ? 0x7E2BE2u : 0xE06000u;
                    fill_vgrad_buf(bits, w, h, {0, 0, w, h}, top, bot);
                    stroke_rect_buf(bits, w, h, {0, 0, w, h}, 2, 0x0A0816u);
                    fill_rect_buf(bits, w, h, {2, 2, w - 2, 4}, 0xFFFFFFu);
                    FontGuard font(make_ui_font(20, FW_HEAVY));
                    draw_outlined_text(hdc, font.f, {0, 0, w, h}, label, RGB(255, 255, 255), RGB(10, 8, 22),
                                       DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                }))
                main.copy(surf, {0, 0, bw, badge_h}, {x, y, x + bw, y + badge_h});
        };
    const LONG guitar_left = snap.cells[0][snap.p1_diff].left;
    const LONG bass_right = snap.cells[1][snap.p2_diff].right; const int w1 = snap.p1_confirmed ? 72 : 44;
    const int w2 = snap.p2_confirmed ? 72 : 44;
    const int x1 = snap.p1_part == 0 ? std::max(4, int(guitar_left) - w1 - badge_gap) : int(bass_right) + badge_gap;
    const int x2 = snap.p2_part == 0 ? std::max(4, int(guitar_left) - w2 - badge_gap) : int(bass_right) + badge_gap;
    draw_diff_badge(snap.p1_confirmed ? "diff_p1_ok" : "diff_p1", snap.p1_confirmed ? L"P1 OK" : L"P1", w1, false, x1,
                    int(std::max(4L, p1_cell.top + badge_inset)));
    draw_diff_badge(snap.p2_confirmed ? "diff_p2_ok" : "diff_p2", snap.p2_confirmed ? L"P2 OK" : L"P2", w2, true, x2,
                    int(std::max(4L, p2_cell.bottom - badge_h - badge_inset))))
FN(
    void draw(IDirect3DDevice9* device, IDirect3DSurface9* dst), const auto scr = nav.prompt.screen;
    nav.popup.drawn = false; D3DSURFACE_DESC desc{};
    if (config.guitar_two_player && SUCCEEDED(dst->GetDesc(&desc)))
        chart_tile.update({device, dst, int(desc.Width), int(desc.Height), desc.Format});
    const bool draw_diff = guitar::diff_grid_visible(); const bool draw_login = guitar::login_overlay_visible();
    if (!draw_login) pin_source_page = -1;
    if ((scr == Screen::Hidden && !draw_diff && !draw_login) || scr == Screen::Start ||
        (scr == Screen::Playing && nav.hold == Navigator::Hold::None) ||
        (scr == Screen::Songs && nav.hold != Navigator::Hold::Exit && !nav.exiting && !draw_diff) ||
        FAILED(dst->GetDesc(&desc))) return;
    const Main main{device, dst, int(desc.Width), int(desc.Height), desc.Format};
    if (scr == Screen::Style || scr == Screen::Lane) {
        const LONG x = scr == Screen::Style ? (nav.choice ? 974 : 404) : (135 + nav.choice * 554);
        main.focus(scr == Screen::Style ? RECT{x, 311, x + 543, 786} : RECT{x, 299, x + 539, 817},
                   scr == Screen::Style ? 8 : 7);
    } else if (scr == Screen::Songs) {
        if (nav.hold == Navigator::Hold::Exit || nav.exiting)
            main.progress({1700, 112, 1900, 126},
                          nav.exiting ? .5 + field<int>(at(target::get().premium_timer), LN::premium_progress) / 120.
                                      : .5 * nav.progress);
    } else if (scr != Screen::Hidden && !draw_login) {
        const bool need_arrows = scr == Screen::Settings && cabinet_instrument() == Instrument::Guitar && !arrows &&
                                 seconds() >= next_sample;
        if (need_arrows) {
            next_sample = seconds() + .5;
            capture_arrows(main);
        }
        if ((nav.popup.drawn = draw_original(main)) && scr == Screen::Settings &&
            cabinet_instrument() == Instrument::Guitar && arrows) {
            main.copy(arrows.Get(), {0, 0, 68, 68}, {187, 936, 221, 970});
            main.copy(arrows.Get(), {68, 0, 136, 68}, {232, 936, 266, 970});
        }
    } if (draw_login) draw_entry_indicators(main);
    if (draw_diff) draw_diff_grid(main))
FN(void reset(), chart_tile = {}; arrows.Reset(); pin_buttons.Reset(); pin_source_page = -1; ui_cache.clear();
   overlay_pass.reset(); numpad = {}; split_numpad = {};
   WHEN(nav.pressed, routing::send_native_pointer({routing::InputEvent::Up, nav.point})); nav = {})
} // namespace navigation
} // namespace gd
#undef HK
#undef FN
#undef WHEN
