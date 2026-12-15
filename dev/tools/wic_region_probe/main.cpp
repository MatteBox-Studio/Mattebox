// Development-only WIC region probe. Output is premultiplied BGRA, one row at
// a time. It is not a production decoder or evidence of bounded codec scratch.
#define NOMINMAX
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <limits>
#include <vector>

using Microsoft::WRL::ComPtr;

int wmain(int argc, wchar_t **argv) {
    if (argc != 7) {
        std::fwprintf(stderr, L"usage: WicRegionProbe input x y width height output\n");
        return 2;
    }
    wchar_t *end = nullptr;
    long values[4]{};
    for (int i = 0; i < 4; ++i) {
        end = nullptr;
        values[i] = std::wcstol(argv[i + 2], &end, 10);
        if (!end || *end || values[i] < 0 || values[i] > 1048576) return 2;
    }
    if (!values[2] || !values[3] || static_cast<unsigned long long>(values[2]) * values[3] > 16ull * 1024 * 1024) return 2;
    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(initialized)) return 3;
    int result = 4;
    {
        ComPtr<IWICImagingFactory> factory;
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICFormatConverter> converter;
        UINT width = 0, height = 0, count = 0;
        HRESULT status = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
        if (SUCCEEDED(status)) status = factory->CreateDecoderFromFilename(argv[1], nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder);
        if (SUCCEEDED(status)) status = decoder->GetFrameCount(&count);
        if (SUCCEEDED(status)) status = decoder->GetFrame(0, &frame);
        if (SUCCEEDED(status)) status = frame->GetSize(&width, &height);
        if (SUCCEEDED(status) && (static_cast<unsigned long long>(values[0]) + values[2] > width ||
                                  static_cast<unsigned long long>(values[1]) + values[3] > height)) status = E_INVALIDARG;
        if (SUCCEEDED(status)) status = factory->CreateFormatConverter(&converter);
        if (SUCCEEDED(status)) status = converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA,
            WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);
        FILE *output = nullptr;
        if (SUCCEEDED(status) && _wfopen_s(&output, argv[6], L"wb") != 0) status = E_FAIL;
        if (SUCCEEDED(status)) {
            const UINT stride = static_cast<UINT>(values[2]) * 4;
            std::vector<BYTE> row(stride);
            for (long y = 0; y < values[3] && SUCCEEDED(status); ++y) {
                WICRect rectangle{static_cast<INT>(values[0]), static_cast<INT>(values[1] + y), static_cast<INT>(values[2]), 1};
                status = converter->CopyPixels(&rectangle, stride, stride, row.data());
                if (SUCCEEDED(status) && std::fwrite(row.data(), 1, stride, output) != stride) status = E_FAIL;
            }
        }
        if (output && std::fclose(output) != 0) status = E_FAIL;
        std::fwprintf(stderr, L"status=0x%08lx source=%ux%u frames=%u region=%ld,%ld,%ld,%ld\n",
            static_cast<unsigned long>(status), width, height, count, values[0], values[1], values[2], values[3]);
        if (SUCCEEDED(status)) result = 0;
    }
    CoUninitialize();
    return result;
}
