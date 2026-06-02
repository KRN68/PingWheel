#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <commdlg.h>
#include <gdiplus.h>
#include <mmsystem.h>
#include <cmath>
#include <algorithm>
#include <cstdlib>
#include <cwctype>
#include <string>
#include <vector>

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "winmm.lib")

using namespace Gdiplus;

constexpr int kSlotCount = 8;
constexpr int kWheelSize = 420;
constexpr int kHotkeyId = 401;
constexpr int kTrayId = 402;
constexpr int kTrayMessage = WM_APP + 1;
constexpr int kMenuConfigure = 1001;
constexpr int kMenuStartup = 1002;
constexpr int kMenuMouse = 1003;
constexpr int kMenuExit = 1004;

struct ShortcutSlot {
    std::wstring name;
    std::wstring path;
};

HINSTANCE gInstance = nullptr;
HWND gMainWindow = nullptr;
HWND gWheelWindow = nullptr;
HWND gConfigWindow = nullptr;
ULONG_PTR gGdiplusToken = 0;
std::vector<ShortcutSlot> gSlots(kSlotCount);
std::wstring gConfigPath;
bool gMiddleMouseEnabled = false;
bool gWheelVisible = false;
int gHoverIndex = -1;
HHOOK gMouseHook = nullptr;
POINT gWheelCenter{};
UINT gHotkeyModifiers = MOD_CONTROL;
UINT gHotkeyKey = VK_SPACE;
std::wstring gHotkeyText = L"Ctrl+Space";

std::wstring AppDataPath() {
    wchar_t path[MAX_PATH]{};
    SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, path);
    std::wstring folder = std::wstring(path) + L"\\PingWheel";
    CreateDirectoryW(folder.c_str(), nullptr);
    return folder;
}

std::wstring ExePath() {
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    return path;
}

std::wstring ReadIniString(const wchar_t* section, const wchar_t* key, const wchar_t* fallback) {
    wchar_t buffer[1024]{};
    GetPrivateProfileStringW(section, key, fallback, buffer, 1024, gConfigPath.c_str());
    return buffer;
}

void WriteIniStringValue(const wchar_t* section, const wchar_t* key, const std::wstring& value) {
    WritePrivateProfileStringW(section, key, value.c_str(), gConfigPath.c_str());
}

std::wstring Trim(std::wstring value) {
    auto first = value.find_first_not_of(L" \t\r\n");
    auto last = value.find_last_not_of(L" \t\r\n");
    if (first == std::wstring::npos) {
        return L"";
    }
    return value.substr(first, last - first + 1);
}

std::wstring Upper(std::wstring value) {
    std::transform(value.begin(), value.end(), value.begin(), towupper);
    return value;
}

bool ParseHotkey(const std::wstring& text, UINT& modifiers, UINT& key) {
    modifiers = 0;
    key = 0;
    std::wstring current;
    std::vector<std::wstring> parts;
    for (wchar_t ch : text) {
        if (ch == L'+') {
            parts.push_back(Trim(current));
            current.clear();
        } else {
            current.push_back(ch);
        }
    }
    parts.push_back(Trim(current));

    for (const auto& rawPart : parts) {
        std::wstring part = Upper(rawPart);
        if (part == L"CTRL" || part == L"CONTROL") {
            modifiers |= MOD_CONTROL;
        } else if (part == L"ALT") {
            modifiers |= MOD_ALT;
        } else if (part == L"SHIFT") {
            modifiers |= MOD_SHIFT;
        } else if (part == L"WIN" || part == L"WINDOWS") {
            modifiers |= MOD_WIN;
        } else if (part == L"SPACE") {
            key = VK_SPACE;
        } else if (part.size() == 1 && part[0] >= L'A' && part[0] <= L'Z') {
            key = part[0];
        } else if (part.size() >= 2 && part[0] == L'F') {
            int number = _wtoi(part.c_str() + 1);
            if (number >= 1 && number <= 24) {
                key = VK_F1 + number - 1;
            }
        }
    }

    bool functionKey = key >= VK_F1 && key <= VK_F24;
    return key != 0 && (modifiers != 0 || functionKey);
}

void RegisterCurrentHotkey() {
    UnregisterHotKey(gMainWindow, kHotkeyId);
    RegisterHotKey(gMainWindow, kHotkeyId, gHotkeyModifiers, gHotkeyKey);
}

