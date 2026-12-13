#include "../src/backgrounds.h"
#include "../src/config.h"
#include <cstdio>
using namespace gd::backgrounds;
int wmain(int argc, wchar_t** argv) {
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
        const auto start = GetTickCount64();
        int count = 0;
        while (GetTickCount64() - start < 5000 && !stream.failed()) {
            if (!stream.take(frame)) {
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
