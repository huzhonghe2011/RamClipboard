#ifndef UNICODE
#define UNICODE
#endif

#ifndef _UNICODE
#define _UNICODE
#endif

#define WIN32_LEAN_AND_MEAN

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <d2d1.h>
#include <dwrite.h>
#include <oleauto.h>
#include <process.h>
#include <uiautomationclient.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifndef BI_ALPHABITFIELDS
#define BI_ALPHABITFIELDS 6
#endif

#ifdef _MSC_VER
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#endif

static constexpr wchar_t kAppTitle[] = L"RamClip";

template<class T>
static void SafeRelease(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

// CF_HDROP 开头的数据结构。
// 不依赖某些 LLVM-MinGW 头文件组合中缺失的系统文件投递头 typedef。
struct DropFilesHeader {
    DWORD pFiles;
    POINT pt;
    BOOL fNC;
    BOOL fWide;
};

static_assert(
    sizeof(DropFilesHeader) == 20,
    "Unexpected CF_HDROP header size"
);
static_assert(offsetof(DropFilesHeader, pFiles) == 0);
static_assert(offsetof(DropFilesHeader, pt) == 4);
static_assert(offsetof(DropFilesHeader, fNC) == 12);
static_assert(offsetof(DropFilesHeader, fWide) == 16);
static_assert(sizeof(wchar_t) == 2, "RamClip expects the Windows UTF-16 ABI");


// Vector storage has no inline string buffer. Erase the entire allocation,
// including spare capacity, on destruction, move-assignment and growth.
template<class T>
struct SecureAllocator {
    using value_type = T;
    using is_always_equal = std::true_type;

    SecureAllocator() noexcept = default;
    template<class U> SecureAllocator(const SecureAllocator<U>&) noexcept {}

    T* allocate(size_t count) { return std::allocator<T>{}.allocate(count); }
    void deallocate(T* data, size_t count) noexcept {
        SecureZeroMemory(data, count * sizeof(T));
        std::allocator<T>{}.deallocate(data, count);
    }
    bool operator==(const SecureAllocator&) const noexcept { return true; }
};

using SecureBytes = std::vector<std::uint8_t, SecureAllocator<std::uint8_t>>;
using SecureText = std::vector<wchar_t, SecureAllocator<wchar_t>>;
using TextView = std::wstring_view;

struct ClipFormatData {
    UINT format = 0;
    SecureBytes bytes;
};

struct PreviewImage {
    int width = 0;
    int height = 0;
    SecureBytes bgra; // BGRA, alpha 255
    bool valid() const { return width > 0 && height > 0 && !bgra.empty(); }
};

enum class PreviewKind {
    Text,
    Image,
    Files,
    Generic
};

struct ClipSlot {
    ClipSlot() = default;
    ClipSlot(ClipSlot&&) noexcept = default;
    ClipSlot& operator=(ClipSlot&&) noexcept = default;

    std::vector<ClipFormatData> formats;
    PreviewKind previewKind = PreviewKind::Generic;
    SecureText previewText;
    PreviewImage previewImage;
    std::wstring typeLabel;
};

struct LayoutItem {
    float y = 0;
    float h = 0;
    int slotIndex = -1;
};

static HWND g_hwnd = nullptr;
static HWND g_instructionHwnd = nullptr;
static HWND g_pasteTarget = nullptr;

static ID2D1Factory* g_d2dFactory = nullptr;
static IDWriteFactory* g_dwFactory = nullptr;
static ID2D1DCRenderTarget* g_dcTarget = nullptr;
static IDWriteTextFormat* g_textFormat = nullptr;
static IDWriteTextFormat* g_smallFormat = nullptr;

static HDC g_memDC = nullptr;
static HBITMAP g_dib = nullptr;
static HGDIOBJ g_oldBitmap = nullptr;
static void* g_dibBits = nullptr;
static int g_surfaceW = 0;
static int g_surfaceH = 0;

static HDC g_instructionMemDC = nullptr;
static HBITMAP g_instructionDib = nullptr;
static HGDIOBJ g_instructionOldBitmap = nullptr;
static void* g_instructionDibBits = nullptr;
static int g_instructionSurfaceW = 0;
static int g_instructionSurfaceH = 0;

static std::vector<ClipSlot> g_slots;
static std::vector<LayoutItem> g_layout;
static int g_selected = -1;

static float g_scale = 1.0f;
static float g_scrollY = 0.0f;
static float g_totalHeight = 0.0f;
static float g_maxScroll = 0.0f;

static int g_windowX = 0;
static int g_windowY = 0;
static int g_windowW = 420;
static int g_windowH = 300;

static int g_instructionX = 0;
static int g_instructionY = 0;
static int g_instructionW = 420;
static int g_instructionH = 300;

static int g_windowTargetX = 0;
static int g_windowTargetY = 0;
static int g_instructionTargetX = 0;
static int g_instructionTargetY = 0;

static float g_instructionAlpha = 0.90f;
static bool g_instructionHovered = false;

static std::vector<float> g_slotHoverAmount;
static int g_hoveredSlot = -1;

static float g_panelSlide = 0.0f;
static bool g_panelOpenTarget = false;

static RECT g_monitorRect{};

static bool g_panelVisible = false;
static bool g_panelHotkeysRegistered = false;
static HHOOK g_panelMouseHook = nullptr;

static constexpr UINT WM_APP_OUTSIDE_CLICK = WM_APP + 1;

static std::wstring g_status;

enum HotkeyId {
    HK_TOGGLE = 100,
    HK_ADD = 101,
    HK_EXIT = 102,

    HK_CYCLE = 110,
    HK_COPY_CURRENT = 111,
    HK_DELETE = 112,
    HK_PASTE = 113,
    HK_PASTE_DELETE = 114,

    HK_GLOBAL_CAPTURE = 120,
    HK_GLOBAL_PASTE = 121,
    HK_GLOBAL_DELETE = 122
};

enum TimerId {
    TIMER_STATUS = 200,
    TIMER_PASTE = 201,
    TIMER_CAPTURE_SELECTION = 202,
    TIMER_UI_ANIMATION = 203,
    TIMER_TOPMOST_WATCH = 204
};

static const wchar_t* kInstructions =
    L"Alt+`：打开/关闭界面\n"
    L"剪贴板槽位位于右上角\n"
    L"点击可切换槽位\n"
    L"Alt+C：将当前选中文字添加为槽位 1\n"
    L"Alt+V：全局粘贴槽位 1（可连续触发）\n"
    L"Alt+Z：删除槽位 1\n"
    L"Alt+1：切换槽位\n"
    L"Alt+2：将当前剪贴板内容添加为槽位 1\n"
    L"Alt+3：复制当前槽位到系统剪贴板\n"
    L"Alt+4：删除当前槽位\n"
    L"Alt+5：全局粘贴当前槽位（可连续触发）\n"
    L"Ctrl+Alt+1：全局粘贴当前槽位并删除（可连续触发）\n"
    L"Ctrl+Alt+`：退出程序";

class ClipboardLock {
public:
    explicit ClipboardLock(int attempts = 1) {
        for (int i = 0; i < attempts; ++i) {
            if (OpenClipboard(g_hwnd)) {
                opened_ = true;
                return;
            }
            if (i + 1 < attempts) Sleep(8);
        }
    }
    ~ClipboardLock() { if (opened_) CloseClipboard(); }
    ClipboardLock(const ClipboardLock&) = delete;
    ClipboardLock& operator=(const ClipboardLock&) = delete;
    explicit operator bool() const { return opened_; }

private:
    bool opened_ = false;
};

static const ClipFormatData* FindFormat(const ClipSlot& slot, UINT fmt) {
    for (const auto& f : slot.formats) {
        if (f.format == fmt) return &f;
    }
    return nullptr;
}

static size_t Utf16End(const SecureBytes& bytes, size_t offset) {
    while (bytes.size() - offset >= sizeof(wchar_t) &&
           (bytes[offset] != 0 || bytes[offset + 1] != 0)) {
        offset += sizeof(wchar_t);
    }
    return offset;
}

static void AppendUtf16(SecureText& text, const std::uint8_t* source, size_t length) {
    if (!length) return;
    const size_t start = text.size();
    text.resize(start + length);
    std::memcpy(text.data() + start, source, length * sizeof(wchar_t));
}

static void AppendAnsi(SecureText& text, const char* source, int length) {
    const int count = MultiByteToWideChar(CP_ACP, 0, source, length, nullptr, 0);
    if (count <= 0) return;
    const size_t start = text.size();
    text.resize(start + count);
    if (!MultiByteToWideChar(CP_ACP, 0, source, length, text.data() + start, count)) {
        SecureZeroMemory(text.data() + start, count * sizeof(wchar_t));
        text.resize(start);
    }
}

static SecureText FileListPreview(const SecureBytes& bytes, int& count) {
    count = 0;
    if (bytes.size() < sizeof(DropFilesHeader)) return {};

    DropFilesHeader header{};
    std::memcpy(&header, bytes.data(), sizeof(header));
    if (header.pFiles < sizeof(header) || header.pFiles >= bytes.size()) return {};

    SecureText out;
    constexpr int maxShown = 8;
    const size_t unit = header.fWide ? sizeof(wchar_t) : 1;
    for (size_t start = header.pFiles; bytes.size() - start >= unit;) {
        const auto* path = bytes.data() + start;
        const size_t end = header.fWide
            ? Utf16End(bytes, start)
            : static_cast<size_t>(std::find(path, bytes.data() + bytes.size(), 0) - bytes.data());
        if (end == start) break;

        if (++count <= maxShown) {
            if (!out.empty()) out.push_back(L'\n');
            if (header.fWide) {
                AppendUtf16(out, path, (end - start) / unit);
            } else {
                AppendAnsi(out, reinterpret_cast<const char*>(path), static_cast<int>(end - start));
            }
        }
        if (bytes.size() - end < unit) break;
        start = end + unit;
    }
    if (count > maxShown) {
        out.push_back(L'\n');
        out.push_back(L'…');
    }
    return out;
}

static bool CheckedAddSize(
    size_t a,
    size_t b,
    size_t& out
) {
    if (a > std::numeric_limits<size_t>::max() - b) {
        return false;
    }
    out = a + b;
    return true;
}

static bool CheckedMulSize(
    size_t a,
    size_t b,
    size_t& out
) {
    if (a != 0 &&
        b > std::numeric_limits<size_t>::max() / a) {
        return false;
    }
    out = a * b;
    return true;
}

static bool ReadBitmapInfoHeader(
    const SecureBytes& b,
    BITMAPINFOHEADER& h
) {
    if (b.size() < sizeof(BITMAPINFOHEADER)) {
        return false;
    }

    std::memcpy(&h, b.data(), sizeof(h));

    if (h.biSize < sizeof(BITMAPINFOHEADER) ||
        static_cast<size_t>(h.biSize) > b.size()) {
        return false;
    }

    return true;
}

static size_t DIBBitsOffset(
    const SecureBytes& b,
    const BITMAPINFOHEADER& h
) {
    size_t offset = static_cast<size_t>(h.biSize);

    if (h.biSize == sizeof(BITMAPINFOHEADER)) {
        size_t maskBytes = 0;
        if (h.biCompression == BI_BITFIELDS) {
            maskBytes = 3 * sizeof(DWORD);
        } else if (h.biCompression == BI_ALPHABITFIELDS) {
            maskBytes = 4 * sizeof(DWORD);
        }

        if (!CheckedAddSize(offset, maskBytes, offset)) {
            return 0;
        }
    }

    DWORD colors = h.biClrUsed;
    if (colors == 0 && h.biBitCount <= 8) {
        colors = 1u << h.biBitCount;
    }

    size_t paletteBytes = 0;
    if (!CheckedMulSize(
            static_cast<size_t>(colors),
            sizeof(RGBQUAD),
            paletteBytes
        ) ||
        !CheckedAddSize(offset, paletteBytes, offset)) {
        return 0;
    }

    if (offset >= b.size()) {
        return 0;
    }

    return offset;
}

static bool ValidateDIBPayload(
    const SecureBytes& b,
    BITMAPINFOHEADER& h,
    size_t& bitsOffset,
    int& srcW,
    int& srcH
) {
    if (!ReadBitmapInfoHeader(b, h)) {
        return false;
    }

    if (h.biPlanes != 1 ||
        h.biWidth <= 0 ||
        h.biHeight == 0 ||
        h.biHeight == INT_MIN) {
        return false;
    }

    srcW = h.biWidth;
    srcH = h.biHeight < 0 ? -h.biHeight : h.biHeight;

    if (srcW > 32768 || srcH > 32768) {
        return false;
    }

    switch (h.biBitCount) {
    case 1:
    case 4:
    case 8:
    case 16:
    case 24:
    case 32:
        break;
    default:
        return false;
    }

    if (h.biCompression != BI_RGB &&
        h.biCompression != BI_BITFIELDS &&
        h.biCompression != BI_ALPHABITFIELDS) {
        return false;
    }

    if ((h.biCompression == BI_BITFIELDS ||
         h.biCompression == BI_ALPHABITFIELDS) &&
        h.biBitCount != 16 &&
        h.biBitCount != 32) {
        return false;
    }

    bitsOffset = DIBBitsOffset(b, h);
    if (bitsOffset == 0) {
        return false;
    }

    size_t rowBits = 0;
    if (!CheckedMulSize(
            static_cast<size_t>(srcW),
            static_cast<size_t>(h.biBitCount),
            rowBits
        )) {
        return false;
    }

    size_t rowBitsRounded = 0;
    if (!CheckedAddSize(rowBits, 31u, rowBitsRounded)) {
        return false;
    }

    size_t stride = (rowBitsRounded / 32u) * 4u;
    size_t pixelBytes = 0;
    if (!CheckedMulSize(
            stride,
            static_cast<size_t>(srcH),
            pixelBytes
        )) {
        return false;
    }

    if (pixelBytes > b.size() - bitsOffset) {
        return false;
    }

    if (h.biSizeImage != 0 &&
        static_cast<size_t>(h.biSizeImage) >
            b.size() - bitsOffset) {
        return false;
    }

    return true;
}

static PreviewImage PreviewFromDIB(const SecureBytes& b) {
    PreviewImage out;

    BITMAPINFOHEADER h{};
    size_t bitsOffset = 0;
    int srcW = 0;
    int srcH = 0;

    if (!ValidateDIBPayload(
            b,
            h,
            bitsOffset,
            srcW,
            srcH
        )) {
        return out;
    }

    const int maxDim = 640;
    const double s = std::min(
        1.0,
        static_cast<double>(maxDim) /
            static_cast<double>(std::max(srcW, srcH))
    );
    const int dstW = std::max(
        1,
        static_cast<int>(std::lround(srcW * s))
    );
    const int dstH = std::max(
        1,
        static_cast<int>(std::lround(srcH * s))
    );

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = dstW;
    bmi.bmiHeader.biHeight = -dstH;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    SecureBytes preview(static_cast<size_t>(dstW) * dstH * 4u);
    void* pixels = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc) return out;

    HBITMAP bmp = CreateDIBSection(
        dc,
        &bmi,
        DIB_RGB_COLORS,
        &pixels,
        nullptr,
        0
    );
    if (!bmp || !pixels) {
        if (bmp) DeleteObject(bmp);
        DeleteDC(dc);
        return out;
    }

    HGDIOBJ old = SelectObject(dc, bmp);
    SetStretchBltMode(dc, HALFTONE);
    SetBrushOrgEx(dc, 0, 0, nullptr);

    const int copied = StretchDIBits(
        dc,
        0, 0, dstW, dstH,
        0, 0, srcW, srcH,
        b.data() + bitsOffset,
        reinterpret_cast<const BITMAPINFO*>(b.data()),
        DIB_RGB_COLORS,
        SRCCOPY
    );

    GdiFlush();
    if (copied != static_cast<int>(GDI_ERROR) && copied != 0) {
        out.width = dstW;
        out.height = dstH;
        std::memcpy(preview.data(), pixels, preview.size());
        out.bgra = std::move(preview);

        for (size_t i = 3; i < out.bgra.size(); i += 4) {
            out.bgra[i] = 255;
        }
    }

    SecureZeroMemory(pixels, static_cast<size_t>(dstW) * dstH * 4u);
    SelectObject(dc, old);
    DeleteObject(bmp);
    DeleteDC(dc);
    return out;
}

