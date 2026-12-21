// Copyright (C) Howard Kapustein. All rights reserved.
// Licensed under the MIT License. See LICENSE in the project root for license information.

#include <stdio.h>
#include <string.h>
#include <windows.h>
#include <processthreadsapi.h>

int wmain()
{
    PCWSTR commandLine{ GetCommandLineW() };
    DWORD processId{ GetCurrentProcessId() };
    DWORD processPriority{ GetPriorityClass(GetCurrentProcess()) };
    DWORD processorNumber{ GetCurrentProcessorNumber() };
    STARTUPINFOW startupInfo{};
    GetStartupInfoW(&startupInfo);
    wprintf(L"CommandLine      : %ls\n"
            L"StartupInfo\n"
            L"  cb             : %u\n"
            L"  lpDesktop      : %ls\n"
            L"  lpTitle        : %ls\n"
            L"  dwX            : %u\n"
            L"  dwY            : %u\n"
            L"  dwXSize        : %u\n"
            L"  dwYSize        : %u\n"
            L"  dwXCountChars  : %u\n"
            L"  dwYCountChars  : %u\n"
            L"  dwFillAttribute: %u\n"
            L"  dwFlags        : %u\n"
            L"  wShowWindow    : %hu\n"
            L"Process\n"
            L"  Id             : %u\n"
            L"  Priority       : 0x%X\n"
            L"  ProcessorNumber: %u\n",
            commandLine,
            startupInfo.cb,
            startupInfo.lpDesktop ? startupInfo.lpDesktop : L"<null>",
            startupInfo.lpTitle ? startupInfo.lpTitle : L"<null>",
            startupInfo.dwX, startupInfo.dwY, startupInfo.dwXSize, startupInfo.dwYSize,
            startupInfo.dwXCountChars, startupInfo.dwYCountChars,
            startupInfo.dwFillAttribute,
            startupInfo.dwFlags,
            startupInfo.wShowWindow,
            processId, processPriority, processorNumber);

    if (wcsstr(commandLine, L"test.wait") != nullptr)
    {
        wprintf(L"Press ENTER to exit");
        wchar_t buffer[100]{};
        fgetws(buffer, ARRAYSIZE(buffer), stdin);
    }

    return 0;
}
