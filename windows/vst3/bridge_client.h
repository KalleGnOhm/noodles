// the plugin's side of the bridge: the DAW's audio and MIDI to auv3_bridge over UDP and the
// answers back. from macos/auv3/NornsAU.mm (see its notes on timing), with Windows sockets,
// events and thread priorities.
#pragma once

#include <winsock2.h>
#include <ws2tcpip.h>
#include <timeapi.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

#include "bridge_protocol.h"

namespace norns {

inline void make_realtime(double) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
}

const uint16_t kMargins[NB_N_MARGINS] = NB_MARGINS;

// single producer / single consumer ring of stereo frames; positions count from reset()
class FrameRing {
  public:
    explicit FrameRing(size_t frames) : buf_(frames * NB_CHANNELS), cap_(frames) {}
    size_t available() const { return w_.load(std::memory_order_acquire) - r_.load(std::memory_order_acquire); }
    size_t space() const { return cap_ - available(); }
    size_t written() const { return w_.load(std::memory_order_acquire); }
    void push(const float *l, const float *r, size_t n) {
        size_t w = w_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; i++, w++) {
            size_t k = (w % cap_) * NB_CHANNELS;
            buf_[k] = l[i];
            buf_[k + 1] = r[i];
        }
        w_.store(w, std::memory_order_release);
    }
    void pop(float *l, float *r, size_t n) {
        size_t rd = r_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; i++, rd++) {
            size_t k = (rd % cap_) * NB_CHANNELS;
            l[i] = buf_[k];
            r[i] = buf_[k + 1];
        }
        r_.store(rd, std::memory_order_release);
    }
    // only while neither side runs
    void reset() {
        r_.store(0);
        w_.store(0);
    }

  private:
    std::vector<float> buf_;
    size_t cap_;
    std::atomic<size_t> r_{0}, w_{0};
};

// single producer / single consumer byte ring for MIDI
class ByteRing {
  public:
    size_t available() const { return w_.load(std::memory_order_acquire) - r_.load(std::memory_order_acquire); }
    void push(const uint8_t *b, size_t n) {
        if (sizeof(buf_) - available() < n) {
            return;
        }
        size_t w = w_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; i++, w++) {
            buf_[w % sizeof(buf_)] = b[i];
        }
        w_.store(w, std::memory_order_release);
    }
    size_t pop(uint8_t *out, size_t max) {
        size_t n = available() < max ? available() : max;
        size_t rd = r_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; i++, rd++) {
            out[i] = buf_[rd % sizeof(buf_)];
        }
        r_.store(rd, std::memory_order_release);
        return n;
    }

  private:
    uint8_t buf_[8192];
    std::atomic<size_t> r_{0}, w_{0};
};

// the host's transport at the start of a render call
struct Transport {
    uint64_t pos; // first input frame of the call
    uint32_t flags;
    double tempo, beat;
};

// render thread -> network thread, newest wins when full
class TransportRing {
  public:
    void push(const Transport &t) {
        size_t w = w_.load(std::memory_order_relaxed);
        if (w - r_.load(std::memory_order_acquire) >= kN) {
            return;
        }
        buf_[w % kN] = t;
        w_.store(w + 1, std::memory_order_release);
    }
    // the last transport that starts at or before `pos`
    bool at(uint64_t pos, Transport *out) {
        size_t r = r_.load(std::memory_order_relaxed), w = w_.load(std::memory_order_acquire);
        while (r < w && buf_[r % kN].pos <= pos) {
            cur_ = buf_[r % kN];
            have_ = true;
            r++;
        }
        r_.store(r, std::memory_order_release);
        *out = cur_;
        return have_;
    }
    void reset() {
        r_.store(0);
        w_.store(0);
        have_ = false;
    }

  private:
    static constexpr size_t kN = 256;
    Transport buf_[kN];
    std::atomic<size_t> r_{0}, w_{0};
    Transport cur_ = {};
    bool have_ = false; // network thread only
};

double now_s() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

uint32_t ceil_block(uint32_t n) {
    return (n + NB_BLOCK - 1) / NB_BLOCK * NB_BLOCK;
}

