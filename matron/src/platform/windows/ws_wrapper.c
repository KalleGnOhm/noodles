/*
 * Windows version of ws-wrapper: runs a program and connects its stdin and stdout to a
 * websocket, which is how maiden talks to matron's and sclang's REPLs.
 *
 *   ws-wrapper ws://127.0.0.1:5555 program.exe [args...]
 */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include <nng/nng.h>
#include <nng/protocol/bus0/bus.h>
#include <nng/transport/ws/websocket.h>

static nng_socket sock;
static HANDLE child_in, child_out;

static void fatal(const char *what, int rv) {
    fprintf(stderr, "ws-wrapper: %s: %s\n", what, nng_strerror(rv));
    exit(1);
}

static void *to_child(void *p) {
    (void)p;
    for (;;) {
        char *buf = NULL;
        size_t n;
        DWORD done;
        if (nng_recv(sock, &buf, &n, NNG_FLAG_ALLOC) != 0) continue;
        WriteFile(child_in, buf, (DWORD)n, &done, NULL);
        nng_free(buf, n);
    }
    return NULL;
}

static void *from_child(void *p) {
    (void)p;
    char buf[4096];
    DWORD n;
    while (ReadFile(child_out, buf, sizeof(buf), &n, NULL) && n > 0) {
        fwrite(buf, 1, n, stdout);
        fflush(stdout);
        nng_send(sock, buf, n, 0);
    }
    return NULL;
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: ws-wrapper WS_URL PROGRAM [args...]\n");
        return 1;
    }

    SECURITY_ATTRIBUTES sa = {sizeof(sa), NULL, TRUE};
    HANDLE in_rd, out_wr;
    CreatePipe(&in_rd, &child_in, &sa, 0);
    CreatePipe(&child_out, &out_wr, &sa, 0);
    SetHandleInformation(child_in, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(child_out, HANDLE_FLAG_INHERIT, 0);

    char line[8192] = "";
    for (int i = 2; i < argc; i++) {
        snprintf(line + strlen(line), sizeof(line) - strlen(line), "%s\"%s\"", i > 2 ? " " : "", argv[i]);
    }

    // the program ends with this wrapper
    HANDLE job = CreateJobObjectA(NULL, NULL);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION info = {0};
    info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof(info));

    STARTUPINFOA si = {0};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = in_rd;
    si.hStdOutput = out_wr;
    si.hStdError = out_wr;
    PROCESS_INFORMATION pi;
    if (!CreateProcessA(NULL, line, NULL, NULL, TRUE, CREATE_SUSPENDED, NULL, NULL, &si, &pi)) {
        fprintf(stderr, "ws-wrapper: cannot start %s (%lu)\n", argv[2], GetLastError());
        return 1;
    }
    AssignProcessToJobObject(job, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(in_rd);
    CloseHandle(out_wr);

    nng_ws_register();
    nng_listener listener;
    int rv;
    // the websocket subprotocol maiden asks for is nng's bus
    if ((rv = nng_bus0_open(&sock)) != 0) fatal("open", rv);
    if ((rv = nng_listener_create(&listener, sock, argv[1])) != 0) fatal("listener", rv);
    nng_listener_set_bool(listener, NNG_OPT_WS_SEND_TEXT, true);
    nng_listener_set_bool(listener, NNG_OPT_WS_RECV_TEXT, true);
    if ((rv = nng_listener_start(listener, 0)) != 0) fatal(argv[1], rv);

    pthread_t a, b;
    pthread_create(&a, NULL, from_child, NULL);
    pthread_create(&b, NULL, to_child, NULL);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    return (int)code;
}
