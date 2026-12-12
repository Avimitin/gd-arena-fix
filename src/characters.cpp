#include "characters.h"
#include "live2d_fit.h"
#include <atomic>
#include <algorithm>
#include <roapi.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <fstream>
#include <map>
#include <mutex>

namespace gd::characters {
namespace fs = std::filesystem;
// Count decoded texels, since a small compressed file can still allocate
// hundreds of MiB in the game. Bound decoder input separately.
void TextureBudget::fit(unsigned& width, unsigned& height) {
    if (!width || !height || width > 8192 || height > 8192)
        throw std::runtime_error("unsupported texture dimensions");
    if (width > 4096 || height > 4096) {
        width = (width + 1) / 2;
        height = (height + 1) / 2;
    }
    if (width * height > remaining)
        throw std::runtime_error("texture budget exceeded");
    remaining -= width * height;
}
// Called on the package loading thread with COM initialized. Send the
// native loader PNG bytes so it still owns all Cubism textures.
void TextureBudget::prepare_png(Bytes& data) {
    using Microsoft::WRL::ComPtr;
    using winrt::check_hresult;
    if (data.size() < 33 || data.size() > UINT_MAX || memcmp(data.data(), "\x89PNG\r\n\x1a\n", 8))
        throw std::runtime_error("expected PNG texture");
    ComPtr<IWICImagingFactory> factory;
    check_hresult(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
    ComPtr<IWICStream> source;
    check_hresult(factory->CreateStream(&source));
    check_hresult(source->InitializeFromMemory(data.data(), UINT(data.size())));
    ComPtr<IWICBitmapDecoder> decoder;
    check_hresult(factory->CreateDecoderFromStream(source.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder));
    ComPtr<IWICBitmapFrameDecode> frame;
    check_hresult(decoder->GetFrame(0, &frame));
    UINT w, h;
    check_hresult(frame->GetSize(&w, &h));
    const UINT original = w;
    const UINT originalHeight = h;
    fit(w, h);
    if (original == w && originalHeight == h)
        return;
    ComPtr<IWICBitmapScaler> scaler;
    check_hresult(factory->CreateBitmapScaler(&scaler));
    check_hresult(scaler->Initialize(frame.Get(), w, h, WICBitmapInterpolationModeFant));
    ComPtr<IStream> output;
    check_hresult(CreateStreamOnHGlobal(nullptr, TRUE, &output));
    ComPtr<IWICBitmapEncoder> encoder;
    check_hresult(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder));
    check_hresult(encoder->Initialize(output.Get(), WICBitmapEncoderNoCache));
    ComPtr<IWICBitmapFrameEncode> dest;
    check_hresult(encoder->CreateNewFrame(&dest, nullptr));
    check_hresult(dest->Initialize(nullptr));
    check_hresult(dest->SetSize(w, h));
    auto format = GUID_WICPixelFormat32bppBGRA;
    check_hresult(dest->SetPixelFormat(&format));
    check_hresult(dest->WriteSource(scaler.Get(), nullptr));
    check_hresult(dest->Commit());
    check_hresult(encoder->Commit());
    STATSTG stat{};
    check_hresult(output->Stat(&stat, STATFLAG_NONAME));
    if (!stat.cbSize.QuadPart || stat.cbSize.QuadPart > (80u << 20))
        throw std::runtime_error("invalid scaled image size");
    Bytes resized(stat.cbSize.LowPart);
    check_hresult(output->Seek({}, STREAM_SEEK_SET, nullptr));
    ULONG read = 0;
    check_hresult(output->Read(resized.data(), ULONG(resized.size()), &read));
    if (read != resized.size())
        throw std::runtime_error("incomplete scaled image");
    // The decoder references data through source until it is released.
    scaler.Reset();
    frame.Reset();
    decoder.Reset();
    source.Reset();
    data.swap(resized);
}
Bytes read_file(const fs::path& path, size_t limit) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    auto n = std::streamoff(f.tellg());
    if (n <= 0 || uint64_t(n) > limit)
        throw std::runtime_error("missing or oversized asset");
    Bytes bytes(static_cast<size_t>(n));
    f.seekg(0);
    if (!f.read(reinterpret_cast<char*>(bytes.data()), n))
        throw std::runtime_error("incomplete asset");
    return bytes;
}
fs::path asset(const fs::path& root, const fs::path& ref) {
    if (ref.empty() || ref.has_root_path() || ref.native().find_first_of(L":\0", 0, 2) != std::wstring::npos)
        throw std::runtime_error("invalid asset path");
    auto file = fs::canonical(root / ref);
    auto relative = file.lexically_relative(fs::canonical(root));
    if (relative.empty() || *relative.begin() == L".." || !fs::is_regular_file(file))
        throw std::runtime_error("asset outside model directory");
    return file;
}

