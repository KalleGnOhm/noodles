// the loaded script's parameters as lua/core/menu.lua lists them for the plugin's knobs, in
// dust/data/noodles_params.txt:
//   N <knob> <name>                              a knob (1-16) that has a parameter
//   P <param> <knob or 0> <group> <name>         a parameter that can have one
//   X <slot> <param> <name>                      an X/Y pad slot (1-3 X, 4-6 Y) that has one
//   A <slot> <amount>                            and how much the pad moves it, 0-100
// (tabs between the fields)
#pragma once

#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

struct sn_param {
    int index, knob;
    std::string group, name;
};

struct sn_params {
    std::string knob[16]; // UTF-8, "" while the knob has none
    std::vector<sn_param> list;
    std::string xy[6];    // the X/Y pad's slots
    int xy_index[6] = {}; // and their place in the list
    int xy_amount[6] = {100, 100, 100, 100, 100, 100};

    static std::wstring file(const std::wstring &home) { return home + L"\\dust\\data\\noodles_params.txt"; }

    // when the file was last written, 0 if there is none
    static uint64_t written(const std::wstring &home) {
        WIN32_FILE_ATTRIBUTE_DATA d;
        if (home.empty() || !GetFileAttributesExW(file(home).c_str(), GetFileExInfoStandard, &d)) return 0;
        return ((uint64_t)d.ftLastWriteTime.dwHighDateTime << 32) | d.ftLastWriteTime.dwLowDateTime;
    }

    bool read(const std::wstring &home) {
        FILE *f = _wfopen(file(home).c_str(), L"rb");
        if (!f) return false;
        for (std::string &name : knob) name.clear();
        list.clear();
        for (int i = 0; i < 6; i++) xy[i].clear(), xy_index[i] = 0, xy_amount[i] = 100;
        char line[600];
        while (fgets(line, sizeof(line), f)) {
            std::vector<std::string> part(1);
            for (const char *c = line; *c && *c != '\n' && *c != '\r'; c++) {
                if (*c == '\t') part.emplace_back();
                else part.back() += *c;
            }
            if (part[0] == "N" && part.size() == 3) {
                const int k = atoi(part[1].c_str());
                if (k >= 1 && k <= 16) knob[k - 1] = part[2];
            } else if (part[0] == "X" && part.size() == 4) {
                const int k = atoi(part[1].c_str());
                if (k >= 1 && k <= 6) xy_index[k - 1] = atoi(part[2].c_str()), xy[k - 1] = part[3];
            } else if (part[0] == "A" && part.size() == 3) {
                const int k = atoi(part[1].c_str());
                if (k >= 1 && k <= 6) xy_amount[k - 1] = atoi(part[2].c_str());
            } else if (part[0] == "P" && part.size() == 5) {
                list.push_back({atoi(part[1].c_str()), atoi(part[2].c_str()), part[3], part[4]});
            }
        }
        fclose(f);
        return true;
    }
};
