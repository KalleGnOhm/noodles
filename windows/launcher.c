/*
 * "Start SoftNorns.exe": double-click instead of typing the run.ps1 command. it lives in the
 * folder that holds the repository (verdandi\). the soundcard and sample rate are in
 * softnorns-device.txt beside it, which choose-device.ps1 writes: on the first start, and when a
 * key is pressed in the first seconds of a later one. arguments go on to run.ps1 and replace
 * that. closing this window stops everything that was started.
 */
#include <windows.h>
#include <conio.h>
#include <stdio.h>
#include <wchar.h>

static int fail(const wchar_t *what) {
    wprintf(L"\n%ls\npress Enter to close.\n", what);
    getwchar();
    return 1;
}

// run a command in this console and wait for it
static DWORD run(wchar_t *cmd, const wchar_t *dir) {
    STARTUPINFOW si = {sizeof(si)};
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(NULL, cmd, NULL, NULL, TRUE, 0, NULL, dir, &si, &pi)) {
        return 1;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return code;
}

// the next line of f without its end and without quotes
static void next_line(FILE *f, wchar_t *line, int size) {
    if (!fgetws(line, size, f)) {
        line[0] = 0;
    }
    line[wcscspn(line, L"\r\n\"")] = 0;
}

// whether a key is pressed within `ms`, in a real console
static int key_within(int ms) {
    DWORD mode;
    if (!GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &mode)) {
        return 0;
    }
    for (; ms > 0; ms -= 50) {
        if (_kbhit()) {
            while (_kbhit()) {
                _getwch();
            }
            return 1;
        }
        Sleep(50);
    }
    return 0;
}

int wmain(int argc, wchar_t **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    wchar_t dir[MAX_PATH], script[MAX_PATH + 64], cmd[4096], device[256] = L"";
    GetModuleFileNameW(NULL, dir, MAX_PATH);
    *wcsrchr(dir, L'\\') = 0;
    swprintf(script, MAX_PATH + 64, L"%ls\\verdandi\\windows\\run.ps1", dir);
    if (GetFileAttributesW(script) == INVALID_FILE_ATTRIBUTES) {
        return fail(L"cannot find verdandi\\windows\\run.ps1 beside this program.");
    }
    int n = swprintf(cmd, 4096, L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"%ls\"", script);
    if (argc > 1) {
        for (int i = 1; i < argc && n > 0; i++) {
            const wchar_t *q = wcschr(argv[i], L' ') ? L"\"" : L"";
            int m = swprintf(cmd + n, 4096 - n, L" %ls%ls%ls", q, argv[i], q);
            n = m < 0 ? -1 : n + m;
        }
    } else {
        wchar_t path[MAX_PATH + 64], rate[32] = L"", extra[32] = L"";
        int buffer = 256, output_only = 0;
        swprintf(path, MAX_PATH + 64, L"%ls\\softnorns-device.txt", dir);
        int choose = GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES;
        for (int again = 0; again < 2; again++) {
            if (choose) {
                wchar_t pick[4096];
                swprintf(pick, 4096,
                         L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File "
                         L"\"%ls\\verdandi\\windows\\choose-device.ps1\" -File \"%ls\"",
                         dir, path);
                if (run(pick, dir)) {
                    return fail(L"no soundcard was chosen.");
                }
            }
            device[0] = rate[0] = 0;
            buffer = 256;
            output_only = 0;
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
            if (choose) {
                break;
            }
            wprintf(L"soundcard: %ls, %ls Hz, buffer %d\npress any key within 3 seconds to change it ...\n",
                    device[0] ? device : L"the system's default", rate[0] ? rate : L"44100", buffer);
            choose = key_within(3000);
            if (!choose) {
                break;
            }
        }
        if (device[0]) {
            n += swprintf(cmd + n, 4096 - n, L" -Device \"%ls\"", device);
        }
        if (_wtoi(rate)) {
            n += swprintf(cmd + n, 4096 - n, L" -Rate %d", _wtoi(rate));
        }
        n += swprintf(cmd + n, 4096 - n, L" -Period %d", buffer);
        if (output_only) {
            n += swprintf(cmd + n, 4096 - n, L" -OutputOnly");
        }
    }

    // everything started below ends when this program does, also by closing the window
    HANDLE job = CreateJobObjectW(NULL, NULL);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit = {0};
    limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limit, sizeof(limit));
    AssignProcessToJobObject(job, GetCurrentProcess());

    SetConsoleTitleW(L"SoftNorns");
    wprintf(L"starting SoftNorns%ls%ls ...\nto stop, close the norns window or this one.\n\n",
            device[0] ? L" on " : L"", device);
    return run(cmd, dir) ? fail(L"SoftNorns did not run, see the message above.") : 0;
}
