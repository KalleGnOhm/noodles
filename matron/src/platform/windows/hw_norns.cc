#include "hw_norns.h"

#include <windows.h>
#include <winhttp.h>

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <deque>
#include <map>
#include <set>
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
std::string knobs[22]; // under lock: what each of the 16 knobs and 6 X/Y slots has yet to send
const DWORD KNOBS_MS = 15;
std::map<int, std::string> moves; // MIDI that keeps changing: under lock, the newest of each
std::set<int> sounding;           // under lock: notes on over there, channel * 128 + note

// the screen is asked for, not pushed, so it stops when Noodles does. it is printed only when it
// has changed, a character per pixel: '0' + its level
const size_t PIXELS = 128 * 64;
const char MARK[] = "NOODLES:";
const DWORD EVERY_MS = 30; // and straight after a knob or key
// (the table makes the text quickly: gsub looks each pixel up without calling lua)
const char ASK[] = "do local p=screen.peek(0,0,128,64) if p~=_noodles_p then _noodles_p=p local t={} "
                   "for i=0,15 do t[string.char(i)]=string.char(48+i) end print('NOODLES:'..p:gsub('.',t)) end "
                   "local q=_menu.mode and _menu.panel or 0 if q~=_noodles_q then _noodles_q=q print('NOODLEM:'..q) end end\n";

// the lua that stands in for a grid and an arc, sent as one line (so: no comments in it)
const char SIM[] = R"lua(
if not _noodles_sim then
  local S = {g = {}, a = {}, G = {}, A = {}}
  _noodles_sim = S
  for i = 1, 128 do S.g[i] = 0 end
  for i = 1, 256 do S.a[i] = 0 end
  local function lv(old, v, rel)
    v = math.floor(rel and old + v or v)
    return v < 0 and 0 or v > 15 and 15 or v
  end
  local function hex(t)
    local o = {}
    for i = 1, #t do o[i] = string.format("%x", t[i]) end
    return table.concat(o)
  end
  function S.gp(force)
    local s = hex(S.g)
    if force or s ~= S.gs then S.gs = s print("NOODLEG:" .. s) end
  end
  function S.ap(force)
    local s = hex(S.a)
    if force or s ~= S.as then S.as = s print("NOODLEA:" .. s) end
  end
  local G, A = grid.vports[1], arc.vports[1]
  for _, k in ipairs{"led", "all", "refresh"} do S.G[k], S.A[k] = G[k], A[k] end
  S.A.segment = A.segment
  G.led = function(self, x, y, v, rel)
    local c, r = math.floor(x), math.floor(y)
    if c >= 1 and c <= 16 and r >= 1 and r <= 8 then
      local i = (r - 1) * 16 + c
      S.g[i] = lv(S.g[i], v, rel)
    end
    S.G.led(self, x, y, v, rel)
  end
  G.all = function(self, v, rel)
    for i = 1, 128 do S.g[i] = lv(S.g[i], v, rel) end
    S.G.all(self, v, rel)
  end
  G.refresh = function(self) S.gp() S.G.refresh(self) end
  local function ring(n, x, v, rel)
    if n >= 1 and n <= 4 then
      local i = (math.floor(n) - 1) * 64 + (math.floor(x) - 1) % 64 + 1
      S.a[i] = lv(S.a[i], v, rel)
    end
  end
  A.led = function(self, n, x, v, rel) ring(n, x, v, rel) S.A.led(self, n, x, v, rel) end
  A.all = function(self, v, rel)
    for i = 1, 256 do S.a[i] = lv(S.a[i], v, rel) end
    S.A.all(self, v, rel)
  end
  A.segment = function(self, n, from, to, level, rel)
    arc.segment({led = function(_, r, x, v, rl) ring(r, x, v, rl) end}, n, from, to, level, rel)
    S.A.segment(self, n, from, to, level, rel)
  end
  A.refresh = function(self) S.ap() S.A.refresh(self) end
end
do
  local S, G, A = _noodles_sim, grid.vports[1], arc.vports[1]
  local function no() end
  if not G.device then
    S.gd = {led = no, all = no, refresh = no, rotation = no, intensity = no, tilt_enable = no, cols = 16, rows = 8}
    G.device, G.cols, G.rows = S.gd, 16, 8
  end
  if not A.device then
    S.ad = {led = no, all = no, refresh = no, segment = no, intensity = no}
    A.device = S.ad
  end
end
_noodles_sim.gp(true)
_noodles_sim.ap(true)
)lua";