static bool BitmapToDIBV5(HBITMAP hbmp, SecureBytes& out) {
    if (!hbmp) return false;

    BITMAP bm{};
    if (!GetObjectW(hbmp, sizeof(bm), &bm)) return false;

    const int w = bm.bmWidth;
    if (bm.bmHeight == INT_MIN) return false;
    const int h = std::abs(bm.bmHeight);
    if (w <= 0 || h <= 0) return false;

    size_t pixelBytes = 0;
    if (!CheckedMulSize(static_cast<size_t>(w) * 4u, h, pixelBytes) ||
        pixelBytes > 512ull * 1024ull * 1024ull) return false;

    out = SecureBytes(sizeof(BITMAPV5HEADER) + pixelBytes);

    auto* v5 = reinterpret_cast<BITMAPV5HEADER*>(out.data());
    v5->bV5Size = sizeof(BITMAPV5HEADER);
    v5->bV5Width = w;
    v5->bV5Height = -h;
    v5->bV5Planes = 1;
    v5->bV5BitCount = 32;
    v5->bV5Compression = BI_BITFIELDS;
    v5->bV5RedMask   = 0x00FF0000;
    v5->bV5GreenMask = 0x0000FF00;
    v5->bV5BlueMask  = 0x000000FF;
    v5->bV5AlphaMask = 0xFF000000;
    v5->bV5CSType = LCS_sRGB;
    v5->bV5SizeImage = static_cast<DWORD>(pixelBytes);

    HDC dc = GetDC(nullptr);
    if (!dc) {
        out = SecureBytes{};
        return false;
    }

    int lines = GetDIBits(
        dc,
        hbmp,
        0,
        static_cast<UINT>(h),
        out.data() + sizeof(BITMAPV5HEADER),
        reinterpret_cast<BITMAPINFO*>(v5),
        DIB_RGB_COLORS
    );
    ReleaseDC(nullptr, dc);

    if (lines != h) {
        out = SecureBytes{};
        return false;
    }

    // DDBs often return zero alpha; make it opaque.
    auto* px = out.data() + sizeof(BITMAPV5HEADER);
    for (size_t i = 3; i < pixelBytes; i += 4) px[i] = 255;
    return true;
}

static std::wstring RegisteredFormatName(UINT fmt) {
    wchar_t name[256]{};
    int n = GetClipboardFormatNameW(fmt, name, 255);
    if (n > 0) return std::wstring(name, name + n);
    return {};
}

static constexpr size_t kPerFormatLimit = 256ull * 1024ull * 1024ull;
static constexpr size_t kTotalLimit = 512ull * 1024ull * 1024ull;

struct ClipboardPolicyFormats {
    UINT exclude = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
    UINT history = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
    UINT cloud = RegisterClipboardFormatW(L"CanUploadToCloudClipboard");

    bool valid() const { return exclude && history && cloud; }
    bool contains(UINT format) const { return format == exclude || format == history || format == cloud; }
};

static const ClipboardPolicyFormats& ClipboardPolicy() {
    static const ClipboardPolicyFormats formats;
    return formats;
}

static bool IsGlobalMemoryClipboardFormat(UINT fmt, TextView name) {
    switch (fmt) {
    case CF_BITMAP:
    case CF_PALETTE:
    case CF_METAFILEPICT:
    case CF_ENHMETAFILE:
    case CF_OWNERDISPLAY:
    case CF_DSPBITMAP:
    case CF_DSPMETAFILEPICT:
    case CF_DSPENHMETAFILE:
        return false;
    default:
        break;
    }

    // These formats can carry live handles, streams or indexes into an OLE
    // data object. A byte copy cannot recreate that provider.
    return !(fmt >= CF_PRIVATEFIRST && fmt <= CF_GDIOBJLAST) &&
        name != L"FileContents" && name != L"Embed Source" &&
        name != L"Embedded Object" && name != L"Link Source";
}

static bool ReadClipboardFormats(
    std::vector<ClipFormatData>& formats,
    bool requireRestorable,
    std::wstring& error
) {
    std::vector<ClipFormatData> captured;
    size_t total = 0;
    bool hasBitmap = false;
    bool hasOleMetadata = false;
    auto incomplete = [&] {
        error = L"当前系统剪贴板含有无法安全备份的格式";
        return false;
    };

    for (UINT fmt = 0;;) {
        SetLastError(ERROR_SUCCESS);
        fmt = EnumClipboardFormats(fmt);
        if (!fmt) {
            if (GetLastError() == ERROR_SUCCESS) break;
            error = L"无法枚举系统剪贴板格式";
            return false;
        }
        if (ClipboardPolicy().contains(fmt)) continue;
        if (fmt == CF_BITMAP) {
            hasBitmap = true;
            continue;
        }

        const auto name = fmt >= 0xC000 ? RegisteredFormatName(fmt) : std::wstring{};
        // The copied Win32 formats stand on their own. OLE ownership metadata
        // must not be republished as if the old data object were still alive.
        if (name == L"Ole Private Data" || name == L"DataObject") {
            hasOleMetadata = true;
            continue;
        }
        if (!IsGlobalMemoryClipboardFormat(fmt, name)) {
            if (requireRestorable) return incomplete();
            continue;
        }

        const auto handle = static_cast<HGLOBAL>(GetClipboardData(fmt));
        const SIZE_T size = handle ? GlobalSize(handle) : 0;
        if (!size || size > kPerFormatLimit || size > kTotalLimit - total) {
            if (requireRestorable) return incomplete();
            continue;
        }

        ClipFormatData data{fmt, SecureBytes(size)};
        const void* source = GlobalLock(handle);
        if (!source) {
            if (requireRestorable) return incomplete();
            continue;
        }
        std::memcpy(data.bytes.data(), source, size);
        GlobalUnlock(handle);

        total += size;
        captured.push_back(std::move(data));
    }

    if (hasBitmap && std::none_of(captured.begin(), captured.end(), [](const auto& data) {
            return data.format == CF_DIB || data.format == CF_DIBV5;
        })) {
        ClipFormatData data{CF_DIBV5, {}};
        auto bitmap = static_cast<HBITMAP>(GetClipboardData(CF_BITMAP));
        if (BitmapToDIBV5(bitmap, data.bytes) && data.bytes.size() <= kTotalLimit - total) {
            captured.push_back(std::move(data));
        } else if (requireRestorable) {
            return incomplete();
        }
    }

    if (requireRestorable && hasOleMetadata && captured.empty()) return incomplete();
    formats = std::move(captured);
    return true;
}

static void BuildSlotPreview(ClipSlot& slot) {
    if (const auto* files = FindFormat(slot, CF_HDROP)) {
        int count = 0;
        slot.previewText = FileListPreview(files->bytes, count);
        slot.previewKind = PreviewKind::Files;
        slot.typeLabel = L"文件";
        if (count > 0) slot.typeLabel += L" · " + std::to_wstring(count) + L" 项";
        return;
    }

    for (UINT format : {CF_DIBV5, CF_DIB}) {
        if (const auto* image = FindFormat(slot, format)) {
            slot.previewImage = PreviewFromDIB(image->bytes);
            if (slot.previewImage.valid()) {
                slot.previewKind = PreviewKind::Image;
                slot.typeLabel = L"图片";
                return;
            }
        }
    }

    if (const auto* text = FindFormat(slot, CF_UNICODETEXT)) {
        AppendUtf16(slot.previewText, text->bytes.data(), Utf16End(text->bytes, 0) / sizeof(wchar_t));
        slot.previewKind = PreviewKind::Text;
        slot.typeLabel = L"文字";
        return;
    }

    slot.previewKind = PreviewKind::Generic;
    slot.typeLabel = L"剪贴板数据 · " + std::to_wstring(slot.formats.size()) + L" 种格式";
    for (const auto& data : slot.formats) {
        if (data.format >= 0xC000) {
            auto name = RegisteredFormatName(data.format);
            if (!name.empty()) {
                slot.previewText.assign(name.begin(), name.end());
                return;
            }
        }
    }
    constexpr TextView unavailable = L"无可预览内容";
    slot.previewText.assign(unavailable.begin(), unavailable.end());
}

static bool CaptureClipboard(ClipSlot& slot, std::wstring& error) {
    ClipSlot captured;
    try {
        {
            ClipboardLock lock(12);
            if (!lock) {
                error = L"无法打开剪贴板（可能正被其他程序占用）";
                return false;
            }
            if (!ReadClipboardFormats(captured.formats, false, error)) return false;
        }
        if (captured.formats.empty()) {
            error = L"当前剪贴板没有可保存的数据";
            return false;
        }
        BuildSlotPreview(captured);
        slot = std::move(captured);
        return true;
    } catch (const std::bad_alloc&) {
        error = L"内存不足，无法保存剪贴板";
        return false;
    }
}

struct WipeGlobal {
    void operator()(HGLOBAL handle) const noexcept {
        const SIZE_T size = GlobalSize(handle);
        if (void* data = GlobalLock(handle)) {
            SecureZeroMemory(data, size);
            GlobalUnlock(handle);
        }
        GlobalFree(handle);
    }
};

struct ClipboardBlock {
    UINT format;
    std::unique_ptr<void, WipeGlobal> memory;
};

using PreparedClipboard = std::vector<ClipboardBlock>;

static bool PrepareClipboardBlock(
    PreparedClipboard& prepared, UINT format, const void* data, size_t size
) {
    if (!format || !size) return false;
    ClipboardBlock block{format, {}};
    block.memory.reset(GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, size));
    if (!block.memory) return false;
    void* target = GlobalLock(block.memory.get());
    if (!target) return false;
    std::memcpy(target, data, size);
    GlobalUnlock(block.memory.get());
    prepared.push_back(std::move(block));
    return true;
}

