// -*- c++ -*-
// device_midi_winmm.inc
//
// WinMM backend for device_midi.cc on Windows. included in place of the ALSA functions
// so the byte parser above (running status, sysex chunks, midi clock) stays shared.
//
// device paths are "winmm:<n>:<port name>", where <n> counts ports sharing a name. an input
// and an output with the same name and <n> make one device.
// input: the WinMM callback queues raw bytes; dev_midi_start takes them off the queue on the
// device thread, like snd_rawmidi_read on linux.
// Windows has no virtual MIDI ports of its own. norns' "virtual" port receives the MIDI of
// a DAW running the plugin, which the bridge sends by UDP (macos/auv3/auv3_bridge.c); what
// is sent to it goes nowhere. a loopback driver's ports show up as ordinary devices.

#include "platform/windows/midi_ports.h"

#include <vector>

// bridge_protocol.h NB_MIDI_PORT
#define DAW_MIDI_PORT 10201
// bridge_protocol.h NB_MIDI_OUT_PORT
#define DAW_MIDI_OUT_PORT 10203

#define MIDI_QUEUE_SIZE 4096
#define SYSEX_SIZE 1024
#define SYSEX_BUFFERS 4
#define SYSEX_OUT_MAX 65536
#define OUT_QUEUE_SIZE 131072

struct winmm_port {
    HMIDIIN in;
    HMIDIOUT out;
    pthread_mutex_t lock;
    pthread_cond_t cond;
    uint8_t queue[MIDI_QUEUE_SIZE];
    size_t head, count;
    volatile bool closing;
    MIDIHDR hdr[SYSEX_BUFFERS];
    char sysex[SYSEX_BUFFERS][SYSEX_SIZE];
    // output: sysex and running status may span calls to dev_midi_send
    uint8_t out_sysex[SYSEX_OUT_MAX];
    size_t out_sysex_len;
    uint8_t out_status;
    uint8_t out_msg[3];
    size_t out_pos;
    // a send can block in the driver and never return, so each output has its own thread
    pthread_t out_thread;
    pthread_cond_t out_cond;
    HANDLE out_done; // set when that thread has left
    uint8_t out_queue[OUT_QUEUE_SIZE];
    size_t out_head, out_count;
    bool out_full;
    char name[64];
};

// every port that is open, so that all can be closed before Noodles leaves
static std::vector<struct winmm_port *> open_ports;
static pthread_mutex_t ports_lock = PTHREAD_MUTEX_INITIALIZER;

static void winmm_write(struct winmm_port *p, const uint8_t *data, size_t n);

static void *winmm_out_thread(void *arg) {
    struct winmm_port *p = (struct winmm_port *)arg;
    uint8_t chunk[256];
    pthread_mutex_lock(&p->lock);
    while (!p->closing) {
        if (p->out_count == 0) {
            pthread_cond_wait(&p->out_cond, &p->lock);
            continue;
        }
        size_t n = 0;
        while (p->out_count > 0 && n < sizeof(chunk)) {
            chunk[n++] = p->out_queue[p->out_head];
            p->out_head = (p->out_head + 1) % OUT_QUEUE_SIZE;
            p->out_count--;
        }
        pthread_mutex_unlock(&p->lock);
        winmm_write(p, chunk, n);
        pthread_mutex_lock(&p->lock);
    }
    pthread_mutex_unlock(&p->lock);
    SetEvent(p->out_done);
    return NULL;
}

static void winmm_queue(struct winmm_port *p, const uint8_t *data, size_t n) {
    pthread_mutex_lock(&p->lock);
    if (p->count + n > MIDI_QUEUE_SIZE) {
        fprintf(stderr, "dev_midi: input overrun, dropped %u bytes\n", (unsigned)n);
    } else {
        for (size_t i = 0; i < n; i++) {
            p->queue[(p->head + p->count++) % MIDI_QUEUE_SIZE] = data[i];
        }
        pthread_cond_signal(&p->cond);
    }
    pthread_mutex_unlock(&p->lock);
}

static void CALLBACK winmm_in(HMIDIIN in, UINT msg, DWORD_PTR user, DWORD_PTR a, DWORD_PTR) {
    struct winmm_port *p = (struct winmm_port *)user;
    if (msg == MIM_DATA) {
        uint8_t data[3] = {(uint8_t)(a & 0xff), (uint8_t)((a >> 8) & 0xff), (uint8_t)((a >> 16) & 0xff)};
        winmm_queue(p, data, midi_msg_len(data[0]));
    } else if (msg == MIM_LONGDATA) {
        MIDIHDR *h = (MIDIHDR *)a;
        if (h->dwBytesRecorded > 0) {
            winmm_queue(p, (const uint8_t *)h->lpData, h->dwBytesRecorded);
            if (!p->closing) {
                midiInAddBuffer(in, h, sizeof(*h));
            }
        }
    }
}

