#pragma once

#include "WinCompat.h"

// Paths must be absolute. No privilege escalation or non-atomic fallback.
// Returns -1 with errno on failure, including ENOSYS when unavailable.
int RenameNoReplace(const char *source, const char *destination);
int RenameNoReplaceAt(int sourceDir, const char *source, int destinationDir, const char *destination);

#if defined(__APPLE__) || defined(__linux__)
struct stat;
// Returns 1 if publication succeeded but restoring the parent mode failed.
int ReplaceHardLinkNative(const char *source, const char *target, const struct stat &approved);
#endif

// Takes ownership of a local file descriptor, including on failure.
HANDLE AdoptLocalFileDescriptor(int fd);

// Like WinPort ReadFile, with the EOF already observed by the read loop.
BOOL ReadFileWithEnd(HANDLE handle, LPVOID buffer, DWORD size, LPDWORD bytesRead, bool &atEnd);

#ifdef TESTING
using DirectoryReadHook = void (*)(const char *directory);
void SetDirectoryReadHook(DirectoryReadHook hook);
#endif
