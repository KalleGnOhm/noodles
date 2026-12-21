#include <windows.h>

#include <initguid.h>

#include <cfgmgr32.h>
#include <devguid.h>
#include <devpkey.h>
#include <setupapi.h>

#include <stdio.h>
#include <string.h>

#include "serial_ports.h"

// "USB\VID_2E8A&PID_000A\m1234567" or "FTDIBUS\VID_0403+PID_6001+m1000123A\0000"
static int serial_from_id(const char *id, char *serial, size_t size) {
    char s[64];
    if (strncmp(id, "FTDIBUS\\", 8) == 0 && sscanf(id, "FTDIBUS\\VID_%*[0-9A-Fa-f]+PID_%*[0-9A-Fa-f]+%63[a-zA-Z0-9]", s) == 1) {
        s[strlen(s) - 1] = '\0'; // FTDI's driver appends the channel letter
    } else if (sscanf(id, "USB\\VID_%*[0-9A-Fa-f]&PID_%*[0-9A-Fa-f]\\%63[a-zA-Z0-9_-]", s) != 1) {
        return 0; // composite devices have a made-up id here, with '&'; ask the parent
    }
    snprintf(serial, size, "%s", s);
    return 1;
}

int serial_ports_list(struct serial_port *ports, int max) {
    HDEVINFO set = SetupDiGetClassDevsA(&GUID_DEVCLASS_PORTS, NULL, NULL, DIGCF_PRESENT);
    if (set == INVALID_HANDLE_VALUE) {
        return 0;
    }
    int n = 0;
    SP_DEVINFO_DATA dev = {0};
    dev.cbSize = sizeof(dev);
    for (DWORD i = 0; n < max && SetupDiEnumDeviceInfo(set, i, &dev); i++) {
        struct serial_port p = {0};
        HKEY key = SetupDiOpenDevRegKey(set, &dev, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
        if (key == INVALID_HANDLE_VALUE) {
            continue;
        }
        DWORD len = sizeof(p.path) - 1;
        LSTATUS got = RegQueryValueExA(key, "PortName", NULL, NULL, (BYTE *)p.path, &len);
        RegCloseKey(key);
        if (got != ERROR_SUCCESS || strncmp(p.path, "COM", 3) != 0) {
            continue;
        }

        char id[MAX_DEVICE_ID_LEN];
        if (SetupDiGetDeviceInstanceIdA(set, &dev, id, sizeof(id), NULL) &&
            !serial_from_id(id, p.serial, sizeof(p.serial))) {
            DEVINST parent;
            if (CM_Get_Parent(&parent, dev.DevInst, 0) == CR_SUCCESS &&
                CM_Get_Device_IDA(parent, id, sizeof(id), 0) == CR_SUCCESS) {
                serial_from_id(id, p.serial, sizeof(p.serial));
            }
        }

        WCHAR desc[128] = {0};
        DEVPROPTYPE type;
        if (SetupDiGetDevicePropertyW(set, &dev, &DEVPKEY_Device_BusReportedDeviceDesc, &type, (BYTE *)desc,
                                      sizeof(desc) - sizeof(WCHAR), NULL, 0)) {
            WideCharToMultiByte(CP_UTF8, 0, desc, -1, p.desc, sizeof(p.desc) - 1, NULL, NULL);
        }
        ports[n++] = p;
    }
    SetupDiDestroyDeviceInfoList(set);
    return n;
}