static bool PrepareClipboard(
    const std::vector<ClipFormatData>& formats, PreparedClipboard& prepared
) {
    if (formats.empty()) return true;
    const auto& policy = ClipboardPolicy();
    constexpr DWORD exclusion = 1; // Presence of this format excludes the entire item.
    if (!policy.valid() ||
        !PrepareClipboardBlock(prepared, policy.exclude, &exclusion, sizeof(exclusion))) {
        return false;
    }
    for (const auto& data : formats) {
        if (policy.contains(data.format)) continue;
        if (!PrepareClipboardBlock(prepared, data.format, data.bytes.data(), data.bytes.size())) {
            return false;
        }
    }
    return prepared.size() > 1;
}

// Called with the clipboard open. If the exclusion format fails, no payload
// is published. A restore retry resumes with the first untransferred block.
static bool PublishClipboard(PreparedClipboard& prepared) {
    for (auto& block : prepared) {
        if (!block.memory) continue;
        if (!SetClipboardData(block.format, block.memory.get())) return false;
        block.memory.release(); // Ownership transfers to Windows.
    }
    return true;
}

struct ClipboardLoan {
    std::optional<PreparedClipboard> backup;
    ULONGLONG restoreAt = 0;
    ULONGLONG reportAt = 0;
    bool restoring = false;
};

static ClipboardLoan g_clipboardLoan;
static bool g_exitPending = false;

enum class RestoreResult { Restored, Replaced, Retry };

static void FinishClipboardLoan() {
    g_clipboardLoan = ClipboardLoan{};
    KillTimer(g_hwnd, TIMER_PASTE);
}

static RestoreResult RestoreOpenClipboard() {
    // The check and all writes share one OpenClipboard lock. A writer must
    // take ownership with EmptyClipboard. A reader can synthesize alternate
    // formats and change the sequence number without taking ownership.
    if (GetClipboardOwner() != g_hwnd) {
        FinishClipboardLoan();
        return RestoreResult::Replaced;
    }
    if (!g_clipboardLoan.restoring) {
        if (!EmptyClipboard()) return RestoreResult::Retry;
        g_clipboardLoan.restoring = true;
    }
    if (!PublishClipboard(*g_clipboardLoan.backup)) return RestoreResult::Retry;
    FinishClipboardLoan();
    return RestoreResult::Restored;
}

static RestoreResult RestoreClipboardLoan() {
    ClipboardLock lock;
    return lock ? RestoreOpenClipboard() : RestoreResult::Retry;
}

static void ScheduleClipboardRestore(DWORD delay) {
    const ULONGLONG now = GetTickCount64();
    g_clipboardLoan.restoreAt = now + delay;
    g_clipboardLoan.reportAt = now + 3000;
}

static bool WriteSlotToClipboard(const ClipSlot& slot, DWORD restoreDelay, std::wstring& error) {
    try {
        PreparedClipboard payload;
        if (slot.formats.empty() || !PrepareClipboard(slot.formats, payload)) {
            error = L"无法准备受保护的剪贴板数据";
            return false;
        }

        ClipboardLock lock(12);
        if (!lock) {
            error = L"无法打开系统剪贴板";
            return false;
        }

        if (g_clipboardLoan.backup && GetClipboardOwner() != g_hwnd) FinishClipboardLoan();
        if (g_clipboardLoan.restoring) {
            error = L"正在恢复上一项操作的系统剪贴板";
            return false;
        }

        std::optional<PreparedClipboard> backup;
        if (!g_clipboardLoan.backup) {
            std::vector<ClipFormatData> original;
            if (!ReadClipboardFormats(original, true, error)) return false;
            if (!PrepareClipboard(original, backup.emplace())) {
                error = L"无法准备系统剪贴板备份";
                return false;
            }
            // Schedule recovery before changing any system data.
            if (!SetTimer(g_hwnd, TIMER_PASTE, 20, nullptr)) {
                error = L"无法启动剪贴板恢复计时器";
                return false;
            }
        }
        if (!EmptyClipboard()) {
            if (backup) KillTimer(g_hwnd, TIMER_PASTE);
            error = L"无法替换系统剪贴板";
            return false;
        }
        if (backup) g_clipboardLoan.backup = std::move(backup);

        if (!PublishClipboard(payload)) {
            ScheduleClipboardRestore(0);
            const auto result = RestoreOpenClipboard();
            error = result == RestoreResult::Retry
                ? L"写入受保护的剪贴板失败，正在重试恢复原内容"
                : L"写入受保护的剪贴板失败，已恢复原内容";
            return false;
        }

        if (restoreDelay) {
            ScheduleClipboardRestore(restoreDelay);
        } else {
            FinishClipboardLoan(); // Alt+3 explicitly leaves the export on Windows' clipboard.
        }
        return true;
    } catch (const std::bad_alloc&) {
        error = L"内存不足，无法准备系统剪贴板操作";
        return false;
    }
}

static void UpdatePasteTargetFromForeground() {
    HWND fg = GetForegroundWindow();
    if (fg && fg != g_hwnd && fg != g_instructionHwnd) {
        g_pasteTarget = fg;
    }
}

static bool WindowHasTopmostStyle(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) {
        return false;
    }

    const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    return (exStyle & WS_EX_TOPMOST) != 0;
}

static void SetWindowTopmostNoActivate(HWND hwnd, bool forceRefresh) {
    if (!hwnd || !IsWindow(hwnd)) {
        return;
    }

    // Normally only repair a window that was actually demoted from the
    // TOPMOST band. When the UI is opened, forceRefresh=true also moves
    // the overlay to the front of the current TOPMOST band without focus.
    if (!forceRefresh && WindowHasTopmostStyle(hwnd)) {
        return;
    }

    SetWindowPos(
        hwnd,
        HWND_TOPMOST,
        0,
        0,
        0,
        0,
        SWP_NOMOVE |
        SWP_NOSIZE |
        SWP_NOACTIVATE |
        SWP_NOSENDCHANGING
    );
}

static void EnsurePanelsTopmost(bool forceRefresh = false) {
    SetWindowTopmostNoActivate(g_hwnd, forceRefresh);
    SetWindowTopmostNoActivate(g_instructionHwnd, forceRefresh);
}


static void WipePanelSurface() {
    if (g_dibBits) {
        GdiFlush();
        SecureZeroMemory(g_dibBits, static_cast<size_t>(g_surfaceW) * g_surfaceH * 4u);
    }
}

static void DestroySurface() {
    WipePanelSurface();
    if (g_memDC) {
        if (g_oldBitmap) SelectObject(g_memDC, g_oldBitmap);
        if (g_dib) DeleteObject(g_dib);
        DeleteDC(g_memDC);
    }
    g_memDC = nullptr;
    g_dib = nullptr;
    g_oldBitmap = nullptr;
    g_dibBits = nullptr;
    g_surfaceW = g_surfaceH = 0;
}

static bool EnsureSurface(int w, int h) {
    if (w <= 0 || h <= 0) return false;
    if (g_memDC && g_surfaceW == w && g_surfaceH == h) return true;

    DestroySurface();

    HDC screen = GetDC(nullptr);
    g_memDC = CreateCompatibleDC(screen);
    ReleaseDC(nullptr, screen);
    if (!g_memDC) return false;

    BITMAPV5HEADER bh{};
    bh.bV5Size = sizeof(BITMAPV5HEADER);
    bh.bV5Width = w;
    bh.bV5Height = -h;
    bh.bV5Planes = 1;
    bh.bV5BitCount = 32;
    bh.bV5Compression = BI_BITFIELDS;
    bh.bV5RedMask = 0x00FF0000;
    bh.bV5GreenMask = 0x0000FF00;
    bh.bV5BlueMask = 0x000000FF;
    bh.bV5AlphaMask = 0xFF000000;
    bh.bV5CSType = LCS_sRGB;

    g_dib = CreateDIBSection(
        g_memDC,
        reinterpret_cast<BITMAPINFO*>(&bh),
        DIB_RGB_COLORS,
        &g_dibBits,
        nullptr,
        0
    );
    if (!g_dib || !g_dibBits) {
        DestroySurface();
        return false;
    }

    g_oldBitmap = SelectObject(g_memDC, g_dib);
    g_surfaceW = w;
    g_surfaceH = h;
    return true;
}


static void DestroyInstructionSurface() {
    if (g_instructionMemDC) {
        if (g_instructionOldBitmap) {
            SelectObject(g_instructionMemDC, g_instructionOldBitmap);
        }
        if (g_instructionDib) {
            DeleteObject(g_instructionDib);
        }
        DeleteDC(g_instructionMemDC);
    }

    g_instructionMemDC = nullptr;
    g_instructionDib = nullptr;
    g_instructionOldBitmap = nullptr;
    g_instructionDibBits = nullptr;
    g_instructionSurfaceW = 0;
    g_instructionSurfaceH = 0;
}

static bool EnsureInstructionSurface(int w, int h) {
    if (w <= 0 || h <= 0) return false;
    if (g_instructionMemDC &&
        g_instructionSurfaceW == w &&
        g_instructionSurfaceH == h) {
        return true;
    }

    DestroyInstructionSurface();

    HDC screen = GetDC(nullptr);
    g_instructionMemDC = CreateCompatibleDC(screen);
    ReleaseDC(nullptr, screen);
    if (!g_instructionMemDC) return false;

    BITMAPV5HEADER bh{};
    bh.bV5Size = sizeof(BITMAPV5HEADER);
    bh.bV5Width = w;
    bh.bV5Height = -h;
    bh.bV5Planes = 1;
    bh.bV5BitCount = 32;
    bh.bV5Compression = BI_BITFIELDS;
    bh.bV5RedMask = 0x00FF0000;
    bh.bV5GreenMask = 0x0000FF00;
    bh.bV5BlueMask = 0x000000FF;
    bh.bV5AlphaMask = 0xFF000000;
    bh.bV5CSType = LCS_sRGB;

    g_instructionDib = CreateDIBSection(
        g_instructionMemDC,
        reinterpret_cast<BITMAPINFO*>(&bh),
        DIB_RGB_COLORS,
        &g_instructionDibBits,
        nullptr,
        0
    );

    if (!g_instructionDib || !g_instructionDibBits) {
        DestroyInstructionSurface();
        return false;
    }

    g_instructionOldBitmap =
        SelectObject(g_instructionMemDC, g_instructionDib);
    g_instructionSurfaceW = w;
    g_instructionSurfaceH = h;
    return true;
}

static HRESULT RecreateTextFormats() {
    SafeRelease(g_textFormat);
    SafeRelease(g_smallFormat);

    float base = 15.0f * g_scale;
    float small = 12.0f * g_scale;

    HRESULT hr = g_dwFactory->CreateTextFormat(
        L"Microsoft YaHei UI",
        nullptr,
        DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        base,
        L"zh-cn",
        &g_textFormat
    );
    if (FAILED(hr)) return hr;

    hr = g_dwFactory->CreateTextFormat(
        L"Microsoft YaHei UI",
        nullptr,
        DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        small,
        L"zh-cn",
        &g_smallFormat
    );
    if (FAILED(hr)) return hr;

    g_textFormat->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    g_smallFormat->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    return S_OK;
}

static float MeasureText(TextView text, IDWriteTextFormat* fmt, float width, float maxHeight = 10000.0f) {
    if (text.empty() || !g_dwFactory || !fmt || width <= 1.0f) return 0.0f;

    IDWriteTextLayout* layout = nullptr;
    HRESULT hr = g_dwFactory->CreateTextLayout(
        text.data(),
        static_cast<UINT32>(text.size()),
        fmt,
        width,
        maxHeight,
        &layout
    );
    if (FAILED(hr) || !layout) return 0.0f;

    DWRITE_TEXT_METRICS m{};
    layout->GetMetrics(&m);
    layout->Release();
    return std::ceil(m.height);
}

static void UpdateMonitorAndScale() {
    HWND anchor = g_pasteTarget && IsWindow(g_pasteTarget) ? g_pasteTarget : GetForegroundWindow();
    HMONITOR mon = MonitorFromWindow(anchor ? anchor : g_hwnd, MONITOR_DEFAULTTONEAREST);

    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(mon, &mi);
    g_monitorRect = mi.rcMonitor;

    UINT dpi = 96;
    // Use the anchor application's DPI because the overlay may still be physically
    // located on another monitor before UpdateLayeredWindow moves it.
    if (anchor && IsWindow(anchor)) {
        UINT d = GetDpiForWindow(anchor);
        if (d) dpi = d;
    } else if (g_hwnd) {
        UINT d = GetDpiForWindow(g_hwnd);
        if (d) dpi = d;
    }
    float newScale = static_cast<float>(dpi) / 96.0f;
    if (newScale < 0.75f) newScale = 0.75f;
    if (newScale > 3.0f) newScale = 3.0f;

    const bool scaleChanged =
        std::fabs(newScale - g_scale) > 0.001f;

    g_scale = newScale;

    if (scaleChanged ||
        !g_textFormat ||
        !g_smallFormat) {
        RecreateTextFormats();
    }
}

