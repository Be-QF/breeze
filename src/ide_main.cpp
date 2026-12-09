// Breeze IDE - a minimal IDLE-style editor for the Breeze language
// Part of Breeze 0.8. See LICENSE / README.md.
//
// Plain Win32 + RichEdit, no third-party dependencies. Layout:
//   [ Run (F5) ] [ Open ] [ Save ]                 status text
//   +---------------- editor (syntax highlighted) ----------+
//   +---------------- output (read-only) --------------------+
//
// Running writes the buffer to %TEMP%\breeze_ide_run.bz and shells out to
// breeze.exe eval, capturing stdout+stderr through a pipe.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <richedit.h>

#include <string>
#include <vector>

static HWND g_edit = nullptr;
static HWND g_run = nullptr;
static HWND g_open = nullptr;
static HWND g_save = nullptr;
static HWND g_out = nullptr;
static HWND g_status = nullptr;
static HFONT g_font = nullptr;
static std::string g_path;
static bool g_highlighting = false;

// ---------------- colours ----------------
static const COLORREF kPlain = RGB(28, 28, 30);
static const COLORREF kKeyword = RGB(0, 92, 197);
static const COLORREF kString = RGB(163, 21, 21);
static const COLORREF kComment = RGB(0, 128, 0);
static const COLORREF kNumber = RGB(9, 134, 173);
static const COLORREF kBuiltin = RGB(121, 40, 160);

static const char* kKeywords[] = {"fn",   "let",  "if",     "else", "while",  "return",
                                  "true", "false", "break", "continue", "extern", "from"};
static const char* kBuiltins[] = {"print", "len", "str",  "chr",  "ord",  "upper", "lower",
                                  "substr", "find", "push", "min", "max", "clamp", "abs",
                                  "to_int", "read_file", "write_file"};

static bool IsKeyword(const std::string& w) {
    for (const char* k : kKeywords) {
        if (w == k) return true;
    }
    return false;
}
static bool IsBuiltin(const std::string& w) {
    for (const char* k : kBuiltins) {
        if (w == k) return true;
    }
    return false;
}

static std::string ExeDir() {
    char buf[MAX_PATH] = {0};
    GetModuleFileNameA(nullptr, buf, MAX_PATH);
    std::string p(buf);
    const size_t slash = p.find_last_of("\\/");
    return slash == std::string::npos ? "." : p.substr(0, slash);
}

static std::string GetText(HWND h) {
    const int n = GetWindowTextLengthA(h);
    std::string s(static_cast<size_t>(n), '\0');
    if (n > 0) GetWindowTextA(h, &s[0], n + 1);
    return s;
}

static void SetText(HWND h, const std::string& s) {
    std::string crlf;
    crlf.reserve(s.size() + 16);
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\n' && (i == 0 || s[i - 1] != '\r')) crlf += "\r\n";
        else crlf += s[i];
    }
    SetWindowTextA(h, crlf.c_str());
}

static void SetStatus(const std::string& s) { SetWindowTextA(g_status, s.c_str()); }

// ---------------- syntax highlighting ----------------
static void ColourRange(long a, long b, COLORREF colour) {
    if (b <= a) return;
    CHARRANGE r{a, b};
    SendMessageA(g_edit, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&r));
    CHARFORMAT2A cf{};
    cf.cbSize = sizeof(cf);
    cf.dwMask = CFM_COLOR;
    cf.crTextColor = colour;
    SendMessageA(g_edit, EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&cf));
}

static void Highlight() {
    if (!g_edit || g_highlighting) return;
    g_highlighting = true;

    CHARRANGE sel{};
    SendMessageA(g_edit, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&sel));
    SendMessageA(g_edit, WM_SETREDRAW, FALSE, 0);

    const std::string text = GetText(g_edit);
    const long n = static_cast<long>(text.size());

    ColourRange(0, n, kPlain);

    long i = 0;
    while (i < n) {
        const char c = text[static_cast<size_t>(i)];
        // line comment
        if (c == '/' && i + 1 < n && text[static_cast<size_t>(i + 1)] == '/') {
            long j = i;
            while (j < n && text[static_cast<size_t>(j)] != '\n') ++j;
            ColourRange(i, j, kComment);
            i = j;
            continue;
        }
        // string
        if (c == '"') {
            long j = i + 1;
            while (j < n) {
                if (text[static_cast<size_t>(j)] == '\\') { j += 2; continue; }
                if (text[static_cast<size_t>(j)] == '"') { ++j; break; }
                if (text[static_cast<size_t>(j)] == '\n') break;
                ++j;
            }
            ColourRange(i, j, kString);
            i = j;
            continue;
        }
        // number
        if (c >= '0' && c <= '9') {
            long j = i;
            while (j < n && ((text[static_cast<size_t>(j)] >= '0' &&
                              text[static_cast<size_t>(j)] <= '9') ||
                             text[static_cast<size_t>(j)] == '.'))
                ++j;
            ColourRange(i, j, kNumber);
            i = j;
            continue;
        }
        // identifier
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_') {
            long j = i;
            while (j < n) {
                const char d = text[static_cast<size_t>(j)];
                if ((d >= 'a' && d <= 'z') || (d >= 'A' && d <= 'Z') ||
                    (d >= '0' && d <= '9') || d == '_')
                    ++j;
                else
                    break;
            }
            const std::string w = text.substr(static_cast<size_t>(i), static_cast<size_t>(j - i));
            if (IsKeyword(w)) ColourRange(i, j, kKeyword);
            else if (IsBuiltin(w)) ColourRange(i, j, kBuiltin);
            i = j;
            continue;
        }
        ++i;
    }

    SendMessageA(g_edit, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&sel));
    SendMessageA(g_edit, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_edit, nullptr, TRUE);
    g_highlighting = false;
}

