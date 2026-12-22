#include "send_win.h"
#include "send_copy.h"

#include <windows.h>
#include <winnetwk.h>

#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include <string>

namespace {

std::wstring wide(const char *s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    std::wstring w(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s, -1, &w[0], n);
    return w;
}

int say(const std::wstring &text, UINT kind) {
    return MessageBoxW(NULL, text.c_str(), L"Send to norns", kind | MB_SETFOREGROUND | MB_TOPMOST);
}

bool is_folder(const std::wstring &path) {
    const DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

volatile LONG busy;

void send(const std::wstring &name) {
    const wchar_t *home = _wgetenv(L"HOME");
    const std::wstring from = std::wstring(home ? home : L".") + L"\\dust\\code\\" + name;
    const std::wstring share = L"\\\\norns.local\\dust";
    const std::wstring code = share + L"\\code";
    if (!is_folder(from)) {
        say(L"The script's folder was not found:\n" + from, MB_OK | MB_ICONWARNING);
        return;
    }
    if (!is_folder(code)) {
        // Windows asks for the norns' login itself; Noodles never sees or keeps it
        NETRESOURCEW share_of = {};
        share_of.dwType = RESOURCETYPE_DISK;
        share_of.lpRemoteName = const_cast<wchar_t *>(share.c_str());
        const DWORD error = WNetAddConnection3W(NULL, &share_of, NULL, NULL, CONNECT_INTERACTIVE | CONNECT_PROMPT);
        if (error == ERROR_CANCELLED) return;
        if (!is_folder(code)) {
            say(L"Could not reach the norns. Check that it is switched on and on the same Wi-Fi.\n\n(Windows error " +
                    std::to_wstring(error ? error : GetLastError()) + L")",
                MB_OK | MB_ICONWARNING);
            return;
        }
    }
    const std::wstring to = code + L"\\" + name;
    if (is_folder(to)) {
        if (say(L"\"" + name + L"\" is already on the norns.\n\nWrite over it? Files with the same name are replaced; " +
                    L"anything else in its folder stays.",
                MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) {
            return;
        }
    } else if (say(L"Send \"" + name + L"\" to the norns?", MB_YESNO | MB_ICONQUESTION) != IDYES) {
        return;
    }
    const int files = send_copy(from, to);
    if (files < 0) {
        say(L"Sending stopped part of the way (Windows error " + std::to_wstring(GetLastError()) + L").",
            MB_OK | MB_ICONWARNING);
    } else {
        say(L"Sent \"" + name + L"\" (" + std::to_wstring(files) + L" files).\n\nOn the norns: SELECT > " + name + L".",
            MB_OK | MB_ICONINFORMATION);
    }
}

void *run(void *arg) {
    char *folder = (char *)arg;
    if (!*folder) say(L"Load a script first: it is the loaded one that gets sent.", MB_OK | MB_ICONINFORMATION);
    else if (strpbrk(folder, "\\/:") || folder[0] == '.') say(L"This script is not in dust/code.", MB_OK | MB_ICONWARNING);
    else send(wide(folder));
    free(folder);
    InterlockedExchange(&busy, 0);
    return NULL;
}

} // namespace

void send_script(const char *folder) {
    if (InterlockedExchange(&busy, 1)) return; // one at a time
    pthread_t thread;
    char *copy = _strdup(folder);
    if (pthread_create(&thread, NULL, run, copy) == 0) {
        pthread_detach(thread);
    } else {
        free(copy);
        InterlockedExchange(&busy, 0);
    }
}
