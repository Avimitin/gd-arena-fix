#pragma once
#include "../background_paths.h"
#include <codecapi.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

namespace editor {
// Called on a worker. Inspect the compressed stream without loading a decoder
// or requesting frames. Stay silent for unknown codecs and supported profiles.
inline std::wstring video_hint(const std::wstring& file) {
    std::error_code error;
    if (gd::backgrounds::kind(file) != gd::backgrounds::Kind::Video || !std::filesystem::is_regular_file(file, error))
        return {};
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)))
        return {};
    struct Apartment {
        ~Apartment() {
            CoUninitialize();
        }
    } apartment;
    if (FAILED(MFStartup(MF_VERSION, MFSTARTUP_LITE)))
        return {};
    struct Session {
        ~Session() {
            MFShutdown();
        }
    } session;
    Microsoft::WRL::ComPtr<IMFSourceReader> reader;
    Microsoft::WRL::ComPtr<IMFMediaType> type;
    GUID codec{};
    if (FAILED(MFCreateSourceReaderFromURL(file.c_str(), nullptr, &reader)) ||
        FAILED(reader->GetNativeMediaType(DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, &type)) ||
        FAILED(type->GetGUID(MF_MT_SUBTYPE, &codec)))
        return {};
    if (codec == MFVideoFormat_H264 || codec == MFVideoFormat_H264_ES) {
        const auto profile = MFGetAttributeUINT32(type.Get(), MF_MT_MPEG2_PROFILE, 0);
        if (profile == eAVEncH264VProfile_High10)
            return L"H.264 High 10";
        if (profile == eAVEncH264VProfile_422)
            return L"H.264 High 4:2:2";
        if (profile == eAVEncH264VProfile_444)
            return L"H.264 High 4:4:4";
    }
    if (codec == MFVideoFormat_AV1)
        return L"AV1";
    return {};
}
} // namespace editor
