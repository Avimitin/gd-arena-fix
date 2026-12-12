#include "startup_fonts.h"
#include <bcrypt.h>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <memory>

namespace gd::startup {
namespace {
bool valid(const Glyph& glyph) {
    const auto& m = glyph.metrics;
    if (!glyph.font || glyph.character > 65535 || m.gmBlackBoxX > 512 || m.gmBlackBoxY > 512 ||
        m.gmptGlyphOrigin.x < -512 || m.gmptGlyphOrigin.x > 512 || m.gmptGlyphOrigin.y < -512 ||
        m.gmptGlyphOrigin.y > 512 || m.gmCellIncX < -512 || m.gmCellIncX > 512 || m.gmCellIncY < -512 ||
        m.gmCellIncY > 512)
        return false;
    return glyph.bytes == ((m.gmBlackBoxX + 3u) & ~3u) * m.gmBlackBoxY;
}
} // namespace
bool Glyphs::decode(std::vector<uint8_t> bytes) {
    if (bytes.empty() || bytes.size() > limit)
        return false;
    decltype(index) entries;
    for (size_t pos = 0; pos < bytes.size();) {
        if (bytes.size() - pos < sizeof(Glyph))
            return false;
        Glyph g;
        std::memcpy(&g, bytes.data() + pos, sizeof(g));
        if (!valid(g) || g.bytes > bytes.size() - pos - sizeof(g) || entries.size() >= 250000 ||
            !entries.emplace(GlyphKey{g.font, g.character}, pos).second)
            return false;
        pos += sizeof(g) + g.bytes;
    }
    data = std::move(bytes);
    index = std::move(entries);
    return true;
}

bool Glyphs::put(const Glyph& g, const void* pixels) {
    if (!valid(g) || (g.bytes && !pixels) || index.size() >= 250000 || limit - data.size() < sizeof(g) + g.bytes)
        return false;
    const auto pos = data.size();
    if (index.contains({g.font, g.character}))
        return false;
    data.resize(pos + sizeof(g) + g.bytes);
    std::memcpy(data.data() + pos, &g, sizeof(g));
    if (g.bytes)
        std::memcpy(data.data() + pos + sizeof(g), pixels, g.bytes);
    index.emplace(GlyphKey{g.font, g.character}, pos);
    return true;
}

bool Glyphs::get(GlyphKey key, GLYPHMETRICS& metrics, DWORD capacity, void* pixels, DWORD& result) const {
    auto it = index.find(key);
    if (it == index.end())
        return false;
    Glyph g;
    std::memcpy(&g, data.data() + it->second, sizeof(g));
    if (pixels && capacity < g.bytes)
        return false;
    metrics = g.metrics;
    result = g.bytes;
    if (pixels && g.bytes)
        std::memcpy(pixels, data.data() + it->second + sizeof(g), g.bytes);
    return true;
}

namespace {
using Digest = std::array<uint8_t, 32>;
bool digest(std::span<const uint8_t> data, Digest& out) {
    BCRYPT_ALG_HANDLE provider = nullptr;
    if (BCryptOpenAlgorithmProvider(&provider, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        return false;
    const auto result = BCryptHash(provider, nullptr, 0, const_cast<PUCHAR>(data.data()), ULONG(data.size()),
                                   out.data(), ULONG(out.size()));
    BCryptCloseAlgorithmProvider(provider, 0);
    return result >= 0;
}

namespace fs = std::filesystem;
struct Cache {
    Glyphs glyphs;
    fs::path path;
    HDC dc{};
    HGDIOBJ face{};
    uint64_t font{};
    unsigned hits{}, added{}, misses{};
    bool disabled{};
    void open() {
        wchar_t root[MAX_PATH];
        const auto len = GetEnvironmentVariableW(L"LOCALAPPDATA", root, MAX_PATH);
        if (!len || len >= MAX_PATH || !fs::path(root).is_absolute())
            return;
        path = fs::path(root) / L"gd-arena-fix" / L"glyphs-v1.bin";
        std::ifstream stream(path, std::ios::binary | std::ios::ate);
        if (!stream)
            return;
        const auto length = std::streamoff(stream.tellg());
        Digest saved{}, actual{};
        if (length <= std::streamoff(saved.size()) || length > std::streamoff(Glyphs::limit + saved.size()))
            return;
        std::vector<uint8_t> bytes(size_t(length) - saved.size());
        stream.seekg(0);
        if (stream.read(reinterpret_cast<char*>(saved.data()), saved.size()) &&
            stream.read(reinterpret_cast<char*>(bytes.data()), bytes.size()) && digest(bytes, actual) &&
            saved == actual)
            glyphs.decode(std::move(bytes));
    }
    void save() {
        if (disabled || !added || path.empty())
            return;
        Digest hash{};
        auto bytes = glyphs.bytes();
        if (!digest(bytes, hash))
            return;
        fs::create_directories(path.parent_path());
        const auto temp = path.wstring() + L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
        const HANDLE file =
            CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return;
        DWORD written = 0;
        const bool ok = WriteFile(file, hash.data(), DWORD(hash.size()), &written, nullptr) && written == hash.size() &&
                        WriteFile(file, bytes.data(), DWORD(bytes.size()), &written, nullptr) &&
                        written == bytes.size();
        CloseHandle(file);
        if (!ok || !MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING))
            DeleteFileW(temp.c_str());
    }

    uint64_t identify(HDC hdc) {
        const auto current = GetCurrentObject(hdc, OBJ_FONT);
        if (!current)
            return 0;
        if (dc == hdc && face == current)
            return font;
        dc = hdc;
        face = current;
        font = 0;
        // Include the actual selected font's TrueType header (including
        // checkSumAdjustment), requested style, device scale and ANSI mapping.
        struct Identity {
            LOGFONTW description;
            UINT codepage;
            int dx, dy;
            BYTE head[54];
        } id{};
        if (GetObjectW(current, sizeof(id.description), &id.description) != sizeof(id.description) ||
            GetFontData(hdc, 0x64616568, 0, id.head, sizeof(id.head)) != sizeof(id.head))
            return 0;
        id.codepage = GetACP();
        id.dx = GetDeviceCaps(hdc, LOGPIXELSX);
        id.dy = GetDeviceCaps(hdc, LOGPIXELSY);
        Digest hash{};
        if (digest({reinterpret_cast<const uint8_t*>(&id), sizeof(id)}, hash))
            std::memcpy(&font, hash.data(), sizeof(font));
        return font;
    }
};

using InitFonts = void*(__fastcall*)();
InitFonts original_fonts;
thread_local Cache* active{};
// The worker owns only its cache and promise. It never touches the game's
// device context or requires a join during DLL teardown.
using Prepare = std::packaged_task<Cache()>;
thread_local std::future<Cache> prepared;
void CALLBACK prepare_cache(PTP_CALLBACK_INSTANCE, void* context) {
    std::unique_ptr<Prepare> task(static_cast<Prepare*>(context));
    (*task)();
}

void* __fastcall init_fonts() {
    if (active || *static_cast<int*>(at(target::get().startup_machine_stage)) != 8)
        return original_fonts();
    Cache cache;
    const auto start = seconds();
    try {
        if (prepared.valid())
            cache = prepared.get();
        else
            cache.open();
    } catch (...) {
        cache.disabled = true;
    }
    struct Scope {
        ~Scope() {
            active = nullptr;
        }
    } scope;
    active = &cache;
    auto result = original_fonts();
    active = nullptr;
    try {
        cache.save();
    } catch (...) {
        log("Font cache write failed, keeping native glyphs");
    }
    log("Startup fonts: %u cached calls, %u native calls, %u new glyphs, %zu bytes, %.3f s", cache.hits, cache.misses,
        cache.added, cache.glyphs.bytes().size(), seconds() - start);
    return result;
}

void outline(InlineContext& c) {
    // Both sites call the same imported GetGlyphOutlineA. The x64 caller
    // reserves four home slots before the remaining three arguments.
    const auto stack = reinterpret_cast<const uintptr_t*>(c.native_rsp());
    auto dc = reinterpret_cast<HDC>(c.rcx);
    auto metrics = reinterpret_cast<GLYPHMETRICS*>(c.r9);
    const DWORD size = DWORD(stack[4]);
    auto pixels = reinterpret_cast<void*>(stack[5]);
    auto matrix = reinterpret_cast<const MAT2*>(stack[6]);
    static constexpr MAT2 identity{{0, 1}, {0, 0}, {0, 0}, {0, 1}};
    auto* cache = active;
    GlyphKey key{};
    if (cache && !cache->disabled && metrics && c.r8 == GGO_GRAY8_BITMAP && matrix &&
        !std::memcmp(matrix, &identity, sizeof(identity))) {
        key = {cache->identify(dc), uint32_t(c.rdx)};
        DWORD result;
        if (key.font && cache->glyphs.get(key, *metrics, size, pixels, result)) {
            ++cache->hits;
            c.rax = result;
            return;
        }
    }
    auto native = *static_cast<decltype(&GetGlyphOutlineA)*>(at(target::get().glyph_import));
    const DWORD result = native(dc, UINT(c.rdx), UINT(c.r8), metrics, size, pixels, matrix);
    c.rax = result;
    if (!cache)
        return;
    ++cache->misses;
    if (key.font && result != GDI_ERROR && result <= size && (pixels || !result)) {
        try {
            if (cache->glyphs.put({key.font, key.character, result, *metrics}, pixels))
                ++cache->added;
        } catch (...) {
            cache->disabled = true;
        }
    }
}
} // namespace
void prefetch_fonts() {
    if (!original_fonts || prepared.valid())
        return;
    try {
        auto task = std::make_unique<Prepare>([] {
            Cache cache;
            cache.open();
            return cache;
        });
        auto result = task->get_future();
        if (TrySubmitThreadpoolCallback(prepare_cache, task.get(), nullptr)) {
            task.release();
            prepared = std::move(result);
        }
    } catch (...) {
        // init_fonts can still read the cache synchronously.
    }
}

void configure_fonts(const target::Profile& p, std::vector<DiagnosticHook>& hooks, std::vector<InlineHook>& inlines) {
    hooks.push_back(
        bind_hook(p.startup_fonts, reinterpret_cast<void*>(init_fonts), reinterpret_cast<void**>(&original_fonts)));
    inlines.push_back({&p.glyph_measure, outline});
    inlines.push_back({&p.glyph_draw, outline});
}
} // namespace gd::startup