class Bridge {
  public:
    static constexpr size_t kOut = 32768; // output frames placed ahead, power of two
    static constexpr uint32_t kGuessJackPeriod = 256;

    Bridge() : toNorns_(16384), outL_(kOut), outR_(kOut), tag_(kOut) {
        WSADATA wsa;
        WSAStartup(MAKEWORD(2, 2), &wsa);
        wake_ = CreateEventA(NULL, FALSE, FALSE, NULL);
        // one norns, so one instance talks to it: whoever holds this
    }
    ~Bridge() {
        stop();
        CloseHandle(wake_);
        CloseHandle(only_);
        WSACleanup();
    }
    // another instance has norns: this one passes audio through
    void setInactive(bool v) { inactive_.store(v); }
    bool taken() const { return taken_.load(); }

    // the link stays up until stop(): connecting takes a moment in which the first notes would
    // be lost, so starting again with the same settings changes nothing
    void start(double sampleRate, uint32_t maxFrames, uint16_t port = NB_PORT) {
        if (running_ && rate_ == (uint32_t)sampleRate && maxFrames == maxFrames_) {
            return;
        }
        stop();
        // a host restarts the plugin to take in a new latency: what was measured must survive
        // that, or the plugin announces a change again and the host restarts it for ever
        bool same = rate_ == (uint32_t)sampleRate && maxFrames == maxFrames_;
        maxFrames_ = maxFrames;
        rate_ = (uint32_t)sampleRate;
        toNorns_.reset();
        transport_.reset();
        for (auto &t : tag_) {
            t.store(-1, std::memory_order_relaxed);
        }
        // the host's real buffer shows with the first render calls; until then, a guess
        guessBlock_ = maxFrames > 0 && maxFrames <= 2048 ? maxFrames : 512;
        if (!same) {
            hostBlock_.store(0);
            ownLatency_.store(ceil_block(guessBlock_) + NB_BLOCK + kMargins[margin_.load()] / 2);
            bridgeLatency_.store(0);
        }
        underruns_.store(0);
        late_.store(0);
        settled_.store(false);
        primed_ = false;
        lastReply_.store(0);
        char name[64];
        snprintf(name, sizeof(name), "Local\\VerdandiPlugin%u", port);
        if (only_) {
            CloseHandle(only_);
        }
        only_ = CreateSemaphoreA(NULL, 1, 1, name);
        taken_.store(WaitForSingleObject(only_, 0) != WAIT_OBJECT_0);
        if (taken_.load()) {
            return;
        }
        sock_ = socket(AF_INET, SOCK_DGRAM, 0);
        if (sock_ == INVALID_SOCKET) {
            ReleaseSemaphore(only_, 1, NULL);
            return;
        }
        // with no bridge listening, Windows would make every receive fail at once
        BOOL report = FALSE;
        DWORD got = 0;
        WSAIoctl(sock_, _WSAIOW(IOC_VENDOR, 12), &report, sizeof(report), NULL, 0, &got, NULL, NULL);
        sockaddr_in addr = {};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        connect(sock_, (sockaddr *)&addr, sizeof(addr));
        DWORD wait_ms = 100;
        setsockopt(sock_, SOL_SOCKET, SO_RCVTIMEO, (const char *)&wait_ms, sizeof(wait_ms));
        lastCall_.store(0);
        covered_ = 0;
        skip_ = 0;
        timeBeginPeriod(1); // the sender paces silence by the millisecond
        running_ = true;
        sender_ = std::thread([this] { sendLoop(); });
        receiver_ = std::thread([this] { receiveLoop(); });
    }

    void stop() {
        if (!running_) {
            return;
        }
        running_ = false;
        SetEvent(wake_);
        sender_.join();
        receiver_.join();
        nb_header_t h = {};
        h.magic = NB_MAGIC;
        h.type = NB_BYE;
        h.sample_rate = rate_;
        send(sock_, (const char *)&h, sizeof(h), 0);
        closesocket(sock_);
        sock_ = INVALID_SOCKET;
        timeEndPeriod(1);
        lastReply_.store(0);
        ReleaseSemaphore(only_, 1, NULL);
    }