static void winmm_open_in(struct winmm_port *p, UINT index, const char *name) {
    MMRESULT err = midiInOpen(&p->in, index, (DWORD_PTR)winmm_in, (DWORD_PTR)p, CALLBACK_FUNCTION);
    if (err != MMSYSERR_NOERROR) {
        fprintf(stderr, "dev_midi: cannot open input %s (error %u; in use by another program?)\n", name,
                (unsigned)err);
        p->in = NULL;
        return;
    }
    for (int i = 0; i < SYSEX_BUFFERS; i++) {
        p->hdr[i].lpData = p->sysex[i];
        p->hdr[i].dwBufferLength = SYSEX_SIZE;
        if (midiInPrepareHeader(p->in, &p->hdr[i], sizeof(MIDIHDR)) == MMSYSERR_NOERROR) {
            midiInAddBuffer(p->in, &p->hdr[i], sizeof(MIDIHDR));
        }
    }
    midiInStart(p->in);
}

static struct winmm_port *keys_port;
static pthread_mutex_t keys_lock = PTHREAD_MUTEX_INITIALIZER;

void noodles_keys_send(const unsigned char *data, unsigned n) {
    pthread_mutex_lock(&keys_lock);
    if (keys_port != NULL) {
        winmm_queue(keys_port, data, n);
    }
    pthread_mutex_unlock(&keys_lock);
}

unsigned int dev_midi_port_count(const char *path) {
    int in, out;
    if (strcmp(path, KEYS_MIDI_PATH) == 0) {
        return 1;
    }
    return midi_port_find(path, &in, &out) ? 1 : 0;
}

