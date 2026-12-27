#pragma once
// HttpWinTests only: the few Windows types and calls Source/Platform/HttpWin.cpp
// uses, so its request code can run on macOS. Bodies are in HttpWinTests.cpp.
#include <cstdint>

using BOOL = int;
using DWORD = std::uint32_t;
using DWORD_PTR = std::uintptr_t;
using LPVOID = void*;
#define CALLBACK
#define TRUE 1
#define FALSE 0
#define CP_UTF8 65001
#define ERROR_SUCCESS 0u

DWORD GetLastError();
int MultiByteToWideChar(unsigned, DWORD, const char*, int, wchar_t*, int);
