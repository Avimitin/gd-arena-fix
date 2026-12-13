#include "../src/backgrounds.h"
#include "../src/config.h"
#include "../src/video_transfer.h"
#include <cstdio>
using namespace gd::backgrounds;
int wmain(int argc, wchar_t** argv) {
    D3D11_TEXTURE2D_DESC desc{1920, 1088, 1, 8, DXGI_FORMAT_NV12, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_DECODER};
    if (!transfer::decoder_surface(desc, 7, 1920, 1080) || transfer::decoder_surface(desc, 8, 1920, 1080) ||
        transfer::decoder_surface(desc, 0, 1920, 1090))
        return 12;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (transfer::decoder_surface(desc, 0, 1920, 1080))
        return 13;
    desc.BindFlags = D3D11_BIND_DECODER;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    if (transfer::decoder_surface(desc, 0, 1920, 1080))
        return 14;
    Paths paths;
    if (paths.enabled())
        return 7;
    paths.overrides[2] = L"extreme";
    if (!paths.enabled() || !paths.for_chart(0, false).empty())
        return 8;
    paths.gameplay = L"default";
    if (paths.for_chart(2, false) != L"extreme" || paths.for_chart(1, true) != L"default" ||
        paths.for_chart(4, false) != L"default" || paths.for_chart(~0u, true) != L"default")
        return 9;
    for (unsigned i = 0; i < difficulty_keys.size(); ++i) {
        paths.overrides[i] = difficulty_keys[i];
        if (paths.for_chart(i % 4, i >= 4) != difficulty_keys[i])
            return 10;
    }
    const RECT main{691, 0, 2611, 1080}, left{0, 0, 691, 1080}, right{2611, 0, 3302, 1080};
    if (!main_region(&main) || main_region(&left) || main_region(&right) || main_region(nullptr))
        return 11;
    Detector d;
    if (d.sample(false, false, 0, 5, 24, 1, true, 0) != Scene::None ||
        d.sample(false, true, 7, 0, 24, 1, true, 1) != Scene::Songs ||
        d.sample(false, true, 3, 0, 24, 1, true, 2) != Scene::None ||
        d.sample(false, false, 0, 5, 24, 1, true, 3) != Scene::None ||
        d.sample(false, false, 0, 5, 25, 1, false, 3.5) != Scene::None ||
        d.sample(false, false, 0, 5, 26, 1, true, 4) != Scene::Gameplay ||
        d.sample(false, false, 0, 5, 26, 1, true, 4.03) != Scene::Gameplay ||
        d.sample(false, false, 0, 5, 27, 2, true, 5) != Scene::Result ||
        d.sample(false, false, 0, 5, 27, 2, true, 5.2) != Scene::None ||
        d.sample(true, false, 0, 5, 28, 3, true, 6) != Scene::None ||
        d.sample(false, false, 0, 5, 0, 0, false, 7) != Scene::None)
        return 1;
    if (kind(L"file.jpg") != Kind::Invalid || kind(L"C:\\video.MP4") != Kind::Video ||
        kind(L"C:\\test.png.exe") != Kind::Invalid)
        return 2;
    for (int i = 1; i < argc; i++) {
        if (std::filesystem::path(argv[i]).extension() == L".ini") {
            auto saved = gd::read_config(argv[i]).backgrounds;
            if (i < 3 || saved.songs != argv[1] || saved.gameplay != argv[2] || saved.result != argv[2])
                return 5;
            continue;
        }
        Stream stream(argv[i]);
        Frame frame;
        const bool video = kind(argv[i]) == Kind::Video;
        Microsoft::WRL::ComPtr<IDirect3D9Ex> api;
        Microsoft::WRL::ComPtr<IDirect3DDevice9Ex> device;
        if (video) {
            D3DPRESENT_PARAMETERS pp{};
            pp.Windowed = TRUE;
            pp.hDeviceWindow = GetDesktopWindow();
            pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
            pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
            pp.BackBufferWidth = pp.BackBufferHeight = 32;
            pp.BackBufferFormat = D3DFMT_X8R8G8B8;
            if (FAILED(Direct3DCreate9Ex(D3D_SDK_VERSION, &api)) ||
                FAILED(api->CreateDeviceEx(0, D3DDEVTYPE_HAL, pp.hDeviceWindow, D3DCREATE_HARDWARE_VERTEXPROCESSING,
                                           &pp, nullptr, &device)))
                return 15;
        }
        const auto start = GetTickCount64();
        int count = 0;
        while (GetTickCount64() - start < 5000 && !stream.failed()) {
            if (video) {
                const HRESULT hr = stream.advance(device.Get());
                if (FAILED(hr) || stream.take(frame))
                    return 16;
                if (hr == S_FALSE) {
                    Sleep(1);
                    continue;
                }
                if (!stream.shared())
                    return 17;
                D3DSURFACE_DESC info{};
                Microsoft::WRL::ComPtr<IDirect3DSurface9> surface, cpu;
                if (FAILED(stream.get()->GetSurfaceLevel(0, &surface)) || FAILED(surface->GetDesc(&info)) ||
                    FAILED(device->CreateOffscreenPlainSurface(info.Width, info.Height, info.Format, D3DPOOL_SYSTEMMEM,
                                                               &cpu, nullptr)) ||
                    FAILED(device->GetRenderTargetData(surface.Get(), cpu.Get())))
                    return 18;
                frame.width = info.Width;
                frame.height = info.Height;
                frame.pixels.resize(size_t(info.Width) * info.Height * 4);
                D3DLOCKED_RECT lock{};
                if (FAILED(cpu->LockRect(&lock, nullptr, D3DLOCK_READONLY)))
                    return 19;
                for (unsigned y = 0; y < info.Height; ++y)
                    memcpy(frame.pixels.data() + y * info.Width * 4, static_cast<BYTE*>(lock.pBits) + y * lock.Pitch,
                           info.Width * 4);
                cpu->UnlockRect();
            } else if (!stream.take(frame)) {
                Sleep(1);
                continue;
            }
            if (frame.pixels.size() != size_t(frame.width) * frame.height * 4 || !frame.width || !frame.height ||
                frame.width > 1920 || frame.height > 1080 || abs(int(frame.width * 9) - int(frame.height * 16)) > 16)
                return 3;
            ++count;
            const auto pixel = [&](unsigned y) {
                return reinterpret_cast<const DWORD*>(frame.pixels.data())[y * frame.width + frame.width / 2] &
                       0xffffff;
            };
            if (count == 1)
                printf("%u x %u top=%06lx middle=%06lx lower=%06lx bottom=%06lx\n", frame.width, frame.height, pixel(0),
                       pixel(frame.height / 2), pixel(frame.height * 9 / 10), pixel(frame.height - 1));
            if (!video || count >= 22)
                break;
        }
        if (!count || stream.failed() || (video && count < 22)) {
            printf("Decode failed on argument %d after %d frames\n", i, count);
            return 4;
        }
    }
    Stream bad(L"C:\\missing-background-file.png");
    for (int i = 0; i < 200 && !bad.failed(); i++)
        Sleep(5);
    return bad.failed() ? 0 : 6;
}
