#include "hw_norns.h"

#include <windows.h>
#include <winhttp.h>

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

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
void (*painter)(const unsigned char *level);
void (*lister)(const char *text);
std::string knobs[16]; // under lock: what each has yet to send
const DWORD KNOBS_MS = 15;

// the screen is asked for, not pushed, so it stops when Noodles does. it is printed only when it
// has changed, a character per pixel: '0' + its level
const size_t PIXELS = 128 * 64;
const char MARK[] = "NOODLES:";
const DWORD EVERY_MS = 30; // and straight after a knob or key
// (the table makes the text quickly: gsub looks each pixel up without calling lua)
const char ASK[] = "do local p=screen.peek(0,0,128,64) if p~=_noodles_p then _noodles_p=p local t={} "
                   "for i=0,15 do t[string.char(i)]=string.char(48+i) end print('NOODLES:'..p:gsub('.',t)) end end\n";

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

// hands on every whole picture in what norns has printed, and drops the rest
void pictures(std::string &got) {
    for (;;) {
        const size_t at = got.find(MARK);
        if (at == std::string::npos) {
            if (got.size() > sizeof(MARK)) got.erase(0, got.size() - sizeof(MARK)); // half a mark, perhaps
            return;
        }
        got.erase(0, at);
        const size_t start = sizeof(MARK) - 1;
        static unsigned char level[PIXELS];
        size_t n = 0;
        while (n < PIXELS && start + n < got.size() && got[start + n] >= '0' && got[start + n] <= '0' + 15) {
            level[n] = (unsigned char)(got[start + n] - '0');
            n++;
        }
        if (n < PIXELS && start + n == got.size()) return; // more to come
        if (n == PIXELS && painter) painter(level);
        got.erase(0, start + n);
    }
}

// hands on the parameter list, once all of it is here
void lists(std::string &got) {
    static const char mark[] = "NOODLESP:";
    for (;;) {
        const size_t at = got.find(mark);
        if (at == std::string::npos) {
            if (got.size() > sizeof(mark)) got.erase(0, got.size() - sizeof(mark));
            return;
        }
        got.erase(0, at);
        const size_t end = got.find('\035');
        if (end == std::string::npos) {
            if (got.size() > 200000) got.clear(); // never ending
            return;
        }
        if (lister) lister(got.substr(sizeof(mark) - 1, end - (sizeof(mark) - 1)).c_str());
        got.erase(0, end + 1);
    }
}

void *drain(void *arg) {
    Link *link = (Link *)arg;
    char buffer[2048];
    std::string got, rest; // the same bytes, searched for pictures and for lists
    DWORD n;
    WINHTTP_WEB_SOCKET_BUFFER_TYPE type;
    while (WinHttpWebSocketReceive(link->socket, buffer, sizeof(buffer), &n, &type) == NO_ERROR &&
           type != WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE) {
        got.append(buffer, n);
        rest.append(buffer, n);
        pictures(got);
        lists(rest);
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
        queue.push_front("_noodles_p=nil\n"); // the first picture comes even if it is an old one
        ULONGLONG asked = 0, turned = 0;
        // what was queued before switching off (keys let go) still goes out
        while (turn == mine && !link.closed) {
            if (state == HW_ON && GetTickCount64() - turned >= KNOBS_MS) {
                for (std::string &knob : knobs) {
                    if (knob.empty()) continue;
                    queue.push_back(knob);
                    knob.clear();
                    turned = GetTickCount64();
                }
            }
            if (state == HW_ON && GetTickCount64() - asked >= EVERY_MS) {
                queue.push_back(ASK);
                asked = GetTickCount64();
            }
            if (queue.empty()) {
                if (state != HW_ON) break;
                struct timespec until;
                clock_gettime(CLOCK_REALTIME, &until);
                until.tv_nsec += KNOBS_MS * 1000000L;
                if (until.tv_nsec >= 1000000000L) until.tv_sec++, until.tv_nsec -= 1000000000L;
                pthread_cond_timedwait(&more, &lock, &until);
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
            if (text != ASK) asked = 0; // see at once what that did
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

void hw_listen(void (*changed)(int state, bool failed), void (*screen)(const unsigned char *level),
               void (*list)(const char *text)) {
    listener = changed;
    painter = screen;
    lister = list;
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
        for (std::string &knob : knobs) knob.clear();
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

void hw_ask(const char *text) {
    pthread_mutex_lock(&lock);
    if (state == HW_ON) {
        queue.push_back(std::string(text) + "\n");
        pthread_cond_broadcast(&more);
    }
    pthread_mutex_unlock(&lock);
}

void hw_knob(int slot, const char *text) {
    pthread_mutex_lock(&lock);
    if (state == HW_ON && slot >= 0 && slot < 16) {
        knobs[slot] = std::string(text) + "\n";
        pthread_cond_broadcast(&more);
    }
    pthread_mutex_unlock(&lock);
}
