#include "../src/characters.h"
#include "../src/live2d_fit.h"
#include <cstdio>
#include <cmath>
#include <roapi.h>
using namespace gd::characters;
using namespace std::literals;

namespace {
void require(bool ok) {
    if (!ok)
        throw std::runtime_error("test failed");
}
void test_framing() {
    using Matrix = std::array<float, 16>;
    constexpr Matrix identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    auto camera = identity;
    camera[0] = -2;
    camera[12] = .2f;
    camera[13] = -.4f;
    auto adjusted = camera;
    Placement{}.apply(adjusted.data());
    require(adjusted == camera);
    Placement{150, -10, 15}.apply(adjusted.data());
    require(adjusted[0] == -3 && adjusted[5] == 1.5f);
    require(std::abs(adjusted[12] - .1f) < .0001f && std::abs(adjusted[13] + .9f) < .0001f);
    require(adjusted[10] == 1 && adjusted[15] == 1);
    uint8_t flags[]{1, 0, 1};
    float opacity[]{1, 1, 0};
    int sizes[]{4, 2, 2};
    const float body[]{-1, -2, 1, -2, 1, 2, -1, 2}, hidden[]{-100, -100, 100, 100};
    const float* xy[]{body, hidden, hidden};
    Drawables d{3, flags, opacity, sizes, xy};
    for (float mirror : {1.f, -1.f}) {
        auto model = identity, view = identity;
        model[12] = .7f;
        model[13] = 1.f;
        view[0] = mirror * 4.62f;
        view[5] = 2.6f;
        view[12] = -.07f;
        view[13] = -.77f;
        Framing fit;
        require(fit.measure(d, model.data(), view.data()));
        require(std::abs(fit.scale - 1.84f / 10.4f) < .0001f);
        auto fitted = view;
        fit.apply(fitted.data());
        for (int i = 0; i < 4; ++i) {
            float x = (body[i * 2] + model[12]) * fitted[0] + fitted[12];
            float y = (body[i * 2 + 1] + model[13]) * fitted[5] + fitted[13];
            require(std::abs(x) <= .921f && std::abs(y) <= .921f);
        }
        view[12] += .2f;
        xy[0] = hidden;
        sizes[0] = 2;
        require(fit.measure(d, model.data(), view.data()));
        fit.apply(view.data());
        require(std::abs(view[12] - fitted[12] - .2f) < .0001f && view[5] == fitted[5]);
        xy[0] = body;
        sizes[0] = 4;
    }
    Framing fit;
    flags[0] = 0;
    require(!fit.measure(d, identity.data(), identity.data()) && !fit.ready);
    flags[0] = 1;
    auto view = identity;
    view[0] = 0;
    require(!fit.measure(d, identity.data(), view.data()));
    view[0] = view[5] = .25f;
    require(fit.measure(d, identity.data(), view.data()));
    require(fit.scale == 1 && fit.x == 0 && fit.y == 0);
    fit = {};
    view[12] = 1.4f;
    require(fit.measure(d, identity.data(), view.data()));
    fit.apply(view.data());
    require(fit.scale == 1 && std::abs(view[12] - .67f) < .001f);
}
Bytes triangle() {
    Bytes bytes;
    auto put = [&](auto value) {
        const auto p = reinterpret_cast<const uint8_t*>(&value);
        bytes.insert(bytes.end(), p, p + sizeof(value));
    };
    for (char c : "PMX "sv)
        put(c);
    put(2.f);
    for (int b : {8, 1, 0, 1, 1, 1, 1, 1, 1})
        put(uint8_t(b));
    for (int i = 0; i < 4; ++i)
        put(0);
    put(3);
    for (int i = 0; i < 3; ++i) {
        put(Vertex{float(i), float(i == 1), 0, 0, 0, -1, 0, 0});
        put(uint16_t(0));
        put(1.f);
    }
    put(3);
    for (int i : {0, 1, 2})
        put(uint8_t(i));
    put(0); // textures
    put(1); // one material
    put(0);
    put(0);
    for (int i = 0; i < 11; ++i)
        put(1.f);
    put(uint8_t(1));
    for (int i = 0; i < 5; ++i)
        put(0.f);
    for (int i : {255, 255, 0, 1, 0})
        put(uint8_t(i));
    put(0);
    put(3);
    return bytes;
}
bool rejected(const Bytes& bytes) {
    try {
        parse_pmx(bytes, {});
    } catch (const std::exception&) {
        return true;
    }
    return false;
}
} // namespace
int wmain(int argc, wchar_t** argv) {
    try {
        test_framing();
        require(kind(L"") == Kind::Original && kind(L"model.pmx") == Kind::Invalid);
        require(kind(L"C:\\folder\\test.PMX") == Kind::Pmx);
        require(kind(L"D:\\models\\test.MODEL3.JSON") == Kind::Live2D);
        require(kind(L"C:\\test.model3.json.exe") == Kind::Invalid);
        for (const wchar_t* ext : {L".png", L".PNG", L".jpg", L".JPG", L".jpeg", L".JpEg", L".webp", L".WEBP", L".gif",
                                   L".GIF", L".bmp", L".BMP", L".tif", L".TIF", L".tiff", L".TiFf"}) {
            require(kind(std::wstring(L"C:\\characters\\rio") + ext) == Kind::Image);
            require(kind(std::wstring(L"rio") + ext) == Kind::Invalid);
            require(kind(std::wstring(L"relative\\rio") + ext) == Kind::Invalid);
        }
        for (const wchar_t* bad :
             {L"C:\\characters\\rio.mp4", L"D:\\characters\\kyoka.webm", L"C:\\characters\\gen.exe",
              L"C:\\characters\\rio.png.exe", L"C:\\characters\\rio\"bad.png", L"C:\\characters\\rio\nbad.png"})
            require(kind(bad) == Kind::Invalid);
        TextureBudget budget;
        UINT w = 8192, h = 8192;
        budget.fit(w, h);
        require(w == 4096 && h == 4096 && budget.remaining == 0);
        for (auto dims : {std::pair{1u, 1u}, std::pair{0u, 8192u}, std::pair{8193u, 1u}}) {
            bool failed = false;
            try {
                if (dims.first != 1)
                    budget = {};
                budget.fit(dims.first, dims.second);
            } catch (const std::exception&) {
                failed = true;
            }
            require(failed);
        }
        auto bytes = triangle();
        const auto mesh = parse_pmx(bytes, {});
        require(mesh.vertices.size() == 3 && mesh.indices.size() == 3 && mesh.materials.size() == 1);
        require(mesh.materials[0].texture == -1 && mesh.half_width == 1 && mesh.half_height == .5f);
        bytes.back() = 1;
        require(rejected(bytes));
        bytes.pop_back();
        require(rejected(bytes));
        bytes.resize(16);
        require(rejected(bytes));
        require(rejected({}));
        // Optional local fixtures. No user model files are part of the tests.
        if (argc > 1)
            require(SUCCEEDED(RoInitialize(RO_INIT_MULTITHREADED)));
        for (int i = 1; i < argc; ++i) {
            std::filesystem::path file(argv[i]);
            auto input = read_file(file, 128 << 20);
            if (file.extension() == L".png") {
                TextureBudget scaled;
                scaled.prepare_png(input);
                TextureBudget verify;
                verify.prepare_png(input);
                require(verify.remaining == scaled.remaining);
                std::printf("PNG %u pixels, %zu bytes\n", 4096u * 4096u - verify.remaining, input.size());
                continue;
            }
            auto m = parse_pmx(input, file.parent_path());
            TextureBudget textures;
            for (const auto& path : m.textures) {
                if (!path.is_absolute())
                    continue;
                unsigned width, height;
                textures.inspect_pmx(read_file(path, 128 << 20), width, height);
            }
            std::printf("%zu vertices, %zu indices, %zu materials, %u texels\n", m.vertices.size(), m.indices.size(),
                        m.materials.size(), 4096u * 4096u - textures.remaining);
        }
        if (argc > 1)
            RoUninitialize();
    } catch (const std::exception& e) {
        std::printf("%s\n", e.what());
        return 1;
    }
    return 0;
}