    bool connected() const { return now_s() - lastReply_.load() < 0.5; }

    // frames between a DAW input frame and norns' answer to it in this plugin's output
    uint32_t latencyFrames() const {
        uint32_t block = hostBlock_.load() > 0 ? hostBlock_.load() : guessBlock_;
        uint32_t own = hostBlock_.load() > 0 ? ownLatency_.load() : ceil_block(block) + NB_BLOCK + kMargins[margin_.load()] / 2;
        uint32_t bridge = bridgeLatency_.load();
        if (bridge == 0) {
            // not connected yet: what the bridge will most likely say
            // (the bridge and crone are a loop in JACK: its period counts twice)
            bridge = ceil_block(block) + 2 * kGuessJackPeriod + kMargins[margin_.load()] + 16;
        }
        return own + bridge;
    }
    // dropouts: the bridge's, plus answers that came too late for this plugin's output
    uint32_t underruns() const { return underruns_.load() + late_.load(); }
    uint32_t hostBlock() const { return hostBlock_.load(); }
    void setMarginIndex(int i) { margin_.store(i < 0 ? 0 : i >= NB_N_MARGINS ? NB_N_MARGINS - 1 : i); }
    int marginIndex() const { return margin_.load(); }

    double tempo() const { return tempo_.load(); }
    bool playing() const { return playing_.load(); }

    // MIDI norns sent to its virtual port (the reader of these is one thread)
    size_t midiFromNorns(uint8_t *out, size_t max) { return fromNorns_.pop(out, max); }

    // render thread
    void midi(const uint8_t *bytes, size_t n) { midi_.push(bytes, n); }

    void process(const float *inL, const float *inR, float *outL, float *outR, size_t n, uint32_t flags,
                 double tempo, double beat) {
        lock();
        double now = now_s();
        lastCall_.store(now, std::memory_order_relaxed);
        // back from a pause: the input so far has to add up to the clock's time again, or
        // the bridge sits on too much or too little of it and drops audio until it has
        // drifted back. silence for what is missing, and what was already covered is skipped
        static const float zero[NB_BLOCK] = {};
        if (covered_ > 0) {
            long owed = lrint((now - covered_) * rate_);
            covered_ = 0;
            skip_ = owed < 0 ? (size_t)-owed : 0;
            for (long left = owed; left > 0 && toNorns_.space() >= NB_BLOCK; left -= NB_BLOCK) {
                toNorns_.push(zero, zero, left < NB_BLOCK ? (size_t)left : NB_BLOCK);
            }
        }
        size_t skip = skip_ < n ? skip_ : n;
        skip_ -= skip;
        uint64_t p0 = toNorns_.written();
        if (n > hostBlock_.load(std::memory_order_relaxed)) {
            hostBlock_.store((uint32_t)n); // the network thread adjusts the latency
        }
        transport_.push({p0, flags, tempo, beat});
        if (toNorns_.space() >= n) {
            toNorns_.push(inL + skip, inR + skip, n - skip);
        }
        unlock();
        SetEvent(wake_);
        if (!connected()) {
            // no norns: stay transparent
            if (outL != inL) memcpy(outL, inL, n * sizeof(float));
            if (outR != inR) memcpy(outR, inR, n * sizeof(float));
            primed_ = false;
            return;
        }
        bool missing = false;
        for (size_t i = 0; i < n; i++) {
            int64_t pos = (int64_t)(p0 + i);
            size_t k = (size_t)pos & (kOut - 1);
            if (tag_[k].load(std::memory_order_acquire) == pos) {
                outL[i] = outL_[k];
                outR[i] = outR_[k];
                primed_ = true;
            } else {
                outL[i] = 0;
                outR[i] = 0;
                missing = true;
            }
        }
        if (missing && primed_ && settled_.load(std::memory_order_relaxed)) {
            late_.fetch_add(1, std::memory_order_relaxed);
        }
    }

