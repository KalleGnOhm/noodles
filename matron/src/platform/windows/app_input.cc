// SYS: Windows' "process loopback" records what every program plays except one process tree.
// that tree is ours (run.ps1 gives its id), so norns does not hear itself. it goes into JACK
// as its own little client, connected to crone's inputs. programs that play through ASIO go
// round Windows' mixer and are not heard
#include "app_input.h"

#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <jack/jack.h>
#include <jack/ringbuffer.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>

namespace {

// as audioclientactivationparams.h, which not every toolchain has
struct LoopbackParams {
    int type;     // 1: process loopback
    DWORD pid;    // the tree
    int mode;     // 1: everything but that tree
};

// ActivateAudioInterfaceAsync answers on a thread of its own, to an "agile" object
struct Activated : IActivateAudioInterfaceCompletionHandler, IAgileObject {
    HANDLE done = CreateEventW(NULL, TRUE, FALSE, NULL);
    std::atomic<ULONG> refs{1};

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **out) override {
        if (id == __uuidof(IUnknown) || id == __uuidof(IActivateAudioInterfaceCompletionHandler)) {
            *out = static_cast<IActivateAudioInterfaceCompletionHandler *>(this);
        } else if (id == __uuidof(IAgileObject)) {
            *out = static_cast<IAgileObject *>(this);
        } else {
            *out = NULL;
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG left = --refs;
        if (!left) {
            CloseHandle(done);
            delete this;
        }
        return left;
    }
    HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation *) override {
        SetEvent(done);
        return S_OK;
    }
};

jack_client_t *client;
jack_port_t *ports[2];
jack_ringbuffer_t *ring; // interleaved stereo floats
bool primed;             // JACK thread only

const size_t FRAME = 2 * sizeof(float);

int process(jack_nframes_t n, void *) {
    float *l = (float *)jack_port_get_buffer(ports[0], n);
    float *r = (float *)jack_port_get_buffer(ports[1], n);
    // Windows hands over some 10 ms at a time, by its own clock: keep a little more than
    // that waiting, and drop what piles up
    const size_t keep = n + 1024;
    size_t ready = jack_ringbuffer_read_space(ring) / FRAME;
    if (ready > 3 * keep) {
        jack_ringbuffer_read_advance(ring, (ready - keep) * FRAME);
        ready = keep;
    }
    if (!primed) primed = ready >= keep;
    if (primed && ready < n) primed = false; // nothing is playing
    for (jack_nframes_t i = 0; i < n; i++) {
        float f[2] = {0, 0};
        if (primed) jack_ringbuffer_read(ring, (char *)f, FRAME);
        l[i] = f[0];
        r[i] = f[1];
    }
    return 0;
}

IAudioClient *open_loopback(DWORD tree, DWORD rate) {
    typedef HRESULT(WINAPI * Activate)(LPCWSTR, REFIID, PROPVARIANT *, IActivateAudioInterfaceCompletionHandler *,
                                       IActivateAudioInterfaceAsyncOperation **);
    HMODULE dll = LoadLibraryW(L"Mmdevapi.dll");
    Activate activate = dll ? (Activate)(void *)GetProcAddress(dll, "ActivateAudioInterfaceAsync") : NULL;
    if (!activate) return NULL;

    LoopbackParams params = {1, tree, 1};
    PROPVARIANT what;
    memset(&what, 0, sizeof(what));
    what.vt = VT_BLOB;
    what.blob.cbSize = sizeof(params);
    what.blob.pBlobData = (BYTE *)&params;

    Activated *handler = new Activated;
    IActivateAudioInterfaceAsyncOperation *operation = NULL;
    IAudioClient *audio = NULL;
    HRESULT hr = activate(L"VAD\\Process_Loopback", __uuidof(IAudioClient), &what, handler, &operation);
    if (SUCCEEDED(hr) && WaitForSingleObject(handler->done, 5000) == WAIT_OBJECT_0) {
        HRESULT result = E_FAIL;
        IUnknown *unknown = NULL;
        hr = operation->GetActivateResult(&result, &unknown);
        if (SUCCEEDED(hr)) hr = result;
        if (SUCCEEDED(hr) && unknown) hr = unknown->QueryInterface(__uuidof(IAudioClient), (void **)&audio);
        if (unknown) unknown->Release();
    }
    if (operation) operation->Release();
    handler->Release();

    if (audio) {
        WAVEFORMATEX format = {};
        format.wFormatTag = 3; // float
        format.nChannels = 2;
        format.nSamplesPerSec = rate;
        format.wBitsPerSample = 32;
        format.nBlockAlign = (WORD)FRAME;
        format.nAvgBytesPerSec = rate * (DWORD)FRAME;
        hr = audio->Initialize(AUDCLNT_SHAREMODE_SHARED,
                               AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK |
                                   AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM,
                               200000, 0, &format, NULL); // 20 ms
        if (FAILED(hr)) {
            audio->Release();
            audio = NULL;
        }
    }
    if (!audio) fprintf(stderr, "SYS: Windows would not record the other programs (0x%08lx)\n", (unsigned long)hr);
    return audio;
}

