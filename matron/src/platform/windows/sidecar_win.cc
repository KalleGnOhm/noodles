/*
 * Windows stand-in for norns/sidecar.cpp. There is no fork, so no helper process: shell
 * commands run through MSYS2's bash (NORNS_SH), one at a time, as on the device. The
 * command goes through an environment variable so Windows quoting never touches it.
 */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include <deque>
#include <string>

#include "sidecar.h"

static pthread_mutex_t run_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t queue_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t queue_cond = PTHREAD_COND_INITIALIZER;

struct request {
    std::string cmd;
    uint32_t timeout_ms;
    void *ctx;
    sidecar_chunk_cb_t on_chunk;
    sidecar_done_cb_t on_done;
};

static std::deque<request> &queue = *new std::deque<request>();

#define OUTPUT_CAP (1024 * 1024)

static void run(const request &r) {
    sidecar_status_t status = {SIDECAR_CMD_FAILED, false, 127, "could not start the shell"};
    const char *sh = getenv("NORNS_SH");
    std::string line = std::string("\"") + (sh ? sh : "C:/msys64/usr/bin/bash.exe") +
                       "\" -c \"export PATH=/usr/bin:$PATH; eval \\\"$NORNS_CMD\\\"\"";

    pthread_mutex_lock(&run_lock);
    SECURITY_ATTRIBUTES sa = {sizeof(sa), NULL, TRUE};
    HANDLE rd = NULL, wr = NULL;
    if (CreatePipe(&rd, &wr, &sa, 0)) {
        SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
        HANDLE nul = CreateFileA("NUL", GENERIC_READ, 0, &sa, OPEN_EXISTING, 0, NULL);
        STARTUPINFOA si = {};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = nul;
        si.hStdOutput = wr;
        si.hStdError = wr;
        PROCESS_INFORMATION pi = {};
        // the job takes the command's own children with it when it is stopped
        HANDLE job = CreateJobObjectA(NULL, NULL);
        SetEnvironmentVariableA("NORNS_CMD", r.cmd.c_str());
        BOOL ok = CreateProcessA(NULL, &line[0], NULL, NULL, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, NULL, NULL,
                                 &si, &pi);
        CloseHandle(wr);
        CloseHandle(nul);
        if (ok) {
            AssignProcessToJobObject(job, pi.hProcess);
            ResumeThread(pi.hThread);
            char buf[4096];
            size_t total = 0;
            ULONGLONG last = GetTickCount64();
            const char *stopped = NULL;
            for (;;) {
                DWORD avail = 0, n = 0;
                if (!PeekNamedPipe(rd, NULL, 0, NULL, &avail, NULL)) {
                    break;
                }
                if (avail > 0) {
                    if (!ReadFile(rd, buf, sizeof(buf), &n, NULL) || n == 0) {
                        break;
                    }
                    total += n;
                    if (total > OUTPUT_CAP) {
                        stopped = "output cap exceeded";
                        break;
                    }
                    if (r.on_chunk) {
                        r.on_chunk(r.ctx, buf, n);
                    }
                    last = GetTickCount64();
                } else if (r.timeout_ms && GetTickCount64() - last > r.timeout_ms) {
                    stopped = "command went quiet";
                    break;
                } else {
                    Sleep(2);
                }
            }
            if (stopped) {
                TerminateJobObject(job, 1);
                status.err = stopped;
            } else {
                DWORD code = 1;
                WaitForSingleObject(pi.hProcess, INFINITE);
                GetExitCodeProcess(pi.hProcess, &code);
                status.code = (int)code;
                status.result = code == 0 ? SIDECAR_OK : SIDECAR_CMD_FAILED;
                status.err = code == 0 ? NULL : "command failed";
            }
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
        CloseHandle(job);
        CloseHandle(rd);
    }
    pthread_mutex_unlock(&run_lock);
    if (r.on_done) {
        r.on_done(r.cmd.c_str(), r.ctx, &status);
    }
}

static void *worker(void *) {
    for (;;) {
        pthread_mutex_lock(&queue_lock);
        while (queue.empty()) {
            pthread_cond_wait(&queue_cond, &queue_lock);
        }
        request r = queue.front();
        queue.pop_front();
        pthread_mutex_unlock(&queue_lock);
        run(r);
    }
    return NULL;
}

int sidecar_client_init() {
    pthread_t t;
    return pthread_create(&t, NULL, worker, NULL);
}

void sidecar_client_cleanup() {
}

void sidecar_client_cmd(const char *cmd, uint32_t timeout_ms, void *ctx, sidecar_chunk_cb_t on_chunk,
                        sidecar_done_cb_t on_done) {
    run({cmd, timeout_ms, ctx, on_chunk, on_done});
}

bool sidecar_client_cmd_async(const char *cmd, uint32_t timeout_ms, void *ctx, sidecar_chunk_cb_t on_chunk,
                              sidecar_done_cb_t on_done) {
    pthread_mutex_lock(&queue_lock);
    queue.push_back({cmd, timeout_ms, ctx, on_chunk, on_done});
    pthread_cond_signal(&queue_cond);
    pthread_mutex_unlock(&queue_lock);
    return true;
}

bool sidecar_client_detach_async(const char *cmd, const char *, void *ctx, sidecar_done_cb_t on_done) {
    return sidecar_client_cmd_async(cmd, SIDECAR_CMD_TIMEOUT_DEFAULT_MS, ctx, NULL, on_done);
}
