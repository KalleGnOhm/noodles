// copying a script's folder, without any windows (send_win.cc has those)
#pragma once

#include <windows.h>

#include <string>

// copies what is in `from` into `to`, making folders as needed; files already there are
// written over, others are left alone. names starting with '.' (.git) stay behind.
// returns the number of files, or -1 with GetLastError() set
int send_copy(const std::wstring &from, const std::wstring &to);