static float SlotCardHeight(const ClipSlot& slot, float cardWidth) {
    const float pad = 12.0f * g_scale;
    const float labelH = 20.0f * g_scale;
    const float contentW = std::max(20.0f, cardWidth - pad * 2.0f);

    if (slot.previewKind == PreviewKind::Image && slot.previewImage.valid()) {
        const float maxImgH = 220.0f * g_scale;
        const float scaleW = contentW / static_cast<float>(slot.previewImage.width);
        const float imgH = static_cast<float>(slot.previewImage.height) * scaleW;
        return pad + labelH + 6.0f * g_scale + std::min(maxImgH, std::max(60.0f * g_scale, imgH)) + pad;
    }

    const TextView preview(slot.previewText.data(), slot.previewText.size());
    float textH = MeasureText(preview.substr(0, 3500), g_textFormat, contentW, 180.0f * g_scale);
    textH = std::clamp(textH, 24.0f * g_scale, 180.0f * g_scale);
    return pad + labelH + 5.0f * g_scale + textH + pad;
}

static void BuildLayoutAndGeometry() {
    UpdateMonitorAndScale();

    const int monitorW = g_monitorRect.right - g_monitorRect.left;
    const int monitorH = g_monitorRect.bottom - g_monitorRect.top;
    const int edge = 5;

    g_windowW = std::max(
        220,
        static_cast<int>(std::lround(monitorW * 0.20))
    );

    const float gap = 7.0f * g_scale;
    const float cardW = static_cast<float>(g_windowW);

    float y = 0.0f;
    g_layout.clear();

    for (int i = 0; i < static_cast<int>(g_slots.size()); ++i) {
        const float h = SlotCardHeight(g_slots[i], cardW);
        g_layout.push_back({ y, h, i });
        y += h + gap;
    }

    if (!g_layout.empty()) {
        y -= gap;
    }

    g_totalHeight = std::max(1.0f, y);

    const int maxH = std::max(100, monitorH - edge * 2);
    g_windowH = std::min(
        maxH,
        std::max(1, static_cast<int>(std::ceil(g_totalHeight)))
    );

    g_maxScroll = std::max(
        0.0f,
        g_totalHeight - static_cast<float>(g_windowH)
    );
    g_scrollY = std::clamp(g_scrollY, 0.0f, g_maxScroll);

    g_windowTargetX = g_monitorRect.right - g_windowW - edge;
    g_windowTargetY = g_monitorRect.top + edge;
}

static void BuildInstructionGeometry() {
    const int monitorW = g_monitorRect.right - g_monitorRect.left;
    const int edge = 5;

    const int minW = static_cast<int>(std::lround(330.0f * g_scale));
    const int maxW = static_cast<int>(std::lround(520.0f * g_scale));
    const int preferredW =
        static_cast<int>(std::lround(monitorW * 0.26));

    g_instructionW = std::clamp(preferredW, minW, maxW);
    g_instructionW = std::min(
        g_instructionW,
        std::max(180, monitorW - edge * 2)
    );

    const float pad = 12.0f * g_scale;
    const float textW = std::max(
        80.0f,
        static_cast<float>(g_instructionW) - pad * 2.0f
    );
    const float textH = MeasureText(
        kInstructions,
        g_textFormat,
        textW
    );

    const float statusGap = 8.0f * g_scale;
    const float statusH = 22.0f * g_scale;

    g_instructionH = std::max(
        static_cast<int>(std::ceil(
            pad + textH + statusGap + statusH + pad
        )),
        static_cast<int>(std::lround(150.0f * g_scale))
    );

    g_instructionTargetX = g_monitorRect.left + edge;
    g_instructionTargetY = g_monitorRect.top + edge;
}

static float SmoothStep01(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

static void ApplyAnimatedPanelPositions() {
    const float eased = SmoothStep01(g_panelSlide);
    const int overshoot = std::max(
        24,
        static_cast<int>(std::lround(36.0f * g_scale))
    );

    const int instructionOffscreenX =
        g_monitorRect.left - g_instructionW - overshoot;
    const int slotOffscreenX =
        g_monitorRect.right + overshoot;

    g_instructionX = static_cast<int>(std::lround(
        instructionOffscreenX +
        (g_instructionTargetX - instructionOffscreenX) * eased
    ));
    g_instructionY = g_instructionTargetY;

    g_windowX = static_cast<int>(std::lround(
        slotOffscreenX +
        (g_windowTargetX - slotOffscreenX) * eased
    ));
    g_windowY = g_windowTargetY;
}

static void EnsureSlotHoverStorage() {
    if (g_slotHoverAmount.size() != g_slots.size()) {
        g_slotHoverAmount.assign(g_slots.size(), 0.0f);
    }
}

static void DrawTextBlock(
    ID2D1RenderTarget* rt,
    IDWriteTextFormat* fmt,
    TextView text,
    const D2D1_RECT_F& rc,
    ID2D1Brush* brush
) {
    if (text.empty()) return;
    rt->DrawTextW(
        text.data(),
        static_cast<UINT32>(text.size()),
        fmt,
        rc,
        brush,
        D2D1_DRAW_TEXT_OPTIONS_CLIP,
        DWRITE_MEASURING_MODE_NATURAL
    );
}

static void RenderInstructions() {
    if (!g_panelVisible || !g_instructionHwnd || !g_dcTarget) return;

    BuildInstructionGeometry();
    ApplyAnimatedPanelPositions();

    if (!EnsureInstructionSurface(g_instructionW, g_instructionH)) return;

    RECT rc{ 0, 0, g_instructionW, g_instructionH };
    if (FAILED(g_dcTarget->BindDC(g_instructionMemDC, &rc))) return;

    g_dcTarget->SetDpi(96.0f, 96.0f);
    g_dcTarget->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    g_dcTarget->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);

    const float a = std::clamp(g_instructionAlpha, 0.20f, 0.90f);

    ID2D1SolidColorBrush* background = nullptr;
    ID2D1SolidColorBrush* borderBrush = nullptr;
    ID2D1SolidColorBrush* textBrush = nullptr;
    ID2D1SolidColorBrush* statusBrush = nullptr;

    g_dcTarget->CreateSolidColorBrush(
        D2D1::ColorF(0.0f, 0.0f, 0.0f, a),
        &background
    );
    g_dcTarget->CreateSolidColorBrush(
        D2D1::ColorF(0.15f, 0.55f, 1.0f, a),
        &borderBrush
    );
    g_dcTarget->CreateSolidColorBrush(
        D2D1::ColorF(1.0f, 1.0f, 1.0f, a),
        &textBrush
    );
    g_dcTarget->CreateSolidColorBrush(
        D2D1::ColorF(0.85f, 0.92f, 1.0f, a),
        &statusBrush
    );

    g_dcTarget->BeginDraw();
    g_dcTarget->Clear(D2D1::ColorF(0, 0, 0, 0));

    const float radius = 11.0f * g_scale;
    const float border = 2.5f * g_scale;
    const float pad = 12.0f * g_scale;

    D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
        D2D1::RectF(
            0.5f * border,
            0.5f * border,
            static_cast<float>(g_instructionW) - 0.5f * border,
            static_cast<float>(g_instructionH) - 0.5f * border
        ),
        radius,
        radius
    );

    g_dcTarget->FillRoundedRectangle(rr, background);
    g_dcTarget->DrawRoundedRectangle(rr, borderBrush, border);

    const float textW =
        static_cast<float>(g_instructionW) - pad * 2.0f;
    const float textH = MeasureText(
        kInstructions,
        g_textFormat,
        textW
    );

    D2D1_RECT_F tr = D2D1::RectF(
        pad,
        pad,
        static_cast<float>(g_instructionW) - pad,
        pad + textH
    );
    DrawTextBlock(
        g_dcTarget,
        g_textFormat,
        kInstructions,
        tr,
        textBrush
    );

    if (!g_status.empty()) {
        D2D1_RECT_F sr = D2D1::RectF(
            pad,
            pad + textH + 8.0f * g_scale,
            static_cast<float>(g_instructionW) - pad,
            static_cast<float>(g_instructionH) - pad
        );
        DrawTextBlock(
            g_dcTarget,
            g_smallFormat,
            g_status,
            sr,
            statusBrush
        );
    }

    const HRESULT endHr = g_dcTarget->EndDraw();

    SafeRelease(background);
    SafeRelease(borderBrush);
    SafeRelease(textBrush);
    SafeRelease(statusBrush);

    if (FAILED(endHr)) return;

    POINT dst{ g_instructionX, g_instructionY };
    POINT src{ 0, 0 };
    SIZE size{ g_instructionW, g_instructionH };

    BLENDFUNCTION blend{};
    blend.BlendOp = AC_SRC_OVER;
    blend.SourceConstantAlpha = 255;
    blend.AlphaFormat = AC_SRC_ALPHA;

    HDC screen = GetDC(nullptr);
    UpdateLayeredWindow(
        g_instructionHwnd,
        screen,
        &dst,
        &size,
        g_instructionMemDC,
        &src,
        0,
        &blend,
        ULW_ALPHA
    );
    ReleaseDC(nullptr, screen);
}