  private:
    // process() and the silence feeder both write the ring
    void lock() {
        while (feed_.test_and_set(std::memory_order_acquire)) {
        }
    }
    void unlock() { feed_.clear(std::memory_order_release); }

    // a host that is stopped or has the plugin inactive makes no render calls. send silence at
    // the pace of the clock then, so that the bridge stays connected and in step
    void feedSilence(double &fedTo) {
        double last = lastCall_.load(std::memory_order_relaxed);
        uint32_t block = hostBlock_.load();
        // a little over one buffer: the bridge must not run dry while this waits
        double quiet = (double)block / rate_ + 0.008;
        if (block == 0 || last == 0 || (!inactive_.load() && now_s() - last < quiet)) {
            fedTo = 0;
            return;
        }
        // the last call's frames cover one buffer from the moment it came
        if (fedTo < last) {
            fedTo = last + (double)block / rate_;
        }
        // in the host's own buffer size and ahead of the clock as its calls are, so the bridge
        // sees the same rhythm
        static const float zero[NB_BLOCK] = {};
        double step = (double)block / rate_;
        if (now_s() - fedTo > 0.1) {
            fedTo = now_s(); // the machine slept: no flood of old silence
        }
        while (now_s() >= fedTo) {
            lock();
            // the host may have come back in the meantime
            if (lastCall_.load(std::memory_order_relaxed) != last) {
                unlock();
                return;
            }
            if (toNorns_.space() >= block) {
                transport_.push({toNorns_.written(), 0, 0, 0});
                for (uint32_t left = block; left > 0;) {
                    uint32_t part = left < NB_BLOCK ? left : NB_BLOCK;
                    toNorns_.push(zero, zero, part);
                    left -= part;
                }
            }
            fedTo += step;
            covered_ = fedTo;
            unlock();
        }
    }

    double hostPeriod() const {
        uint32_t block = hostBlock_.load() > 0 ? hostBlock_.load() : guessBlock_;
        return rate_ > 0 ? (double)block / rate_ : 0.005;
    }

    // DAW input -> norns, woken by each render call
    void sendLoop() {
        make_realtime(hostPeriod());
        uint8_t pkt[NB_MAX_PACKET];
        float l[NB_BLOCK], r[NB_BLOCK];
        uint32_t seq = 0;
        bool sized = false;
        int lastMargin = -1;
        double fedTo = 0;
        while (running_) {
            WaitForSingleObject(wake_, 2);
            feedSilence(fedTo);
            // the own latency follows the biggest host buffer so far: set by the first render
            // call (before any answer is placed), afterwards it only grows
            uint32_t block = hostBlock_.load();
            int margin = margin_.load();
            if (block > 0) {
                uint32_t own = ceil_block(block) + NB_BLOCK + kMargins[margin] / 2;
                if (!sized || own > ownLatency_.load() || margin != lastMargin) {
                    ownLatency_.store(own);
                    sized = true;
                    lastMargin = margin;
                }
            }
            while (toNorns_.available() >= NB_BLOCK) {
                toNorns_.pop(l, r, NB_BLOCK);
                uint64_t pos = (uint64_t)seq * NB_BLOCK;
                nb_header_t h = {};
                h.magic = NB_MAGIC;
                h.type = NB_AUDIO;
                h.frames = NB_BLOCK;
                h.seq = seq++;
                h.sample_rate = rate_;
                h.daw_block = (uint16_t)(hostBlock_.load() > 8192 ? 8192 : hostBlock_.load());
                h.margin = kMargins[margin];
                Transport t;
                if (transport_.at(pos, &t)) {
                    h.flags = t.flags;
                    h.tempo = t.tempo;
                    h.beat = t.beat;
                    if ((t.flags & NB_HOST_PLAYING) && rate_ > 0) {
                        h.beat += (double)(pos - t.pos) / rate_ * t.tempo / 60.0;
                    }
                    tempo_.store((t.flags & NB_HOST_TEMPO) ? t.tempo : 0);
                    playing_.store((t.flags & NB_HOST_PLAYING) != 0);
                }
                memcpy(pkt, &h, sizeof(h));
                memcpy(pkt + sizeof(h), l, sizeof(l));
                memcpy(pkt + sizeof(h) + sizeof(l), r, sizeof(r));
                send(sock_, (const char *)pkt, sizeof(h) + NB_AUDIO_BYTES(NB_BLOCK), 0);
            }
            size_t m = midi_.pop(pkt + sizeof(nb_header_t), NB_MAX_MIDI);
            if (m > 0) {
                nb_header_t h = {};
                h.magic = NB_MAGIC;
                h.type = NB_MIDI;
                h.frames = (uint16_t)m;
                h.seq = seq;
                h.sample_rate = rate_;
                memcpy(pkt, &h, sizeof(h));
                send(sock_, (const char *)pkt, (int)(sizeof(h) + m), 0);
            }
        }
    }

