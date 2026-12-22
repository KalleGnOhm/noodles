// an audio file dropped on Noodles' window, the DAW plugin or the Rack module: copied into the
// running norns' dust/audio/dropped, where scripts find it. header only, for all three
#pragma once

#include <windows.h>

#include <cstdio>
#include <cstring>
#include <string>

#include "remote_protocol.h" // SN_HOME_NAME

// the same file byte for byte: dropping it twice makes no second copy
static inline bool sn_same_file(const std::wstring &a, const std::wstring &b) {
    FILE *x = _wfopen(a.c_str(), L"rb"), *y = _wfopen(b.c_str(), L"rb");
    bool same = x && y;
    char one[4096], two[4096];
    while (same) {
        const size_t n = fread(one, 1, sizeof(one), x), m = fread(two, 1, sizeof(two), y);
        same = n == m && memcmp(one, two, n) == 0;
        if (n < sizeof(one)) break;
    }
    if (x) fclose(x);
    if (y) fclose(y);
    return same;
}

// the running Noodles' norns home, "" if none runs
static inline std::wstring sn_home() {
    std::wstring home;
    HANDLE map = OpenFileMappingA(FILE_MAP_READ, FALSE, SN_HOME_NAME);
    if (!map) return home;
    const wchar_t *text = (const wchar_t *)MapViewOfFile(map, FILE_MAP_READ, 0, 0, SN_HOME_CHARS * sizeof(wchar_t));
    if (text) {
        home.assign(text, wcsnlen(text, SN_HOME_CHARS));
        UnmapViewOfFile(text);
    }
    CloseHandle(map);
    return home;
}

// note: what to tell, in UTF-8. true: the file is there, and its name is in dropped/.last for
// Noodles to load (SN_DROPPED)
static inline bool sn_take_drop(const std::wstring &home, const std::wstring &from, char *note, size_t size) {
    const size_t cut = from.find_last_of(L"\\/");
    const std::wstring name = from.substr(cut + 1);
    const size_t dot = name.find_last_of(L'.');
    const std::wstring stem = name.substr(0, dot), end = dot == std::wstring::npos ? L"" : name.substr(dot);
    bool audio = false;
    for (const wchar_t *kind : {L".wav", L".aif", L".aiff", L".flac", L".ogg"}) {
        audio = audio || _wcsicmp(end.c_str(), kind) == 0;
    }
    if (!audio) {
        snprintf(note, size, "Only WAV, AIFF, FLAC and OGG files can be added");
        return false;
    }
    if (home.empty()) {
        snprintf(note, size, "Noodles is not running");
        return false;
    }
    std::wstring folder = home + L"\\dust\\audio";
    CreateDirectoryW(folder.c_str(), NULL);
    folder += L"\\dropped";
    CreateDirectoryW(folder.c_str(), NULL);
    // never over another sample of the same name
    std::wstring to = folder + L"\\" + name;
    bool there = false;
    for (int i = 2; !there && GetFileAttributesW(to.c_str()) != INVALID_FILE_ATTRIBUTES; i++) {
        if (sn_same_file(from, to)) there = true;
        else to = folder + L"\\" + stem + L" " + std::to_wstring(i) + end;
    }
    const bool ok = there || CopyFileW(from.c_str(), to.c_str(), TRUE);
    char plain[300] = "";
    WideCharToMultiByte(CP_UTF8, 0, name.c_str(), -1, plain, sizeof(plain) - 1, NULL, NULL);
    snprintf(note, size, ok ? "Added to audio/dropped: %.90s" : "Could not add %.90s", plain);
    if (ok) {
        const std::wstring took = to.substr(to.find_last_of(L'\\') + 1);
        char utf8[600] = "";
        WideCharToMultiByte(CP_UTF8, 0, took.c_str(), -1, utf8, sizeof(utf8) - 1, NULL, NULL);
        FILE *last = _wfopen((folder + L"\\.last").c_str(), L"wb");
        if (last) {
            fputs(utf8, last);
            fclose(last);
        }
    }
    return ok;
}