static void RenderPanel() {
    if (!g_panelVisible || !g_hwnd || !g_dcTarget) return;

    BuildLayoutAndGeometry();
    ApplyAnimatedPanelPositions();
    EnsureSlotHoverStorage();

    if (!EnsureSurface(g_windowW, g_windowH)) return;

    RECT rc{ 0, 0, g_windowW, g_windowH };
    if (FAILED(g_dcTarget->BindDC(g_memDC, &rc))) return;

    g_dcTarget->SetDpi(96.0f, 96.0f);
    g_dcTarget->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    g_dcTarget->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);

    g_dcTarget->BeginDraw();
    g_dcTarget->Clear(D2D1::ColorF(0, 0, 0, 0));

    // Layered windows treat fully transparent pixels as mouse-transparent.
    // Paint the entire right-side window with an almost invisible non-zero
    // alpha so the gaps between slot cards still receive wheel/click input.
    ID2D1SolidColorBrush* hitSurfaceBrush = nullptr;
    g_dcTarget->CreateSolidColorBrush(
        D2D1::ColorF(
            0.0f,
            0.0f,
            0.0f,
            1.0f / 255.0f
        ),
        &hitSurfaceBrush
    );
    if (hitSurfaceBrush) {
        g_dcTarget->FillRectangle(
            D2D1::RectF(
                0.0f,
                0.0f,
                static_cast<float>(g_windowW),
                static_cast<float>(g_windowH)
            ),
            hitSurfaceBrush
        );
    }

    const float radius = 11.0f * g_scale;
    const float border = 3.0f * g_scale;
    const float pad = 12.0f * g_scale;
    const float labelH = 20.0f * g_scale;

    for (const auto& item : g_layout) {
        const float top = item.y - g_scrollY;
        const float bottom = top + item.h;

        if (bottom < 0.0f || top > g_windowH) continue;
        if (item.slotIndex < 0 ||
            item.slotIndex >= static_cast<int>(g_slots.size())) {
            continue;
        }

        const int slotIndex = item.slotIndex;
        const bool selected = slotIndex == g_selected;

        float hoverAmount = 0.0f;
        if (slotIndex >= 0 &&
            slotIndex < static_cast<int>(g_slotHoverAmount.size())) {
            hoverAmount = std::clamp(
                g_slotHoverAmount[slotIndex],
                0.0f,
                1.0f
            );
        }

        // Hover no longer changes slot opacity.
        // Selected slot stays at 90%, other slots stay at 60%.
        const float alpha = selected ? 0.90f : 0.60f;

        ID2D1SolidColorBrush* background = nullptr;
        ID2D1SolidColorBrush* borderBrush = nullptr;
        ID2D1SolidColorBrush* textBrush = nullptr;
        ID2D1SolidColorBrush* labelBrush = nullptr;
        ID2D1SolidColorBrush* scrollbarBrush = nullptr;

        g_dcTarget->CreateSolidColorBrush(
            D2D1::ColorF(0.0f, 0.0f, 0.0f, alpha),
            &background
        );

        if (selected) {
            // Current slot always keeps its green border.
            g_dcTarget->CreateSolidColorBrush(
                D2D1::ColorF(
                    0.20f,
                    0.95f,
                    0.38f,
                    alpha
                ),
                &borderBrush
            );
        } else {
            // Other slots smoothly transition from white to the same blue
            // used by the left instruction panel while hovered.
            const float borderR =
                1.00f + (0.15f - 1.00f) * hoverAmount;
            const float borderG =
                1.00f + (0.55f - 1.00f) * hoverAmount;
            const float borderB = 1.00f;

            g_dcTarget->CreateSolidColorBrush(
                D2D1::ColorF(
                    borderR,
                    borderG,
                    borderB,
                    alpha
                ),
                &borderBrush
            );
        }

        g_dcTarget->CreateSolidColorBrush(
            D2D1::ColorF(1.0f, 1.0f, 1.0f, alpha),
            &textBrush
        );
        g_dcTarget->CreateSolidColorBrush(
            D2D1::ColorF(
                selected ? 0.88f : 0.86f,
                selected ? 1.00f : 0.86f,
                selected ? 0.90f : 0.86f,
                alpha
            ),
            &labelBrush
        );
        g_dcTarget->CreateSolidColorBrush(
            D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.55f),
            &scrollbarBrush
        );

        D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
            D2D1::RectF(
                0.5f * border,
                top + 0.5f * border,
                static_cast<float>(g_windowW) - 0.5f * border,
                bottom - 0.5f * border
            ),
            radius,
            radius
        );

        g_dcTarget->FillRoundedRectangle(rr, background);
        g_dcTarget->DrawRoundedRectangle(
            rr,
            borderBrush,
            border
        );

        const ClipSlot& slot = g_slots[slotIndex];

        std::wstring label =
            L"槽位 " +
            std::to_wstring(slotIndex + 1) +
            L" · " +
            slot.typeLabel;

        if (selected) {
            label = L"▶ " + label;
        }

        D2D1_RECT_F lr = D2D1::RectF(
            pad,
            top + pad,
            static_cast<float>(g_windowW) - pad,
            top + pad + labelH
        );

        DrawTextBlock(
            g_dcTarget,
            g_smallFormat,
            label,
            lr,
            labelBrush
        );

        const float contentTop =
            top + pad + labelH + 5.0f * g_scale;
        const float contentBottom = bottom - pad;
        const float contentW = std::max(
            1.0f,
            static_cast<float>(g_windowW) - pad * 2.0f
        );

        if (slot.previewKind == PreviewKind::Image &&
            slot.previewImage.valid()) {
            ID2D1Bitmap* bmp = nullptr;

            D2D1_BITMAP_PROPERTIES props{};
            props.pixelFormat = D2D1::PixelFormat(
                DXGI_FORMAT_B8G8R8A8_UNORM,
                D2D1_ALPHA_MODE_PREMULTIPLIED
            );
            props.dpiX = 96.0f;
            props.dpiY = 96.0f;

            const HRESULT hr = g_dcTarget->CreateBitmap(
                D2D1::SizeU(
                    slot.previewImage.width,
                    slot.previewImage.height
                ),
                slot.previewImage.bgra.data(),
                static_cast<UINT32>(
                    slot.previewImage.width * 4
                ),
                props,
                &bmp
            );

            if (SUCCEEDED(hr) && bmp) {
                const float srcAspect =
                    static_cast<float>(slot.previewImage.width) /
                    slot.previewImage.height;

                const float boxH =
                    std::max(1.0f, contentBottom - contentTop);

                float drawW = contentW;
                float drawH = drawW / srcAspect;

                if (drawH > boxH) {
                    drawH = boxH;
                    drawW = drawH * srcAspect;
                }

                const float x =
                    pad + (contentW - drawW) * 0.5f;

                D2D1_RECT_F dst = D2D1::RectF(
                    x,
                    contentTop,
                    x + drawW,
                    contentTop + drawH
                );

                g_dcTarget->DrawBitmap(
                    bmp,
                    dst,
                    alpha,
                    D2D1_BITMAP_INTERPOLATION_MODE_LINEAR
                );

                bmp->Release();
            }
        } else {
            TextView preview(slot.previewText.data(), slot.previewText.size());
            SecureText truncated;
            if (preview.size() > 3500) {
                truncated.reserve(3501);
                truncated.insert(truncated.end(), preview.begin(), preview.begin() + 3500);
                truncated.push_back(L'…');
                preview = TextView(truncated.data(), truncated.size());
            }

            D2D1_RECT_F cr = D2D1::RectF(
                pad,
                contentTop,
                static_cast<float>(g_windowW) - pad,
                contentBottom
            );

            DrawTextBlock(
                g_dcTarget,
                g_textFormat,
                preview,
                cr,
                textBrush
            );
        }

        SafeRelease(background);
        SafeRelease(borderBrush);
        SafeRelease(textBrush);
        SafeRelease(labelBrush);
        SafeRelease(scrollbarBrush);
    }

    if (g_maxScroll > 0.0f) {
        ID2D1SolidColorBrush* scrollbarBrush = nullptr;
        g_dcTarget->CreateSolidColorBrush(
            D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.55f),
            &scrollbarBrush
        );

        const float trackMargin = 4.0f * g_scale;
        const float trackW = 4.0f * g_scale;
        const float trackH =
            static_cast<float>(g_windowH) -
            2.0f * trackMargin;

        const float thumbH = std::max(
            28.0f * g_scale,
            trackH *
            (static_cast<float>(g_windowH) / g_totalHeight)
        );

        const float thumbTravel =
            std::max(1.0f, trackH - thumbH);

        const float thumbY =
            trackMargin +
            (g_scrollY / g_maxScroll) * thumbTravel;

        D2D1_ROUNDED_RECT sb = D2D1::RoundedRect(
            D2D1::RectF(
                static_cast<float>(g_windowW) -
                    trackMargin -
                    trackW,
                thumbY,
                static_cast<float>(g_windowW) -
                    trackMargin,
                thumbY + thumbH
            ),
            trackW * 0.5f,
            trackW * 0.5f
        );

        g_dcTarget->FillRoundedRectangle(
            sb,
            scrollbarBrush
        );
        SafeRelease(scrollbarBrush);
    }

    const HRESULT endHr = g_dcTarget->EndDraw();
    SafeRelease(hitSurfaceBrush);
    if (FAILED(endHr)) {
        WipePanelSurface();
        return;
    }

    POINT dst{ g_windowX, g_windowY };
    POINT src{ 0, 0 };
    SIZE size{ g_windowW, g_windowH };

    BLENDFUNCTION blend{};
    blend.BlendOp = AC_SRC_OVER;
    blend.SourceConstantAlpha = 255;
    blend.AlphaFormat = AC_SRC_ALPHA;

    HDC screen = GetDC(nullptr);
    UpdateLayeredWindow(
        g_hwnd,
        screen,
        &dst,
        &size,
        g_memDC,
        &src,
        0,
        &blend,
        ULW_ALPHA
    );
    ReleaseDC(nullptr, screen);
    // UpdateLayeredWindow retains its own copy; the writable DIB is ours.
    WipePanelSurface();
}

static void SetStatus(const std::wstring& s) {
    g_status = s;
    KillTimer(g_hwnd, TIMER_STATUS);
    SetTimer(g_hwnd, TIMER_STATUS, 1600, nullptr);

    if (g_panelVisible) {
        RenderPanel();
        RenderInstructions();
    } else if (!s.empty()) {
        MessageBeep(MB_ICONINFORMATION);
    }
}

static bool HasSelectedSlot() {
    return g_selected >= 0 && g_selected < static_cast<int>(g_slots.size());
}

static void EnsureSelectionVisible() {
    if (!HasSelectedSlot()) return;

    for (const auto& item : g_layout) {
        if (item.slotIndex != g_selected) continue;

        float top = item.y;
        float bottom = item.y + item.h;
        if (top < g_scrollY) {
            g_scrollY = top;
        } else if (bottom > g_scrollY + g_windowH) {
            g_scrollY = bottom - g_windowH;
        }
        g_scrollY = std::clamp(g_scrollY, 0.0f, g_maxScroll);
        return;
    }
}

static void CycleSelection() {
    if (g_slots.empty()) {
        g_selected = -1;
        SetStatus(L"当前没有任何槽位");
        return;
    }
    if (g_selected < 0 || g_selected >= static_cast<int>(g_slots.size())) g_selected = 0;
    else g_selected = (g_selected + 1) % static_cast<int>(g_slots.size());

    BuildLayoutAndGeometry();
    EnsureSelectionVisible();
    RenderPanel();
}

struct SelectionRequest {
    HWND foreground = nullptr;
    HWND focus = nullptr;
    ULONGLONG deadline = 0;
    ClipSlot slot;
    enum class Result { Unavailable, TooLarge, Ready };
    Result result = Result::Unavailable;
};

static HANDLE g_selectionThread = nullptr;
static SelectionRequest g_selection;
static bool g_selectionTimeoutReported = false;

static bool ClipboardOperationBusy() {
    return g_clipboardLoan.backup || g_selectionThread || g_exitPending;
}

static void AddSlotToFront(ClipSlot&& slot) {
    g_slots.insert(g_slots.begin(), std::move(slot));
    g_slotHoverAmount.insert(g_slotHoverAmount.begin(), 0.0f);
    g_selected = 0;
    g_scrollY = 0.0f;

    if (g_panelVisible) {
        RenderPanel();
        RenderInstructions();
    }
}

static void AddClipboardSlot() {
    if (ClipboardOperationBusy()) {
        SetStatus(L"上一项剪贴板操作尚未结束");
        return;
    }

    ClipSlot slot;
    std::wstring err;

    if (!CaptureClipboard(slot, err)) {
        SetStatus(err);
        return;
    }

    AddSlotToFront(std::move(slot));

    if (g_panelVisible) {
        SetStatus(L"已添加为槽位 1");
    } else {
        MessageBeep(MB_OK);
    }
}

static void CopySelectedToClipboard() {
    if (ClipboardOperationBusy()) {
        SetStatus(L"上一项剪贴板操作尚未结束");
        return;
    }

    if (!HasSelectedSlot()) {
        SetStatus(L"当前没有任何槽位");
        return;
    }

    std::wstring err;
    if (!WriteSlotToClipboard(g_slots[g_selected], 0, err)) {
        SetStatus(err);
        return;
    }

    SetStatus(
        L"已复制槽位 " +
        std::to_wstring(g_selected + 1) +
        L" 到系统剪贴板"
    );
}

static bool DeleteSlotAt(int index) {
    if (index < 0 || index >= static_cast<int>(g_slots.size())) {
        return false;
    }

    g_slots.erase(g_slots.begin() + index);
    if (index >= 0 &&
        index < static_cast<int>(g_slotHoverAmount.size())) {
        g_slotHoverAmount.erase(
            g_slotHoverAmount.begin() + index
        );
    }
    g_hoveredSlot = -1;

    if (g_slots.empty()) {
        g_selected = -1;
    } else if (g_selected > index) {
        --g_selected;
    } else if (g_selected == index) {
        if (index >= static_cast<int>(g_slots.size())) {
            g_selected = static_cast<int>(g_slots.size()) - 1;
        } else {
            g_selected = index;
        }
    }

    g_scrollY = std::max(0.0f, g_scrollY);

    if (g_panelVisible) {
        RenderPanel();
        RenderInstructions();
    }

    return true;
}

static void DeleteSelected() {
    if (ClipboardOperationBusy()) {
        SetStatus(L"上一项剪贴板操作尚未结束");
        return;
    }

    if (!HasSelectedSlot()) {
        SetStatus(L"当前没有任何槽位");
        return;
    }

    DeleteSlotAt(g_selected);
    SetStatus(L"已删除当前槽位");
}

static void DeleteLatest() {
    if (ClipboardOperationBusy()) {
        SetStatus(L"上一项剪贴板操作尚未结束");
        return;
    }

    if (g_slots.empty()) {
        SetStatus(L"当前没有任何槽位");
        return;
    }

    DeleteSlotAt(0);

    if (g_panelVisible) {
        SetStatus(L"已删除槽位 1");
    }
}

static bool SendPasteFromRegisteredHotkey(WORD triggerVk) {
    INPUT in[13]{};
    UINT count = 0;
    auto addKey = [&](WORD vk, bool up) {
        auto& event = in[count++];
        event = INPUT{};
        event.type = INPUT_KEYBOARD;
        event.ki.wVk = vk;
        if (up) event.ki.dwFlags |= KEYEVENTF_KEYUP;
        if (vk == VK_RMENU || vk == VK_RCONTROL) event.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
    };

    constexpr WORD modifiers[] = {VK_LMENU, VK_RMENU, VK_LCONTROL, VK_RCONTROL};
    bool held[std::size(modifiers)]{};
    if (GetAsyncKeyState(triggerVk) & 0x8000) addKey(triggerVk, true);
    for (size_t i = 0; i < std::size(modifiers); ++i) {
        held[i] = (GetAsyncKeyState(modifiers[i]) & 0x8000) != 0;
        if (held[i]) addKey(modifiers[i], true);
    }

    addKey(VK_LCONTROL, false);
    addKey('V', false);
    addKey('V', true);
    addKey(VK_LCONTROL, true);

    // The backup may take long enough for the user to have released the
    // hotkey. Restore only the modifiers still held when injection began.
    for (size_t i = 0; i < std::size(modifiers); ++i) {
        if (held[i]) addKey(modifiers[i], false);
    }

    const UINT sent = SendInput(count, in, sizeof(INPUT));
    if (sent == count) return true;
    if (sent) {
        count = 0;
        addKey('V', true);
        addKey(VK_LCONTROL, true);
        for (size_t i = 0; i < std::size(modifiers); ++i) {
            if (held[i]) addKey(modifiers[i], false);
        }
        SendInput(count, in, sizeof(INPUT));
    }
    return false;
}

