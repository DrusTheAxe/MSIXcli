// Copyright (C) Howard Kapustein. All rights reserved.
// Licensed under the MIT License. See LICENSE in the project root for license information.

#pragma once

namespace msixcli::winrt
{
    namespace WF = ABI::Windows::Foundation;

    using Pair = ABI::Windows::Foundation::Collections::IKeyValuePair<HSTRING, IInspectable*>;
    using Iterable = ABI::Windows::Foundation::Collections::IIterable<Pair*>;
    using Iterator = ABI::Windows::Foundation::Collections::IIterator<Pair*>;

    struct HStringDeleter
    {
        void operator()(HSTRING value) const noexcept
        {
            if (value)
            {
                WindowsDeleteString(value);
            }
        }
    };

    struct InspectableDeleter
    {
        void operator()(IInspectable* value) const noexcept
        {
            if (value)
            {
                value->Release();
            }
        }
    };

    using unique_hstring_array_ptr = wil::unique_any_array_ptr<HSTRING, wil::cotaskmem_deleter, HStringDeleter>;
    using unique_inspectable_array_ptr = wil::unique_any_array_ptr<IInspectable*, wil::cotaskmem_deleter, InspectableDeleter>;

    inline constexpr unsigned max_dump_depth{ 32 };

    inline void indent(unsigned depth) noexcept
    {
        constexpr unsigned max_indent_depth{ 128 };
        const unsigned safeDepth{ depth < max_indent_depth ? depth : max_indent_depth };
        wprintf(L"%*s", static_cast<int>(safeDepth * 4), L"");
    }

    inline HRESULT dump_inspectable(IInspectable* value) noexcept
    {
        if (!value)
        {
            wprintf(L"<null>\n");
            return S_OK;
        }

        wil::unique_hstring className;
        if (SUCCEEDED(value->GetRuntimeClassName(wil::out_param(className))))
        {
            UINT32 length{};
            PCWSTR name{ WindowsGetStringRawBuffer(className.get(), &length) };
            wprintf(L"<Inspectable: %.*ls (%p)>\n", static_cast<int>(length), name, value);
        }
        else
        {
            wprintf(L"<Inspectable: %p>\n", value);
        }
        return S_OK;
    }

    inline HRESULT dump_value(
        IInspectable* value,
        bool timeZoneIsLocal,
        unsigned depth,
        unsigned maxDepth) noexcept;

    inline HRESULT dump_propertyset(
        ABI::Windows::Foundation::Collections::IPropertySet* properties,
        bool timeZoneIsLocal,
        unsigned depth = 0,
        unsigned maxDepth = max_dump_depth) noexcept
    {
        RETURN_HR_IF_NULL(E_POINTER, properties);

        wil::com_ptr_nothrow<Iterable> iterable;
        RETURN_IF_FAILED(properties->QueryInterface(IID_PPV_ARGS(iterable.put())));

        wil::com_ptr_nothrow<Iterator> iterator;
        RETURN_IF_FAILED(iterable->First(iterator.put()));

        boolean hasCurrent{};
        RETURN_IF_FAILED(iterator->get_HasCurrent(&hasCurrent));
        while (hasCurrent)
        {
            wil::com_ptr_nothrow<Pair> pair;
            RETURN_IF_FAILED(iterator->get_Current(pair.put()));

            wil::unique_hstring key;
            RETURN_IF_FAILED(pair->get_Key(wil::out_param(key)));
            std::uint32_t length{};
            const wchar_t* name{ WindowsGetStringRawBuffer(key.get(), &length) };
            indent(depth);
            wprintf(L"%.*s: ", static_cast<int>(length), name);

            wil::com_ptr_nothrow<IInspectable> value;
            RETURN_IF_FAILED(pair->get_Value(value.put()));
            RETURN_IF_FAILED(dump_value(value.get(), timeZoneIsLocal, depth, maxDepth));

            RETURN_IF_FAILED(iterator->MoveNext(&hasCurrent));
        }
        return S_OK;
    }

