#include "mod.h"
#include <algorithm>
#include <bcrypt.h>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <memory>
#include <mutex>
#include <stdexcept>

namespace gd {
Config config;
HMODULE self = nullptr, game = nullptr;
static std::mutex log_mutex;
void log(const char* format, ...) {
    char text[2048];
    va_list args;
    va_start(args, format);
    vsnprintf_s(text, sizeof(text), _TRUNCATE, format, args);
    va_end(args);
    std::lock_guard<std::mutex> guard(log_mutex);
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(self, path, MAX_PATH);
    if (auto slash = wcsrchr(path, L'\\'))
        slash[1] = 0;
    wcscat_s(path, L"gd-arena-fix.log");
    FILE* file = nullptr;
    // The first successful open starts this launch's log, including early
    // configuration errors. The mutex also serializes concurrent first writes.
    static bool started = false;
    _wfopen_s(&file, path, started ? L"a" : L"w");
    if (file) {
        started = true;
        fprintf(file, "[%.6f] %s\n", seconds(), text);
        fclose(file);
    }
    OutputDebugStringA(text);
}
double seconds() {
    static const double frequency = [] {
        LARGE_INTEGER v;
        QueryPerformanceFrequency(&v);
        return double(v.QuadPart);
    }();
    LARGE_INTEGER v;
    QueryPerformanceCounter(&v);
    return double(v.QuadPart) / frequency;
}
bool write_memory(void* destination, const void* source, size_t size) {
    DWORD protection;
    if (!VirtualProtect(destination, size, PAGE_EXECUTE_READWRITE, &protection))
        return false;
    memcpy(destination, source, size);
    FlushInstructionCache(GetCurrentProcess(), destination, size);
    DWORD ignored;
    return VirtualProtect(destination, size, protection, &ignored) != FALSE;
}
void* at(uintptr_t va) {
    return reinterpret_cast<uint8_t*>(game) + (va - target::get().preferred_base);
}
static void** find_import(HMODULE module, const char* name, const char* dll, unsigned ordinal) {
    auto base = reinterpret_cast<uint8_t*>(module);
    if (!base || reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_magic != IMAGE_DOS_SIGNATURE)
        return nullptr;
    auto nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC)
        return nullptr;
    auto directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!directory.VirtualAddress)
        return nullptr;
    auto desc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + directory.VirtualAddress);
    for (; desc->Name; ++desc) {
        if (dll && _stricmp(reinterpret_cast<const char*>(base + desc->Name), dll))
            continue;
        if (!desc->OriginalFirstThunk)
            continue;
        auto names = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + desc->OriginalFirstThunk);
        auto slots = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + desc->FirstThunk);
        for (; names->u1.AddressOfData; ++names, ++slots) {
            if (IMAGE_SNAP_BY_ORDINAL64(names->u1.Ordinal)) {
                if (!name && IMAGE_ORDINAL64(names->u1.Ordinal) == ordinal)
                    return reinterpret_cast<void**>(&slots->u1.Function);
                continue;
            }
            if (!name)
                continue;
            auto item = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
            if (!strcmp(reinterpret_cast<const char*>(item->Name), name))
                return reinterpret_cast<void**>(&slots->u1.Function);
        }
    }
    return nullptr;
}
void** import_slot(HMODULE module, const char* name) {
    return find_import(module, name, nullptr, 0);
}
void** import_ordinal(HMODULE module, const char* dll, unsigned ordinal) {
    return find_import(module, nullptr, dll, ordinal);
}
std::string sha256_file(const wchar_t* path) {
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return {};
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    std::string result;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0 &&
        BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0) {
        uint8_t buffer[65536], digest[32];
        DWORD read;
        bool good = true;
        while (true) {
            if (!ReadFile(file, buffer, sizeof(buffer), &read, nullptr)) {
                good = false;
                break;
            }
            if (!read)
                break;
            if (BCryptHashData(hash, buffer, read, 0) < 0) {
                good = false;
                break;
            }
        }
        if (good && BCryptFinishHash(hash, digest, sizeof(digest), 0) >= 0) {
            char hex[65];
            for (size_t i = 0; i < sizeof(digest); ++i)
                sprintf_s(hex + i * 2, 3, "%02x", digest[i]);
            result = hex;
        }
    }
    if (hash)
        BCryptDestroyHash(hash);
    if (algorithm)
        BCryptCloseAlgorithmProvider(algorithm, 0);
    CloseHandle(file);
    return result;
}
// Only read metadata from the loaded module. The disk file can differ from
// what the game is running when a launcher applies patches in memory.
template <typename T> static bool read_image_metadata(HMODULE module, size_t offset, T& result) {
    const auto address = reinterpret_cast<uintptr_t>(module) + offset;
    SIZE_T size = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), &result, sizeof(T), &size) &&
           size == sizeof(T);
}
static bool matches_image_build(HMODULE module, size_t section_offset, const IMAGE_NT_HEADERS64& nt,
                                const target::Profile& profile) {
    const auto& build = profile.build;
    const auto& opt = nt.OptionalHeader;
    if (opt.SizeOfCode != build.code_size || opt.AddressOfEntryPoint != build.entrypoint ||
        opt.SizeOfImage != build.image_size || nt.FileHeader.NumberOfSections != build.sections.size() ||
        section_offset + build.sections.size() * sizeof(IMAGE_SECTION_HEADER) > opt.SizeOfHeaders ||
        opt.SizeOfHeaders > build.sections.front().rva)
        return false;
    for (const auto& layout : build.sections) {
        IMAGE_SECTION_HEADER section{};
        if (!read_image_metadata(module, section_offset, section) || section.VirtualAddress != layout.rva ||
            section.Misc.VirtualSize != layout.virtual_size || section.Characteristics != layout.characteristics)
            return false;
        section_offset += sizeof(section);
    }
    std::array<uint8_t, 24> codeview{};
    if (!read_image_metadata(module, build.codeview_rva, codeview) || codeview != build.codeview_id)
        return false;
    const auto base = reinterpret_cast<uintptr_t>(module);
    return reinterpret_cast<uintptr_t>(GetProcAddress(module, "dll_entry_init")) == base + build.avs_init &&
           reinterpret_cast<uintptr_t>(GetProcAddress(module, "dll_entry_main")) == base + build.avs_main;
}
bool validate_game(HMODULE module) {
    target::selected = nullptr;
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 nt{};
    if (!module || !read_image_metadata(module, 0, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE ||
        dos.e_lfanew < static_cast<LONG>(sizeof(dos)) || dos.e_lfanew >= 4096 ||
        !read_image_metadata(module, dos.e_lfanew, nt) || nt.Signature != IMAGE_NT_SIGNATURE ||
        nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 || !(nt.FileHeader.Characteristics & IMAGE_FILE_DLL) ||
        nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
        nt.FileHeader.SizeOfOptionalHeader != sizeof(IMAGE_OPTIONAL_HEADER64))
        return false;
    const target::Profile* match = nullptr;
    for (const auto* profile : target::supported) {
        if (!matches_image_build(module, static_cast<size_t>(dos.e_lfanew) + sizeof(nt), nt, *profile))
            continue;
        if (match)
            return false;
        match = profile;
    }
    target::selected = match;
    if (match)
        log("gdxg.dll loaded build: %s (PE layout, CodeView ID and AVS entry points verified)", match->name);
    return match != nullptr;
}
// Replace individual slots in the existing table. Native D3D implementations
// can use private slots beyond the public COM interface: cloning only the public
// table truncates those slots and is unsafe. Calls still chain to Spice wrappers.
struct Table {
    void** address;
    std::unique_ptr<void*[]> original;
    size_t count;
};
static std::vector<Table> tables;
static std::mutex tables_mutex;
// Device, swap chain and D3D calls can alternate on the same thread.
// Cache only immutable snapshots. A pre-registration miss must stay a miss.
struct OriginalTableCache {
    void** address = nullptr;
    void** original = nullptr;
    size_t count = 0;
};

void hook_method(void* object, size_t count, size_t index, void* replacement) {
    std::lock_guard<std::mutex> guard(tables_mutex);
    auto current = *reinterpret_cast<void***>(object);
    if (std::none_of(tables.begin(), tables.end(), [=](auto& table) { return table.address == current; })) {
        Table table{current, std::make_unique<void*[]>(count), count};
        memcpy(table.original.get(), current, count * sizeof(void*));
        tables.push_back(std::move(table));
    }
    if (!write_memory(current + index, &replacement, sizeof(replacement)))
        throw std::runtime_error("cannot write COM method slot");
}
static thread_local OriginalTableCache cache[4];
static void* lookup_original(void** current, size_t index) {
    static thread_local unsigned next = 0;
    std::lock_guard<std::mutex> guard(tables_mutex);
    for (auto& table : tables)
        if (table.address == current) {
            if (index >= table.count)
                return current[index];
            cache[next++ % std::size(cache)] = {table.address, table.original.get(), table.count};
            return table.original[index];
        }
    return current[index];
}
void* original_method(void* object, size_t index) {
    auto current = *reinterpret_cast<void***>(object);
    for (const auto& entry : cache)
        if (entry.address == current && index < entry.count)
            return entry.original[index];
    return lookup_original(current, index);
}
} // namespace gd
