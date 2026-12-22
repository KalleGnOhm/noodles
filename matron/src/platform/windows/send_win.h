// SETUP > "Send this script to norns": the loaded script's folder, copied to a hardware norns
// on the same network through the folder it shares (\\norns.local\dust)
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// folder: the script's folder under dust/code, "" if none is loaded. asks before writing
// over a script that is there already. returns at once; the work is on a thread of its own
void send_script(const char *folder);

// SETUP > "Get a script from norns": the other way, a folder picked there
void get_script(void);

#ifdef __cplusplus
}
#endif
