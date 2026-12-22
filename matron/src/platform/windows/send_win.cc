#include "send_win.h"
#include "send_copy.h"

#include <windows.h>
#include <winnetwk.h>
#include <shlobj.h>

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

const std::wstring SHARE = L"\\\\norns.local\\dust";
const std::wstring CODE = SHARE + L"\\code";

std::wstring scripts_here() {
    const wchar_t *home = _wgetenv(L"HOME");
    return std::wstring(home ? home : L".") + L"\\dust\\code";
}

// false: the norns' scripts cannot be seen (and it has been said, unless cancelled)
bool reach(const std::wstring &share, const std::wstring &code) {
    if (is_folder(code)) return true;
    // Windows asks for the norns' login itself; Noodles never sees or keeps it
    NETRESOURCEW share_of = {};
    share_of.dwType = RESOURCETYPE_DISK;
    share_of.lpRemoteName = const_cast<wchar_t *>(share.c_str());
    const DWORD error = WNetAddConnection3W(NULL, &share_of, NULL, NULL, CONNECT_INTERACTIVE | CONNECT_PROMPT);
    if (error == ERROR_CANCELLED) return false;
    if (is_folder(code)) return true;
    say(L"Could not reach the norns. Check that it is switched on and on the same Wi-Fi.\n\n(Windows error " +
            std::to_wstring(error ? error : GetLastError()) + L")",
        MB_OK | MB_ICONWARNING);
    return false;
}

// the folder picked on the norns, "" if none was
std::wstring pick() {
    std::wstring path;
    IFileOpenDialog *dialog = NULL;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, IID_IFileOpenDialog,
                                (void **)&dialog))) {
        return path;
    }
    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_DONTADDTORECENT);
    dialog->SetTitle(L"Get a script from norns: pick its folder");
    dialog->SetOkButtonLabel(L"Get this script");
    IShellItem *start = NULL;
    if (SUCCEEDED(SHCreateItemFromParsingName(CODE.c_str(), NULL, IID_IShellItem, (void **)&start))) {
        dialog->SetFolder(start);
        start->Release();
    }
    IShellItem *picked = NULL;
    if (SUCCEEDED(dialog->Show(NULL)) && SUCCEEDED(dialog->GetResult(&picked))) {
        PWSTR name = NULL;
        if (SUCCEEDED(picked->GetDisplayName(SIGDN_FILESYSPATH, &name))) {
            path = name;
            CoTaskMemFree(name);
        }
        picked->Release();
    }
    dialog->Release();
    return path;
}

void get() {
    if (!reach(SHARE, CODE)) return;
    const std::wstring from = pick();
    if (from.empty()) return;
    // a script is a folder directly in "code" (on the share, or a drive mapped to it)
    const size_t cut = from.find_last_of(L'\\');
    const std::wstring parent = cut == std::wstring::npos ? L"" : from.substr(0, cut);
    const std::wstring name = from.substr(cut + 1);
    const size_t above = parent.find_last_of(L'\\');
    if (above == std::wstring::npos || _wcsicmp(parent.c_str() + above + 1, L"code") != 0 || name.empty() ||
        name[0] == L'.') {
        say(L"Pick a script's own folder, one of those directly in \"code\".", MB_OK | MB_ICONINFORMATION);
        return;
    }
    const std::wstring to = scripts_here() + L"\\" + name;
    if (is_folder(to) &&
        say(L"\"" + name + L"\" is already in Noodles.\n\nWrite over it? Files with the same name are replaced " +
                L"by the ones from the norns; anything else in its folder stays.",
            MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) {
        return;
    }
    const int files = send_copy(from, to);
    if (files < 0) {
        say(L"Getting it stopped part of the way (Windows error " + std::to_wstring(GetLastError()) + L").",
            MB_OK | MB_ICONWARNING);
    } else {
        say(L"Got \"" + name + L"\" (" + std::to_wstring(files) + L" files).\n\nIn Noodles: SELECT > " + name + L".",
            MB_OK | MB_ICONINFORMATION);
    }
}

void send(const std::wstring &name) {
    const std::wstring from = scripts_here() + L"\\" + name;
    if (!is_folder(from)) {
        say(L"The script's folder was not found:\n" + from, MB_OK | MB_ICONWARNING);
        return;
    }
    if (!reach(SHARE, CODE)) return;
    const std::wstring to = CODE + L"\\" + name;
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

void *run_get(void *) {
    const HRESULT com = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    get();
    if (SUCCEEDED(com)) CoUninitialize();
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

void get_script(void) {
    if (InterlockedExchange(&busy, 1)) return;
    pthread_t thread;
    if (pthread_create(&thread, NULL, run_get, NULL) == 0) pthread_detach(thread);
    else InterlockedExchange(&busy, 0);
}
