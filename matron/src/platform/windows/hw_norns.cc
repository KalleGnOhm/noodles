#include "hw_norns.h"

#include <windows.h>
#include <winhttp.h>

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

#include <deque>
#include <string>

namespace {

pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t more = PTHREAD_COND_INITIALIZER;
std::deque<std::string> queue;
int state = HW_OFF;
unsigned turn = 0; // counts the switchings on: a thread of an older one gives up
bool held[4];
void (*listener)(int state, bool failed);

void tell(int now, bool failed) {
    if (listener) listener(now, failed);
}

// under lock
void line(const char *format, int a, int b) {
    char text[160];
    snprintf(text, sizeof(text), format, a, b);
    queue.push_back(text);
    pthread_cond_broadcast(&more);
}

HINTERNET open_socket(HINTERNET *session, HINTERNET *connection) {
    const wchar_t *host = _wgetenv(L"NOODLES_NORNS_HOST");
    *session = WinHttpOpen(L"Noodles", WINHTTP_ACCESS_TYPE_NO_PROXY, NULL, NULL, 0);
    if (!*session) return NULL;
    WinHttpSetTimeouts(*session, 8000, 8000, 4000, 4000);
    *connection = WinHttpConnect(*session, host ? host : L"norns.local", 5555, 0);
    if (!*connection) return NULL;
    HINTERNET request = WinHttpOpenRequest(*connection, L"GET", L"/", NULL, NULL, NULL, 0);
    if (!request) return NULL;
    HINTERNET socket = NULL;
    if (WinHttpSetOption(request, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, NULL, 0) &&
        WinHttpSendRequest(request, L"Sec-WebSocket-Protocol: bus.sp.nanomsg.org\r\n", (DWORD)-1, NULL, 0, 0, 0) &&
        WinHttpReceiveResponse(request, NULL)) {
        socket = WinHttpWebSocketCompleteUpgrade(request, 0);
    }
    WinHttpCloseHandle(request);
    if (socket) {
        // what norns prints is read and dropped, however long it stays quiet
        DWORD never = 0;
        WinHttpSetOption(socket, WINHTTP_OPTION_RECEIVE_TIMEOUT, &never, sizeof(never));
    }
    return socket;
}

struct Link {
    HINTERNET socket;
    unsigned turn;
    volatile bool closed;
};

void *drain(void *arg) {
    Link *link = (Link *)arg;
    char buffer[2048];
    DWORD n;
    WINHTTP_WEB_SOCKET_BUFFER_TYPE type;
    while (WinHttpWebSocketReceive(link->socket, buffer, sizeof(buffer), &n, &type) == NO_ERROR &&
           type != WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE) {
    }
    pthread_mutex_lock(&lock);
    link->closed = true;
    pthread_cond_broadcast(&more);
    pthread_mutex_unlock(&lock);
    return NULL;
}

void *run(void *arg) {
    const unsigned mine = (unsigned)(uintptr_t)arg;
    HINTERNET session = NULL, connection = NULL;
    Link link = {open_socket(&session, &connection), mine, false};
    bool failed = link.socket == NULL;

    pthread_mutex_lock(&lock);
    if (!failed && turn == mine && state == HW_CONNECTING) {
        state = HW_ON;
        pthread_mutex_unlock(&lock);
        tell(HW_ON, false);
        pthread_t reader;
        const bool reading = pthread_create(&reader, NULL, drain, &link) == 0;
        pthread_mutex_lock(&lock);
        // what was queued before switching off (keys let go) still goes out
        while (turn == mine && !link.closed) {
            if (queue.empty()) {
                if (state != HW_ON) break;
                pthread_cond_wait(&more, &lock);
                continue;
            }
            std::string text = queue.front();
            queue.pop_front();
            pthread_mutex_unlock(&lock);
            const DWORD error = WinHttpWebSocketSend(link.socket, WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE,
                                                     (void *)text.data(), (DWORD)text.size());
            pthread_mutex_lock(&lock);
            if (error != NO_ERROR) {
                link.closed = true;
            }
        }
        failed = link.closed && turn == mine && state == HW_ON;
        pthread_mutex_unlock(&lock);
        WinHttpWebSocketShutdown(link.socket, WINHTTP_WEB_SOCKET_SUCCESS_CLOSE_STATUS, NULL, 0);
        WinHttpCloseHandle(link.socket); // ends the read
        if (reading) pthread_join(reader, NULL);
        pthread_mutex_lock(&lock);
    } else if (link.socket) {
        WinHttpCloseHandle(link.socket);
    }
    const bool gone = failed && turn == mine && state != HW_OFF;
    if (gone) {
        state = HW_OFF;
        queue.clear();
    }
    pthread_mutex_unlock(&lock);
    if (connection) WinHttpCloseHandle(connection);
    if (session) WinHttpCloseHandle(session);
    if (gone) tell(HW_OFF, true);
    return NULL;
}

} // namespace

void hw_listen(void (*changed)(int state, bool failed)) {
    listener = changed;
}

int hw_state(void) {
    pthread_mutex_lock(&lock);
    const int now = state;
    pthread_mutex_unlock(&lock);
    return now;
}

void hw_switch(bool on) {
    pthread_mutex_lock(&lock);
    if (on == (state != HW_OFF)) {
        pthread_mutex_unlock(&lock);
        return;
    }
    if (on) {
        state = HW_CONNECTING;
        turn++;
        queue.clear();
        for (bool &h : held) h = false;
        pthread_t thread;
        if (pthread_create(&thread, NULL, run, (void *)(uintptr_t)turn) == 0) pthread_detach(thread);
        else state = HW_OFF;
    } else {
        // no key stays down over there
        for (int n = 1; n <= 3; n++) {
            if (held[n]) line("_norns.key(%d, %d)\n", n, 0);
            held[n] = false;
        }
        state = HW_OFF;
        pthread_cond_broadcast(&more);
    }
    const int now = state;
    pthread_mutex_unlock(&lock);
    tell(now, false);
}

void hw_key(int n, int z) {
    pthread_mutex_lock(&lock);
    if (state == HW_ON && n >= 1 && n <= 3) {
        held[n] = z != 0;
        line("_norns.key(%d, %d)\n", n, z != 0);
    }
    pthread_mutex_unlock(&lock);
}

void hw_enc(int n, int delta) {
    pthread_mutex_lock(&lock);
    if (state == HW_ON && n >= 1 && n <= 3) line("_norns.enc(%d, %d)\n", n, delta);
    pthread_mutex_unlock(&lock);
}

void hw_nudge(int n, int delta) {
    pthread_mutex_lock(&lock);
    // past the knob's sensitivity; only calls that every norns has
    if (state == HW_ON && n >= 1 && n <= 3) {
        line("if norns.encoders.callback then norns.encoders.callback(%d, %d) end screen.ping()\n", n, delta);
    }
    pthread_mutex_unlock(&lock);
}
