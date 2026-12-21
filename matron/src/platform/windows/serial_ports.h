// COM ports and what is plugged into them, shared by libmonome's platform file and the
// device monitor
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

struct serial_port {
    char path[16];   // "COM3"
    char serial[64]; // USB serial number, "" if unknown
    char desc[128];  // what the device calls itself on the bus, "" if unknown
};

// fills at most max entries with the ports now present, returns how many
int serial_ports_list(struct serial_port *ports, int max);

#ifdef __cplusplus
}
#endif