const char UNSIM[] = R"lua(
if _noodles_sim then
  local S, G, A = _noodles_sim, grid.vports[1], arc.vports[1]
  for k, f in pairs(S.G) do G[k] = f end
  for k, f in pairs(S.A) do A[k] = f end
  if S.gd and G.device == S.gd then G.device, G.cols, G.rows = nil, 0, 0 end
  if S.ad and A.device == S.ad then A.device = nil end
  _noodles_sim = nil
end
)lua";

std::string one_line(const char *lua) {
    std::string s(lua);
    for (char &ch : s) {
        if (ch == '\n') ch = ' ';
    }
    return s + "\n";
}

// under lock
bool sim_there;
bool grid_down[128];
uint8_t grid_lights[128], arc_lights[256];
void (*grid_news)(void);
void (*arc_news)(void);
uint8_t shown_page; // under lock
void (*page_news)(void);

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

// MIDI as the script there gets it from port 1, with the menu's mappings
std::string midi_line(int status, int d1, int d2) {
    char text[160];
    const int kind = status & 0xf0;
    char bytes[32];
    if (kind == 0xc0 || kind == 0xd0) snprintf(bytes, sizeof(bytes), "%d,%d", status, d1);
    else snprintf(bytes, sizeof(bytes), "%d,%d,%d", status, d1, d2);
    snprintf(text, sizeof(text),
             "do local d={%s} local f=midi.vports[1].event if f then f(d) end norns.menu_midi_event(d,1) end\n", bytes);
    return text;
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

// the lights the stand-in printed: the mark, then a hex digit for each
void lights(std::string &got, const char *mark, size_t count, uint8_t *to, void (*news)(void)) {
    const size_t start = strlen(mark);
    for (;;) {
        const size_t at = got.find(mark);
        if (at == std::string::npos) {
            if (got.size() > start) got.erase(0, got.size() - start);
            return;
        }
        got.erase(0, at);
        uint8_t level[256];
        size_t n = 0;
        for (; n < count && start + n < got.size(); n++) {
            const char h = got[start + n];
            if (h >= '0' && h <= '9') level[n] = (uint8_t)(h - '0');
            else if (h >= 'a' && h <= 'f') level[n] = (uint8_t)(h - 'a' + 10);
            else break;
        }
        if (n < count && start + n == got.size()) return; // more to come
        if (n == count) {
            pthread_mutex_lock(&lock);
            memcpy(to, level, count);
            pthread_mutex_unlock(&lock);
            if (news) news();
        }
        got.erase(0, start + n);
    }
}

void *drain(void *arg) {
    Link *link = (Link *)arg;
    char buffer[2048];
    std::string got, rest, keys, rings, menu; // the same bytes, each searched for its own
    DWORD n;
    WINHTTP_WEB_SOCKET_BUFFER_TYPE type;
    while (WinHttpWebSocketReceive(link->socket, buffer, sizeof(buffer), &n, &type) == NO_ERROR &&
           type != WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE) {
        got.append(buffer, n);
        rest.append(buffer, n);
        pictures(got);
        lists(rest);
        keys.append(buffer, n);
        rings.append(buffer, n);
        menu.append(buffer, n);
        lights(menu, "NOODLEM:", 1, &shown_page, page_news);
        lights(keys, "NOODLEG:", 128, grid_lights, grid_news);
        lights(rings, "NOODLEA:", 256, arc_lights, arc_news);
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
        queue.push_front("_noodles_p=nil _noodles_q=nil\n"); // the first picture comes even if it is an old one
        ULONGLONG asked = 0, turned = 0;
        // what was queued before switching off (keys let go) still goes out
        while (turn == mine && !link.closed) {
            if (state == HW_ON && GetTickCount64() - turned >= KNOBS_MS) {
                for (auto &move : moves) queue.push_back(move.second), turned = GetTickCount64();
                moves.clear();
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
        sim_there = false;
        moves.clear();
        sounding.clear();
        for (bool &d : grid_down) d = false;
        memset(grid_lights, 0, sizeof(grid_lights));
        memset(arc_lights, 0, sizeof(arc_lights));
        shown_page = 0;
        pthread_t thread;
        if (pthread_create(&thread, NULL, run, (void *)(uintptr_t)turn) == 0) pthread_detach(thread);
        else state = HW_OFF;
    } else {
        // no key stays down over there
        for (int n = 1; n <= 3; n++) {
            if (held[n]) line("_norns.key(%d, %d)\n", n, 0);
            held[n] = false;
        }
        for (int i = 0; i < 128; i++) {
            if (grid_down[i]) line("local k=grid.vports[1].key if k then k(%d, %d, 0) end\n", i % 16 + 1, i / 16 + 1);
            grid_down[i] = false;
        }
        for (int note : sounding) queue.push_back(midi_line(0x80 | note / 128, note % 128, 0));
        sounding.clear();
        if (sim_there) queue.push_back(one_line(UNSIM));
        sim_there = false;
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

void hw_midi(int status, int d1, int d2) {
    const int kind = status & 0xf0, channel = status & 0x0f;
    if (kind < 0x80 || kind > 0xe0) return;
    pthread_mutex_lock(&lock);
    if (state == HW_ON) {
        if (kind == 0x80 || kind == 0x90 || kind == 0xc0) {
            if (kind == 0x90 && d2 > 0) sounding.insert(channel * 128 + d1);
            else if (kind != 0xc0) sounding.erase(channel * 128 + d1);
            queue.push_back(midi_line(status, d1, d2));
        } else {
            const int which = kind == 0xb0 || kind == 0xa0 ? d1 : 0;
            moves[status * 128 + which] = midi_line(status, d1, d2);
        }
        pthread_cond_broadcast(&more);
    }
    pthread_mutex_unlock(&lock);
}

void hw_page(int n) {
    pthread_mutex_lock(&lock);
    // as the buttons here (lua/core/menu.lua _norns.window_button), with calls every norns has.
    // too long for line()'s buffer
    if (state == HW_ON && n >= 1 && n <= 4) {
        queue.push_back("do local n,M=" + std::to_string(n) +
                        ",_menu if M.mode and M.page==M.panels[n] and not M.locked then M.set_mode(false) "
                        "else if not M.mode then M.set_mode(true) end M.panel=n M.set_page(M.panels[n]) end end\n");
        pthread_cond_broadcast(&more);
    }
    pthread_mutex_unlock(&lock);
}

int hw_page_read(void) {
    pthread_mutex_lock(&lock);
    const int n = shown_page;
    pthread_mutex_unlock(&lock);
    return n;
}

void hw_page_listen(void (*changed)(void)) {
    page_news = changed;
}

void hw_knob(int slot, const char *text) {
    pthread_mutex_lock(&lock);
    if (state == HW_ON && slot >= 0 && slot < 22) {
        knobs[slot] = std::string(text) + "\n";
        pthread_cond_broadcast(&more);
    }
    pthread_mutex_unlock(&lock);
}

void hw_sim_listen(void (*grid)(void), void (*arc)(void)) {
    grid_news = grid;
    arc_news = arc;
}

void hw_sim(void) {
    pthread_mutex_lock(&lock);
    // once a connection: every print it answers with redraws the grid, which asks again
    if (state == HW_ON && !sim_there) {
        sim_there = true;
        queue.push_back(one_line(SIM));
        pthread_cond_broadcast(&more);
    }
    pthread_mutex_unlock(&lock);
}

void hw_grid_read(uint8_t level[16][16]) {
    pthread_mutex_lock(&lock);
    memset(level, 0, 16 * 16);
    for (int i = 0; i < 128; i++) level[i / 16][i % 16] = grid_lights[i];
    pthread_mutex_unlock(&lock);
}

void hw_arc_read(uint8_t level[4][64]) {
    pthread_mutex_lock(&lock);
    memcpy(level, arc_lights, sizeof(arc_lights));
    pthread_mutex_unlock(&lock);
}

void hw_grid_key(int x, int y, int z) {
    pthread_mutex_lock(&lock);
    if (state == HW_ON && x >= 0 && x < 16 && y >= 0 && y < 8) {
        grid_down[y * 16 + x] = z != 0;
        char text[120];
        snprintf(text, sizeof(text), "local k=grid.vports[1].key if k then k(%d, %d, %d) end\n", x + 1, y + 1, z != 0);
        queue.push_back(text);
        pthread_cond_broadcast(&more);
    }
    pthread_mutex_unlock(&lock);
}

void hw_arc_turn(int ring, int delta) {
    pthread_mutex_lock(&lock);
    if (state == HW_ON) line("local f=arc.vports[1].delta if f then f(%d, %d) end\n", ring + 1, delta);
    pthread_mutex_unlock(&lock);
}

void hw_arc_key(int ring, int z) {
    pthread_mutex_lock(&lock);
    if (state == HW_ON) line("local f=arc.vports[1].key if f then f(%d, %d) end\n", ring + 1, z != 0);
    pthread_mutex_unlock(&lock);
}