    // norns' answers -> the output, as soon as they arrive
    void receiveLoop() {
        make_realtime(hostPeriod());
        uint8_t pkt[NB_MAX_PACKET];
        while (running_) {
            int got = recv(sock_, (char *)pkt, sizeof(pkt), 0);
            if (got > (int)sizeof(nb_header_t)) {
                nb_header_t h;
                memcpy(&h, pkt, sizeof(h));
                if (h.magic == NB_MAGIC && h.type == NB_MIDI && got == (int)sizeof(h) + h.frames) {
                    fromNorns_.push(pkt + sizeof(h), h.frames);
                    continue;
                }
            }
            if (got == (int)(sizeof(nb_header_t) + NB_AUDIO_BYTES(NB_BLOCK))) {
                nb_header_t h;
                memcpy(&h, pkt, sizeof(h));
                if (h.magic == NB_MAGIC && h.type == NB_AUDIO && h.frames == NB_BLOCK) {
                    bridgeLatency_.store(h.latency);
                    underruns_.store(h.underruns);
                    settled_.store((h.flags & NB_SETTLED) != 0);
                    place(h.seq, (const float *)(pkt + sizeof(h)),
                          (const float *)(pkt + sizeof(h) + NB_BLOCK * sizeof(float)));
                    lastReply_ = now_s();
                }
            }
        }
    }

    // the answer to block seq plays at its input position + the own latency
    void place(uint32_t seq, const float *l, const float *r) {
        int64_t at = (int64_t)seq * NB_BLOCK + ownLatency_.load();
        for (int i = 0; i < NB_BLOCK; i++) {
            int64_t pos = at + i;
            size_t k = (size_t)pos & (kOut - 1);
            tag_[k].store(-1, std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_release);
            outL_[k] = l[i];
            outR_[k] = r[i];
            tag_[k].store(pos, std::memory_order_release);
        }
    }

    FrameRing toNorns_;
    ByteRing midi_, fromNorns_;
    TransportRing transport_;
    std::vector<float> outL_, outR_;
    std::vector<std::atomic<int64_t>> tag_;
    std::thread sender_, receiver_;
    HANDLE wake_, only_ = NULL;
    uint32_t maxFrames_ = 0;
    std::atomic<bool> taken_{false};
    std::atomic<bool> running_{false};
    std::atomic_flag feed_ = ATOMIC_FLAG_INIT;
    std::atomic<double> lastCall_{0};
    std::atomic<bool> inactive_{false};
    double covered_ = 0; // until when the idle silence reaches (under feed_)
    size_t skip_ = 0;    // input frames it has already covered (render thread)
    std::atomic<uint32_t> late_{0};
    std::atomic<bool> settled_{false};
    bool primed_ = false; // render thread only
    std::atomic<double> lastReply_{0};
    std::atomic<uint32_t> hostBlock_{512}, ownLatency_{640}, bridgeLatency_{0}, underruns_{0};
    std::atomic<int> margin_{NB_DEFAULT_MARGIN_INDEX};
    std::atomic<double> tempo_{0};
    std::atomic<bool> playing_{false};
    uint32_t guessBlock_ = 512;
    SOCKET sock_ = INVALID_SOCKET;
    uint32_t rate_ = 0;
};

} // namespace norns
