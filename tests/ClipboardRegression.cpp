// Run on an isolated interactive Windows desktop. This test replaces its
// current clipboard with synthetic fixtures.
#include "../RamClip.cpp"

#include <cstdio>
#include <stdexcept>
#include <thread>

static void Check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

static HWND MakeWindow(const wchar_t* type, const wchar_t* title, DWORD style, HWND parent = nullptr) {
    HWND window = CreateWindowExW(0, type, title, style, 100, 100, 460, 200,
        parent, nullptr, GetModuleHandleW(nullptr), nullptr);
    Check(window != nullptr, "create test window");
    return window;
}

static ClipSlot TextSlot(TextView text) {
    ClipSlot slot;
    auto& bytes = slot.formats.emplace_back(ClipFormatData{CF_UNICODETEXT, {}}).bytes;
    bytes.resize((text.size() + 1) * sizeof(wchar_t), 0);
    std::memcpy(bytes.data(), text.data(), text.size() * sizeof(wchar_t));
    return slot;
}

static void ReplaceClipboard(HWND owner, ClipSlot slot) {
    PreparedClipboard blocks;
    for (const auto& data : slot.formats) {
        Check(PrepareClipboardBlock(blocks, data.format, data.bytes.data(), data.bytes.size()), "stage fixture");
    }
    bool opened = false;
    for (int i = 0; !opened && i < 20; ++i) {
        opened = OpenClipboard(owner) != FALSE;
        if (!opened) Sleep(10);
    }
    Check(opened, "open clipboard for fixture");
    const bool success = EmptyClipboard() && PublishClipboard(blocks);
    CloseClipboard();
    Check(success, "replace clipboard with fixture");
}

static void CheckText(TextView expected, bool excluded) {
    ClipboardLock lock(12);
    Check(static_cast<bool>(lock), "open clipboard for verification");
    Check((IsClipboardFormatAvailable(ClipboardPolicy().exclude) != FALSE) == excluded, "exclusion marker");
    const auto block = static_cast<HGLOBAL>(GetClipboardData(CF_UNICODETEXT));
    const auto* text = block ? static_cast<const wchar_t*>(GlobalLock(block)) : nullptr;
    Check(text != nullptr, "read clipboard text");
    const bool matches = TextView(text) == expected;
    GlobalUnlock(block);
    Check(matches, "clipboard text");
}

static void CheckEmptyClipboard() {
    ClipboardLock lock(12);
    Check(static_cast<bool>(lock) && CountClipboardFormats() == 0, "empty clipboard restored");
}

static void ExerciseBinaryFormats(HWND external) {
    ClipSlot source;
    constexpr wchar_t fileNames[] = L"C:\\ramclip-test\\fixture.bmp\0";
    const DropFilesHeader drop{sizeof(DropFilesHeader), {}, FALSE, TRUE};
    auto& file = source.formats.emplace_back(ClipFormatData{CF_HDROP, {}}).bytes;
    file.resize(sizeof(drop) + sizeof(fileNames));
    std::memcpy(file.data(), &drop, sizeof(drop));
    std::memcpy(file.data() + sizeof(drop), fileNames, sizeof(fileNames));

    BITMAPINFOHEADER header{};
    header.biSize = sizeof(header);
    header.biWidth = 1;
    header.biHeight = 1;
    header.biPlanes = 1;
    header.biBitCount = 32;
    header.biCompression = BI_RGB;
    header.biSizeImage = 4;
    auto& pixels = source.formats.emplace_back(ClipFormatData{CF_DIB, {}}).bytes;
    pixels.resize(sizeof(header) + header.biSizeImage, 0x7F);
    std::memcpy(pixels.data(), &header, sizeof(header));
    ReplaceClipboard(external, std::move(source));

    ClipSlot captured;
    std::wstring error;
    Check(CaptureClipboard(captured, error), "capture file list and image with Alt+2 path");
    Check(captured.previewKind == PreviewKind::Files && FindFormat(captured, CF_DIB), "binary formats captured");

    const ClipSlot text = TextSlot(L"ramclip-binary-backup");
    Check(WriteSlotToClipboard(text, 500, error), "borrow clipboard with binary formats");
    Check(RestoreClipboardLoan() == RestoreResult::Restored, "restore binary clipboard formats");
    ClipSlot restored;
    Check(CaptureClipboard(restored, error), "read restored binary clipboard");
    for (UINT id : {CF_DIB, CF_HDROP}) {
        const auto* before = FindFormat(captured, id);
        const auto* after = FindFormat(restored, id);
        Check(before && after && before->bytes == after->bytes, "binary data round-trips through restore");
    }
}

