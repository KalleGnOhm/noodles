#include "send_copy.h"

int send_copy(const std::wstring &from, const std::wstring &to) {
    if (!CreateDirectoryW(to.c_str(), NULL) && GetLastError() != ERROR_ALREADY_EXISTS) return -1;
    WIN32_FIND_DATAW found;
    HANDLE find = FindFirstFileW((from + L"\\*").c_str(), &found);
    if (find == INVALID_HANDLE_VALUE) return -1;
    int files = 0;
    DWORD error = 0;
    do {
        if (found.cFileName[0] == L'.') continue;
        const std::wstring a = from + L"\\" + found.cFileName, b = to + L"\\" + found.cFileName;
        if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            const int n = send_copy(a, b);
            if (n < 0) error = GetLastError();
            else files += n;
        } else if (!CopyFileW(a.c_str(), b.c_str(), FALSE)) {
            error = GetLastError();
        } else {
            files++;
        }
    } while (!error && FindNextFileW(find, &found));
    FindClose(find);
    if (error) {
        SetLastError(error);
        return -1;
    }
    return files;
}