void capture(HANDLE stop) {
    const char *root = getenv("NORNS_ROOT_PID");
    const DWORD tree = root ? (DWORD)strtoul(root, NULL, 10) : 0;
    if (!tree) { // without it our own sound would be recorded too, round and round
        fprintf(stderr, "SYS: needs run.ps1 to start Noodles\n");
        return;
    }
    const bool com = SUCCEEDED(CoInitializeEx(NULL, COINIT_MULTITHREADED));
    jack_status_t status;
    client = jack_client_open("sys", JackNoStartServer, &status);
    IAudioClient *audio = client ? open_loopback(tree, jack_get_sample_rate(client)) : NULL;
    IAudioCaptureClient *from = NULL;
    HANDLE more = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (audio && SUCCEEDED(audio->SetEventHandle(more)) &&
        SUCCEEDED(audio->GetService(__uuidof(IAudioCaptureClient), (void **)&from))) {
        ring = jack_ringbuffer_create((1 << 16) * FRAME);
        primed = false;
        ports[0] = jack_port_register(client, "out_l", JACK_DEFAULT_AUDIO_TYPE, JackPortIsOutput, 0);
        ports[1] = jack_port_register(client, "out_r", JACK_DEFAULT_AUDIO_TYPE, JackPortIsOutput, 0);
        jack_set_process_callback(client, process, NULL);
        if (ports[0] && ports[1] && jack_activate(client) == 0 && SUCCEEDED(audio->Start())) {
            jack_connect(client, jack_port_name(ports[0]), "crone:input_1");
            jack_connect(client, jack_port_name(ports[1]), "crone:input_2");
            fprintf(stderr, "SYS: recording what other programs play\n");
            const HANDLE waits[2] = {stop, more};
            while (WaitForMultipleObjects(2, waits, FALSE, 100) != WAIT_OBJECT_0) {
                UINT32 next = 0;
                while (SUCCEEDED(from->GetNextPacketSize(&next)) && next > 0) {
                    BYTE *data = NULL;
                    UINT32 frames = 0;
                    DWORD flags = 0;
                    if (FAILED(from->GetBuffer(&data, &frames, &flags, NULL, NULL))) break;
                    if (jack_ringbuffer_write_space(ring) >= frames * FRAME) {
                        if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
                            const float zero[2] = {0, 0};
                            for (UINT32 i = 0; i < frames; i++) jack_ringbuffer_write(ring, (const char *)zero, FRAME);
                        } else {
                            jack_ringbuffer_write(ring, (const char *)data, frames * FRAME);
                        }
                    }
                    from->ReleaseBuffer(frames);
                }
            }
            audio->Stop();
        }
    }
    if (from) from->Release();
    if (audio) audio->Release();
    if (client) jack_client_close(client); // takes the connections along
    client = NULL;
    if (ring) jack_ringbuffer_free(ring);
    ring = NULL;
    CloseHandle(more);
    if (com) CoUninitialize();
}

std::mutex lock;
std::thread *worker; // a pointer: quitting with SYS on must not trip over a live thread
HANDLE stop_event;

} // namespace

void app_input_set(bool on) {
    std::lock_guard<std::mutex> hold(lock);
    if (on == (worker != NULL)) return;
    if (on) {
        stop_event = CreateEventW(NULL, TRUE, FALSE, NULL);
        worker = new std::thread(capture, stop_event);
    } else {
        SetEvent(stop_event);
        worker->join();
        delete worker;
        worker = NULL;
        CloseHandle(stop_event);
    }
}
