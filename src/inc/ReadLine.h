// Copyright (C) Howard Kapustein. All rights reserved.
// Licensed under the MIT License. See LICENSE in the project root for license information.

#pragma once

#include <windows.h>

#include <cstdio>
#include <cwchar>
#include <limits>

#include <wil/resource.h>
#include <wil/result.h>

// Reads text using stdin's CRT encoding. EOF after characters completes the line;
// EOF before any characters returns ERROR_HANDLE_EOF. Empty lines are allowed.
inline HRESULT ReadLine(wil::unique_process_heap_string& string) noexcept
{
    string.reset();
    size_t capacity{ 128 };
    auto buffer{ wil::make_process_heap_string_nothrow(nullptr, capacity - 1) };
    RETURN_IF_NULL_ALLOC(buffer.get());
    size_t length{};

    for (;;)
    {
        const wint_t character{ std::fgetwc(stdin) };
        if (character == WEOF)
        {
            RETURN_HR_IF(HRESULT_FROM_WIN32(ERROR_READ_FAULT), std::ferror(stdin) != 0);
            RETURN_HR_IF(HRESULT_FROM_WIN32(ERROR_HANDLE_EOF), length == 0);
            break;
        }
        if (character == L'\n')
        {
            if ((length != 0) && (buffer.get()[length - 1] == L'\r'))
            {
                --length;
            }
            break;
        }

        if (length == capacity - 1)
        {
            RETURN_HR_IF(E_OUTOFMEMORY, capacity > (std::numeric_limits<size_t>::max)() / sizeof(wchar_t) / 2);
            const size_t newCapacity{ capacity * 2 };
            const auto grown{ static_cast<PWSTR>(::HeapReAlloc(::GetProcessHeap(), 0, buffer.get(), newCapacity * sizeof(wchar_t))) };
            RETURN_IF_NULL_ALLOC(grown);
            // HeapReAlloc has taken ownership of the previous allocation.
            (void)buffer.release();
            buffer.reset(grown);
            capacity = newCapacity;
        }
        buffer.get()[length++] = static_cast<wchar_t>(character);
    }

    buffer.get()[length] = L'\0';
    string = wistd::move(buffer);
    return S_OK;
}
