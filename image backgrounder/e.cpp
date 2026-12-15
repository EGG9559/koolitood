

#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#include <commdlg.h>
#include <gdiplus.h>
#include <iostream>
#include <string>
#include <vector>
#include <memory>
#include <climits>

#ifdef _MSC_VER
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#endif

// ------------------------- config -----------------------------------
static const double PAD_IMAGE_RATIO = 0.70;   // mode 1: image occupies this fraction of the canvas
static const double CORNER_RADIUS   = 0.2237; // macOS corner radius as fraction of canvas
static const BYTE   BG_R = 255, BG_G = 255, BG_B = 255, BG_A = 255; // card color
// ---------------------------------------------------------------------

using Gdiplus::REAL;

static std::wstring PickPngFile() {
    wchar_t buf[MAX_PATH];
    buf[0] = L'\0';
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = L"PNG images (*.png)\0*.png\0All files (*.*)\0*.*\0";
    ofn.lpstrFile   = buf;
    ofn.nMaxFile    = MAX_PATH;
    ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
    if (GetOpenFileNameW(&ofn)) return buf;
    return L"";
}

static std::wstring DownloadsDir() {
    PWSTR path = nullptr;
    if (SHGetKnownFolderPath(FOLDERID_Downloads, 0, NULL, &path) != S_OK || !path)
        return L"";
    std::wstring result(path);
    CoTaskMemFree(path);
    return result;
}

static std::wstring MakeUniquePath(const std::wstring& dir, const std::wstring& name) {
    auto exists = [](const std::wstring& p) {
        return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
    };
    std::wstring p = dir + L"\\" + name;
    if (!exists(p)) return p;

    size_t dot = name.find_last_of(L'.');
    std::wstring stem = (dot == std::wstring::npos) ? name : name.substr(0, dot);
    std::wstring ext  = (dot == std::wstring::npos) ? L""   : name.substr(dot);
    for (int i = 2;; ++i) {
        p = dir + L"\\" + stem + L"_" + std::to_wstring(i) + ext;
        if (!exists(p)) return p;
    }
}

static bool GetPngEncoderClsid(CLSID* clsid) {
    UINT num = 0, size = 0;
    if (Gdiplus::GetImageEncodersSize(&num, &size) != Gdiplus::Ok || size == 0) return false;
    std::vector<char> buffer(size);
    Gdiplus::ImageCodecInfo* codecs = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buffer.data());
    if (Gdiplus::GetImageEncoders(num, size, codecs) != Gdiplus::Ok) return false;
    for (UINT i = 0; i < num; ++i) {
        if (wcscmp(codecs[i].MimeType, L"image/png") == 0) {
            *clsid = codecs[i].Clsid;
            return true;
        }
    }
    return false;
}

static std::wstring BaseNameNoExt(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    size_t dot   = path.find_last_of(L'.');
    std::wstring name = (slash == std::wstring::npos) ? path : path.substr(slash + 1);
    if (dot != std::wstring::npos && dot > slash) name = name.substr(0, dot - slash - 1);
    return name;
}