void LoadConfig() {
    gConfigPath = AppDataPath() + L"\\shortcuts.ini";

    const wchar_t* defaultNames[kSlotCount] = {
        L"Notepad", L"Calculator", L"Explorer", L"Paint",
        L"Terminal", L"Browser", L"Settings", L"Downloads"
    };
    const wchar_t* defaultPaths[kSlotCount] = {
        L"notepad.exe", L"calc.exe", L"explorer.exe", L"mspaint.exe",
        L"wt.exe", L"https://www.google.com", L"ms-settings:", L"%USERPROFILE%\\Downloads"
    };

    for (int i = 0; i < kSlotCount; ++i) {
        wchar_t section[16]{};
        wsprintfW(section, L"Slot%d", i + 1);
        gSlots[i].name = ReadIniString(section, L"Name", defaultNames[i]);
        gSlots[i].path = ReadIniString(section, L"Path", defaultPaths[i]);
    }

    gMiddleMouseEnabled = GetPrivateProfileIntW(L"Settings", L"MiddleMouse", 0, gConfigPath.c_str()) == 1;
    gHotkeyText = ReadIniString(L"Settings", L"Hotkey", L"Ctrl+Space");
    UINT parsedModifiers = 0;
    UINT parsedKey = 0;
    if (ParseHotkey(gHotkeyText, parsedModifiers, parsedKey)) {
        gHotkeyModifiers = parsedModifiers;
        gHotkeyKey = parsedKey;
    } else {
        gHotkeyText = L"Ctrl+Space";
        gHotkeyModifiers = MOD_CONTROL;
        gHotkeyKey = VK_SPACE;
    }
}

void SaveConfig() {
    for (int i = 0; i < kSlotCount; ++i) {
        wchar_t section[16]{};
        wsprintfW(section, L"Slot%d", i + 1);
        WriteIniStringValue(section, L"Name", gSlots[i].name);
        WriteIniStringValue(section, L"Path", gSlots[i].path);
    }
    WriteIniStringValue(L"Settings", L"MiddleMouse", gMiddleMouseEnabled ? L"1" : L"0");
    WriteIniStringValue(L"Settings", L"Hotkey", gHotkeyText);
}

bool StartupEnabled() {
    HKEY key{};
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_READ, &key) != ERROR_SUCCESS) {
        return false;
    }
    wchar_t value[MAX_PATH + 8]{};
    DWORD size = sizeof(value);
    bool enabled = RegQueryValueExW(key, L"PingWheel", nullptr, nullptr, reinterpret_cast<LPBYTE>(value), &size) == ERROR_SUCCESS;
    RegCloseKey(key);
    return enabled;
}

void SetStartup(bool enabled) {
    HKEY key{};
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS) {
        return;
    }
    if (enabled) {
        std::wstring value = L"\"" + ExePath() + L"\"";
        RegSetValueExW(key, L"PingWheel", 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(key, L"PingWheel");
    }
    RegCloseKey(key);
}

void AddTrayIcon() {
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = gMainWindow;
    nid.uID = kTrayId;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = kTrayMessage;
    nid.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    lstrcpynW(nid.szTip, L"PingWheel", ARRAYSIZE(nid.szTip));
    Shell_NotifyIconW(NIM_ADD, &nid);
}

void RemoveTrayIcon() {
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = gMainWindow;
    nid.uID = kTrayId;
    Shell_NotifyIconW(NIM_DELETE, &nid);
}

void PlayHoverSound() {
    PlaySoundW(L"SystemAsterisk", nullptr, SND_ALIAS | SND_ASYNC | SND_NODEFAULT);
}

void LaunchSlot(int index) {
    if (index < 0 || index >= kSlotCount || gSlots[index].path.empty()) {
        return;
    }
    wchar_t expanded[2048]{};
    ExpandEnvironmentStringsW(gSlots[index].path.c_str(), expanded, 2048);
    ShellExecuteW(nullptr, L"open", expanded, nullptr, nullptr, SW_SHOWNORMAL);
}

int HitTestSlot(POINT screenPoint) {
    double dx = screenPoint.x - gWheelCenter.x;
    double dy = screenPoint.y - gWheelCenter.y;
    double distance = std::sqrt(dx * dx + dy * dy);
    if (distance < 58 || distance > 205) {
        return -1;
    }

    double angle = std::atan2(dy, dx) * 180.0 / 3.14159265358979323846;
    angle += 112.5;
    if (angle < 0) {
        angle += 360.0;
    }
    return static_cast<int>(angle / 45.0) % kSlotCount;
}

void HideWheel() {
    gWheelVisible = false;
    gHoverIndex = -1;
    ShowWindow(gWheelWindow, SW_HIDE);
}

