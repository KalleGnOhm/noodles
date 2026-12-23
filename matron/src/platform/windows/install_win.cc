// SETUP > "Install a script from a link": a box to paste maiden's ";install https://..." line
// (or the link alone) into. maiden does the install, as it does for that line: a git clone
// into dust/code, which maiden can update later
#include "install_win.h"

#include <windows.h>
#include <winhttp.h>

#include <pthread.h>

#include <string>

namespace {

const wchar_t *TITLE = L"Install a script";
const int ID_LINK = 100;

volatile LONG busy;
HWND box, field;
std::string chosen; // the link, when Install was pressed

void say(const std::wstring &text, UINT kind) {
    MessageBoxW(NULL, text.c_str(), TITLE, kind | MB_SETFOREGROUND | MB_TOPMOST);
}

std::string narrow(const std::wstring &w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, NULL, 0, NULL, NULL);
    std::string s(n > 0 ? n - 1 : 0, '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], n, NULL, NULL);
    return s;
}

std::wstring widen(const std::string &s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, NULL, 0);
    std::wstring w(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
    return w;
}

// the link in what was pasted: from "https://" to the next space. "" if there is none
std::string link_in(const std::string &text) {
    size_t from = text.find("https://");
    if (from == std::string::npos) return "";
    size_t to = text.find_first_of(" \t\r\n\"'", from);
    std::string link = text.substr(from, to == std::string::npos ? std::string::npos : to - from);
    while (!link.empty() && link.back() == '/') link.pop_back();
    return link.size() > 8 ? link : "";
}

std::wstring clipboard(HWND owner) {
    std::wstring text;
    if (!OpenClipboard(owner)) return text;
    HANDLE data = GetClipboardData(CF_UNICODETEXT);
    const wchar_t *p = data ? (const wchar_t *)GlobalLock(data) : NULL;
    if (p) {
        text = p;
        GlobalUnlock(data);
    }
    CloseClipboard();
    return text;
}

LRESULT CALLBACK proc(HWND window, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_COMMAND && LOWORD(w) == IDOK) {
        wchar_t text[1024] = L"";
        GetWindowTextW(field, text, 1024);
        chosen = link_in(narrow(text));
        if (chosen.empty()) say(L"Paste a link that starts with https://", MB_ICONINFORMATION);
        else DestroyWindow(window);
        return 0;
    }
    if (msg == WM_COMMAND && LOWORD(w) == IDCANCEL) {
        DestroyWindow(window);
        return 0;
    }
    if (msg == WM_CLOSE) {
        DestroyWindow(window);
        return 0;
    }
    if (msg == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, msg, w, l);
}

// false: cancelled. chosen: the link
bool ask() {
    chosen.clear();
    WNDCLASSW wc = {};
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"NoodlesInstall";
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    RegisterClassW(&wc);

    const HDC screen = GetDC(NULL);
    const int dpi = GetDeviceCaps(screen, LOGPIXELSX);
    ReleaseDC(NULL, screen);
    auto px = [dpi](int n) { return MulDiv(n, dpi, 96); };

    RECT r = {0, 0, px(480), px(120)};
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    AdjustWindowRect(&r, style, FALSE);
    const int width = r.right - r.left, height = r.bottom - r.top;
    box = CreateWindowExW(WS_EX_TOPMOST, wc.lpszClassName, TITLE, style, (GetSystemMetrics(SM_CXSCREEN) - width) / 2,
                          (GetSystemMetrics(SM_CYSCREEN) - height) / 2, width, height, NULL, NULL, wc.hInstance, NULL);
    if (!box) return false;

    NONCLIENTMETRICSW metrics = {};
    metrics.cbSize = sizeof(metrics);
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0);
    HFONT font = CreateFontIndirectW(&metrics.lfMessageFont);
    auto child = [&](const wchar_t *kind, const wchar_t *text, DWORD how, int x, int y, int w, int h, int id) {
        HWND c = CreateWindowExW(wcscmp(kind, L"EDIT") ? 0 : WS_EX_CLIENTEDGE, kind, text, WS_CHILD | WS_VISIBLE | how,
                                 px(x), px(y), px(w), px(h), box, (HMENU)(INT_PTR)id, wc.hInstance, NULL);
        SendMessageW(c, WM_SETFONT, (WPARAM)font, TRUE);
        return c;
    };
    child(L"STATIC", L"Paste a ;install line, or the script's link:", 0, 14, 14, 452, 20, 0);
    // what was just copied is filled in
    const std::wstring copied = widen(link_in(narrow(clipboard(box))));
    field = child(L"EDIT", copied.c_str(), WS_TABSTOP | ES_AUTOHSCROLL, 14, 40, 452, 26, ID_LINK);
    child(L"BUTTON", L"Install", WS_TABSTOP | BS_DEFPUSHBUTTON, 278, 80, 90, 28, IDOK);
    child(L"BUTTON", L"Cancel", WS_TABSTOP, 376, 80, 90, 28, IDCANCEL);

    ShowWindow(box, SW_SHOW);
    SetForegroundWindow(box);
    SetFocus(field);
    SendMessageW(field, EM_SETSEL, 0, -1);
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (!IsDialogMessageW(box, &msg)) { // Tab, Enter and Esc
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    DeleteObject(font);
    return !chosen.empty();
}

