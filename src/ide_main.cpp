// Breeze IDE - a minimal IDLE-style editor for the Breeze language
// Part of Breeze 0.8. See LICENSE / README.md.
//
// Win32 + RichEdit, Unicode throughout (so Chinese source renders correctly),
// no third-party dependencies.
//
//   [ Run (F5) ] [ Open ] [ Save ]                 status text
//   +---------------- editor (syntax highlighted) ----------+
//   +---------------- output (read-only) --------------------+
//
// Colours follow the VS Code Light+ palette, which is deliberately low-contrast:
// keywords deep blue, strings brown-red, comments grey, numbers teal, builtins
// teal-blue. Chinese keywords are highlighted as well.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <richedit.h>

#include <cstdio>
#include <string>
#include <vector>

static HWND g_edit = nullptr;
static HWND g_run = nullptr;
static HWND g_open = nullptr;
static HWND g_save = nullptr;
static HWND g_out = nullptr;
static HWND g_status = nullptr;
static HFONT g_font = nullptr;
static std::wstring g_path;
static bool g_colouring = false;

// ---------------- colours (VS Code Light+, low contrast) ----------------
static const COLORREF kPlain = RGB(30, 30, 30);
static const COLORREF kKeyword = RGB(0, 51, 179);      // deep blue
static const COLORREF kControl = RGB(175, 0, 219);      // fn/let/if... magenta-ish
static const COLORREF kString = RGB(163, 21, 21);       // brown-red
static const COLORREF kComment = RGB(122, 130, 136);    // grey
static const COLORREF kNumber = RGB(9, 134, 173);       // teal
static const COLORREF kBuiltin = RGB(38, 127, 153);     // teal-blue

static const wchar_t* kControlKw[] = {L"fn",   L"let",    L"if",   L"else",    L"while",
                                      L"return", L"true", L"false", L"break", L"continue",
                                      L"extern", L"from"};
static const wchar_t* kBuiltinKw[] = {L"print", L"len",   L"str",  L"chr",   L"ord",     L"upper",
                                      L"lower", L"substr", L"find", L"push", L"min",    L"max",
                                      L"clamp", L"abs",   L"to_int", L"read_file", L"write_file"};
// Chinese keyword aliases (each maps to one of the control keywords)
static const wchar_t* kZhKw[] = {L"\u51FD\u6570", L"\u8BA9", L"\u5982\u679C", L"\u5426\u5219",
                                 L"\u5F53", L"\u8FD4\u56DE", L"\u6253\u5370", L"\u771F",
                                 L"\u5047", L"\u8DF3\u51FA", L"\u7EE7\u7EED"};

template <size_t N>
static bool In(const std::wstring& w, const wchar_t* (&table)[N]) {
    for (size_t i = 0; i < N; ++i) {
        if (w == table[i]) return true;
    }
    return false;
}

static std::wstring ExeDir() {
    wchar_t buf[MAX_PATH] = {0};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring p(buf);
    const size_t slash = p.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"." : p.substr(0, slash);
}

static std::wstring GetText(HWND h) {
    const int n = GetWindowTextLengthW(h);
    std::wstring s(static_cast<size_t>(n), L'\0');
    if (n > 0) GetWindowTextW(h, &s[0], n + 1);
    return s;
}

static void SetText(HWND h, const std::wstring& s) {
    std::wstring crlf;
    crlf.reserve(s.size() + 16);
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == L'\n' && (i == 0 || s[i - 1] != L'\r')) crlf += L"\r\n";
        else crlf += s[i];
    }
    SetWindowTextW(h, crlf.c_str());
}

static void SetStatus(const std::wstring& s) { SetWindowTextW(g_status, s.c_str()); }

// ---------------- syntax highlighting ----------------
static void ColourRange(long a, long b, COLORREF colour) {
    if (b <= a) return;
    SendMessageW(g_edit, EM_SETSEL, static_cast<WPARAM>(a), static_cast<LPARAM>(b));
    CHARFORMAT2W cf{};
    cf.cbSize = sizeof(cf);
    cf.dwMask = CFM_COLOR;
    cf.crTextColor = colour;
    SendMessageW(g_edit, EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&cf));
}

static bool IsWordChar(wchar_t c) {
    return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') ||
           c == L'_';
}
static bool IsCjk(wchar_t c) { return c >= 0x4E00 && c <= 0x9FFF; }