void ShowWheelAtCursor() {
    POINT cursor{};
    GetCursorPos(&cursor);
    gWheelCenter = cursor;

    int left = cursor.x - kWheelSize / 2;
    int top = cursor.y - kWheelSize / 2;
    SetWindowRgn(gWheelWindow, CreateEllipticRgn(0, 0, kWheelSize, kWheelSize), TRUE);
    SetWindowPos(gWheelWindow, HWND_TOPMOST, left, top, kWheelSize, kWheelSize, SWP_SHOWWINDOW);
    gWheelVisible = true;
    SetForegroundWindow(gWheelWindow);
    InvalidateRect(gWheelWindow, nullptr, TRUE);
}

void DrawCenteredText(Graphics& graphics, const std::wstring& text, RectF rect, Color color, float size) {
    FontFamily family(L"Segoe UI");
    Font font(&family, size, FontStyleRegular, UnitPixel);
    SolidBrush brush(color);
    StringFormat format;
    format.SetAlignment(StringAlignmentCenter);
    format.SetLineAlignment(StringAlignmentCenter);
    format.SetTrimming(StringTrimmingEllipsisWord);
    graphics.DrawString(text.c_str(), -1, &font, rect, &format, &brush);
}

void PaintWheel(HWND hwnd) {
    PAINTSTRUCT ps{};
    HDC hdc = BeginPaint(hwnd, &ps);
    Graphics graphics(hdc);
    graphics.SetSmoothingMode(SmoothingModeAntiAlias);

    RectF outer(10.0f, 10.0f, static_cast<float>(kWheelSize - 20), static_cast<float>(kWheelSize - 20));
    RectF inner(145.0f, 145.0f, 110.0f, 110.0f);
    Color colors[kSlotCount] = {
        Color(235, 48, 121, 186), Color(235, 28, 151, 140),
        Color(235, 241, 196, 15), Color(235, 39, 174, 96),
        Color(235, 52, 152, 219), Color(235, 155, 89, 182),
        Color(235, 230, 126, 34), Color(235, 236, 240, 241)
    };

    SolidBrush shadow(Color(80, 0, 0, 0));
    graphics.FillEllipse(&shadow, RectF(6.0f, 8.0f, kWheelSize - 12.0f, kWheelSize - 12.0f));

    for (int i = 0; i < kSlotCount; ++i) {
        float start = -112.5f + i * 45.0f;
        Color base = colors[i];
        if (i == gHoverIndex) {
            base = Color(255, min(255, static_cast<int>(base.GetR()) + 35), min(255, static_cast<int>(base.GetG()) + 35), min(255, static_cast<int>(base.GetB()) + 35));
        }
        SolidBrush brush(base);
        Pen separator(Color(190, 18, 24, 38), 2.0f);
        graphics.FillPie(&brush, outer, start, 44.0f);
        graphics.DrawPie(&separator, outer, start, 44.0f);

        double radians = (start + 22.5) * 3.14159265358979323846 / 180.0;
        float tx = 210.0f + static_cast<float>(std::cos(radians) * 126.0);
        float ty = 210.0f + static_cast<float>(std::sin(radians) * 126.0);
        RectF textRect(tx - 58.0f, ty - 22.0f, 116.0f, 44.0f);
        DrawCenteredText(graphics, gSlots[i].name, textRect, Color(245, 14, 20, 32), 15.0f);
    }

    SolidBrush centerBrush(Color(245, 20, 24, 32));
    graphics.FillEllipse(&centerBrush, inner);
    DrawCenteredText(graphics, L"PingWheel", RectF(145.0f, 145.0f, 110.0f, 110.0f), Color(255, 255, 255, 255), 15.0f);

    EndPaint(hwnd, &ps);
}

void ToggleMouseHook();

LRESULT CALLBACK MouseProc(int code, WPARAM wParam, LPARAM lParam) {
    if (code == HC_ACTION && gMiddleMouseEnabled && wParam == WM_MBUTTONDOWN) {
        ShowWheelAtCursor();
        return 1;
    }
    return CallNextHookEx(gMouseHook, code, wParam, lParam);
}

void ToggleMouseHook() {
    if (gMouseHook) {
        UnhookWindowsHookEx(gMouseHook);
        gMouseHook = nullptr;
    }
    if (gMiddleMouseEnabled) {
        gMouseHook = SetWindowsHookExW(WH_MOUSE_LL, MouseProc, gInstance, 0);
    }
}

