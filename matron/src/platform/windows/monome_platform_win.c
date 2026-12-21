/*
 * libmonome's platform layer for Windows, in place of its src/platform/windows.c, which has
 * no event loop (so no key presses) and can spin forever while looking up a serial number.
 */
#include <windows.h>

#include <fcntl.h>
#include <io.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <monome.h>

#include "internal.h"
#include "platform.h"

#include "serial_ports.h"
#include "vgrid_win.h"

// the virtual grid and arc have no port: their "serial lines" are queues in this process,
// with the descriptors -2 and -3
#define IS_VIRTUAL(fd) ((fd) <= -2)
#define VIRTUAL_DEVICE(fd) (-2 - (fd))

// a device that never answers must not hang startup: waiting fails this long after opening.
// only the protocols' opening handshake waits.
#define OPEN_TIMEOUT_MS 5000
static ULONGLONG open_deadline;

static HANDLE handle_of(monome_t *monome) {
    return (HANDLE)_get_osfhandle(monome->fd);
}

// bytes waiting, -1 if the port is gone
static long queued(monome_t *monome) {
    if (IS_VIRTUAL(monome->fd)) {
        return (long)vgrid_win_queued(VIRTUAL_DEVICE(monome->fd));
    }
    HANDLE h = handle_of(monome);
    DWORD errors;
    COMSTAT stat;
    return ClearCommError(h, &errors, &stat) ? (long)stat.cbInQue : -1;
}

char *monome_platform_get_dev_serial(const char *path) {
    if (vgrid_win_device(path) >= 0) {
        return _strdup(strchr(path, '-') + 1);
    }
    struct serial_port ports[64];
    int n = serial_ports_list(ports, 64);
    for (int i = 0; i < n; i++) {
        if (strcmp(ports[i].path, path) == 0 && ports[i].serial[0]) {
            return _strdup(ports[i].serial);
        }
    }
    return NULL;
}

int monome_platform_open(monome_t *monome, const monome_devmap_t *m, const char *dev) {
    if (vgrid_win_device(dev) >= 0) {
        monome->fd = -2 - vgrid_win_device(dev);
        open_deadline = GetTickCount64() + OPEN_TIMEOUT_MS;
        return 0;
    }

    char name[64];
    snprintf(name, sizeof(name), "\\\\.\\%s", dev);
    HANDLE h = CreateFileA(name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        fprintf(stderr, "libmonome: cannot open %s (error %lu; in use by another program?)\n", dev, GetLastError());
        return 1;
    }

    DCB dcb = {0};
    dcb.DCBlength = sizeof(dcb);
    // a read returns at once with what has arrived; a write gives up rather than hang
    COMMTIMEOUTS timeouts = {MAXDWORD, 0, 0, 0, 500};
    if (!GetCommState(h, &dcb)) {
        goto err;
    }
    dcb.BaudRate = (m->quirks & QUIRK_57600_BAUD) ? CBR_57600 : CBR_115200;
    dcb.ByteSize = 8;
    dcb.StopBits = ONESTOPBIT;
    dcb.Parity = NOPARITY;
    dcb.fBinary = TRUE;
    dcb.fParity = FALSE;
    dcb.fOutxCtsFlow = dcb.fOutxDsrFlow = FALSE;
    dcb.fOutX = dcb.fInX = FALSE;
    // grids with their own USB stack stay silent until the host raises DTR
    dcb.fDtrControl = DTR_CONTROL_ENABLE;
    dcb.fRtsControl = RTS_CONTROL_ENABLE;
    if (!SetCommState(h, &dcb) || !SetCommTimeouts(h, &timeouts)) {
        goto err;
    }
    PurgeComm(h, PURGE_RXCLEAR | PURGE_TXCLEAR);

    monome->fd = _open_osfhandle((intptr_t)h, _O_RDWR | _O_BINARY);
    open_deadline = GetTickCount64() + OPEN_TIMEOUT_MS;
    return 0;

err:
    fprintf(stderr, "libmonome: cannot set up %s (error %lu)\n", dev, GetLastError());
    CloseHandle(h);
    return 1;
}

int monome_platform_close(monome_t *monome) {
    return IS_VIRTUAL(monome->fd) ? 0 : !!_close(monome->fd);
}

// one overlapped read or write, so that writing does not wait behind reading
static long transfer(HANDLE h, void *buf, size_t n, int writing) {
    OVERLAPPED ov = {0};
    DWORD done = 0;
    if (!(ov.hEvent = CreateEventA(NULL, TRUE, FALSE, NULL))) {
        return -1;
    }
    BOOL ok = writing ? WriteFile(h, buf, (DWORD)n, NULL, &ov) : ReadFile(h, buf, (DWORD)n, NULL, &ov);
    if (ok || GetLastError() == ERROR_IO_PENDING) {
        ok = GetOverlappedResult(h, &ov, &done, TRUE);
    }
    CloseHandle(ov.hEvent);
    return ok ? (long)done : -1;
}

ssize_t monome_platform_write(monome_t *monome, const uint8_t *buf, size_t nbyte) {
    if (IS_VIRTUAL(monome->fd)) {
        vgrid_win_write(VIRTUAL_DEVICE(monome->fd), buf, nbyte);
        return nbyte;
    }
    return transfer(handle_of(monome), (void *)buf, nbyte, 1);
}

// nothing waiting returns 0 at once; a message that has begun is waited for briefly
ssize_t monome_platform_read(monome_t *monome, uint8_t *buf, size_t nbyte) {
    if (IS_VIRTUAL(monome->fd)) {
        return vgrid_win_read(VIRTUAL_DEVICE(monome->fd), buf, nbyte);
    }
    size_t total = 0;
    for (int idle = 0; total < nbyte && idle < 25;) {
        long n = transfer(handle_of(monome), buf + total, nbyte - total, 0);
        if (n < 0) {
            return -1;
        }
        total += n;
        if (total == 0) {
            break;
        }
        if (n == 0) {
            Sleep(1);
            idle++;
        }
    }
    return total;
}

// 0 when there is something to read, 1 on timeout, -1 on error
int monome_platform_wait_for_input(monome_t *monome, uint_t msec) {
    ULONGLONG end = GetTickCount64() + msec;
    do {
        long n = queued(monome);
        if (n != 0) {
            return n > 0 ? 0 : -1;
        }
        Sleep(2);
    } while (GetTickCount64() < end);
    return GetTickCount64() > open_deadline ? -1 : 1;
}

// runs on the device's thread until it is cancelled or the port goes away
void monome_event_loop(monome_t *monome) {
    for (;;) {
        pthread_testcancel();
        long n = queued(monome);
        if (n < 0) {
            break;
        }
        if (n == 0) {
            Sleep(2);
            continue;
        }
        monome_event_handle_next(monome);
    }
}

void *m_malloc(size_t size) {
    return malloc(size);
}

void *m_calloc(size_t nmemb, size_t size) {
    return calloc(nmemb, size);
}

void *m_strdup(const char *s) {
    return _strdup(s);
}

void m_free(void *ptr) {
    free(ptr);
}

void m_sleep(uint_t msec) {
    Sleep(msec);
}
