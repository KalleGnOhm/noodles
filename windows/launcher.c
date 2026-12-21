/*
 * "Noodles.exe": double-click instead of typing the run.ps1 command. it lives in the
 * folder that holds the repository (noodles\, or softnorns\ or verdandi\ from earlier). it has no window of its own: what run.ps1 says
 * goes to norns-home\launcher.log. the soundcard, sample rate and buffer size are in
 * noodles-device.txt beside it, written by choose-device.ps1 on the first start and by the
 * SETUP menu in Noodles, which asks for a restart with noodles-device.txt.restart.
 * arguments go on to run.ps1 and replace that. closing Noodles stops everything.
 */
#include <windows.h>
#include <conio.h>
#include <stdio.h>
#include <wchar.h>

#include "vst3/remote_protocol.h"

// where this program is, so that the plugin can start it
static void remember(void) {
    char path[MAX_PATH];
    DWORD n = GetModuleFileNameA(NULL, path, MAX_PATH);
    CreateMutexA(NULL, FALSE, SN_LAUNCHER_NAME);
    if (n > 0 && n < MAX_PATH) RegSetKeyValueA(HKEY_CURRENT_USER, SN_REG_KEY, SN_REG_VALUE, REG_SZ, path, n + 1);
}

static int fail(const wchar_t *what) {
    MessageBoxW(NULL, what, L"Noodles", MB_OK | MB_ICONWARNING);
    return 1;
}