std::wstring escape(const std::string &s) {
    std::wstring out;
    for (unsigned char c : s) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.' ||
            c == '_' || c == '~') {
            out += (wchar_t)c;
        } else {
            wchar_t hex[4];
            swprintf(hex, 4, L"%%%02X", c);
            out += hex;
        }
    }
    return out;
}

// maiden's answer: its HTTP status, 0 if it did not answer. body: what it said
DWORD post(const std::wstring &path, std::string &body) {
    DWORD status = 0;
    HINTERNET session = WinHttpOpen(L"Noodles", WINHTTP_ACCESS_TYPE_NO_PROXY, NULL, NULL, 0);
    HINTERNET connection = session ? WinHttpConnect(session, L"127.0.0.1", 5000, 0) : NULL;
    HINTERNET request =
        connection ? WinHttpOpenRequest(connection, L"POST", path.c_str(), NULL, NULL, NULL, 0) : NULL;
    if (request) {
        WinHttpSetTimeouts(request, 5000, 5000, 30000, 600000); // a large script takes its time
        if (WinHttpSendRequest(request, NULL, 0, NULL, 0, 0, 0) && WinHttpReceiveResponse(request, NULL)) {
            DWORD size = sizeof(status);
            WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, NULL, &status, &size,
                                NULL);
            char part[512];
            DWORD got = 0;
            while (WinHttpReadData(request, part, sizeof(part), &got) && got > 0 && body.size() < 4096)
                body.append(part, got);
        }
        WinHttpCloseHandle(request);
    }
    if (connection) WinHttpCloseHandle(connection);
    if (session) WinHttpCloseHandle(session);
    return status;
}

// a SuperCollider engine anywhere in the folder: those are read when Noodles starts
bool has_engine(const std::wstring &folder) {
    WIN32_FIND_DATAW found;
    HANDLE h = FindFirstFileW((folder + L"\\*").c_str(), &found);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool yes = false;
    do {
        const std::wstring name = found.cFileName;
        if (name == L"." || name == L".." || name == L".git") continue;
        if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) yes = has_engine(folder + L"\\" + name);
        else yes = name.size() > 3 && name.compare(name.size() - 3, 3, L".sc") == 0;
    } while (!yes && FindNextFileW(h, &found));
    FindClose(h);
    return yes;
}

void *run(void *) {
    if (ask()) {
        std::string name = chosen.substr(chosen.find_last_of('/') + 1);
        for (const char *end : {".git", ".zip"})
            if (name.size() > 4 && name.compare(name.size() - 4, 4, end) == 0) name.resize(name.size() - 4);
        std::string body;
        const DWORD status = post(L"/api/v1/project/install?url=" + escape(chosen), body);
        const wchar_t *home = _wgetenv(L"HOME");
        const std::wstring folder = std::wstring(home ? home : L".") + L"\\dust\\code\\" + widen(name);
        if (status == 201) {
            say(L"Installed " + widen(name) + L".\n\n" +
                    (has_engine(folder) ? L"It has its own sound engine: close Noodles and open it again, then "
                                          L"load it from SELECT."
                                        : L"Load it from SELECT."),
                MB_ICONINFORMATION);
        } else if (!status) {
            say(L"maiden did not answer, so nothing was installed.", MB_ICONWARNING);
        } else {
            say(L"Could not install " + widen(name) + L".\n\n" + widen(body), MB_ICONWARNING);
        }
    }
    InterlockedExchange(&busy, 0);
    return NULL;
}

} // namespace

void install_script(void) {
    if (InterlockedExchange(&busy, 1)) return; // one at a time
    pthread_t thread;
    if (pthread_create(&thread, NULL, run, NULL) == 0) pthread_detach(thread);
    else InterlockedExchange(&busy, 0);
}