void ShowTrayMenu() {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, kMenuConfigure, L"Configure shortcuts...");
    AppendMenuW(menu, MF_STRING | (StartupEnabled() ? MF_CHECKED : 0), kMenuStartup, L"Start with Windows");
    AppendMenuW(menu, MF_STRING | (gMiddleMouseEnabled ? MF_CHECKED : 0), kMenuMouse, L"Open with middle mouse");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kMenuExit, L"Exit");

    POINT cursor{};
    GetCursorPos(&cursor);
    SetForegroundWindow(gMainWindow);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, cursor.x, cursor.y, 0, gMainWindow, nullptr);
    DestroyMenu(menu);
}

void BrowseForSlot(HWND owner, int slot) {
    OPENFILENAMEW ofn{};
    wchar_t file[MAX_PATH]{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrFilter = L"Programs and shortcuts\0*.exe;*.lnk;*.bat;*.cmd\0All files\0*.*\0";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (GetOpenFileNameW(&ofn)) {
        SetDlgItemTextW(owner, 3000 + slot, file);
    }
}

void SaveConfigWindow(HWND hwnd) {
    wchar_t buffer[1024]{};
    for (int i = 0; i < kSlotCount; ++i) {
        GetDlgItemTextW(hwnd, 2000 + i, buffer, 1024);
        gSlots[i].name = buffer;
        GetDlgItemTextW(hwnd, 3000 + i, buffer, 1024);
        gSlots[i].path = buffer;
    }
    gMiddleMouseEnabled = SendMessageW(GetDlgItem(hwnd, 5001), BM_GETCHECK, 0, 0) == BST_CHECKED;
    GetDlgItemTextW(hwnd, 5002, buffer, 1024);
    UINT parsedModifiers = 0;
    UINT parsedKey = 0;
    if (ParseHotkey(buffer, parsedModifiers, parsedKey)) {
        gHotkeyText = buffer;
        gHotkeyModifiers = parsedModifiers;
        gHotkeyKey = parsedKey;
        RegisterCurrentHotkey();
    } else {
        MessageBoxW(hwnd, L"Use a hotkey like Ctrl+Space, Alt+Q, Ctrl+Shift+P, or F8.", L"Invalid hotkey", MB_ICONWARNING);
        return;
    }
    SaveConfig();
    ToggleMouseHook();
    DestroyWindow(hwnd);
}

LRESULT CALLBACK ConfigProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE: {
        CreateWindowW(L"STATIC", L"Assign your wheel slots", WS_CHILD | WS_VISIBLE, 18, 14, 260, 22, hwnd, nullptr, gInstance, nullptr);
        for (int i = 0; i < kSlotCount; ++i) {
            int y = 46 + i * 34;
            wchar_t label[16]{};
            wsprintfW(label, L"%d", i + 1);
            CreateWindowW(L"STATIC", label, WS_CHILD | WS_VISIBLE, 18, y + 4, 24, 20, hwnd, nullptr, gInstance, nullptr);
            CreateWindowW(L"EDIT", gSlots[i].name.c_str(), WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL, 44, y, 120, 24, hwnd, reinterpret_cast<HMENU>(2000 + i), gInstance, nullptr);
            CreateWindowW(L"EDIT", gSlots[i].path.c_str(), WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL, 172, y, 300, 24, hwnd, reinterpret_cast<HMENU>(3000 + i), gInstance, nullptr);
            CreateWindowW(L"BUTTON", L"...", WS_CHILD | WS_VISIBLE, 482, y, 34, 24, hwnd, reinterpret_cast<HMENU>(4000 + i), gInstance, nullptr);
        }
        HWND check = CreateWindowW(L"BUTTON", L"Open wheel with middle mouse button", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 44, 324, 270, 24, hwnd, reinterpret_cast<HMENU>(5001), gInstance, nullptr);
        SendMessageW(check, BM_SETCHECK, gMiddleMouseEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
        CreateWindowW(L"STATIC", L"Hotkey", WS_CHILD | WS_VISIBLE, 44, 356, 70, 22, hwnd, nullptr, gInstance, nullptr);
        CreateWindowW(L"EDIT", gHotkeyText.c_str(), WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL, 112, 352, 140, 24, hwnd, reinterpret_cast<HMENU>(5002), gInstance, nullptr);
        CreateWindowW(L"BUTTON", L"Save", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON, 332, 392, 86, 30, hwnd, reinterpret_cast<HMENU>(IDOK), gInstance, nullptr);
        CreateWindowW(L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE, 426, 392, 86, 30, hwnd, reinterpret_cast<HMENU>(IDCANCEL), gInstance, nullptr);
        break;
    }
    case WM_COMMAND: {
        int id = LOWORD(wParam);
        if (id >= 4000 && id < 4000 + kSlotCount) {
            BrowseForSlot(hwnd, id - 4000);
        } else if (id == IDOK) {
            SaveConfigWindow(hwnd);
        } else if (id == IDCANCEL) {
            DestroyWindow(hwnd);
        }
        break;
    }
    case WM_DESTROY:
        gConfigWindow = nullptr;
        break;
    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    return 0;
}

void ShowConfigWindow() {
    if (gConfigWindow) {
        SetForegroundWindow(gConfigWindow);
        return;
    }
    gConfigWindow = CreateWindowExW(WS_EX_DLGMODALFRAME, L"PingWheelConfig", L"PingWheel Settings",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, CW_USEDEFAULT, CW_USEDEFAULT, 548, 442,
        gMainWindow, nullptr, gInstance, nullptr);
    ShowWindow(gConfigWindow, SW_SHOW);
}

LRESULT CALLBACK WheelProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_PAINT:
        PaintWheel(hwnd);
        break;
    case WM_MOUSEMOVE: {
        POINT p{};
        GetCursorPos(&p);
        int index = HitTestSlot(p);
        if (index != gHoverIndex) {
            gHoverIndex = index;
            if (index >= 0) {
                PlayHoverSound();
            }
            InvalidateRect(hwnd, nullptr, TRUE);
        }
        break;
    }
    case WM_LBUTTONDOWN: {
        POINT p{};
        GetCursorPos(&p);
        int index = HitTestSlot(p);
        HideWheel();
        LaunchSlot(index);
        break;
    }
    case WM_RBUTTONDOWN:
    case WM_KEYDOWN:
    case WM_KILLFOCUS:
        HideWheel();
        break;
    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    return 0;
}