static void Highlight() {
    if (!g_edit || g_colouring) return;
    g_colouring = true;

    CHARRANGE sel{};
    SendMessageW(g_edit, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&sel));
    SendMessageW(g_edit, WM_SETREDRAW, FALSE, 0);

    // RichEdit counts a line break as ONE character (\r), while GetWindowTextW
    // returns \r\n (two). Strip the \r so string indices match character positions.
    const std::wstring raw = GetText(g_edit);
    std::wstring text;
    text.reserve(raw.size());
    for (wchar_t c : raw) {
        if (c != L'\r') text += c;
    }
    const long n = static_cast<long>(text.size());
    ColourRange(0, n, kPlain);

    long i = 0;
    while (i < n) {
        const wchar_t c = text[static_cast<size_t>(i)];

        if (c == L'/' && i + 1 < n && text[static_cast<size_t>(i + 1)] == L'/') {
            long j = i;
            while (j < n && text[static_cast<size_t>(j)] != L'\n') ++j;
            ColourRange(i, j, kComment);
            i = j;
            continue;
        }
        if (c == L'"') {
            long j = i + 1;
            while (j < n) {
                if (text[static_cast<size_t>(j)] == L'\\') { j += 2; continue; }
                if (text[static_cast<size_t>(j)] == L'"') { ++j; break; }
                if (text[static_cast<size_t>(j)] == L'\n') break;
                ++j;
            }
            ColourRange(i, j, kString);
            i = j;
            continue;
        }
        if (c >= L'0' && c <= L'9') {
            long j = i;
            while (j < n) {
                const wchar_t d = text[static_cast<size_t>(j)];
                if ((d >= L'0' && d <= L'9') || d == L'.') ++j;
                else break;
            }
            ColourRange(i, j, kNumber);
            i = j;
            continue;
        }
        // CJK run: check against Chinese keyword aliases
        if (IsCjk(c)) {
            long j = i;
            while (j < n && IsCjk(text[static_cast<size_t>(j)])) ++j;
            const std::wstring w = text.substr(static_cast<size_t>(i), static_cast<size_t>(j - i));
            if (In(w, kZhKw)) ColourRange(i, j, kControl);
            i = j;
            continue;
        }
        if (IsWordChar(c)) {
            long j = i;
            while (j < n && IsWordChar(text[static_cast<size_t>(j)])) ++j;
            const std::wstring w = text.substr(static_cast<size_t>(i), static_cast<size_t>(j - i));
            if (In(w, kControlKw)) {
                ColourRange(i, j, kControl);
            } else if (In(w, kBuiltinKw)) {
                ColourRange(i, j, kBuiltin);
            }
            i = j;
            continue;
        }
        ++i;
    }

    SendMessageW(g_edit, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&sel));
    SendMessageW(g_edit, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_edit, nullptr, TRUE);
    g_colouring = false;
}

// ---------------- run ----------------
static std::string ToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()),
                                      nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), &s[0], n, nullptr,
                        nullptr);
    return s;
}

static std::wstring FromUtf8(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), &w[0], n);
    return w;
}

static std::wstring RunSource(const std::wstring& source) {
    wchar_t tmpdir[MAX_PATH] = {0};
    GetTempPathW(MAX_PATH, tmpdir);
    const std::wstring file = std::wstring(tmpdir) + L"breeze_ide_run.bz";
    {
        const std::string utf8 = ToUtf8(source);
        HANDLE f = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) return L"cannot write temp file\n";
        DWORD wrote = 0;
        WriteFile(f, utf8.data(), static_cast<DWORD>(utf8.size()), &wrote, nullptr);
        CloseHandle(f);
    }

    std::wstring cmd = L"\"" + ExeDir() + L"\\breeze.exe\" eval \"" + file + L"\"";

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return L"cannot create pipe\n";
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.hStdOutput = wr;
    si.hStdError = wr;
    si.wShowWindow = SW_HIDE;

    PROCESS_INFORMATION pi{};
    std::string out;
    if (!CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                        nullptr, &si, &pi)) {
        CloseHandle(rd);
        CloseHandle(wr);
        return L"cannot start breeze.exe (is it next to the IDE?)\n";
    }
    CloseHandle(wr);

    char buf[4096];
    DWORD got = 0;
    while (ReadFile(rd, buf, sizeof(buf), &got, nullptr) && got > 0) out.append(buf, got);
    WaitForSingleObject(pi.hProcess, 20000);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(rd);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);

    std::wstring res = FromUtf8(out);
    if (res.empty()) res = L"(no output)";
    if (code != 0) res += L"\n[exit code " + std::to_wstring(code) + L"]";
    return res;
}

static void DoRun() {
    const std::wstring source = GetText(g_edit);
    if (source.empty()) {
        SetStatus(L"nothing to run");
        return;
    }
    SetStatus(L"running...");
    SetText(g_out, RunSource(source));
    SetStatus(L"done");
}

