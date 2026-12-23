#include "settings_win.h"
#include "hw_norns.h"
#include "midi_ports.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>

static std::string port1;
static pthread_mutex_t port1_lock = PTHREAD_MUTEX_INITIALIZER;

void settings_controller_now(const char *name) {
    pthread_mutex_lock(&port1_lock);
    port1 = name;
    pthread_mutex_unlock(&port1_lock);
}

namespace {

struct Card {
    std::string name;
    int in = 0, out = 0;
};

struct Settings {
    std::string device;
    int rate = 44100, buffer = 256;
    bool output_only = false;
};

// what jackd -l says about the soundcards. a server name of its own leaves ours alone
std::vector<Card> cards() {
    std::vector<Card> all, usable;
    SECURITY_ATTRIBUTES sa = {sizeof(sa), NULL, TRUE};
    HANDLE read, write;
    if (!CreatePipe(&read, &write, &sa, 0)) return usable;
    SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOA si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = si.hStdError = write;
    PROCESS_INFORMATION pi;
    char cmd[] = "jackd.exe -n noodles-list -d portaudio -l";
    BOOL started = CreateProcessA(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    CloseHandle(write);
    std::string text;
    if (started) {
        char part[1024];
        DWORD n;
        while (ReadFile(read, part, sizeof(part), &n, NULL) && n > 0) text.append(part, n);
        WaitForSingleObject(pi.hProcess, 3000);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    CloseHandle(read);
    for (size_t at = 0; at < text.size();) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(at, end - at);
        at = end + 1;
        while (!line.empty() && line.back() == '\r') line.pop_back();
        size_t eq = line.find("= ");
        if (eq == std::string::npos) continue;
        const std::string value = line.substr(eq + 2);
        if (line.compare(0, 5, "Name ") == 0) {
            all.push_back(Card{value});
        } else if (!all.empty() && line.compare(0, 10, "Max inputs") == 0) {
            all.back().in = atoi(value.c_str());
        } else if (!all.empty() && line.compare(0, 11, "Max outputs") == 0) {
            all.back().out = atoi(value.c_str());
        }
    }
    // ASIO first, then WASAPI; the older drivers list the same cards again with more delay
    for (const char *kind : {"ASIO::", "Windows WASAPI::"}) {
        for (const Card &c : all) {
            if (c.out >= 2 && c.name.rfind(kind, 0) == 0) usable.push_back(c);
        }
    }
    return usable;
}

std::wstring wide(const std::string &s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, NULL, 0);
    std::wstring w(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
    return w;
}

Settings load(const std::wstring &path) {
    Settings s;
    FILE *f = _wfopen(path.c_str(), L"r");
    if (!f) return s;
    char line[512];
    for (int i = 0; fgets(line, sizeof(line), f); i++) {
        std::string l = line;
        while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
        if (i == 0 && l.compare(0, 3, "\xef\xbb\xbf") == 0) l.erase(0, 3);
        if (i == 0) s.device = l;
        else if (i == 1 && atoi(l.c_str()) > 0) s.rate = atoi(l.c_str());
        else if (l.compare(0, 7, "buffer ") == 0) s.buffer = atoi(l.c_str() + 7);
        else if (l == "output-only") s.output_only = true;
    }
    fclose(f);
    return s;
}

bool save(const std::wstring &path, const Settings &s) {
    FILE *f = _wfopen(path.c_str(), L"w");
    if (!f) return false;
    fprintf(f, "%s\n%d\nbuffer %d\n%s", s.device.c_str(), s.rate, s.buffer, s.output_only ? "output-only\n" : "");
    fclose(f);
    return true;
}

} // namespace

bool settings_menu(HWND owner, std::string *controller, int *script) {
    const wchar_t *env = _wgetenv(L"NOODLES_SETTINGS");
    if (!env || !*env) {
        MessageBoxW(owner, L"Start Noodles with the Noodles.exe in the project folder to change the soundcard here.", L"Noodles",
                    MB_OK | MB_ICONINFORMATION);
        return false;
    }
    const std::wstring path = env;
    Settings s = load(path);
    std::vector<Card> list = cards();
    // a card that is in use may not be listed: keep the chosen one in the menu
    bool listed = s.device.empty();
    for (const Card &c : list) listed = listed || c.name == s.device;
    if (!listed) list.insert(list.begin(), Card{s.device, s.output_only ? 0 : 2, 2});
    const int buffers[] = {64, 96, 128, 256, 512, 1024}, rates[] = {44100, 48000};

    HMENU menu = CreatePopupMenu(), device = CreatePopupMenu(), buffer = CreatePopupMenu(), rate = CreatePopupMenu();
    for (size_t i = 0; i < list.size() && i < 100; i++) {
        std::string label = list[i].name.substr(list[i].name.find("::") + 2);
        label += list[i].name.rfind("ASIO", 0) == 0 ? "  (ASIO)" : "  (Windows)";
        AppendMenuW(device, MF_STRING | (list[i].name == s.device ? MF_CHECKED : 0), 100 + i, wide(label).c_str());
    }
    for (int i = 0; i < 6; i++) {
        AppendMenuW(buffer, MF_STRING | (s.buffer == buffers[i] ? MF_CHECKED : 0), 200 + i,
                    (std::to_wstring(buffers[i]) + L" samples").c_str());
    }
    for (int i = 0; i < 2; i++) {
        AppendMenuW(rate, MF_STRING | (s.rate == rates[i] ? MF_CHECKED : 0), 300 + i,
                    (std::to_wstring(rates[i]) + L" Hz").c_str());
    }
    // every device that can play into norns. the plugin and the module need no choosing
    // (lua/core/midi.lua)
    std::vector<std::string> inputs;
    for (auto &kv : midi_ports_list()) {
        if (kv.second.in >= 0) inputs.push_back(kv.second.name);
    }
    pthread_mutex_lock(&port1_lock);
    const std::string now = port1;
    pthread_mutex_unlock(&port1_lock);
    HMENU midi = CreatePopupMenu();
    for (size_t i = 0; i < inputs.size() && i < 100; i++) {
        std::string label;
        for (char ch : inputs[i]) label += ch == '&' ? std::string("&&") : std::string(1, ch);
        AppendMenuW(midi, MF_STRING | (inputs[i] == now ? MF_CHECKED : 0), 400 + i, wide(label).c_str());
    }

    AppendMenuW(menu, MF_STRING, 500, L"Send this script to norns...");
    AppendMenuW(menu, MF_STRING, 501, L"Get a script from norns...");
    AppendMenuW(menu, MF_STRING | (hw_state() != HW_OFF ? MF_CHECKED : 0), 502, L"Control the hardware norns");
    AppendMenuW(menu, MF_STRING, 503, L"Install a script from a link...");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)midi, L"MIDI controller");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)device, L"Soundcard");
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)buffer, L"Buffer size");
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)rate, L"Sample rate");

    POINT at;
    GetCursorPos(&at);
    SetForegroundWindow(owner);
    int picked = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, at.x, at.y, 0, owner, NULL);
    DestroyMenu(menu);

    if (picked >= 500 && picked <= 503) {
        *script = picked - 499;
        return false;
    }
    if (picked >= 400 && picked < 400 + (int)inputs.size()) {
        *controller = inputs[picked - 400];
        return false;
    }

    const Settings was = s;
    if (picked >= 100 && picked < 100 + (int)list.size()) {
        s.device = list[picked - 100].name;
        s.output_only = list[picked - 100].in == 0;
    } else if (picked >= 200 && picked < 206) {
        s.buffer = buffers[picked - 200];
    } else if (picked >= 300 && picked < 302) {
        s.rate = rates[picked - 300];
    }
    if (s.device == was.device && s.buffer == was.buffer && s.rate == was.rate) return false;
    if (MessageBoxW(owner, L"Noodles restarts to use this, and the running script stops.\n\nRestart now?",
                    L"Noodles", MB_YESNO | MB_ICONQUESTION) != IDYES) {
        return false;
    }
    if (!save(path, s)) {
        MessageBoxW(owner, L"The settings could not be saved.", L"Noodles", MB_OK | MB_ICONWARNING);
        return false;
    }
    // the launcher starts again when it finds this
    FILE *f = _wfopen((path + L".restart").c_str(), L"w");
    if (f) fclose(f);
    return true;
}