static bool EnsureForegroundTarget(HWND target) {
    if (!target || !IsWindow(target)) {
        return false;
    }

    if (GetForegroundWindow() == target) {
        return true;
    }

    SetForegroundWindow(target);
    return GetForegroundWindow() == target;
}

static void StartPasteSlot(
    int slotIndex,
    bool deleteAfterCopy,
    WORD triggerVk
) {
    if (g_selectionThread || g_exitPending) {
        SetStatus(L"上一项剪贴板操作尚未结束");
        return;
    }
    if (slotIndex < 0 || slotIndex >= static_cast<int>(g_slots.size())) {
        SetStatus(L"当前没有可粘贴的槽位");
        return;
    }

    UpdatePasteTargetFromForeground();
    if (!EnsureForegroundTarget(g_pasteTarget)) {
        SetStatus(L"无法切换到原粘贴窗口，已取消本次粘贴");
        return;
    }

    const auto& slot = g_slots[slotIndex];
    const DWORD delay = FindFormat(slot, CF_HDROP) ? 800 : 500;
    std::wstring error;
    if (!WriteSlotToClipboard(slot, delay, error)) {
        SetStatus(L"已取消粘贴：" + error);
        return;
    }

    if (GetForegroundWindow() != g_pasteTarget || GetClipboardOwner() != g_hwnd ||
        !SendPasteFromRegisteredHotkey(triggerVk)) {
        ScheduleClipboardRestore(0);
        const auto result = RestoreClipboardLoan();
        SetStatus(result == RestoreResult::Retry
            ? L"未能发送粘贴按键，正在重试恢复系统剪贴板"
            : L"未能发送粘贴按键，已结束剪贴板借用");
        return;
    }

    // The slot stays available if injection fails. Applications consume the
    // injected input asynchronously, so injection is the commit point.
    if (deleteAfterCopy) DeleteSlotAt(slotIndex);
}

static void StartPasteSelected(bool deleteAfterCopy) {
    if (!HasSelectedSlot()) {
        SetStatus(L"当前没有任何槽位");
        return;
    }

    StartPasteSlot(
        g_selected,
        deleteAfterCopy,
        deleteAfterCopy ? '1' : '5'
    );
}

static void StartPasteLatest() {
    if (g_slots.empty()) {
        SetStatus(L"当前没有任何槽位");
        return;
    }

    StartPasteSlot(
        0,
        false,
        'V'
    );
}

struct ReleaseCom {
    void operator()(IUnknown* value) const { value->Release(); }
};

template<class T>
using ComPtr = std::unique_ptr<T, ReleaseCom>;

static HWND FocusInWindow(HWND window) {
    if (!window) return nullptr;
    GUITHREADINFO info{};
    info.cbSize = sizeof(info);
    const DWORD thread = GetWindowThreadProcessId(window, nullptr);
    if (!thread || !GetGUIThreadInfo(thread, &info) || info.hwndActive != window) return nullptr;
    return info.hwndFocus;
}

static bool SelectionStillCurrent(const SelectionRequest& request) {
    return GetTickCount64() < request.deadline &&
        GetForegroundWindow() == request.foreground &&
        FocusInWindow(request.foreground) == request.focus;
}

struct SelectionText {
    BSTR value = nullptr;
    SelectionText() = default;
    SelectionText(const SelectionText&) = delete;
    SelectionText& operator=(const SelectionText&) = delete;

    ~SelectionText() {
        if (value) {
            SecureZeroMemory(value, SysStringByteLen(value) + sizeof(wchar_t));
            SysFreeString(value);
        }
    }
};

static constexpr int kMaxSelectionUnits = 8 * 1024 * 1024;

static void SaveTextSelection(SelectionRequest& request, ClipFormatData&& format) {
    if (!SelectionStillCurrent(request) || format.bytes.empty()) return;
    format.bytes.resize(format.bytes.size() + sizeof(wchar_t), 0);
    request.slot.formats.push_back(std::move(format));
    BuildSlotPreview(request.slot);
    request.result = SelectionRequest::Result::Ready;
}

static bool AppendSelectionText(SecureBytes& bytes, TextView text) {
    // CF_UNICODETEXT uses CRLF. Preserve CRLF pairs and normalize single CR/LF.
    const size_t joinLength = bytes.empty() ? 0 : 2;
    size_t length = text.size() + joinLength;
    for (size_t i = 0; i < text.size(); ++i) {
        if ((text[i] == L'\n' && (i == 0 || text[i - 1] != L'\r')) ||
            (text[i] == L'\r' && (i + 1 == text.size() || text[i + 1] != L'\n'))) {
            ++length;
        }
    }
    if (length > kMaxSelectionUnits - bytes.size() / sizeof(wchar_t)) return false;

    const size_t start = bytes.size();
    bytes.resize(start + length * sizeof(wchar_t));
    auto* target = bytes.data() + start;
    auto append = [&](wchar_t character) {
        std::memcpy(target, &character, sizeof(character));
        target += sizeof(character);
    };
    if (joinLength) {
        append(L'\r');
        append(L'\n');
    }
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == L'\n' && (i == 0 || text[i - 1] != L'\r')) append(L'\r');
        append(text[i]);
        if (text[i] == L'\r' && (i + 1 == text.size() || text[i + 1] != L'\n')) append(L'\n');
    }
    return true;
}

// Classic Win32 Edit controls also expose selection offsets and text directly.
// Read through system-marshalled messages with bounded waits and screen out
// password controls before allocating a text buffer.
static void ReadClassicEditSelection(SelectionRequest& request) {
    DWORD process = 0;
    GetWindowThreadProcessId(request.focus, &process);
    wchar_t name[16]{};
    if (!process || process == GetCurrentProcessId() ||
        !GetClassNameW(request.focus, name, static_cast<int>(std::size(name))) ||
        lstrcmpiW(name, L"Edit") != 0 || (GetWindowLongPtrW(request.focus, GWL_STYLE) & ES_PASSWORD)) {
        return;
    }
    auto query = [&](UINT msg, WPARAM w, LPARAM l, DWORD_PTR& answer) {
        return SelectionStillCurrent(request) &&
            SendMessageTimeoutW(request.focus, msg, w, l,
                SMTO_ABORTIFHUNG | SMTO_BLOCK | SMTO_ERRORONEXIT, 250, &answer);
    };

    DWORD_PTR password = 0;
    if (!query(EM_GETPASSWORDCHAR, 0, 0, password) || password) return;
    DWORD start = 0;
    DWORD end = 0;
    DWORD_PTR ignored = 0;
    if (!query(EM_GETSEL, reinterpret_cast<WPARAM>(&start),
            reinterpret_cast<LPARAM>(&end), ignored) || start >= end) return;

    DWORD_PTR length = 0;
    if (!query(WM_GETTEXTLENGTH, 0, 0, length) || end > length) return;
    if (length > kMaxSelectionUnits) {
        request.result = SelectionRequest::Result::TooLarge;
        return;
    }

    SecureText text(length + 1);
    DWORD_PTR copied = 0;
    if (!query(WM_GETTEXT, text.size(), reinterpret_cast<LPARAM>(text.data()), copied) ||
        copied != length) return;

    DWORD latestStart = 0;
    DWORD latestEnd = 0;
    if (!query(EM_GETSEL, reinterpret_cast<WPARAM>(&latestStart),
            reinterpret_cast<LPARAM>(&latestEnd), ignored) ||
        start != latestStart || end != latestEnd) return;

    ClipFormatData format{CF_UNICODETEXT, {}};
    if (!AppendSelectionText(format.bytes, TextView(text.data() + start, end - start))) {
        request.result = SelectionRequest::Result::TooLarge;
        return;
    }
    SaveTextSelection(request, std::move(format));
}

// Runs in an MTA with no window. Requests only the selection from the
// provider; invoking Copy would allow that provider to publish unmarked data.
static void ReadSelectedText(SelectionRequest& request) {
    IUIAutomation2* automationRaw = nullptr;
    if (!SelectionStillCurrent(request) ||
        FAILED(CoCreateInstance(__uuidof(CUIAutomation8), nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(&automationRaw)))) {
        return;
    }
    ComPtr<IUIAutomation2> automation(automationRaw);
    if (FAILED(automation->put_ConnectionTimeout(300)) ||
        FAILED(automation->put_TransactionTimeout(400))) {
        return;
    }

    IUIAutomationElement* focusedRaw = nullptr;
    if (FAILED(automation->GetFocusedElement(&focusedRaw)) || !focusedRaw) return;
    ComPtr<IUIAutomationElement> focused(focusedRaw);

    IUIAutomationTreeWalker* walkerRaw = nullptr;
    if (FAILED(automation->get_RawViewWalker(&walkerRaw)) || !walkerRaw) return;
    ComPtr<IUIAutomationTreeWalker> walker(walkerRaw);
    focused->AddRef();
    ComPtr<IUIAutomationElement> element(focused.get());
    ComPtr<IUIAutomationTextPattern> pattern;
    bool inTargetWindow = false;
    for (int i = 0; element && i < 24 && SelectionStillCurrent(request); ++i) {
        BOOL password = FALSE;
        if (FAILED(element->get_CurrentIsPassword(&password)) || password) return;

        UIA_HWND native{};
        if (FAILED(element->get_CurrentNativeWindowHandle(&native))) return;
        if (native) {
            if (GetAncestor(reinterpret_cast<HWND>(native), GA_ROOT) != request.foreground) return;
            inTargetWindow = true;
        }

        if (!pattern) {
            IUIAutomationTextPattern* raw = nullptr;
            element->GetCurrentPatternAs(UIA_TextPatternId, IID_PPV_ARGS(&raw));
            pattern.reset(raw);
        }
        if (inTargetWindow && pattern) break;

        IUIAutomationElement* parent = nullptr;
        if (FAILED(walker->GetParentElement(element.get(), &parent))) return;
        element.reset(parent);
    }

    if (!pattern || !inTargetWindow || !SelectionStillCurrent(request)) return;
    IUIAutomationTextRangeArray* rangesRaw = nullptr;
    if (FAILED(pattern->GetSelection(&rangesRaw)) || !rangesRaw) return;
    ComPtr<IUIAutomationTextRangeArray> ranges(rangesRaw);
    int count = 0;
    if (FAILED(ranges->get_Length(&count)) || count <= 0) return;

    if (count > 1024) {
        request.result = SelectionRequest::Result::TooLarge;
        return;
    }

    ClipFormatData format{CF_UNICODETEXT, {}};
    for (int i = 0; i < count; ++i) {
        if (!SelectionStillCurrent(request)) return;
        IUIAutomationTextRange* rangeRaw = nullptr;
        if (FAILED(ranges->GetElement(i, &rangeRaw)) || !rangeRaw) return;
        ComPtr<IUIAutomationTextRange> range(rangeRaw);
        SelectionText text;
        const int remaining = kMaxSelectionUnits - static_cast<int>(format.bytes.size() / sizeof(wchar_t));
        if (FAILED(range->GetText(remaining + 1, &text.value))) return;
        const size_t length = SysStringLen(text.value);
        if (!length) continue;
        if (!AppendSelectionText(format.bytes, TextView(text.value, length))) {
            request.result = SelectionRequest::Result::TooLarge;
            return;
        }
    }

    if (format.bytes.empty() || !SelectionStillCurrent(request)) return;
    IUIAutomationElement* currentRaw = nullptr;
    if (FAILED(automation->GetFocusedElement(&currentRaw)) || !currentRaw) return;
    ComPtr<IUIAutomationElement> current(currentRaw);
    BOOL sameFocus = FALSE;
    if (FAILED(automation->CompareElements(focused.get(), current.get(), &sameFocus)) ||
        !sameFocus || !SelectionStillCurrent(request)) return;

    SaveTextSelection(request, std::move(format));
}

static unsigned __stdcall CaptureSelectionWorker(void* context) {
    auto& request = *static_cast<SelectionRequest*>(context);
    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    try {
        if (SUCCEEDED(initialized)) ReadSelectedText(request);
        if (request.result == SelectionRequest::Result::Unavailable && SelectionStillCurrent(request)) {
            ReadClassicEditSelection(request);
        }
    } catch (const std::bad_alloc&) {
        request.slot = ClipSlot{};
    }
    if (SUCCEEDED(initialized)) CoUninitialize();
    return 0;
}

static void FinishSelectionRequest() {
    CloseHandle(g_selectionThread);
    g_selectionThread = nullptr;
    g_selection = SelectionRequest{};
    g_selectionTimeoutReported = false;
    KillTimer(g_hwnd, TIMER_CAPTURE_SELECTION);
}