static void DoOpen() {
    wchar_t file[MAX_PATH] = {0};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = GetActiveWindow();
    ofn.lpstrFilter = L"Breeze source (*.bz)\0*.bz\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameW(&ofn)) return;

    HANDLE f = CreateFileW(file, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    const DWORD size = GetFileSize(f, nullptr);
    std::string bytes(size, '\0');
    DWORD got = 0;
    ReadFile(f, &bytes[0], size, &got, nullptr);
    CloseHandle(f);
    bytes.resize(got);

    g_path = file;
    SetText(g_edit, FromUtf8(bytes));
    Highlight();
    SetStatus(std::wstring(L"opened ") + file);
}

static void DoSave() {
    wchar_t file[MAX_PATH] = {0};
    if (!g_path.empty()) wcsncpy_s(file, g_path.c_str(), MAX_PATH - 1);
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = GetActiveWindow();
    ofn.lpstrFilter = L"Breeze source (*.bz)\0*.bz\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"bz";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&ofn)) return;

    const std::string utf8 = ToUtf8(GetText(g_edit));
    HANDLE f = CreateFileW(file, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        SetStatus(L"cannot save");
        return;
    }
    DWORD wrote = 0;
    WriteFile(f, utf8.data(), static_cast<DWORD>(utf8.size()), &wrote, nullptr);
    CloseHandle(f);
    g_path = file;
    SetStatus(std::wstring(L"saved ") + file);
}

static void Layout(HWND hwnd) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    const int pad = 8;
    const int btnH = 32;
    const int statusW = 260;
    const int outH = (rc.bottom - btnH - pad * 3) / 3;
    const int editH = rc.bottom - btnH - pad * 3 - outH;

    int x = pad;
    MoveWindow(g_run, x, pad, 90, btnH, TRUE);   x += 90 + pad;
    MoveWindow(g_open, x, pad, 90, btnH, TRUE);  x += 90 + pad;
    MoveWindow(g_save, x, pad, 90, btnH, TRUE);
    MoveWindow(g_status, rc.right - statusW - pad, pad, statusW, btnH, TRUE);
    MoveWindow(g_edit, pad, pad + btnH + pad, rc.right - pad * 2, editH, TRUE);
    MoveWindow(g_out, pad, pad + btnH + pad + editH + pad, rc.right - pad * 2, outH, TRUE);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: {
            g_font = CreateFontW(-18, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                 FIXED_PITCH | FF_MODERN, L"Consolas");

            g_run = CreateWindowW(L"BUTTON", L"Run (F5)",
                                  WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 0, 0, 90, 30, hwnd,
                                  (HMENU)1, nullptr, nullptr);
            g_open = CreateWindowW(L"BUTTON", L"Open", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 0,
                                   0, 90, 30, hwnd, (HMENU)2, nullptr, nullptr);
            g_save = CreateWindowW(L"BUTTON", L"Save", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 0,
                                   0, 90, 30, hwnd, (HMENU)3, nullptr, nullptr);

            g_edit = CreateWindowExW(
                WS_EX_CLIENTEDGE, L"RichEdit20W", L"",
                WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE |
                    ES_AUTOVSCROLL | ES_WANTRETURN | ES_NOHIDESEL,
                0, 0, 0, 0, hwnd, (HMENU)10, nullptr, nullptr);
            g_out = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                    WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE |
                                        ES_AUTOVSCROLL | ES_READONLY,
                                    0, 0, 0, 0, hwnd, (HMENU)11, nullptr, nullptr);
            g_status = CreateWindowW(L"STATIC", L"ready", WS_CHILD | WS_VISIBLE | SS_RIGHT, 0, 0,
                                     0, 0, hwnd, (HMENU)12, nullptr, nullptr);

            SendMessageW(g_edit, WM_SETFONT, (WPARAM)g_font, TRUE);
            SendMessageW(g_out, WM_SETFONT, (WPARAM)g_font, TRUE);

            const wchar_t welcome[] =
                L"// Breeze IDE \u2014 press F5 to run\n"
                L"// Chinese keywords are highlighted too\n"
                L"fn main() {\n"
                L"    let answer = 6 * 7;\n"
                L"    print(\"the answer is \" + str(answer));\n"
                L"\n"
                L"    \u8BA9 \u7ED3\u679C = 10;\n"
                L"    \u5982\u679C (\u7ED3\u679C > 5) { \u6253\u5370(\"\u5F88\u5927\"); }\n"
                L"}\n";
            SetText(g_edit, welcome);
            Highlight();
            Layout(hwnd);
            return 0;
        }
        case WM_SIZE:
            Layout(hwnd);
            return 0;
        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case 1: DoRun(); return 0;
                case 2: DoOpen(); return 0;
                case 3: DoSave(); return 0;
                case 10:
                    if (HIWORD(wp) == EN_CHANGE) Highlight();
                    return 0;
                default: break;
            }
            break;
        case WM_KEYDOWN:
            if (wp == VK_F5) {
                DoRun();
                return 0;
            }
            break;
        case WM_DESTROY:
            if (g_font) DeleteObject(g_font);
            PostQuitMessage(0);
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int show) {
    LoadLibraryW(L"Riched20.dll");

    WNDCLASSW wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"BreezeIDE";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    if (!RegisterClassW(&wc)) return 1;

    const int w = 960, h = 720;
    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    const int x = wa.left + ((wa.right - wa.left) - w) / 2;
    const int y = wa.top + ((wa.bottom - wa.top) - h) / 2;
    HWND hwnd = CreateWindowW(L"BreezeIDE", L"Breeze IDE", WS_OVERLAPPEDWINDOW, x, y, w, h,
                              nullptr, nullptr, inst, nullptr);
    if (!hwnd) return 1;

    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_F5) {
            DoRun();
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