// ---------------- run ----------------
static std::string RunSource(const std::string& source) {
    char tmpdir[MAX_PATH] = {0};
    GetTempPathA(MAX_PATH, tmpdir);
    const std::string file = std::string(tmpdir) + "breeze_ide_run.bz";
    {
        HANDLE f = CreateFileA(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) return "cannot write temp file\n";
        DWORD wrote = 0;
        WriteFile(f, source.data(), static_cast<DWORD>(source.size()), &wrote, nullptr);
        CloseHandle(f);
    }

    std::string cmd = "\"" + ExeDir() + "\\breeze.exe\" eval \"" + file + "\"";

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return "cannot create pipe\n";
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.hStdOutput = wr;
    si.hStdError = wr;
    si.wShowWindow = SW_HIDE;

    PROCESS_INFORMATION pi{};
    std::string out;
    if (!CreateProcessA(nullptr, &cmd[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                        nullptr, &si, &pi)) {
        CloseHandle(rd);
        CloseHandle(wr);
        return "cannot start breeze.exe (is it next to the IDE?)\n";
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

    if (out.empty()) out = "(no output)";
    if (code != 0) out += "\n[exit code " + std::to_string(code) + "]";
    return out;
}

static void DoRun() {
    const std::string source = GetText(g_edit);
    if (source.empty()) {
        SetStatus("nothing to run");
        return;
    }
    SetStatus("running...");
    SetText(g_out, RunSource(source));
    SetStatus("done");
}

static void DoOpen() {
    char file[MAX_PATH] = {0};
    OPENFILENAMEA ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = GetActiveWindow();
    ofn.lpstrFilter = "Breeze source (*.bz)\0*.bz\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameA(&ofn)) return;

    HANDLE f = CreateFileA(file, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    const DWORD size = GetFileSize(f, nullptr);
    std::string s(size, '\0');
    DWORD got = 0;
    ReadFile(f, &s[0], size, &got, nullptr);
    CloseHandle(f);
    s.resize(got);

    g_path = file;
    SetText(g_edit, s);
    Highlight();
    SetStatus("opened " + g_path);
}

static void DoSave() {
    char file[MAX_PATH] = {0};
    if (!g_path.empty()) strncpy_s(file, g_path.c_str(), MAX_PATH - 1);
    OPENFILENAMEA ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = GetActiveWindow();
    ofn.lpstrFilter = "Breeze source (*.bz)\0*.bz\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = "bz";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameA(&ofn)) return;

    const std::string source = GetText(g_edit);
    HANDLE f = CreateFileA(file, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        SetStatus("cannot save");
        return;
    }
    DWORD wrote = 0;
    WriteFile(f, source.data(), static_cast<DWORD>(source.size()), &wrote, nullptr);
    CloseHandle(f);
    g_path = file;
    SetStatus("saved " + g_path);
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
            g_font = CreateFontA(-16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                 FIXED_PITCH | FF_MODERN, "Consolas");

            g_run = CreateWindowA("BUTTON", "Run (F5)", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                  0, 0, 90, 30, hwnd, (HMENU)1, nullptr, nullptr);
            g_open = CreateWindowA("BUTTON", "Open", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 0, 0,
                                   90, 30, hwnd, (HMENU)2, nullptr, nullptr);
            g_save = CreateWindowA("BUTTON", "Save", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 0, 0,
                                   90, 30, hwnd, (HMENU)3, nullptr, nullptr);

            g_edit = CreateWindowExA(
                WS_EX_CLIENTEDGE, "RichEdit20A", "",
                WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE |
                    ES_AUTOVSCROLL | ES_WANTRETURN | ES_NOHIDESEL,
                0, 0, 0, 0, hwnd, (HMENU)10, nullptr, nullptr);
            g_out = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
                                    WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE |
                                        ES_AUTOVSCROLL | ES_READONLY,
                                    0, 0, 0, 0, hwnd, (HMENU)11, nullptr, nullptr);
            g_status = CreateWindowA("STATIC", "ready", WS_CHILD | WS_VISIBLE | SS_RIGHT, 0, 0, 0,
                                     0, hwnd, (HMENU)12, nullptr, nullptr);

            SendMessageA(g_edit, WM_SETFONT, (WPARAM)g_font, TRUE);
            SendMessageA(g_out, WM_SETFONT, (WPARAM)g_font, TRUE);

            const char welcome[] =
                "// Breeze IDE - press F5 to run\n"
                "// keywords, strings, comments and numbers are highlighted\n"
                "fn main() {\n"
                "    let answer = 6 * 7;\n"
                "    print(\"the answer is \" + str(answer));\n"
                "}\n";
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
    return DefWindowProcA(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPSTR, int show) {
    LoadLibraryA("Riched20.dll");

    WNDCLASSA wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.lpszClassName = "BreezeIDE";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    if (!RegisterClassA(&wc)) return 1;

    const int w = 960, h = 720;
    RECT wa{};
    SystemParametersInfoA(SPI_GETWORKAREA, 0, &wa, 0);
    const int x = wa.left + ((wa.right - wa.left) - w) / 2;
    const int y = wa.top + ((wa.bottom - wa.top) - h) / 2;
    HWND hwnd = CreateWindowA("BreezeIDE", "Breeze IDE", WS_OVERLAPPEDWINDOW, x, y, w, h, nullptr,
                              nullptr, inst, nullptr);
    if (!hwnd) return 1;

    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageA(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_F5) {
            DoRun();
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    return 0;
}