static void ExerciseLoans(HWND external) {
    std::wstring error;
    const ClipSlot first = TextSlot(L"ramclip-test-first");
    const ClipSlot second = TextSlot(L"ramclip-test-second");
    ReplaceClipboard(external, TextSlot(L"ramclip-test-original"));
    Check(WriteSlotToClipboard(first, 500, error), "write temporary clipboard");
    CheckText(L"ramclip-test-first", true);
    Check(WriteSlotToClipboard(second, 500, error), "reuse original backup in a burst");
    CheckText(L"ramclip-test-second", true);
    Check(RestoreClipboardLoan() == RestoreResult::Restored, "restore original after burst");
    CheckText(L"ramclip-test-original", true);

    Check(WriteSlotToClipboard(first, 500, error), "borrow before concurrent writer");
    ReplaceClipboard(external, TextSlot(L"ramclip-test-concurrent"));
    Check(RestoreClipboardLoan() == RestoreResult::Replaced, "skip restore after ownership changes");
    CheckText(L"ramclip-test-concurrent", false);
    Check(WriteSlotToClipboard(first, 500, error), "borrow from new owner");
    ReplaceClipboard(external, TextSlot(L"ramclip-test-between-pastes"));
    Check(WriteSlotToClipboard(second, 500, error), "take a new backup after ownership changes");
    Check(RestoreClipboardLoan() == RestoreResult::Restored, "restore the new backup");
    CheckText(L"ramclip-test-between-pastes", true);

    ReplaceClipboard(external, ClipSlot{});
    Check(WriteSlotToClipboard(first, 500, error), "borrow empty clipboard");
    Check(RestoreClipboardLoan() == RestoreResult::Restored, "restore an empty original");
    CheckEmptyClipboard();

    ReplaceClipboard(external, TextSlot(L"ramclip-test-failure-original"));
    ClipSlot invalid = TextSlot(L"ramclip-test-rejected");
    invalid.formats.push_back({0, {1}});
    Check(!WriteSlotToClipboard(invalid, 500, error), "reject an invalid payload");
    CheckText(L"ramclip-test-failure-original", false);

    // The synthetic FileContents format uses a real HGLOBAL here, but
    // RamClip cannot assume that a real OLE provider does the same.
    auto unbackable = TextSlot(L"ramclip-test-unbackable");
    unbackable.formats.push_back({RegisterClipboardFormatW(L"FileContents"), {1, 2}});
    ReplaceClipboard(external, std::move(unbackable));
    Check(!WriteSlotToClipboard(first, 500, error), "reject a backup with live formats");
    CheckText(L"ramclip-test-unbackable", false);

    ReplaceClipboard(external, TextSlot(L"ramclip-test-lock-original"));
    Check(WriteSlotToClipboard(first, 500, error), "borrow before lock contention");
    HANDLE locked = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE release = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    Check(locked && release, "create contention events");
    bool tookLock = false;
    std::thread reader([&] {
        tookLock = OpenClipboard(nullptr) != FALSE;
        SetEvent(locked);
        WaitForSingleObject(release, INFINITE);
        if (tookLock) CloseClipboard();
    });
    WaitForSingleObject(locked, INFINITE);
    const auto result = RestoreClipboardLoan();
    const bool retained = g_clipboardLoan.backup.has_value();
    // Expire the three-second report deadline while the other thread holds
    // the clipboard, then exercise the same timer path used by RamClip.
    g_clipboardLoan.restoreAt = 0;
    g_clipboardLoan.reportAt = 1;
    SendMessageW(g_hwnd, WM_TIMER, TIMER_PASTE, 0);
    const bool stillRetained = g_clipboardLoan.backup && !g_clipboardLoan.reportAt;
    SetEvent(release);
    reader.join();
    CloseHandle(locked);
    CloseHandle(release);
    Check(tookLock && result == RestoreResult::Retry && retained && stillRetained, "keep backup after timeout");
    g_clipboardLoan.restoreAt = 0;
    SendMessageW(g_hwnd, WM_TIMER, TIMER_PASTE, 0);
    Check(!g_clipboardLoan.backup, "retry restores the clipboard after contention");
    CheckText(L"ramclip-test-lock-original", true);

    Check(WriteSlotToClipboard(second, 0, error), "explicit export");
    Check(!g_clipboardLoan.backup, "explicit export stays current");
    CheckText(L"ramclip-test-second", true);

    Check(WriteSlotToClipboard(first, 500, error), "borrow before exit");
    SendMessageW(g_hwnd, WM_CLOSE, 0, 0);
    Check(!IsWindow(g_hwnd), "normal exit after restoring clipboard");
    g_hwnd = external;
    CheckText(L"ramclip-test-second", true);
}