// returns empty string on success, otherwise an error message
static std::wstring Convert(const std::wstring& src, int mode) {
    CLSID pngClsid;
    if (!GetPngEncoderClsid(&pngClsid))
        return L"PNG encoder not found on this system.";

    std::unique_ptr<Gdiplus::Bitmap> img(new Gdiplus::Bitmap(src.c_str(), FALSE));
    if (!img || img->GetLastStatus() != Gdiplus::Ok)
        return L"Could not load that file as an image.";

    UINT sw = img->GetWidth(), sh = img->GetHeight();
    if (sw == 0 || sh == 0) return L"Image has zero size.";

    std::unique_ptr<Gdiplus::Bitmap> argb(img->Clone(0, 0, sw, sh, PixelFormat32bppARGB));
    if (!argb || argb->GetLastStatus() != Gdiplus::Ok)
        return L"Could not convert image to RGBA.";

    UINT canvas = (sw > sh) ? sw : sh;
    if (canvas > static_cast<UINT>(INT_MAX))
        return L"Image dimensions are too large to process.";
    UINT inner  = (mode == 1) ? (UINT)(canvas * PAD_IMAGE_RATIO + 0.5) : canvas;

    std::unique_ptr<Gdiplus::Bitmap> out(new Gdiplus::Bitmap((INT)canvas, (INT)canvas, PixelFormat32bppARGB));
    if (!out || out->GetLastStatus() != Gdiplus::Ok)
        return L"Could not create output bitmap.";

    Gdiplus::Graphics g(out.get());
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
    g.SetCompositingQuality(Gdiplus::CompositingQualityGammaCorrected);

    REAL c = (REAL)canvas;
    REAL r = (REAL)(canvas * CORNER_RADIUS);
    REAL d = r * 2.0f;

    Gdiplus::GraphicsPath path;
    path.AddArc(0.0f,     0.0f, d, d, 180.0f, 90.0f);
    path.AddArc(c - d,    0.0f, d, d, 270.0f, 90.0f);
    path.AddArc(c - d, c - d,   d, d,   0.0f, 90.0f);
    path.AddArc(0.0f,   c - d,  d, d,  90.0f, 90.0f);
    path.CloseFigure();

    Gdiplus::SolidBrush white(Gdiplus::Color(BG_A, BG_R, BG_G, BG_B));
    g.FillPath(&white, &path);
    g.SetClip(&path);

    REAL scale = (sw > sh) ? (REAL)inner / (REAL)sw : (REAL)inner / (REAL)sh;
    REAL dw = (REAL)sw * scale, dh = (REAL)sh * scale;
    Gdiplus::RectF dst((c - dw) / 2.0f, (c - dh) / 2.0f, dw, dh);

    Gdiplus::ImageAttributes attrs;
    attrs.SetWrapMode(Gdiplus::WrapModeTileFlipXY);
    g.DrawImage(argb.get(), dst, 0.0f, 0.0f, (REAL)sw, (REAL)sh, Gdiplus::UnitPixel, &attrs);
    g.ResetClip();

    std::wstring downloads = DownloadsDir();
    if (downloads.empty())
        return L"Could not locate the Downloads folder.";
    std::wstring outPath = MakeUniquePath(downloads, BaseNameNoExt(src) + L"_white.png");
    if (out->Save(outPath.c_str(), &pngClsid, NULL) != Gdiplus::Ok)
        return L"Failed to save to " + outPath;

    std::wcout << L"  Saved: " << outPath << L"\n";
    return L"";
}

int main() {
    ULONG_PTR token = 0;
    Gdiplus::GdiplusStartupInput gsi;
    if (Gdiplus::GdiplusStartup(&token, &gsi, NULL) != Gdiplus::Ok) {
        std::wcerr << L"Failed to initialize GDI+.\n";
        return 1;
    }

    for (;;) {
        std::wcout << L"\n--- PNG -> macOS-style white icon ---\n";
        std::wcout << L"1) Padded app-icon style (image shrunk onto the card)\n";
        std::wcout << L"2) Full size (image fills the square, white behind it)\n";
        std::wcout << L"3) Exit\n> ";

        std::string line;
        if (!std::getline(std::cin, line)) break;
        if (line.empty()) continue;

        char choice = line[0];
        if (choice == '3') break;
        if (choice != '1' && choice != '2') {
            std::wcout << L"Enter 1, 2 or 3.\n";
            continue;
        }

        std::wstring file = PickPngFile();
        if (file.empty()) {
            std::wcout << L"  Selection cancelled.\n";
            continue;
        }
        if (file.length() < 4 || _wcsicmp(file.c_str() + file.length() - 4, L".png") != 0) {
            std::wcout << L"  Not a .png file.\n";
            continue;
        }

        std::wstring err = Convert(file, choice == '1' ? 1 : 2);
        if (!err.empty()) std::wcout << L"  ERROR: " << err << L"\n";
    }

    Gdiplus::GdiplusShutdown(token);
    return 0;
}

#else

#include <iostream>

int main() {
    std::cerr << "This image converter requires Windows APIs (GDI+ and the Windows file dialog).\n";
    return 1;
}

#endif
