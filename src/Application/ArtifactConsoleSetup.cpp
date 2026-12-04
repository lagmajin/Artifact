#include "ArtifactConsoleSetup.hpp"

#if defined(_WIN32)
#include <clocale>
#include <cstdio>
#include <fcntl.h>
#include <io.h>
#include <iostream>
#include <windows.h>
#endif

namespace Artifact {

#if defined(_WIN32)
void configureWindowsUtf8Console() {
  if (GetConsoleWindow() != nullptr) {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
  }

  std::setlocale(LC_ALL, ".UTF-8");

  const int stdoutFd = _fileno(stdout);
  if (stdoutFd >= 0 && _isatty(stdoutFd)) {
    _setmode(stdoutFd, _O_U8TEXT);
  }

  const int stderrFd = _fileno(stderr);
  if (stderrFd >= 0 && _isatty(stderrFd)) {
    _setmode(stderrFd, _O_U8TEXT);
  }

  const int stdinFd = _fileno(stdin);
  if (stdinFd >= 0 && _isatty(stdinFd)) {
    _setmode(stdinFd, _O_U8TEXT);
  }
}

void configureWindowsBinaryConsole() {
  const int stdinFd = _fileno(stdin);
  if (stdinFd >= 0) {
    _setmode(stdinFd, _O_BINARY);
  }
  const int stdoutFd = _fileno(stdout);
  if (stdoutFd >= 0) {
    _setmode(stdoutFd, _O_BINARY);
  }
}

static void bindWindowsStandardHandleToCrt(DWORD standardHandleId,
                                           int fileDescriptor) {
  const HANDLE standardHandle = GetStdHandle(standardHandleId);
  if (standardHandle == nullptr || standardHandle == INVALID_HANDLE_VALUE) {
    return;
  }
  const intptr_t existingHandle = _get_osfhandle(fileDescriptor);
  if (existingHandle != -1 && existingHandle != -2 &&
      reinterpret_cast<HANDLE>(existingHandle) == standardHandle) {
    return;
  }

  HANDLE duplicateHandle = INVALID_HANDLE_VALUE;
  if (!DuplicateHandle(GetCurrentProcess(), standardHandle,
                       GetCurrentProcess(), &duplicateHandle, 0, TRUE,
                       DUPLICATE_SAME_ACCESS)) {
    return;
  }
  const int duplicateDescriptor =
      _open_osfhandle(reinterpret_cast<intptr_t>(duplicateHandle), _O_BINARY);
  if (duplicateDescriptor < 0) {
    CloseHandle(duplicateHandle);
    return;
  }
  if (_dup2(duplicateDescriptor, fileDescriptor) != 0) {
    _close(duplicateDescriptor);
    return;
  }
  _close(duplicateDescriptor);
}

void configureWindowsCliConsole() {
  if (GetConsoleWindow() == nullptr) {
    AttachConsole(ATTACH_PARENT_PROCESS);
  }
  bindWindowsStandardHandleToCrt(STD_INPUT_HANDLE, 0);
  bindWindowsStandardHandleToCrt(STD_OUTPUT_HANDLE, 1);
  bindWindowsStandardHandleToCrt(STD_ERROR_HANDLE, 2);
  if (GetConsoleWindow() != nullptr) {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
  }
  std::setlocale(LC_ALL, ".UTF-8");
  const int standardDescriptors[] = {0, 1, 2};
  for (const int descriptor : standardDescriptors) {
    if (_get_osfhandle(descriptor) != -1 && _get_osfhandle(descriptor) != -2) {
      _setmode(descriptor, _O_BINARY);
    }
  }
  std::cin.clear();
  std::cout.clear();
  std::cerr.clear();
}
#else
void configureWindowsUtf8Console() {}
void configureWindowsBinaryConsole() {}
void configureWindowsCliConsole() {}
#endif

}
