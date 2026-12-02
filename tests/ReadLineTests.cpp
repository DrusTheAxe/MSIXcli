// Copyright (C) Howard Kapustein. All rights reserved.
// Licensed under the MIT License. See LICENSE in the project root for license information.

#include <ReadLine.h>

#define CHECK(condition) RETURN_HR_IF_MSG(E_FAIL, !(condition), "%hs", #condition)

// Feed: "hello world\n\n", 4096 'x' characters, "\nnext\nfinal" then EOF.
HRESULT TestReadLine() noexcept
{
    wil::unique_process_heap_string line;
    RETURN_IF_FAILED(ReadLine(line));
    CHECK(std::wcscmp(line.get(), L"hello world") == 0);
    RETURN_IF_FAILED(ReadLine(line));
    CHECK(line && line.get()[0] == L'\0');
    RETURN_IF_FAILED(ReadLine(line));
    CHECK(std::wcslen(line.get()) == 4096);
    for (size_t index = 0; index < 4096; ++index)
    {
        CHECK(line.get()[index] == L'x');
    }
    RETURN_IF_FAILED(ReadLine(line));
    CHECK(std::wcscmp(line.get(), L"next") == 0);
    RETURN_IF_FAILED(ReadLine(line));
    CHECK(std::wcscmp(line.get(), L"final") == 0);
    CHECK(ReadLine(line) == HRESULT_FROM_WIN32(ERROR_HANDLE_EOF));
    CHECK(!line);
    return S_OK;
}

int wmain()
{
    const HRESULT hr{ TestReadLine() };
    if (FAILED(hr))
    {
        std::fwprintf(stderr, L"ReadLine tests failed: 0x%08lX\n", static_cast<ULONG>(hr));
        return 1;
    }
    std::wprintf(L"ReadLine tests passed.\n");
    return 0;
}