int dev_midi_init(void *self, unsigned int, bool) {
    struct dev_midi *midi = (struct dev_midi *)self;
    struct dev_common *base = (struct dev_common *)self;

    int in = -1, out = -1;
    bool keys = strcmp(base->path, KEYS_MIDI_PATH) == 0;
    if (!keys && !midi_port_find(base->path, &in, &out)) {
        return -1;
    }
    struct winmm_port *p = (struct winmm_port *)calloc(1, sizeof(*p));
    if (p == NULL) {
        return -1;
    }
    pthread_mutex_init(&p->lock, NULL);
    pthread_cond_init(&p->cond, NULL);
    pthread_cond_init(&p->out_cond, NULL);
    midi->port = p;
    snprintf(p->name, sizeof(p->name), "%s", base->name);

    if (in >= 0) {
        winmm_open_in(p, (UINT)in, base->name);
    }
    if (out >= 0 && midiOutOpen(&p->out, (UINT)out, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
        fprintf(stderr, "dev_midi: cannot open output %s (in use by another program?)\n", base->name);
        p->out = NULL;
    }
    if (p->out != NULL) {
        p->out_done = CreateEventA(NULL, TRUE, FALSE, NULL);
        pthread_create(&p->out_thread, NULL, winmm_out_thread, p);
        pthread_detach(p->out_thread);
    }
    pthread_mutex_lock(&ports_lock);
    open_ports.push_back(p);
    pthread_mutex_unlock(&ports_lock);
    if (keys) {
        pthread_mutex_lock(&keys_lock);
        keys_port = p;
        pthread_mutex_unlock(&keys_lock);
        base->start = &dev_midi_start;
        base->deinit = &dev_midi_deinit;
        midi->clock_enabled = true;
        return 0;
    }
    if (p->in == NULL && p->out == NULL) {
        dev_midi_deinit(self);
        return -1;
    }
    fprintf(stderr, "dev_midi: opened %s (%s)\n", base->name,
            p->in == NULL ? "output only" : (p->out == NULL ? "input only" : "in and out"));

    base->start = p->in != NULL ? &dev_midi_start : NULL;
    base->deinit = &dev_midi_deinit;
    midi->clock_enabled = true;
    return 0;
}

static SOCKET daw_socket = INVALID_SOCKET;

static void *daw_midi_start(void *self) {
    struct dev_midi *midi = (struct dev_midi *)self;
    midi_input_state_t state = {};
    while (true) {
        pthread_testcancel();
        int n = recv(daw_socket, (char *)state.buffer, DEV_MIDI_INPUT_BUFFER_SIZE, 0);
        if (n > 0) {
            dev_midi_consume_buffer(&state, n, midi);
        }
    }
    return NULL;
}

int dev_midi_virtual_init(void *self) {
    struct dev_midi *midi = (struct dev_midi *)self;
    struct dev_common *base = (struct dev_common *)self;
    midi->port = NULL;
    base->start = NULL;
    base->deinit = &dev_midi_deinit;

    const char *env = getenv("NORNS_DAW_MIDI_PORT");
    struct sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(env ? atoi(env) : DAW_MIDI_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    SOCKET s = socket(AF_INET, SOCK_DGRAM, 0);
    DWORD wait_ms = 100; // so that the reader can be cancelled
    if (s != INVALID_SOCKET && bind(s, (struct sockaddr *)&addr, sizeof(addr)) == 0 &&
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&wait_ms, sizeof(wait_ms)) == 0) {
        daw_socket = s;
        base->start = &daw_midi_start;
        midi->clock_enabled = true;
    } else {
        fprintf(stderr, "dev_midi: cannot listen for the DAW's MIDI\n");
    }
    return 0;
}

// false: the driver still has a message of this port's, which is then left open
static bool winmm_close(struct winmm_port *p) {
    pthread_mutex_lock(&p->lock);
    p->closing = true;
    if (p->out != NULL) {
        pthread_cond_signal(&p->out_cond);
    }
    pthread_mutex_unlock(&p->lock);
    if (p->in != NULL) {
        midiInStop(p->in);
        midiInReset(p->in); // hands the sysex buffers back
        for (int i = 0; i < SYSEX_BUFFERS; i++) {
            midiInUnprepareHeader(p->in, &p->hdr[i], sizeof(MIDIHDR));
        }
        midiInClose(p->in);
        p->in = NULL;
    }
    if (p->out != NULL) {
        if (WaitForSingleObject(p->out_done, 500) != WAIT_OBJECT_0) {
            fprintf(stderr, "dev_midi: %s does not respond, left open\n", p->name);
            return false;
        }
        CloseHandle(p->out_done);
        midiOutClose(p->out);
        p->out = NULL;
    }
    return true;
}

// takes p off the open ports; false: it was closed already
static bool winmm_forget(struct winmm_port *p) {
    bool found = false;
    pthread_mutex_lock(&ports_lock);
    for (size_t i = 0; i < open_ports.size(); i++) {
        if (open_ports[i] == p) {
            open_ports.erase(open_ports.begin() + i);
            found = true;
            break;
        }
    }
    pthread_mutex_unlock(&ports_lock);
    return found;
}

static DWORD WINAPI winmm_close_every(LPVOID) {
    pthread_mutex_lock(&ports_lock);
    std::vector<struct winmm_port *> ports;
    ports.swap(open_ports);
    pthread_mutex_unlock(&ports_lock);
    for (struct winmm_port *p : ports) {
        fprintf(stderr, "dev_midi: closing %s\n", p->name);
        winmm_close(p); // not freed: the process is leaving
    }
    fprintf(stderr, "dev_midi: ports closed\n");
    return 0;
}

void noodles_midi_close(void) {
    HANDLE t = CreateThread(NULL, 0, winmm_close_every, NULL, 0, NULL);
    if (t != NULL) {
        WaitForSingleObject(t, 3000); // a driver that hangs must not keep the window
        CloseHandle(t);
    }
}

void dev_midi_deinit(void *self) {
    struct dev_midi *midi = (struct dev_midi *)self;
    struct winmm_port *p = midi->port;
    if (p == NULL) {
        return;
    }
    pthread_mutex_lock(&keys_lock);
    if (keys_port == p) {
        keys_port = NULL;
    }
    pthread_mutex_unlock(&keys_lock);
    midi->port = NULL;
    if (winmm_forget(p) && winmm_close(p)) {
        pthread_cond_destroy(&p->out_cond);
        pthread_cond_destroy(&p->cond);
        pthread_mutex_destroy(&p->lock);
        free(p);
    }
}

static void winmm_unlock(void *lock) {
    pthread_mutex_unlock((pthread_mutex_t *)lock);
}

void *dev_midi_start(void *self) {
    struct dev_midi *midi = (struct dev_midi *)self;
    struct winmm_port *p = midi->port;
    midi_input_state_t state = {};

    while (true) {
        ssize_t n = 0;
        pthread_mutex_lock(&p->lock);
        pthread_cleanup_push(winmm_unlock, &p->lock); // dev_delete cancels us in the wait
        while (p->count == 0) {
            pthread_cond_wait(&p->cond, &p->lock);
        }
        while (p->count > 0 && n < DEV_MIDI_INPUT_BUFFER_SIZE) {
            state.buffer[n++] = p->queue[p->head];
            p->head = (p->head + 1) % MIDI_QUEUE_SIZE;
            p->count--;
        }
        pthread_cleanup_pop(1);
        dev_midi_consume_buffer(&state, n, midi);
    }
    return NULL;
}

static void winmm_send_sysex(struct winmm_port *p) {
    MIDIHDR h = {};
    h.lpData = (LPSTR)p->out_sysex;
    h.dwBufferLength = h.dwBytesRecorded = (DWORD)p->out_sysex_len;
    if (midiOutPrepareHeader(p->out, &h, sizeof(h)) == MMSYSERR_NOERROR) {
        if (midiOutLongMsg(p->out, &h, sizeof(h)) == MMSYSERR_NOERROR) {
            while (!(h.dwFlags & MHDR_DONE)) {
                Sleep(1);
            }
        }
        midiOutUnprepareHeader(p->out, &h, sizeof(h));
    }
}

ssize_t dev_midi_send(void *self, uint8_t *data, size_t n) {
    struct dev_midi *midi = (struct dev_midi *)self;
    struct winmm_port *p = midi->port;
    if (p == NULL) {
        // the virtual port: to the plugin or module, through the bridge
        const char *env = getenv("NORNS_DAW_MIDI_OUT_PORT");
        struct sockaddr_in addr = {};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(env ? atoi(env) : DAW_MIDI_OUT_PORT);
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (daw_socket != INVALID_SOCKET && n <= 1024) {
            sendto(daw_socket, (const char *)data, (int)n, 0, (struct sockaddr *)&addr, sizeof(addr));
        }
        return (ssize_t)n;
    }
    if (p->out == NULL) {
        if (p == keys_port) {
            return (ssize_t)n; // notes sent to the keyboard go nowhere
        }
        return -1;
    }
    pthread_mutex_lock(&p->lock);
    bool fits = p->out_count + n <= OUT_QUEUE_SIZE;
    if (fits) {
        for (size_t i = 0; i < n; i++) {
            p->out_queue[(p->out_head + p->out_count++) % OUT_QUEUE_SIZE] = data[i];
        }
        pthread_cond_signal(&p->out_cond);
    } else if (!p->out_full) {
        fprintf(stderr, "dev_midi: an output does not take its messages, dropping them\n");
    }
    p->out_full = !fits;
    pthread_mutex_unlock(&p->lock);
    return (ssize_t)n;
}

// on the port's own thread
static void winmm_write(struct winmm_port *p, const uint8_t *data, size_t n) {
    // WinMM takes one message at a time
    for (size_t i = 0; i < n; i++) {
        uint8_t b = data[i];
        if (b >= 0xf8) {
            midiOutShortMsg(p->out, b); // real time, may arrive inside another message
            continue;
        }
        if (b == 0xf0) {
            p->out_sysex_len = 0;
            p->out_sysex[p->out_sysex_len++] = b;
            continue;
        }
        if (p->out_sysex_len > 0 && (b < 0x80 || b == 0xf7)) {
            if (p->out_sysex_len < SYSEX_OUT_MAX) {
                p->out_sysex[p->out_sysex_len++] = b;
            }
            if (b == 0xf7) {
                winmm_send_sysex(p);
                p->out_sysex_len = 0;
            }
            continue;
        }
        p->out_sysex_len = 0; // any other status byte ends an unfinished sysex
        if (b & 0x80) {
            p->out_status = b;
            p->out_pos = 0;
            p->out_msg[p->out_pos++] = b;
        } else {
            if (p->out_status == 0) {
                continue;
            }
            if (p->out_pos == 0) {
                p->out_msg[p->out_pos++] = p->out_status; // running status
            }
            p->out_msg[p->out_pos++] = b;
        }
        if (p->out_pos >= midi_msg_len(p->out_status)) {
            DWORD m = 0;
            for (size_t k = 0; k < p->out_pos; k++) {
                m |= (DWORD)p->out_msg[k] << (8 * k);
            }
            midiOutShortMsg(p->out, m);
            p->out_pos = 0;
            if (p->out_status >= 0xf0) {
                p->out_status = 0; // system common messages do not repeat
            }
        }
    }
}