// run a command and wait for it: in a console window of its own (to ask something), or with
// none and what it prints in `log`
static DWORD run(wchar_t *cmd, const wchar_t *dir, const wchar_t *log) {
    SECURITY_ATTRIBUTES sa = {sizeof(sa), NULL, TRUE};
    STARTUPINFOW si = {sizeof(si)};
    HANDLE out = INVALID_HANDLE_VALUE;
    if (log) {
        out = CreateFileW(log, GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (out != INVALID_HANDLE_VALUE) {
            si.dwFlags = STARTF_USESTDHANDLES;
            si.hStdOutput = si.hStdError = out;
        }
    }
    PROCESS_INFORMATION pi;
    DWORD code = 1;
    if (CreateProcessW(NULL, cmd, NULL, NULL, log != NULL, log ? CREATE_NO_WINDOW : CREATE_NEW_CONSOLE, NULL, dir, &si,
                       &pi)) {
        WaitForSingleObject(pi.hProcess, INFINITE);
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    if (out != INVALID_HANDLE_VALUE) CloseHandle(out);
    return code;
}

// the next line of f without its end and without quotes
static void next_line(FILE *f, wchar_t *line, int size) {
    if (!fgetws(line, size, f)) {
        line[0] = 0;
    }
    line[wcscspn(line, L"\r\n\"")] = 0;
}

// the repository's folder beside this program
static const wchar_t *repo = L"noodles";

// ask for the soundcard in a console window
static int choose_device(const wchar_t *dir, const wchar_t *path) {
    wchar_t pick[4096];
    swprintf(pick, 4096,
             L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File "
             L"\"%ls\\%ls\\windows\\choose-device.ps1\" -File \"%ls\"",
             dir, repo, path);
    return run(pick, dir, NULL) == 0;
}

// the run.ps1 command with what the settings file says
static void command(wchar_t *cmd, const wchar_t *script, const wchar_t *path, int argc, wchar_t **argv) {
    int n = swprintf(cmd, 4096, L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"%ls\"", script);
    if (argc > 1) {
        for (int i = 1; i < argc && n > 0; i++) {
            const wchar_t *q = wcschr(argv[i], L' ') ? L"\"" : L"";
            int m = swprintf(cmd + n, 4096 - n, L" %ls%ls%ls", q, argv[i], q);
            n = m < 0 ? -1 : n + m;
        }
        return;
    }
    wchar_t device[256] = L"", rate[32] = L"", extra[32] = L"";
    int buffer = 256, output_only = 0;
    FILE *f = _wfopen(path, L"r, ccs=UTF-8");
    if (f) {
        next_line(f, device, 256);
        next_line(f, rate, 32);
        // then, in any order and each only if wanted: "buffer N", "output-only"
        for (int i = 0; i < 2; i++) {
            next_line(f, extra, 32);
            if (!wcsncmp(extra, L"buffer ", 7) && _wtoi(extra + 7) > 0) {
                buffer = _wtoi(extra + 7);
            } else if (!wcscmp(extra, L"output-only")) {
                output_only = 1;
            }
        }
        fclose(f);
    }
    if (device[0]) n += swprintf(cmd + n, 4096 - n, L" -Device \"%ls\"", device);
    if (_wtoi(rate)) n += swprintf(cmd + n, 4096 - n, L" -Rate %d", _wtoi(rate));
    n += swprintf(cmd + n, 4096 - n, L" -Period %d", buffer);
    if (output_only) swprintf(cmd + n, 4096 - n, L" -OutputOnly");
}

int wmain(int argc, wchar_t **argv) {
    HANDLE first = CreateMutexA(NULL, FALSE, SN_LAUNCHER_NAME);
    if (first && GetLastError() == ERROR_ALREADY_EXISTS) return fail(L"Noodles is already running.");
    remember();
    wchar_t dir[MAX_PATH], script[MAX_PATH + 64], path[MAX_PATH + 64], flag[MAX_PATH + 80], log[MAX_PATH + 64];
    wchar_t cmd[4096];
    GetModuleFileNameW(NULL, dir, MAX_PATH);
    *wcsrchr(dir, L'\\') = 0;
    swprintf(script, MAX_PATH + 64, L"%ls\\%ls\\windows\\run.ps1", dir, repo);
    // a source folder that kept an earlier name
    static const wchar_t *const older[] = {L"softnorns", L"verdandi"};
    for (int i = 0; i < 2 && GetFileAttributesW(script) == INVALID_FILE_ATTRIBUTES; i++) {
        repo = older[i];
        swprintf(script, MAX_PATH + 64, L"%ls\\%ls\\windows\\run.ps1", dir, repo);
    }
    if (GetFileAttributesW(script) == INVALID_FILE_ATTRIBUTES) {
        return fail(L"Cannot find noodles\\windows\\run.ps1 beside this program.");
    }
    swprintf(path, MAX_PATH + 64, L"%ls\\noodles-device.txt", dir);
    swprintf(flag, MAX_PATH + 80, L"%ls.restart", path);
    swprintf(log, MAX_PATH + 64, L"%ls\\norns-home", dir);
    CreateDirectoryW(log, NULL);
    wcscat(log, L"\\launcher.log");
    SetEnvironmentVariableW(L"NOODLES_SETTINGS", path);
    if (argc <= 1 && GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES && !choose_device(dir, path)) {
        return fail(L"No soundcard was chosen.");
    }

    // everything started below ends when this program does
    HANDLE job = CreateJobObjectW(NULL, NULL);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit = {0};
    limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limit, sizeof(limit));
    AssignProcessToJobObject(job, GetCurrentProcess());

    for (;;) {
        DeleteFileW(flag);
        command(cmd, script, path, argc, argv);
        DWORD code = run(cmd, dir, log);
        if (GetFileAttributesW(flag) != INVALID_FILE_ATTRIBUTES) continue; // SETUP chose something
        if (!code) return 0;
        wchar_t text[MAX_PATH + 256];
        swprintf(text, MAX_PATH + 256,
                 L"Noodles did not start (see %ls).\n\nChoose the soundcard again and retry?", log);
        if (argc > 1 || MessageBoxW(NULL, text, L"Noodles", MB_YESNO | MB_ICONWARNING) != IDYES ||
            !choose_device(dir, path)) {
            return 1;
        }
    }
}