LRESULT CALLBACK MainProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE:
        AddTrayIcon();
        RegisterHotKey(hwnd, kHotkeyId, gHotkeyModifiers, gHotkeyKey);
        break;
    case WM_HOTKEY:
        ShowWheelAtCursor();
        break;
    case kTrayMessage:
        if (LOWORD(lParam) == WM_RBUTTONUP) {
            ShowTrayMenu();
        } else if (LOWORD(lParam) == WM_LBUTTONDBLCLK) {
            ShowConfigWindow();
        }
        break;
    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case kMenuConfigure:
            ShowConfigWindow();
            break;
        case kMenuStartup:
            SetStartup(!StartupEnabled());
            break;
        case kMenuMouse:
            gMiddleMouseEnabled = !gMiddleMouseEnabled;
            SaveConfig();
            ToggleMouseHook();
            break;
        case kMenuExit:
            DestroyWindow(hwnd);
            break;
        }
        break;
    case WM_DESTROY:
        UnregisterHotKey(hwnd, kHotkeyId);
        if (gMouseHook) {
            UnhookWindowsHookEx(gMouseHook);
        }
        RemoveTrayIcon();
        PostQuitMessage(0);
        break;
    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    return 0;
}

int APIENTRY wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR, int) {
    gInstance = instance;
    GdiplusStartupInput gdiplusStartupInput;
    GdiplusStartup(&gGdiplusToken, &gdiplusStartupInput, nullptr);

    LoadConfig();

    WNDCLASSW mainClass{};
    mainClass.lpfnWndProc = MainProc;
    mainClass.hInstance = instance;
    mainClass.lpszClassName = L"PingWheelMain";
    RegisterClassW(&mainClass);

    WNDCLASSW wheelClass{};
    wheelClass.lpfnWndProc = WheelProc;
    wheelClass.hInstance = instance;
    wheelClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wheelClass.hbrBackground = reinterpret_cast<HBRUSH>(GetStockObject(NULL_BRUSH));
    wheelClass.lpszClassName = L"PingWheelWheel";
    RegisterClassW(&wheelClass);

    WNDCLASSW configClass{};
    configClass.lpfnWndProc = ConfigProc;
    configClass.hInstance = instance;
    configClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    configClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    configClass.lpszClassName = L"PingWheelConfig";
    RegisterClassW(&configClass);

    gMainWindow = CreateWindowW(L"PingWheelMain", L"PingWheel", WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, nullptr, nullptr, instance, nullptr);

    gWheelWindow = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"PingWheelWheel", L"PingWheel",
        WS_POPUP, 0, 0, kWheelSize, kWheelSize, nullptr, nullptr, instance, nullptr);

    ToggleMouseHook();

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    GdiplusShutdown(gGdiplusToken);
    return 0;
}
