#pragma once
#include <windows.h>
#include <wincodec.h>
#include <vector>

#pragma comment(lib, "windowscodecs.lib")

namespace UI
{
    inline HICON IconFromPng(const wchar_t* path, int size = 32)
    {
        IWICImagingFactory* f = nullptr;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(&f))))
            return nullptr;

        HICON icon = nullptr;
        IWICBitmapDecoder* d = nullptr;
        IWICBitmapFrameDecode* fr = nullptr;
        IWICFormatConverter* cv = nullptr;
        std::vector<BYTE> src;

        const bool ok =
            SUCCEEDED(f->CreateDecoderFromFilename(path, nullptr, GENERIC_READ,
                WICDecodeMetadataCacheOnDemand, &d)) && d &&
            SUCCEEDED(d->GetFrame(0, &fr)) && fr &&
            SUCCEEDED(f->CreateFormatConverter(&cv)) && cv &&
            SUCCEEDED(cv->Initialize(fr, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone,
                nullptr, 0.0, WICBitmapPaletteTypeCustom));

        if (ok)
        {
            UINT sw = 0, sh = 0;
            cv->GetSize(&sw, &sh);
            src.resize(size_t(sw) * sh * 4);

            if (sw && sh && SUCCEEDED(cv->CopyPixels(nullptr, sw * 4, UINT(src.size()), src.data())))
            {
                BITMAPV5HEADER bi = {};
                bi.bV5Size = sizeof(bi);
                bi.bV5Width = size;
                bi.bV5Height = -size;
                bi.bV5Planes = 1;
                bi.bV5BitCount = 32;
                bi.bV5Compression = BI_BITFIELDS;
                bi.bV5RedMask = 0x00FF0000;
                bi.bV5GreenMask = 0x0000FF00;
                bi.bV5BlueMask = 0x000000FF;
                bi.bV5AlphaMask = 0xFF000000;

                HDC dc = GetDC(nullptr);
                void* bits = nullptr;
                HBITMAP colour = CreateDIBSection(dc, (BITMAPINFO*)&bi, DIB_RGB_COLORS, &bits, nullptr, 0);
                ReleaseDC(nullptr, dc);

                if (colour && bits)
                {
                    BYTE* dst = (BYTE*)bits;
                    for (int y = 0; y < size; ++y)
                    {
                        const UINT sy = UINT(y) * sh / size;
                        for (int x = 0; x < size; ++x)
                        {
                            const UINT sx = UINT(x) * sw / size;
                            const BYTE* p = &src[(size_t(sy) * sw + sx) * 4];
                            BYTE* q = &dst[(size_t(y) * size + x) * 4];
                            q[0] = p[0]; q[1] = p[1]; q[2] = p[2]; q[3] = p[3];
                        }
                    }

                    HBITMAP mask = CreateBitmap(size, size, 1, 1, nullptr);
                    ICONINFO ii = {};
                    ii.fIcon = TRUE;
                    ii.hbmColor = colour;
                    ii.hbmMask = mask;

                    icon = CreateIconIndirect(&ii);

                    if (mask) DeleteObject(mask);
                    DeleteObject(colour);
                }
            }
        }

        if (cv) cv->Release();
        if (fr) fr->Release();
        if (d) d->Release();
        f->Release();
        return icon;
    }
}