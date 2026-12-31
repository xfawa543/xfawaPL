/* xwin.h -- the (small) kernel32 surface the runtime needs, declared
 * Rust-style: own prototypes, no windows.h, symbols resolved by the
 * bundled kernel32 import library.
 */
#ifndef XWIN_H
#define XWIN_H

typedef void*       HANDLE;
typedef int         xr_bool;
typedef unsigned long xr_DWORD;
typedef xr_DWORD*   LPDWORD;
typedef const char* LPCSTR;
typedef void*       LPVOID;
typedef unsigned long long xr_SIZE_T;
typedef union { struct { unsigned long LowPart; long HighPart; } s; long long ll; } xr_LARGEINTEGER;

#define XR_STD_INPUT_HANDLE   ((xr_DWORD)-10)
#define XR_STD_OUTPUT_HANDLE  ((xr_DWORD)-11)
#define XR_STD_ERROR_HANDLE   ((xr_DWORD)-12)
#define XR_INVALID_HANDLE     ((HANDLE)(long long)-1)
#define XR_MEM_COMMIT         0x1000L
#define XR_MEM_RESERVE        0x2000L
#define XR_PAGE_READWRITE     0x04L

__declspec(dllimport) HANDLE  __stdcall GetStdHandle(xr_DWORD nStdHandle);
__declspec(dllimport) xr_bool __stdcall GetConsoleMode(HANDLE h, LPDWORD mode);
__declspec(dllimport) xr_bool __stdcall ReadFile(HANDLE h, void* buf, xr_DWORD n, LPDWORD read, LPVOID overlapped);
__declspec(dllimport) xr_bool __stdcall WriteFile(HANDLE h, const void* buf, xr_DWORD n, LPDWORD written, LPVOID overlapped);
__declspec(dllimport) LPVOID  __stdcall VirtualAlloc(LPVOID addr, xr_SIZE_T size, xr_DWORD type, xr_DWORD protect);
__declspec(dllimport) void    __stdcall ExitProcess(unsigned code);
__declspec(dllimport) void    __stdcall GetSystemTimeAsFileTime(unsigned long long* ft);
__declspec(dllimport) xr_bool __stdcall QueryPerformanceCounter(xr_LARGEINTEGER* v);
__declspec(dllimport) xr_bool __stdcall QueryPerformanceFrequency(xr_LARGEINTEGER* v);

#endif /* XWIN_H */