namespace {
namespace layout = target::layout::characters;
using namespace winrt::Windows::Data::Json;
using Load = void*(__fastcall*)(void*, unsigned*);
using Create = void*(__fastcall*)(void*, const char*);
using Draw = intptr_t(__fastcall*)(uint8_t*, const uint8_t*);
Load original_load;
Create original_create;
Draw original_draw;
constexpr std::string_view folders[]{"000_rio", "001_kyoka", "002_gen"};
constexpr size_t slots = std::size(folders);
static_assert(slots == std::size(names));
struct Package {
    std::map<std::string, Bytes, std::less<>> files;
    bool failed = false;
};
Package packages[slots];
std::atomic_bool replaced[slots]{};
bool auto_fit = false;
std::mutex packages_mutex;
// Scene changes may allocate fresh model addresses. Bound the history
// while allowing multiple views of the same character.
struct Instance {
    const void* model{};
    size_t slot{};
    Kind kind{};
    Framing fit{};
};
std::array<Instance, slots * 8> models{};
std::mutex models_mutex;

size_t slot_for(std::string_view& path) {
    if (!path.starts_with("/data/product/live2d/"))
        return slots;
    path.remove_prefix(sizeof("/data/product/live2d/") - 1);
    const auto slash = path.find('/');
    if (slash != path.npos)
        for (size_t i = 0; i < slots; ++i)
            if (path.substr(0, slash) == folders[i]) {
                path.remove_prefix(slash + 1);
                return i;
            }
    return slots;
}

JsonObject parse(std::string_view text) {
    if (text.starts_with("\xef\xbb\xbf"))
        text.remove_prefix(3);
    return JsonObject::Parse(winrt::to_hstring(text));
}
std::string_view as_text(const Bytes& bytes) {
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}
struct Apartment {
    HRESULT result = RoInitialize(RO_INIT_MULTITHREADED);
    ~Apartment() {
        if (SUCCEEDED(result))
            RoUninitialize();
    }
};

// Build an in-memory manifest with stable ASCII resource names. Keep the
// cabinet's motion groups and completion callbacks even for VTube exports
// with no motion files. All dependencies must be available before swapping.
Package prepare(const fs::path& path, std::string_view native) {
    Apartment apartment;
    auto source = parse(as_text(read_file(path, 4 << 20)));
    if (source.GetNamedNumber(L"Version") != 3)
        throw std::runtime_error("expected Cubism model3");
    auto src = source.GetNamedObject(L"FileReferences");
    auto manifest = parse(native);
    auto refs = manifest.GetNamedObject(L"FileReferences");
    Package result;
    size_t remaining = 192 << 20;
    auto load = [&](const winrt::hstring& ref, const std::string& alias) -> Bytes& {
        auto& data = result.files[alias];
        data = read_file(asset(path.parent_path(), ref.c_str()), remaining);
        remaining -= data.size();
        return data;
    };
    auto& moc = load(src.GetNamedString(L"Moc"), "gd.moc3");
    auto check = reinterpret_cast<int(__fastcall*)(void*, unsigned)>(at(target::get().moc_check.address));
    if (moc.size() < 1920 || memcmp(moc.data(), "MOC3", 4) || !moc[4] || moc[4] > 5 || moc[5] != 0 ||
        !check(moc.data(), unsigned(moc.size())))
        throw std::runtime_error("invalid or unsupported MOC3");
    refs.SetNamedValue(L"Moc", JsonValue::CreateStringValue(L"gd.moc3"));
    auto textures = src.GetNamedArray(L"Textures");
    if (!textures.Size() || textures.Size() > 16)
        throw std::runtime_error("invalid texture count");
    JsonArray aliases;
    TextureBudget budget;
    for (unsigned i = 0; i < textures.Size(); ++i) {
        const auto name = "gd" + std::to_string(i) + ".png";
        auto& png = load(textures.GetStringAt(i), name);
        remaining += png.size();
        budget.prepare_png(png);
        if (png.size() > remaining)
            throw std::runtime_error("package too large");
        remaining -= png.size();
        aliases.Append(JsonValue::CreateStringValue(winrt::to_hstring(name)));
    }
    refs.SetNamedValue(L"Textures", aliases);
    if (src.HasKey(L"Physics")) {
        parse(as_text(load(src.GetNamedString(L"Physics"), "gd.physics3.json")));
        refs.SetNamedValue(L"Physics", JsonValue::CreateStringValue(L"gd.physics3.json"));
    } else if (refs.HasKey(L"Physics"))
        refs.Remove(L"Physics");
    for (auto key : {L"Groups", L"HitAreas", L"Layout"})
        if (source.HasKey(key))
            manifest.SetNamedValue(key, source.GetNamedValue(key));
    auto json = winrt::to_string(manifest.Stringify());
    result.files["manifest"] = Bytes(json.begin(), json.end());
    return result;
}

// The game passes an owning MSVC string by value. Its reader destroys it,
// and its buffer release function always uses the game's aligned allocator.
void* copy_buffer(const Bytes& data, unsigned* size) {
    auto alloc = reinterpret_cast<void*(__fastcall*)(size_t, size_t)>(at(target::get().game_alloc.address));
    void* memory = alloc(data.size() + 1, 64);
    if (!memory)
        return nullptr;
    memcpy(memory, data.data(), data.size());
    static_cast<uint8_t*>(memory)[data.size()] = 0;
    *size = unsigned(data.size());
    return memory;
}
void* __fastcall load(void* name, unsigned* size) {
    auto words = static_cast<const uintptr_t*>(name);
    std::string_view path(words[3] < 16 ? static_cast<const char*>(name) : reinterpret_cast<const char*>(words[0]),
                          words[2]);
    const size_t slot = slot_for(path);
    if (slot == slots || config.characters[slot].empty())
        return original_load(name, size);
    const bool manifest = path.ends_with(".model3.json");
    if (!manifest && !path.starts_with("gd"))
        return original_load(name, size);
    if (!manifest) {
        std::lock_guard lock(packages_mutex);
        const auto& files = packages[slot].files;
        auto it = files.find(path);
        if (it != files.end()) {
            auto memory = copy_buffer(it->second, size);
            if (memory && path == "gd.moc3")
                replaced[slot] = true;
            reinterpret_cast<void(__fastcall*)(void*)>(at(target::get().game_string_free.address))(name);
            return memory;
        }
        return original_load(name, size);
    }
    void* native = original_load(name, size);
    if (!native || !*size)
        return native;
    std::lock_guard lock(packages_mutex);
    auto& package = packages[slot];
    if (package.failed)
        return native;
    try {
        if (kind(config.characters[slot]) != Kind::Live2D)
            return native;
        if (package.files.empty()) {
            log("Characters: %ls preparing Live2D package", names[slot]);
            package = prepare(config.characters[slot], {static_cast<const char*>(native), *size});
            log("Characters: %ls Live2D package ready (%zu files)", names[slot], package.files.size());
        }
        if (auto memory = copy_buffer(package.files.at("manifest"), size)) {
            reinterpret_cast<void(__fastcall*)(void*)>(at(target::get().cubism_release.address))(native);
            return memory;
        }
    } catch (const std::exception& e) {
        package.failed = true;
        log("Characters: %ls Live2D error (%s), using original", names[slot], e.what());
    } catch (...) {
        package.failed = true;
        log("Characters: %ls Live2D package invalid or incomplete, using original", names[slot]);
    }
    return native;
}

void* __fastcall create(void* manager, const char* file) {
    std::string_view path = file ? file : "";
    const size_t slot = slot_for(path);
    void* model = original_create(manager, file);
    if (model) {
        std::lock_guard lock(models_mutex);
        for (auto& entry : models)
            if (entry.model == model)
                entry = {};
        try {
            const auto type = slot < slots ? kind(config.characters[slot]) : Kind::Original;
            if (type == Kind::Pmx || (type == Kind::Live2D && auto_fit)) {
                std::move_backward(models.begin(), models.end() - 1, models.end());
                models.front() = {model, slot, type};
                if (type == Kind::Pmx)
                    log("Characters: %ls PMX attached", names[slot]);
            }
        } catch (...) {
        }
    }
    return model;
}
template <class T> T drawable(const target::Site& site, void* core) {
    return reinterpret_cast<T(__fastcall*)(void*)>(at(site.address))(core);
}
void measure(Instance& instance, const uint8_t* model, const float* view) {
    const auto framework = *reinterpret_cast<const uint8_t* const*>(model + layout::loaded);
    const auto base = *reinterpret_cast<const uint8_t* const*>(model + layout::model_matrix);
    if (!framework || !base)
        return;
    auto core = *reinterpret_cast<void* const*>(framework + layout::core_model);
    if (!core)
        return;
    const auto& p = target::get();
    Drawables geometry{drawable<int>(p.drawable_count, core), drawable<const uint8_t*>(p.drawable_flags, core),
                       drawable<const float*>(p.drawable_opacity, core), drawable<const int*>(p.drawable_sizes, core),
                       drawable<const float* const*>(p.drawable_xy, core)};
    if (instance.fit.measure(geometry, reinterpret_cast<const float*>(base + layout::matrix), view))
        log("Characters: %ls Live2D fit scale %.3f offset %.3f %.3f", names[instance.slot], instance.fit.scale,
            instance.fit.x, instance.fit.y);
}
intptr_t __fastcall draw(uint8_t* model, const uint8_t* matrix) {
    if (!model || !matrix || !*reinterpret_cast<void**>(model + layout::loaded) || !model[layout::visible] ||
        model[layout::hidden])
        return original_draw(model, matrix);
    const auto view = reinterpret_cast<const float*>(matrix + layout::matrix);
    Instance selected{};
    {
        std::lock_guard lock(models_mutex);
        for (auto& entry : models)
            if (entry.model == model) {
                if (entry.kind == Kind::Live2D && !entry.fit.ready && replaced[entry.slot])
                    measure(entry, model, view);
                selected = entry;
                break;
            }
    }
    if (selected.kind == Kind::Pmx && draw_pmx(selected.slot, view))
        return 0;
    if (selected.fit.ready) {
        // Native draw multiplies in place. Give it a private copy of the
        // CubismMatrix44 so the next character never inherits the correction.
        struct Matrix {
            uintptr_t vtable;
            float data[16];
        };
        static_assert(offsetof(Matrix, data) == layout::matrix);
        Matrix adjusted;
        memcpy(&adjusted, matrix, sizeof(adjusted));
        selected.fit.apply(adjusted.data);
        return original_draw(model, reinterpret_cast<const uint8_t*>(&adjusted));
    }
    return original_draw(model, matrix);
}
bool matches(const target::Site& site) {
    return site.address && site.signature.length &&
           !memcmp(at(site.address), site.signature.storage.data(), site.signature.length);
}
} // namespace
void configure(const target::Profile& p, std::vector<DiagnosticHook>& hooks) {
    bool live = false, pmx = false;
    for (const auto& path : config.characters) {
        live |= kind(path) == Kind::Live2D;
        pmx |= kind(path) == Kind::Pmx;
    }
    if (live) {
        if (matches(p.cubism_read) && matches(p.cubism_release) && matches(p.game_alloc) &&
            matches(p.game_string_free) && matches(p.moc_check))
            hooks.push_back(
                bind_hook(p.cubism_read, reinterpret_cast<void*>(load), reinterpret_cast<void**>(&original_load)));
        else
            log("Characters: Live2D disabled, loader signature mismatch");
    }
    auto_fit = live && config.live2d_auto_fit && matches(p.drawable_count) && matches(p.drawable_flags) &&
               matches(p.drawable_opacity) && matches(p.drawable_sizes) && matches(p.drawable_xy);
    if (live && config.live2d_auto_fit && !auto_fit)
        log("Characters: Auto Fit disabled, Cubism signature mismatch");
    if (pmx || auto_fit) {
        if (matches(p.cubism_model) && matches(p.cubism_draw)) {
            hooks.push_back(
                bind_hook(p.cubism_model, reinterpret_cast<void*>(create), reinterpret_cast<void**>(&original_create)));
            hooks.push_back(
                bind_hook(p.cubism_draw, reinterpret_cast<void*>(draw), reinterpret_cast<void**>(&original_draw)));
        } else
            log("Characters: PMX and Auto Fit disabled, renderer signature mismatch");
    }
}
} // namespace gd::characters