    inline HRESULT dump_value(
        IInspectable* value,
        bool timeZoneIsLocal,
        unsigned depth,
        unsigned maxDepth) noexcept
    {
        if (!value)
        {
            wprintf(L"<null>\n");
            return S_OK;
        }

        // Nested IPropertySet.
        wil::com_ptr_nothrow<ABI::Windows::Foundation::Collections::IPropertySet> nested;
        if (SUCCEEDED(value->QueryInterface(IID_PPV_ARGS(nested.put()))))
        {
            if (depth >= maxDepth)
            {
                wprintf(L"<maximum depth reached>\n");
                return S_OK;
            }
            wprintf(L"{\n");
            RETURN_IF_FAILED(dump_propertyset(nested.get(), timeZoneIsLocal, depth + 1, maxDepth));
            indent(depth);
            wprintf(L"}\n");
            return S_OK;
        }

        // Boxed Windows Runtime value.
        wil::com_ptr_nothrow<WF::IPropertyValue> propertyValue;
        if (FAILED(value->QueryInterface(IID_PPV_ARGS(propertyValue.put()))))
        {
            RETURN_IF_FAILED(dump_inspectable(value));
            return S_OK;
        }

        WF::PropertyType type{};
        RETURN_IF_FAILED(propertyValue->get_Type(&type));
        switch (type)
        {
            case WF::PropertyType_Empty:
            {
                wprintf(L"<empty>\n");
                break;
            }
            case WF::PropertyType_UInt8:
            {
                std::uint8_t v{};
                RETURN_IF_FAILED(propertyValue->GetUInt8(&v));
                wprintf(L"%u\n", static_cast<std::uint32_t>(v));
                break;
            }
            case WF::PropertyType_Int16:
            {
                std::int16_t v{};
                RETURN_IF_FAILED(propertyValue->GetInt16(&v));
                wprintf(L"%hd\n", v);
                break;
            }
            case WF::PropertyType_UInt16:
            {
                std::uint16_t v{};
                RETURN_IF_FAILED(propertyValue->GetUInt16(&v));
                wprintf(L"%hu\n", v);
                break;
            }
            case WF::PropertyType_Int32:
            {
                std::int32_t v{};
                RETURN_IF_FAILED(propertyValue->GetInt32(&v));
                wprintf(L"%d\n", v);
                break;
            }
            case WF::PropertyType_UInt32:
            {
                std::uint32_t v{};
                RETURN_IF_FAILED(propertyValue->GetUInt32(&v));
                wprintf(L"%u\n", v);
                break;
            }
            case WF::PropertyType_Int64:
            {
                std::int64_t v{};
                RETURN_IF_FAILED(propertyValue->GetInt64(&v));
                wprintf(L"%lld\n", static_cast<std::int64_t>(v));
                break;
            }
            case WF::PropertyType_UInt64:
            {
                std::uint64_t v{};
                RETURN_IF_FAILED(propertyValue->GetUInt64(&v));
                wprintf(L"%llu\n", static_cast<std::uint64_t>(v));
                break;
            }
            case WF::PropertyType_Single:
            {
                float v{};
                RETURN_IF_FAILED(propertyValue->GetSingle(&v));
                wprintf(L"%g\n", static_cast<double>(v));
                break;
            }
            case WF::PropertyType_Double:
            {
                double v{};
                RETURN_IF_FAILED(propertyValue->GetDouble(&v));
                wprintf(L"%g\n", v);
                break;
            }
            case WF::PropertyType_Char16:
            {
                wchar_t v{};
                RETURN_IF_FAILED(propertyValue->GetChar16(&v));
                wprintf(L"%lc\n", v);
                break;
            }
            case WF::PropertyType_Boolean:
            {
                boolean v{};
                RETURN_IF_FAILED(propertyValue->GetBoolean(&v));
                wprintf(L"%s\n", v ? L"true" : L"false");
                break;
            }
            case WF::PropertyType_String:
            {
                wil::unique_hstring text{};
                RETURN_IF_FAILED(propertyValue->GetString(wil::out_param(text)));
                UINT32 length{};
                PCWSTR v{ WindowsGetStringRawBuffer(text.get(), &length) };
                wprintf(L"\"%.*s\"\n", static_cast<int>(length), v);
                break;
            }
            case WF::PropertyType_Inspectable:
            {
                RETURN_IF_FAILED(dump_inspectable(value));
                break;
            }
            case WF::PropertyType_DateTime:
            {
                WF::DateTime v{};
                RETURN_IF_FAILED(propertyValue->GetDateTime(&v));
                FILETIME fileTime{ wil::filetime::from_int64(static_cast<std::uint64_t>(v.UniversalTime)) };
                SYSTEMTIME systemTime{};
                RETURN_IF_FAILED(wil::filetime::to_systemtime(fileTime, timeZoneIsLocal, systemTime));
                wprintf(L"%04u-%02u-%02u %02u:%02u:%02u.%03u%ls\n",
                    systemTime.wYear, systemTime.wMonth, systemTime.wDay,
                    systemTime.wHour, systemTime.wMinute, systemTime.wSecond,
                    systemTime.wMilliseconds, timeZoneIsLocal ? L"" : L" UTC");
                break;
            }
            case WF::PropertyType_TimeSpan:
            {
                WF::TimeSpan v{};
                RETURN_IF_FAILED(propertyValue->GetTimeSpan(&v));
                const auto ticks{ v.Duration };
                const bool negative{ ticks < 0 };
                const auto magnitude{ negative ?
                    std::uint64_t{0} - static_cast<std::uint64_t>(ticks) :
                    static_cast<std::uint64_t>(ticks) };
                constexpr auto ticksPerSecond{ wil::filetime_duration::one_second };
                wprintf(L"%lld ticks (%s%llu.%07llu seconds)\n",
                    static_cast<std::int64_t>(ticks),
                    negative ? L"-" : L"",
                    static_cast<std::uint64_t>(magnitude / ticksPerSecond),
                    static_cast<std::uint64_t>(magnitude % ticksPerSecond));
                break;
            }
            case WF::PropertyType_Guid:
            {
                GUID v{};
                RETURN_IF_FAILED(propertyValue->GetGuid(&v));
                wchar_t buffer[wil::guid_string_buffer_length]{};
                StringFromGUID2(v, buffer, ARRAYSIZE(buffer));
                wprintf(L"%s\n", buffer);
                break;
            }
            case WF::PropertyType_Point:
            {
                WF::Point v{};
                RETURN_IF_FAILED(propertyValue->GetPoint(&v));
                wprintf(L"Point(X=%g, Y=%g)\n", static_cast<double>(v.X), static_cast<double>(v.Y));
                break;
            }
            case WF::PropertyType_Size:
            {
                WF::Size v{};
                RETURN_IF_FAILED(propertyValue->GetSize(&v));
                wprintf(L"Size(Width=%g, Height=%g)\n", static_cast<double>(v.Width), static_cast<double>(v.Height));
                break;
            }
            case WF::PropertyType_Rect:
            {
                WF::Rect v{};
                RETURN_IF_FAILED(propertyValue->GetRect(&v));

                wprintf(L"Rect(X=%g, Y=%g, Width=%g, Height=%g)\n",
                    static_cast<double>(v.X), static_cast<double>(v.Y),
                    static_cast<double>(v.Width), static_cast<double>(v.Height));
                break;
            }
            case WF::PropertyType_OtherType:
            {
                wprintf(L"<OtherType: unsupported>\n");
                break;
            }
            case WF::PropertyType_UInt8Array:
            {
                UINT32 count{};
                wil::unique_cotaskmem_ptr<BYTE> values;
                RETURN_IF_FAILED(propertyValue->GetUInt8Array(&count, wil::out_param(values)));

                wprintf(L"UInt8[%u] { ", count);
                for (UINT32 index{}; index < count; ++index)
                {
                    wprintf(L"%s%u", index ? L", " : L"", static_cast<unsigned>(values.get()[index]));
                }
                wprintf(L" }\n");
                break;
            }
            case WF::PropertyType_Int16Array:
            {
                UINT32 count{};
                wil::unique_cotaskmem_ptr<INT16> values;
                RETURN_IF_FAILED(propertyValue->GetInt16Array(&count, wil::out_param(values)));
                wprintf(L"Int16[%u] { ", count);
                for (UINT32 index{}; index < count; ++index)
                {
                    wprintf(L"%s%d", index ? L", " : L"", static_cast<int>(values.get()[index]));
                }
                wprintf(L" }\n");
                break;
            }
            case WF::PropertyType_UInt16Array:
            {
                UINT32 count{};
                wil::unique_cotaskmem_ptr<UINT16> values;
                RETURN_IF_FAILED(propertyValue->GetUInt16Array(&count, wil::out_param(values)));
                wprintf(L"UInt16[%u] { ", count);
                for (UINT32 index{}; index < count; ++index)
                {
                    wprintf(L"%s%u", index ? L", " : L"", static_cast<unsigned>(values.get()[index]));
                }
                wprintf(L" }\n");
                break;
            }
            case WF::PropertyType_Int32Array:
            {
                UINT32 count{};
                wil::unique_cotaskmem_ptr<INT32> values;
                RETURN_IF_FAILED(propertyValue->GetInt32Array(&count, wil::out_param(values)));
                wprintf(L"Int32[%u] { ", count);
                for (UINT32 index{}; index < count; ++index)
                {
                    wprintf(L"%s%d", index ? L", " : L"", values.get()[index]);
                }
                wprintf(L" }\n");
                break;
            }
            case WF::PropertyType_UInt32Array:
            {
                UINT32 count{};
                wil::unique_cotaskmem_ptr<UINT32> values;
                RETURN_IF_FAILED(propertyValue->GetUInt32Array(&count, wil::out_param(values)));
                wprintf(L"UInt32[%u] { ", count);
                for (UINT32 index{}; index < count; ++index)
                {
                    wprintf(L"%s%u", index ? L", " : L"", values.get()[index]);
                }
                wprintf(L" }\n");
                break;
            }
            case WF::PropertyType_Int64Array:
            {
                UINT32 count{};
                wil::unique_cotaskmem_ptr<INT64> values;
                RETURN_IF_FAILED(propertyValue->GetInt64Array(&count, wil::out_param(values)));
                wprintf(L"Int64[%u] { ", count);
                for (UINT32 index{}; index < count; ++index)
                {
                    wprintf(L"%s%lld", index ? L", " : L"", static_cast<std::int64_t>(values.get()[index]));
                }
                wprintf(L" }\n");
                break;
            }
            case WF::PropertyType_UInt64Array:
            {
                UINT32 count{};
                wil::unique_cotaskmem_ptr<UINT64> values;
                RETURN_IF_FAILED(propertyValue->GetUInt64Array(&count, wil::out_param(values)));
                wprintf(L"UInt64[%u] { ", count);
                for (UINT32 index{}; index < count; ++index)
                {
                    wprintf(L"%s%llu", index ? L", " : L"", static_cast<std::uint64_t>(values.get()[index]));
                }
                wprintf(L" }\n");
                break;
            }
            case WF::PropertyType_SingleArray:
            {
                UINT32 count{};
                wil::unique_cotaskmem_ptr<FLOAT> values;
                RETURN_IF_FAILED(propertyValue->GetSingleArray(&count, wil::out_param(values)));
                wprintf(L"Single[%u] { ", count);
                for (UINT32 index{}; index < count; ++index)
                {
                    wprintf(L"%s%g", index ? L", " : L"", static_cast<double>(values.get()[index]));
                }
                wprintf(L" }\n");
                break;
            }
            case WF::PropertyType_DoubleArray:
            {
                UINT32 count{};
                wil::unique_cotaskmem_ptr<DOUBLE> values;
                RETURN_IF_FAILED(propertyValue->GetDoubleArray(&count, wil::out_param(values)));
                wprintf(L"Double[%u] { ", count);
                for (UINT32 index{}; index < count; ++index)
                {
                    wprintf(L"%s%g", index ? L", " : L"", values.get()[index]);
                }
                wprintf(L" }\n");
                break;
            }
            case WF::PropertyType_Char16Array:
            {
                UINT32 count{};
                wil::unique_cotaskmem_ptr<WCHAR> values;
                RETURN_IF_FAILED(propertyValue->GetChar16Array(&count, wil::out_param(values)));
                wprintf(L"Char16[%u] { ", count);
                for (UINT32 index{}; index < count; ++index)
                {
                    wprintf(L"%sU+%04X", index ? L", " : L"", static_cast<unsigned>(values.get()[index]));
                }
                wprintf(L" }\n");
                break;
            }
            case WF::PropertyType_BooleanArray:
            {
                UINT32 count{};
                wil::unique_cotaskmem_ptr<boolean> values;
                RETURN_IF_FAILED(propertyValue->GetBooleanArray(&count, wil::out_param(values)));
                wprintf(L"Boolean[%u] { ", count);
                for (UINT32 index{}; index < count; ++index)
                {
                    wprintf(L"%s%s", index ? L", " : L"", values.get()[index] ? L"true" : L"false");
                }
                wprintf(L" }\n");
                break;
            }
            case WF::PropertyType_StringArray:
            {
                UINT32 count{};
                HSTRING* raw{};
                RETURN_IF_FAILED(propertyValue->GetStringArray(&count, &raw));
                unique_hstring_array_ptr values;
                values.reset(raw, count);
                wprintf(L"String[%u] { ", count);
                for (UINT32 index{}; index < count; ++index)
                {
                    UINT32 length{};
                    PCWSTR v{ WindowsGetStringRawBuffer(values[index], &length) };
                    wprintf(L"%s\"%.*s\"", index ? L", " : L"", static_cast<int>(length), v);
                }
                wprintf(L" }\n");
                break;
            }
            case WF::PropertyType_InspectableArray:
            {
                if (depth >= maxDepth)
                {
                    wprintf(L"<maximum depth reached>\n");
                    break;
                }
                UINT32 count{};
                IInspectable** raw{};
                RETURN_IF_FAILED(propertyValue->GetInspectableArray(&count, &raw));
                unique_inspectable_array_ptr values;
                values.reset(raw, count);
                wprintf(L"Inspectable[%u] {\n", count);
                for (UINT32 index{}; index < count; ++index)
                {
                    indent(depth + 1);
                    wprintf(L"[%u]: ", index);
                    RETURN_IF_FAILED(dump_value(values[index], timeZoneIsLocal, depth + 1, maxDepth));
                }
                indent(depth);
                wprintf(L"}\n");
                break;
            }
            case WF::PropertyType_DateTimeArray:
            {
                UINT32 count{};
                wil::unique_cotaskmem_ptr<WF::DateTime> values;
                RETURN_IF_FAILED(propertyValue->GetDateTimeArray(&count, wil::out_param(values)));
                wprintf(L"DateTime[%u] { ", count);
                for (UINT32 index{}; index < count; ++index)
                {
                    const FILETIME fileTime{ wil::filetime::from_int64(static_cast<std::uint64_t>(values.get()[index].UniversalTime)) };
                    SYSTEMTIME systemTime{};
                    RETURN_IF_FAILED(wil::filetime::to_systemtime(fileTime, timeZoneIsLocal, systemTime));
                    wprintf(L"%s%04u-%02u-%02u %02u:%02u:%02u.%03u%ls",
                        index ? L", " : L"",
                        systemTime.wYear, systemTime.wMonth, systemTime.wDay,
                        systemTime.wHour, systemTime.wMinute, systemTime.wSecond,
                        systemTime.wMilliseconds, timeZoneIsLocal ? L"" : L" UTC");
                }
                wprintf(L" }\n");
                break;
            }
            case WF::PropertyType_TimeSpanArray:
            {
                UINT32 count{};
                wil::unique_cotaskmem_ptr<WF::TimeSpan> values;
                RETURN_IF_FAILED(propertyValue->GetTimeSpanArray(&count, wil::out_param(values)));
                wprintf(L"TimeSpan[%u] { ", count);

                for (UINT32 index{}; index < count; ++index)
                {
                    const auto ticks{ values.get()[index].Duration };
                    const bool negative{ ticks < 0 };
                    const auto magnitude{ negative ?
                        std::uint64_t{0} - static_cast<std::uint64_t>(ticks) :
                        static_cast<std::uint64_t>(ticks) };
                    constexpr auto ticksPerSecond = wil::filetime_duration::one_second;
                    wprintf(L"%s%s%llu.%07llu seconds",
                        index ? L", " : L"",
                        negative ? L"-" : L"",
                        static_cast<std::uint64_t>(magnitude / ticksPerSecond),
                        static_cast<std::uint64_t>(magnitude % ticksPerSecond));
                }
                wprintf(L" }\n");
                break;
            }
            case WF::PropertyType_GuidArray:
            {
                UINT32 count{};
                wil::unique_cotaskmem_ptr<GUID> values;
                RETURN_IF_FAILED(propertyValue->GetGuidArray(&count, wil::out_param(values)));
                wprintf(L"Guid[%u] { ", count);
                for (UINT32 index{}; index < count; ++index)
                {
                    wchar_t buffer[wil::guid_string_buffer_length]{};
                    StringFromGUID2(values.get()[index], buffer, ARRAYSIZE(buffer));
                    wprintf(L"%s%s", index ? L", " : L"", buffer);
                }
                wprintf(L" }\n");
                break;
            }
            case WF::PropertyType_PointArray:
            {
                UINT32 count{};
                wil::unique_cotaskmem_ptr<WF::Point> values;
                RETURN_IF_FAILED(propertyValue->GetPointArray(&count, wil::out_param(values)));
                wprintf(L"Point[%u] { ", count);
                for (UINT32 index{}; index < count; ++index)
                {
                    const auto& v{ values.get()[index] };
                    wprintf(L"%s(%g, %g)", index ? L", " : L"", static_cast<double>(v.X), static_cast<double>(v.Y));
                }
                wprintf(L" }\n");
                break;
            }
            case WF::PropertyType_SizeArray:
            {
                UINT32 count{};
                wil::unique_cotaskmem_ptr<WF::Size> values;
                RETURN_IF_FAILED(propertyValue->GetSizeArray(&count, wil::out_param(values)));
                wprintf(L"Size[%u] { ", count);
                for (UINT32 index{}; index < count; ++index)
                {
                    const auto& v{ values.get()[index] };
                    wprintf(L"%s(%g x %g)", index ? L", " : L"", static_cast<double>(v.Width), static_cast<double>(v.Height));
                }
                wprintf(L" }\n");
                break;
            }
            case WF::PropertyType_RectArray:
            {
                UINT32 count{};
                wil::unique_cotaskmem_ptr<WF::Rect> values;
                RETURN_IF_FAILED(propertyValue->GetRectArray(&count, wil::out_param(values)));
                wprintf(L"Rect[%u] { ", count);
                for (UINT32 index{}; index < count; ++index)
                {
                    const auto& v{ values.get()[index] };
                    wprintf(L"%s(%g, %g, %g, %g)",
                        index ? L", " : L"",
                        static_cast<double>(v.X),
                        static_cast<double>(v.Y),
                        static_cast<double>(v.Width),
                        static_cast<double>(v.Height));
                }
                wprintf(L" }\n");
                break;
            }
            case WF::PropertyType_OtherTypeArray:
            {
                wprintf(L"<OtherTypeArray: unsupported>\n");
                break;
            }
            default:
            {
                wprintf(L"<PropertyType %u>\n", static_cast<unsigned>(type));
                break;
            }
        }
        return S_OK;
    }
}