static void PumpUntil(const auto& done, DWORD milliseconds) {
    const ULONGLONG end = GetTickCount64() + milliseconds;
    while (!done() && GetTickCount64() < end) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(10);
    }
    Check(done(), "operation did not finish");
}

static constexpr UINT kFocusFixture = WM_APP + 30;

static LRESULT CALLBACK EditFixtureProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == kFocusFixture) {
        HWND edit = GetDlgItem(hwnd, static_cast<int>(wParam));
        SetForegroundWindow(hwnd);
        SetFocus(edit);
        return 0;
    }
    if (msg == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static int RunEditFixture() {
    WNDCLASSW windowClass{};
    windowClass.lpfnWndProc = EditFixtureProc;
    windowClass.hInstance = GetModuleHandleW(nullptr);
    windowClass.lpszClassName = L"RamClipEditFixture";
    Check(RegisterClassW(&windowClass) != 0, "register edit fixture window");
    const auto title = std::to_wstring(GetCurrentProcessId());
    HWND window = MakeWindow(windowClass.lpszClassName, title.c_str(), WS_OVERLAPPEDWINDOW);
    HWND edit = CreateWindowW(L"Edit", L"before 文字 after", WS_CHILD | WS_VISIBLE,
        12, 12, 280, 24, window, reinterpret_cast<HMENU>(1), windowClass.hInstance, nullptr);
    HWND password = CreateWindowW(L"Edit", L"fixture-password", WS_CHILD | WS_VISIBLE | ES_PASSWORD,
        12, 42, 280, 24, window, reinterpret_cast<HMENU>(2), windowClass.hInstance, nullptr);
    Check(edit && password, "create fixture edit controls");
    ShowWindow(window, SW_SHOW);
    SetForegroundWindow(window);
    SetFocus(edit);
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

struct EditFixture {
    PROCESS_INFORMATION process{};
    HWND window = nullptr;

    ~EditFixture() {
        if (window) PostMessageW(window, WM_CLOSE, 0, 0);
        if (process.hProcess) {
            WaitForSingleObject(process.hProcess, 2000);
            CloseHandle(process.hProcess);
            CloseHandle(process.hThread);
        }
    }
};

static void ExerciseHotkeyHandlers(HWND external) {
    wchar_t exe[MAX_PATH]{};
    Check(GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe))) != 0, "locate test executable");
    std::wstring command = L"\"" + std::wstring(exe) + L"\" --edit-fixture";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    EditFixture fixture;
    Check(CreateProcessW(exe, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr,
        &startup, &fixture.process) != FALSE, "launch cross-process edit fixture");
    AllowSetForegroundWindow(fixture.process.dwProcessId);
    const auto title = std::to_wstring(fixture.process.dwProcessId);
    PumpUntil([&] {
        fixture.window = FindWindowW(L"RamClipEditFixture", title.c_str());
        return fixture.window != nullptr && IsWindowVisible(fixture.window);
    }, 5000);
    const HWND edit = GetDlgItem(fixture.window, 1);
    const HWND password = GetDlgItem(fixture.window, 2);
    SendMessageW(fixture.window, kFocusFixture, 1, 0);
    Check(GetForegroundWindow() == fixture.window && FocusInWindow(fixture.window) == edit, "focus test edit");
    SendMessageW(edit, EM_SETSEL, 7, 9);

    ReplaceClipboard(external, TextSlot(L"ramclip-test-hotkey-original"));
    const DWORD sequence = GetClipboardSequenceNumber();
    SendMessageW(g_hwnd, WM_HOTKEY, HK_GLOBAL_CAPTURE, 0);
    PumpUntil([] { return !g_selectionThread; }, 5000);
    Check(g_slots.size() == 1, "Alt+C adds one slot");
    const auto& preview = g_slots.front().previewText;
    Check(TextView(preview.data(), preview.size()) == L"文字", "Alt+C reads selected text");
    Check(GetClipboardSequenceNumber() == sequence, "Alt+C leaves system clipboard untouched");
    CheckText(L"ramclip-test-hotkey-original", false);

    SendMessageW(edit, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(L""));
    SendMessageW(g_hwnd, WM_HOTKEY, HK_GLOBAL_PASTE, 0);
    PumpUntil([] { return !g_clipboardLoan.backup; }, 5000);
    wchar_t pasted[16]{};
    SendMessageW(edit, WM_GETTEXT, std::size(pasted), reinterpret_cast<LPARAM>(pasted));
    Check(TextView(pasted) == L"文字", "Alt+V delivers text to target");
    CheckText(L"ramclip-test-hotkey-original", true);

    SendMessageW(edit, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(L""));
    SendMessageW(g_hwnd, WM_HOTKEY, HK_PASTE_DELETE, 0);
    PumpUntil([] { return !g_clipboardLoan.backup; }, 5000);
    SendMessageW(edit, WM_GETTEXT, std::size(pasted), reinterpret_cast<LPARAM>(pasted));
    Check(TextView(pasted) == L"文字" && g_slots.empty(), "paste and delete");
    CheckText(L"ramclip-test-hotkey-original", true);

    SendMessageW(g_hwnd, WM_HOTKEY, HK_GLOBAL_CAPTURE, 0);
    PumpUntil([] { return !g_selectionThread; }, 5000);
    Check(g_slots.empty(), "an empty selection adds no slot");
    const DWORD afterPaste = GetClipboardSequenceNumber();
    SendMessageW(fixture.window, kFocusFixture, 2, 0);
    SendMessageW(password, EM_SETSEL, 0, -1);
    SendMessageW(g_hwnd, WM_HOTKEY, HK_GLOBAL_CAPTURE, 0);
    PumpUntil([] { return !g_selectionThread; }, 5000);
    Check(g_slots.empty(), "a password field adds no slot");
    Check(GetClipboardSequenceNumber() == afterPaste, "failed captures leave system clipboard untouched");
}

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--edit-fixture") return RunEditFixture();
        WNDCLASSW windowClass{};
        windowClass.lpfnWndProc = WndProc;
        windowClass.hInstance = GetModuleHandleW(nullptr);
        windowClass.lpszClassName = L"RamClipRegression";
        Check(RegisterClassW(&windowClass) != 0, "register RamClip test window");
        g_hwnd = MakeWindow(windowClass.lpszClassName, L"RamClip test owner", WS_POPUP);
        const HWND external = MakeWindow(L"STATIC", L"External clipboard owner", WS_POPUP);
        Check(ClipboardPolicy().valid(), "register exclusion formats");

        ExerciseHotkeyHandlers(external);
        ExerciseBinaryFormats(external);
        ExerciseLoans(external);
        DestroyWindow(external);
        std::puts("RamClip clipboard regression checks passed.");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