static void StartCaptureSelectionToLatest() {
    if (ClipboardOperationBusy()) {
        SetStatus(L"上一项剪贴板操作尚未结束");
        return;
    }

    const HWND foreground = GetForegroundWindow();
    const HWND focus = FocusInWindow(foreground);
    if (!focus || foreground == g_hwnd || foreground == g_instructionHwnd) {
        SetStatus(L"没有可复制文字选区的前台控件");
        return;
    }

    if (!SetTimer(g_hwnd, TIMER_CAPTURE_SELECTION, 20, nullptr)) {
        SetStatus(L"无法启动选区读取计时器");
        return;
    }

    g_selection.foreground = foreground;
    g_selection.focus = focus;
    g_selection.deadline = GetTickCount64() + 2000;
    g_selectionThread = reinterpret_cast<HANDLE>(_beginthreadex(
        nullptr, 0, CaptureSelectionWorker, &g_selection, 0, nullptr
    ));
    if (!g_selectionThread) {
        g_selection = SelectionRequest{};
        KillTimer(g_hwnd, TIMER_CAPTURE_SELECTION);
        SetStatus(L"无法启动选区读取");
    }
}

static void PollSelectionRequest() {
    if (!g_selectionThread) return;
    const bool timedOut = GetTickCount64() >= g_selection.deadline;
    if (WaitForSingleObject(g_selectionThread, 0) != WAIT_OBJECT_0) {
        if (timedOut && !g_exitPending && !g_selectionTimeoutReported) {
            g_selectionTimeoutReported = true;
            SetStatus(L"读取文字选区超时");
        }
        return;
    }
    const bool timeoutReported = g_selectionTimeoutReported;
    const auto result = g_selection.result;
    ClipSlot slot;
    if (!g_exitPending && result == SelectionRequest::Result::Ready &&
        SelectionStillCurrent(g_selection)) {
        slot = std::move(g_selection.slot);
    }
    FinishSelectionRequest();
    if (g_exitPending) return;

    if (!slot.formats.empty()) {
        AddSlotToFront(std::move(slot));
        if (g_panelVisible) SetStatus(L"已将选中文字加入槽位 1");
        else MessageBeep(MB_OK);
    } else if (timedOut) {
        if (!timeoutReported) SetStatus(L"读取文字选区超时");
    } else if (result == SelectionRequest::Result::TooLarge) {
        SetStatus(L"选中文字超过大小上限");
    } else {
        SetStatus(L"未能读取文字选区，目标控件可能不支持 UI Automation 文字选区");
    }
}

static int HitTestSlot(float clientY);
static void UnregisterPanelHotkeys();
static void HidePanel();
static void InstallPanelMouseHook();
static void RemovePanelMouseHook();

static int HitTestSlotAtScreenPoint(const POINT& cursor) {
    if (!g_panelVisible || g_panelSlide <= 0.001f) {
        return -1;
    }

    RECT panelRect{
        g_windowX,
        g_windowY,
        g_windowX + g_windowW,
        g_windowY + g_windowH
    };

    if (!PtInRect(&panelRect, cursor)) {
        return -1;
    }

    const float clientY =
        static_cast<float>(cursor.y - g_windowY);

    return HitTestSlot(clientY);
}

static bool AnimateToward(
    float& value,
    float target,
    float factor,
    float snap = 0.004f
) {
    const float old = value;
    const float delta = target - value;

    if (std::fabs(delta) <= snap) {
        value = target;
    } else {
        value += delta * factor;
    }

    return std::fabs(value - old) > 0.0005f;
}

static void UpdateUiAnimation() {
    if (!g_panelVisible) return;

    bool needInstructionRender = false;
    bool needPanelRender = false;

    const float slideTarget =
        g_panelOpenTarget ? 1.0f : 0.0f;

    if (AnimateToward(
            g_panelSlide,
            slideTarget,
            0.18f,
            0.005f
        )) {
        needInstructionRender = true;
        needPanelRender = true;
    }

    POINT cursor{};
    const bool haveCursor = !!GetCursorPos(&cursor);

    bool instructionHovered = false;
    if (g_panelOpenTarget && haveCursor) {
        RECT r{
            g_instructionX,
            g_instructionY,
            g_instructionX + g_instructionW,
            g_instructionY + g_instructionH
        };
        instructionHovered = !!PtInRect(&r, cursor);
    }

    g_instructionHovered = instructionHovered;

    const float instructionTarget =
        instructionHovered ? 0.20f : 0.90f;

    if (AnimateToward(
            g_instructionAlpha,
            instructionTarget,
            0.18f
        )) {
        needInstructionRender = true;
    }

    EnsureSlotHoverStorage();

    int hoveredSlot = -1;
    if (g_panelOpenTarget && haveCursor) {
        hoveredSlot = HitTestSlotAtScreenPoint(cursor);
    }

    g_hoveredSlot = hoveredSlot;

    for (int i = 0;
         i < static_cast<int>(g_slotHoverAmount.size());
         ++i) {
        const float target =
            (i == hoveredSlot) ? 1.0f : 0.0f;

        if (AnimateToward(
                g_slotHoverAmount[i],
                target,
                0.20f
            )) {
            needPanelRender = true;
        }
    }

    if (needPanelRender) {
        RenderPanel();
    }

    if (needInstructionRender) {
        RenderInstructions();
    }

    if (!g_panelOpenTarget &&
        g_panelSlide <= 0.001f) {
        g_panelSlide = 0.0f;
        g_panelVisible = false;

        UnregisterPanelHotkeys();

        ShowWindow(g_hwnd, SW_HIDE);
        if (g_instructionHwnd) {
            ShowWindow(g_instructionHwnd, SW_HIDE);
        }

        KillTimer(g_hwnd, TIMER_UI_ANIMATION);
        KillTimer(g_hwnd, TIMER_TOPMOST_WATCH);
    }
}

static void RegisterPanelHotkeys() {
    if (g_panelHotkeysRegistered) return;

    const bool okCycle = !!RegisterHotKey(
        g_hwnd,
        HK_CYCLE,
        MOD_ALT | MOD_NOREPEAT,
        '1'
    );
    const bool okCopy = !!RegisterHotKey(
        g_hwnd,
        HK_COPY_CURRENT,
        MOD_ALT | MOD_NOREPEAT,
        '3'
    );
    const bool okDelete = !!RegisterHotKey(
        g_hwnd,
        HK_DELETE,
        MOD_ALT | MOD_NOREPEAT,
        '4'
    );

    if (okCycle &&
        okCopy &&
        okDelete) {
        g_panelHotkeysRegistered = true;
        return;
    }

    UnregisterHotKey(g_hwnd, HK_CYCLE);
    UnregisterHotKey(g_hwnd, HK_COPY_CURRENT);
    UnregisterHotKey(g_hwnd, HK_DELETE);

    g_panelHotkeysRegistered = false;
    SetStatus(
        L"部分面板快捷键注册失败，可能与其他软件冲突"
    );
}

static void UnregisterPanelHotkeys() {
    if (!g_panelHotkeysRegistered) return;

    UnregisterHotKey(g_hwnd, HK_CYCLE);
    UnregisterHotKey(g_hwnd, HK_COPY_CURRENT);
    UnregisterHotKey(g_hwnd, HK_DELETE);

    g_panelHotkeysRegistered = false;
}

static void ShowPanel() {
    UpdatePasteTargetFromForeground();

    g_panelOpenTarget = true;

    // Every time the UI opens, slot 1 is the selected slot.
    g_selected = g_slots.empty() ? -1 : 0;
    g_scrollY = 0.0f;

    if (!g_panelVisible) {
        g_panelVisible = true;
        g_panelSlide = 0.0f;
        g_instructionAlpha = 0.90f;
        g_instructionHovered = false;
        g_hoveredSlot = -1;
        EnsureSlotHoverStorage();

        for (float& v : g_slotHoverAmount) {
            v = 0.0f;
        }

        ShowWindow(g_hwnd, SW_SHOWNOACTIVATE);
        ShowWindow(
            g_instructionHwnd,
            SW_SHOWNOACTIVATE
        );
    }

    // Reassert topmost every time the UI opens. This puts both overlays
    // back at the front of the current TOPMOST band without activating them.
    EnsurePanelsTopmost(true);

    // While visible, periodically repair TOPMOST only if another program or
    // a shell/display transition actually removed it.
    KillTimer(g_hwnd, TIMER_TOPMOST_WATCH);
    SetTimer(g_hwnd, TIMER_TOPMOST_WATCH, 1000, nullptr);

    RegisterPanelHotkeys();
    InstallPanelMouseHook();

    RenderPanel();
    RenderInstructions();

    KillTimer(g_hwnd, TIMER_UI_ANIMATION);
    SetTimer(g_hwnd, TIMER_UI_ANIMATION, 16, nullptr);
}

static void HidePanel() {
    if (!g_panelVisible) return;

    g_panelOpenTarget = false;
    g_instructionHovered = false;
    g_hoveredSlot = -1;

    // The visuals continue sliding out, but interactive panel-only input stops
    // immediately so one close action cannot accidentally trigger another.
    UnregisterPanelHotkeys();
    RemovePanelMouseHook();

    KillTimer(g_hwnd, TIMER_TOPMOST_WATCH);
    KillTimer(g_hwnd, TIMER_UI_ANIMATION);
    SetTimer(g_hwnd, TIMER_UI_ANIMATION, 16, nullptr);
}

static void TogglePanel() {
    if (g_panelVisible && g_panelOpenTarget) {
        HidePanel();
    } else {
        ShowPanel();
    }
}

static int HitTestSlot(float clientY) {
    float logicalY = clientY + g_scrollY;
    for (const auto& item : g_layout) {
        if (item.slotIndex < 0) continue;
        if (logicalY >= item.y && logicalY <= item.y + item.h) return item.slotIndex;
    }
    return -1;
}

static LRESULT CALLBACK PanelMouseHookProc(
    int code,
    WPARAM wParam,
    LPARAM lParam
) {
    if (code >= 0 &&
        g_panelVisible &&
        g_panelOpenTarget &&
        (wParam == WM_LBUTTONDOWN ||
         wParam == WM_RBUTTONDOWN ||
         wParam == WM_MBUTTONDOWN)) {

        const auto* mouse =
            reinterpret_cast<const MSLLHOOKSTRUCT*>(lParam);

        if (mouse) {
            const int slot =
                HitTestSlotAtScreenPoint(mouse->pt);

            // Clicking a real slot is handled by the right-side window.
            // Any other click closes the UI but is not swallowed.
            if (slot < 0 && g_hwnd) {
                PostMessageW(
                    g_hwnd,
                    WM_APP_OUTSIDE_CLICK,
                    0,
                    0
                );
            }
        }
    }

    return CallNextHookEx(
        g_panelMouseHook,
        code,
        wParam,
        lParam
    );
}

static void InstallPanelMouseHook() {
    if (g_panelMouseHook) return;

    g_panelMouseHook = SetWindowsHookExW(
        WH_MOUSE_LL,
        PanelMouseHookProc,
        GetModuleHandleW(nullptr),
        0
    );
}

static void RemovePanelMouseHook() {
    if (!g_panelMouseHook) return;

    UnhookWindowsHookEx(g_panelMouseHook);
    g_panelMouseHook = nullptr;
}

