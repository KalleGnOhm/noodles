// device monitor for Windows: MIDI ports, and grids and arcs on COM ports. rather than
// register a window for notifications, a thread compares the lists once a second.

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <set>
#include <vector>

#include "device_list.h"
#include "device_monitor.h"
#include "midi_ports.h"
#include "serial_ports.h"

static std::string utf8(const wchar_t *w) {
    char buf[128];
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, buf, sizeof(buf), NULL, NULL);
    return n > 0 ? std::string(buf) : std::string("midi");
}

// Windows calls a device's further ports "MIDIIN2 (name)" and "MIDIOUT2 (name)". both
// become "name 2", so the two directions make one device. names are cut at 31 characters,
// MIDIOUT ones a character sooner, hence the prefix comparison.
static void parse_port(const std::string &raw, std::string &base, std::string &number) {
    base = raw;
    number = "";
    size_t at = raw.compare(0, 6, "MIDIIN") == 0 ? 6 : (raw.compare(0, 7, "MIDIOUT") == 0 ? 7 : 0);
    size_t open = raw.find(" (");
    if (at == 0 || open == std::string::npos || open <= at ||
        raw.find_first_not_of("0123456789", at) != open) {
        return;
    }
    number = raw.substr(at, open - at);
    base = raw.substr(open + 2);
    if (!base.empty() && base.back() == ')') {
        base.pop_back();
    }
}

struct port_entry {
    std::string base, number;
    int in, out;
};

static void add_port(std::vector<port_entry> &ports, const std::string &raw, int index, bool input) {
    std::string base, number;
    parse_port(raw, base, number);
    for (auto &p : ports) {
        size_t n = std::min(p.base.size(), base.size());
        bool same = p.number == number &&
                    (number.empty() ? p.base == base : p.base.compare(0, n, base, 0, n) == 0);
        int &side = input ? p.in : p.out;
        if (same && side < 0) {
            side = index;
            if (base.size() > p.base.size()) {
                p.base = base;
            }
            return;
        }
    }
    ports.push_back({base, number, input ? index : -1, input ? -1 : index});
}

// ports sharing a name are told apart by their order
static std::map<std::string, midi_port> name_ports(const std::vector<port_entry> &entries) {
    std::map<std::string, midi_port> ports;
    std::map<std::string, int> seen;
    for (auto &e : entries) {
        std::string name = e.number.empty() ? e.base : e.base + " " + e.number;
        int n = seen[name]++;
        ports.emplace("winmm:" + std::to_string(n) + ":" + name, midi_port{name, e.in, e.out});
    }
    return ports;
}

std::map<std::string, midi_port> midi_ports_list(void) {
    std::vector<port_entry> ports;
    for (UINT i = 0; i < midiInGetNumDevs(); i++) {
        MIDIINCAPSW caps;
        if (midiInGetDevCapsW(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR) {
            add_port(ports, utf8(caps.szPname), (int)i, true);
        }
    }
    for (UINT i = 0; i < midiOutGetNumDevs(); i++) {
        MIDIOUTCAPSW caps;
        // Windows' own software synth is left out: a send to it can hang in the driver
        if (midiOutGetDevCapsW(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR && caps.wTechnology != MOD_SWSYNTH &&
            wcscmp(caps.szPname, L"Microsoft GS Wavetable Synth") != 0) {
            add_port(ports, utf8(caps.szPname), (int)i, false);
        }
    }
    return name_ports(ports);
}

bool midi_port_find(const char *path, int *in, int *out) {
    if (path == NULL) {
        return false;
    }
    auto ports = midi_ports_list();
    auto found = ports.find(path);
    if (found == ports.end()) {
        return false;
    }
    *in = found->second.in;
    *out = found->second.out;
    return true;
}

// grids and arcs name themselves "monome"; older ones only show it in the serial number
static bool is_monome(const struct serial_port &p) {
    const char *s = p.serial;
    bool old = (s[0] == 'm' || s[0] == 'M') && s[1] >= '0' && s[1] <= '9';
    return strncmp(p.desc, "monome", 6) == 0 || old || strncmp(s, "a40h", 4) == 0;
}

static std::set<std::string> monomes;

static void rescan_serial(void) {
    struct serial_port ports[64];
    int n = serial_ports_list(ports, 64);
    std::set<std::string> now;
    for (int i = 0; i < n; i++) {
        if (is_monome(ports[i])) {
            now.insert(ports[i].path);
        }
    }
    for (auto &path : monomes) {
        if (now.count(path) == 0) {
            fprintf(stderr, "dev_monitor: removing monome device %s\n", path.c_str());
            dev_list_remove(DEV_TYPE_MONOME, path.c_str());
        }
    }
    for (auto &path : now) {
        if (monomes.count(path) == 0) {
            fprintf(stderr, "dev_monitor: adding monome device %s\n", path.c_str());
            dev_list_add(DEV_TYPE_MONOME, path.c_str(), strdup("monome"), NULL);
        }
    }
    monomes = now;
}

static std::map<std::string, midi_port> known;
static pthread_t watcher;
static volatile bool watching = false;

static void rescan(void) {
    auto now = midi_ports_list();
    for (auto &kv : known) {
        if (now.count(kv.first) == 0) {
            fprintf(stderr, "dev_monitor: removing midi device %s\n", kv.second.name.c_str());
            dev_list_remove(DEV_TYPE_MIDI, kv.first.c_str());
        }
    }
    for (auto &kv : now) {
        if (known.count(kv.first) == 0) {
            fprintf(stderr, "dev_monitor: adding midi device %s\n", kv.second.name.c_str());
            dev_list_add(DEV_TYPE_MIDI, kv.first.c_str(), strdup(kv.second.name.c_str()), NULL);
        }
    }
    known = now;
}

static void *watch(void *) {
    while (watching) {
        Sleep(1000);
        if (watching) {
            rescan();
            rescan_serial();
        }
    }
    return NULL;
}

void dev_monitor_init(void) {}

int dev_monitor_scan(void) {
    rescan();
    rescan_serial();
    if (!watching) {
        watching = true;
        if (pthread_create(&watcher, NULL, watch, NULL) != 0) {
            watching = false;
        }
    }
    return 0;
}

void dev_monitor_deinit(void) {
    if (watching) {
        watching = false;
        pthread_join(watcher, NULL);
    }
}