static LRESULT CALLBACK InstructionWndProc(
    HWND hwnd,
    UINT msg,
    WPARAM wParam,
    LPARAM lParam
) {
    switch (msg) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

static LRESULT CALLBACK WndProc(
    HWND hwnd,
    UINT msg,
    WPARAM wParam,
    LPARAM lParam
) {
    switch (msg) {
    case WM_CREATE:
        return 0;

    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;

    case WM_NCHITTEST: {
        POINT pt{
            GET_X_LPARAM(lParam),
            GET_Y_LPARAM(lParam)
        };
        ScreenToClient(hwnd, &pt);

        if (pt.x < 0 ||
            pt.x >= g_windowW ||
            pt.y < 0 ||
            pt.y >= g_windowH) {
            return HTTRANSPARENT;
        }

        // The entire right-side clipboard window is one continuous hit area,
        // so wheel input works even in the gaps between slot cards.
        return HTCLIENT;
    }

    case WM_LBUTTONDOWN: {
        const int idx = HitTestSlot(
            static_cast<float>(GET_Y_LPARAM(lParam))
        );

        if (idx >= 0 &&
            idx < static_cast<int>(g_slots.size())) {
            g_selected = idx;
            RenderPanel();
        } else {
            // A click in a right-side gap is not a slot click.
            HidePanel();
        }
        return 0;
    }

    case WM_LBUTTONUP:
    case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
    case WM_RBUTTONDBLCLK:
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP:
        return 0;

    case WM_MOUSEWHEEL: {
        if (g_maxScroll <= 0.0f) return 0;

        const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
        g_scrollY -=
            static_cast<float>(delta) /
            WHEEL_DELTA *
            70.0f *
            g_scale;

        g_scrollY = std::clamp(
            g_scrollY,
            0.0f,
            g_maxScroll
        );

        RenderPanel();
        return 0;
    }

    case WM_DPICHANGED:
    case WM_DISPLAYCHANGE:
        if (g_panelVisible) {
            EnsurePanelsTopmost(true);
            RenderPanel();
            RenderInstructions();
        }
        return 0;

    case WM_APP_OUTSIDE_CLICK:
        if (g_panelVisible && g_panelOpenTarget) {
            HidePanel();
        }
        return 0;

    case WM_HOTKEY:
        if (g_exitPending) return 0;
        switch (static_cast<int>(wParam)) {
        case HK_TOGGLE:
            TogglePanel();
            break;

        case HK_ADD:
            AddClipboardSlot();
            break;

        case HK_EXIT:
            SendMessageW(hwnd, WM_CLOSE, 0, 0);
            break;

        case HK_GLOBAL_CAPTURE:
            StartCaptureSelectionToLatest();
            break;

        case HK_GLOBAL_PASTE:
            StartPasteLatest();
            if (g_panelVisible && g_panelOpenTarget) {
                HidePanel();
            }
            break;

        case HK_GLOBAL_DELETE:
            DeleteLatest();
            break;

        case HK_CYCLE:
            if (g_panelVisible) {
                CycleSelection();
            }
            break;

        case HK_COPY_CURRENT:
            if (g_panelVisible && g_panelOpenTarget) {
                CopySelectedToClipboard();
                HidePanel();
            }
            break;

        case HK_DELETE:
            if (g_panelVisible) {
                DeleteSelected();
            }
            break;

        case HK_PASTE:
            StartPasteSelected(false);
            if (g_panelVisible && g_panelOpenTarget) {
                HidePanel();
            }
            break;

        case HK_PASTE_DELETE:
            StartPasteSelected(true);
            if (g_panelVisible && g_panelOpenTarget) {
                HidePanel();
            }
            break;
        }
        return 0;

    case WM_TIMER:
        if (wParam == TIMER_STATUS) {
            KillTimer(hwnd, TIMER_STATUS);
            g_status.clear();

            if (g_panelVisible) {
                RenderPanel();
                RenderInstructions();
            }
            return 0;
        }

        if (wParam == TIMER_UI_ANIMATION) {
            UpdateUiAnimation();
            return 0;
        }

        if (wParam == TIMER_TOPMOST_WATCH) {
            if (!g_panelVisible || !g_panelOpenTarget) {
                KillTimer(hwnd, TIMER_TOPMOST_WATCH);
                return 0;
            }

            // Normal watchdog pass: only repair actual demotion.
            EnsurePanelsTopmost(false);
            return 0;
        }

        if (wParam == TIMER_PASTE) {
            if (!g_clipboardLoan.backup) return 0;
            const ULONGLONG now = GetTickCount64();
            if (now < g_clipboardLoan.restoreAt) return 0;

            const auto result = RestoreClipboardLoan();
            if (result == RestoreResult::Retry) {
                g_clipboardLoan.restoreAt = now + 100;
                if (g_clipboardLoan.reportAt && now >= g_clipboardLoan.reportAt) {
                    g_clipboardLoan.reportAt = 0;
                    SetStatus(L"暂时无法恢复系统剪贴板，将继续重试");
                }
            } else if (g_exitPending) {
                if (!g_selectionThread) DestroyWindow(hwnd);
            } else if (g_panelVisible) {
                SetStatus(result == RestoreResult::Restored
                    ? L"已恢复系统剪贴板"
                    : L"系统剪贴板已更新，保留新内容");
            }
            return 0;
        }

        if (wParam == TIMER_CAPTURE_SELECTION) {
            PollSelectionRequest();
            if (g_exitPending && !g_selectionThread && !g_clipboardLoan.backup) {
                DestroyWindow(hwnd);
            }
            return 0;
        }
        break;

    case WM_CLOSE:
        g_exitPending = true;
        if (g_clipboardLoan.backup) {
            ScheduleClipboardRestore(0);
            if (RestoreClipboardLoan() == RestoreResult::Retry) {
                SetStatus(L"正在恢复系统剪贴板，恢复后退出");
                return 0;
            }
        }
        if (!g_selectionThread) DestroyWindow(hwnd);
        return 0;

    case WM_ENDSESSION:
        if (wParam) {
            g_exitPending = true;
            if (g_clipboardLoan.backup) RestoreClipboardLoan();
            g_slots.clear();
            WipePanelSurface();
        }
        return 0;

    case WM_DESTROY:
        if (g_clipboardLoan.backup) RestoreClipboardLoan();
        FinishClipboardLoan();
        g_slots.clear();
        DestroySurface();
        UnregisterPanelHotkeys();
        RemovePanelMouseHook();

        UnregisterHotKey(hwnd, HK_TOGGLE);
        UnregisterHotKey(hwnd, HK_ADD);
        UnregisterHotKey(hwnd, HK_EXIT);
        UnregisterHotKey(hwnd, HK_GLOBAL_CAPTURE);
        UnregisterHotKey(hwnd, HK_GLOBAL_PASTE);
        UnregisterHotKey(hwnd, HK_GLOBAL_DELETE);
        UnregisterHotKey(hwnd, HK_PASTE);
        UnregisterHotKey(hwnd, HK_PASTE_DELETE);

        KillTimer(hwnd, TIMER_STATUS);
        KillTimer(hwnd, TIMER_PASTE);
        KillTimer(hwnd, TIMER_CAPTURE_SELECTION);
        KillTimer(hwnd, TIMER_UI_ANIMATION);
        KillTimer(hwnd, TIMER_TOPMOST_WATCH);

        if (g_instructionHwnd) {
            DestroyWindow(g_instructionHwnd);
            g_instructionHwnd = nullptr;
        }

        PostQuitMessage(0);
        return 0;
    }

    return DefWindowProcW(
        hwnd,
        msg,
        wParam,
        lParam
    );
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(
        DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
    );

    HRESULT hr = D2D1CreateFactory(
        D2D1_FACTORY_TYPE_SINGLE_THREADED,
        &g_d2dFactory
    );
    if (FAILED(hr)) {
        MessageBoxW(
            nullptr,
            L"Direct2D 初始化失败。",
            kAppTitle,
            MB_ICONERROR
        );
        return 1;
    }

    hr = DWriteCreateFactory(
        DWRITE_FACTORY_TYPE_SHARED,
        __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(&g_dwFactory)
    );
    if (FAILED(hr)) {
        MessageBoxW(
            nullptr,
            L"DirectWrite 初始化失败。",
            kAppTitle,
            MB_ICONERROR
        );
        SafeRelease(g_d2dFactory);
        return 1;
    }

    D2D1_RENDER_TARGET_PROPERTIES props =
        D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_SOFTWARE,
            D2D1::PixelFormat(
                DXGI_FORMAT_B8G8R8A8_UNORM,
                D2D1_ALPHA_MODE_PREMULTIPLIED
            ),
            96.0f,
            96.0f,
            D2D1_RENDER_TARGET_USAGE_NONE,
            D2D1_FEATURE_LEVEL_DEFAULT
        );

    hr = g_d2dFactory->CreateDCRenderTarget(
        &props,
        &g_dcTarget
    );
    if (FAILED(hr)) {
        MessageBoxW(
            nullptr,
            L"Direct2D 渲染目标初始化失败。",
            kAppTitle,
            MB_ICONERROR
        );
        SafeRelease(g_dwFactory);
        SafeRelease(g_d2dFactory);
        return 1;
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = L"RamClipOverlayWindow";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);

    if (!RegisterClassExW(&wc)) {
        MessageBoxW(
            nullptr,
            L"窗口类注册失败。",
            kAppTitle,
            MB_ICONERROR
        );
        SafeRelease(g_dcTarget);
        SafeRelease(g_dwFactory);
        SafeRelease(g_d2dFactory);
        return 1;
    }

    WNDCLASSEXW instructionClass{};
    instructionClass.cbSize = sizeof(instructionClass);
    instructionClass.lpfnWndProc = InstructionWndProc;
    instructionClass.hInstance = hInst;
    instructionClass.lpszClassName =
        L"RamClipInstructionOverlayWindow";
    instructionClass.hCursor =
        LoadCursorW(nullptr, IDC_ARROW);

    if (!RegisterClassExW(&instructionClass)) {
        MessageBoxW(
            nullptr,
            L"说明栏窗口类注册失败。",
            kAppTitle,
            MB_ICONERROR
        );
        SafeRelease(g_dcTarget);
        SafeRelease(g_dwFactory);
        SafeRelease(g_d2dFactory);
        return 1;
    }

    g_hwnd = CreateWindowExW(
        WS_EX_TOPMOST |
            WS_EX_TOOLWINDOW |
            WS_EX_LAYERED |
            WS_EX_NOACTIVATE,
        wc.lpszClassName,
        kAppTitle,
        WS_POPUP,
        0,
        0,
        1,
        1,
        nullptr,
        nullptr,
        hInst,
        nullptr
    );

    if (!g_hwnd) {
        MessageBoxW(
            nullptr,
            L"窗口创建失败。",
            kAppTitle,
            MB_ICONERROR
        );
        SafeRelease(g_dcTarget);
        SafeRelease(g_dwFactory);
        SafeRelease(g_d2dFactory);
        return 1;
    }

    g_instructionHwnd = CreateWindowExW(
        WS_EX_TOPMOST |
            WS_EX_TOOLWINDOW |
            WS_EX_LAYERED |
            WS_EX_NOACTIVATE |
            WS_EX_TRANSPARENT,
        instructionClass.lpszClassName,
        L"RamClip Instructions",
        WS_POPUP,
        0,
        0,
        1,
        1,
        nullptr,
        nullptr,
        hInst,
        nullptr
    );

    if (!g_instructionHwnd) {
        MessageBoxW(
            nullptr,
            L"说明栏窗口创建失败。",
            kAppTitle,
            MB_ICONERROR
        );
        DestroyWindow(g_hwnd);
        g_hwnd = nullptr;
        SafeRelease(g_dcTarget);
        SafeRelease(g_dwFactory);
        SafeRelease(g_d2dFactory);
        return 1;
    }

    UpdateMonitorAndScale();

    const bool okToggle = !!RegisterHotKey(
        g_hwnd,
        HK_TOGGLE,
        MOD_ALT | MOD_NOREPEAT,
        VK_OEM_3
    );

    const bool okAdd = !!RegisterHotKey(
        g_hwnd,
        HK_ADD,
        MOD_ALT | MOD_NOREPEAT,
        '2'
    );

    const bool okExit = !!RegisterHotKey(
        g_hwnd,
        HK_EXIT,
        MOD_CONTROL | MOD_ALT | MOD_NOREPEAT,
        VK_OEM_3
    );

    const bool okGlobalCapture = !!RegisterHotKey(
        g_hwnd,
        HK_GLOBAL_CAPTURE,
        MOD_ALT | MOD_NOREPEAT,
        'C'
    );

    const bool okGlobalPaste = !!RegisterHotKey(
        g_hwnd,
        HK_GLOBAL_PASTE,
        MOD_ALT | MOD_NOREPEAT,
        'V'
    );

    const bool okGlobalDelete = !!RegisterHotKey(
        g_hwnd,
        HK_GLOBAL_DELETE,
        MOD_ALT | MOD_NOREPEAT,
        'Z'
    );

    const bool okPasteSelected = !!RegisterHotKey(
        g_hwnd,
        HK_PASTE,
        MOD_ALT | MOD_NOREPEAT,
        '5'
    );

    const bool okPasteDeleteSelected = !!RegisterHotKey(
        g_hwnd,
        HK_PASTE_DELETE,
        MOD_CONTROL | MOD_ALT | MOD_NOREPEAT,
        '1'
    );

    if (!okToggle ||
        !okAdd ||
        !okExit ||
        !okGlobalCapture ||
        !okGlobalPaste ||
        !okGlobalDelete ||
        !okPasteSelected ||
        !okPasteDeleteSelected) {
        MessageBoxW(
            nullptr,
            L"至少一个全局快捷键注册失败，可能与其他软件冲突。\n\n"
            L"需要：Alt+`、Alt+2、Ctrl+Alt+`、Alt+C、Alt+V、Alt+Z、Alt+5、Ctrl+Alt+1。",
            kAppTitle,
            MB_ICONWARNING
        );
    }

    MessageBoxW(
        nullptr,
        L"按下Alt+`打开/关闭界面",
        kAppTitle,
        MB_OK | MB_ICONINFORMATION
    );

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g_selectionThread) {
        WaitForSingleObject(g_selectionThread, INFINITE);
        FinishSelectionRequest();
    }
    DestroyInstructionSurface();
    DestroySurface();

    SafeRelease(g_textFormat);
    SafeRelease(g_smallFormat);
    SafeRelease(g_dcTarget);
    SafeRelease(g_dwFactory);
    SafeRelease(g_d2dFactory);

    return static_cast<int>(msg.wParam);
}
