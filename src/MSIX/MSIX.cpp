// Copyright (C) Howard Kapustein. All rights reserved.
// Licensed under the MIT License. See LICENSE in the project root for license information.

#include "pch.h"

#include <windows.h>
#include <StreamOverFile.h>

#if !defined(MSIXADMIN)
#define MSIXADMIN 1
#endif

#if !defined(MSIX_EXE_NAME)
#if MSIXADMIN == 0
#define MSIX_EXE_NAME   L"msix"
#else
#define MSIX_EXE_NAME   L"msixadmin"
#endif
#endif

#include "Help.h"
#include "Command_Tree.h"

static bool g_benchmark{};

[[noreturn]] void UnknownArgument(PCWSTR arg)
{
    wprintf(L"Error 0x00000001: Unknown argument\n"
            L"    Full command line: '%ls'\n"
            L"Argument: %ls\n",
            GetCommandLine(), arg);
    ::ExitProcess(1);
}

[[noreturn]] void UnsupportedArgument(PCWSTR arg)
{
    wprintf(L"Error 0x00000001: Unsupported argument\n"
            L"    Full command line: '%ls'\n"
            L"Argument: %ls\n",
            GetCommandLine(), arg);
    ::ExitProcess(1);
}

[[noreturn]] void UnknownFileType(PCWSTR filename)
{
    wprintf(L"Error 0x00000001: Unknown file type\n"
            L"    Full command line: '%ls'\n"
            L"Argument: %ls\n",
            GetCommandLine(), filename);
    ::ExitProcess(1);
}

HRESULT FindPackageDependencies(
    PCWSTR packageFamilyName,
    std::uint32_t& packageDependencyIdsCount,
    PWSTR** packageDependencyIds)
{
    packageDependencyIdsCount = 0;
    *packageDependencyIds = nullptr;

    decltype(::FindPackageDependency)* findPackageDependencyFunction{};

    wil::unique_hmodule module;
    RETURN_IF_FAILED(wil::win32::load_library(L"kernelbase.dll", wil::out_param(module)));
    if (module)
    {
        RETURN_IF_FAILED(wil::win32::try_get_function(module.get(), "FindPackageDependency", &findPackageDependencyFunction));
    }
    if (!findPackageDependencyFunction)
    {
        return S_OK;
    }

    FindPackageDependencyCriteria findPackageDependencyCriteria{};
    findPackageDependencyCriteria.PackageFamilyName = packageFamilyName;
    RETURN_IF_FAILED(findPackageDependencyFunction(&findPackageDependencyCriteria, &packageDependencyIdsCount, packageDependencyIds));
    return S_OK;
}

HRESULT GetPackageDependencyResolvedToPackageFullName(
    PCWSTR packageDependencyId,
    PWSTR* packageFullName)
{
    *packageFullName = nullptr;

    decltype(::GetResolvedPackageFullNameForPackageDependency)* getResolvedPackageFullNameForPackageDependencyFunction{};

    wil::unique_hmodule module;
    RETURN_IF_FAILED(wil::win32::load_library(L"kernelbase.dll", wil::out_param(module)));
    if (module)
    {
        RETURN_IF_FAILED(wil::win32::try_get_function(module.get(), "GetResolvedPackageFullNameForPackageDependency", &getResolvedPackageFullNameForPackageDependencyFunction));
    }
    if (!getResolvedPackageFullNameForPackageDependencyFunction)
    {
        return S_OK;
    }

    RETURN_IF_FAILED(getResolvedPackageFullNameForPackageDependencyFunction(packageDependencyId, packageFullName));
    return S_OK;
}

HRESULT ActivateInstance(
    IInspectable** inspectable,
    PCWSTR activatableClassId)
{
    *inspectable = nullptr;
    HSTRING_HEADER classIdHeader{};
    HSTRING classId{};
    RETURN_IF_FAILED(::WindowsCreateStringReference(activatableClassId, static_cast<std::uint32_t>(wcslen(activatableClassId)), &classIdHeader, &classId));
    RETURN_IF_FAILED(::RoActivateInstance(classId, inspectable));
    return S_OK;
}

HRESULT ActivateInstance(
    wil::com_ptr_nothrow<IInspectable>& inspectable,
    PCWSTR activatableClassId)
{
    RETURN_IF_FAILED(ActivateInstance(inspectable.put(), activatableClassId));
    return S_OK;
}

HRESULT GetActivationFactory(
    IInspectable** inspectable,
    PCWSTR activatableClassId)
{
    *inspectable = nullptr;
    HSTRING_HEADER classIdHeader{};
    HSTRING classId{};
    RETURN_IF_FAILED(::WindowsCreateStringReference(activatableClassId, static_cast<std::uint32_t>(wcslen(activatableClassId)), &classIdHeader, &classId));
    RETURN_IF_FAILED(::RoGetActivationFactory(classId, IID_PPV_ARGS(inspectable)));
    return S_OK;
}

HRESULT GetActivationFactory(
    wil::com_ptr_nothrow<IInspectable>& inspectable,
    PCWSTR activatableClassId)
{
    RETURN_IF_FAILED(GetActivationFactory(inspectable.put(), activatableClassId));
    return S_OK;
}

template<typename T>
HRESULT GetActivationFactory(
    wil::com_ptr_nothrow<T>& factory,
    PCWSTR activatableClassId)
{
    factory.reset();
    HSTRING_HEADER classIdHeader{};
    HSTRING classId{};
    RETURN_IF_FAILED(::WindowsCreateStringReference(activatableClassId, static_cast<std::uint32_t>(wcslen(activatableClassId)), &classIdHeader, &classId));
    RETURN_IF_FAILED(::RoGetActivationFactory(classId, IID_PPV_ARGS(factory.put())));
    return S_OK;
}

HRESULT FindProvisionedPackageFullNames(
    ABI::Windows::Management::Deployment::IPackageManager9* packageManager9,
    wil::unique_cotaskmem_array_ptr<wil::unique_cotaskmem_string>& packageFullNames,
    bool sort = false)
{
    packageFullNames.reset();

    wil::com_ptr_nothrow<ABI::Windows::Foundation::Collections::IVector<ABI::Windows::ApplicationModel::Package*>> packages;
    RETURN_IF_FAILED(packageManager9->FindProvisionedPackages(packages.put()));
    std::uint32_t count{};
    RETURN_IF_FAILED(packages->get_Size(&count));

    auto allocation{ wil::make_unique_cotaskmem_nothrow<PWSTR[]>(count) };
    RETURN_IF_NULL_ALLOC(allocation);
    wil::unique_cotaskmem_array_ptr<wil::unique_cotaskmem_string> stringsFullNames{ allocation.release(), count };

    for (std::uint32_t index = 0; index < count; ++index)
    {
        wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackage> package;
        RETURN_IF_FAILED(packages->GetAt(index, package.put()));
        wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackageId> packageId;
        RETURN_IF_FAILED(package->get_Id(packageId.put()));
        wil::unique_hstring packageFullName;
        RETURN_IF_FAILED(packageId->get_FullName(wil::out_param(packageFullName)));
        PCWSTR fullName{ WindowsGetStringRawBuffer(packageFullName.get(), nullptr) };
        auto string{ wil::make_cotaskmem_string_nothrow(fullName) };
        RETURN_IF_NULL_ALLOC(string);
        stringsFullNames[index] = string.release();
    }

    if (sort)
    {
        qsort(stringsFullNames.get(), count, sizeof(PWSTR), wil::compare_wstring_nocase);
    }

    packageFullNames = wistd::move(stringsFullNames);
    return S_OK;
}

HRESULT FindProvisionedPackageFamilyNames(
    ABI::Windows::Management::Deployment::IPackageManager9* packageManager9,
    wil::unique_cotaskmem_array_ptr<wil::unique_cotaskmem_string>& packageFamilyNames,
    bool sort = false)
{
    packageFamilyNames.reset();

    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager9> packageManager9local;
    if (!packageManager9)
    {
        wil::com_ptr_nothrow<IInspectable> inspectable;
        RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_Management_Deployment_PackageManager));
        RETURN_IF_FAILED(inspectable.query_to(packageManager9local.put()));
        packageManager9 = packageManager9local.get();
    }

    wil::com_ptr_nothrow<ABI::Windows::Foundation::Collections::IVector<ABI::Windows::ApplicationModel::Package*>> packages;
    RETURN_IF_FAILED(packageManager9->FindProvisionedPackages(packages.put()));
    std::uint32_t count{};
    RETURN_IF_FAILED(packages->get_Size(&count));

    auto allocation{ wil::make_unique_cotaskmem_nothrow<PWSTR[]>(count) };
    RETURN_IF_NULL_ALLOC(allocation);
    wil::unique_cotaskmem_array_ptr<wil::unique_cotaskmem_string> stringsFamilyNames{ allocation.release(), count };

    for (std::uint32_t index = 0; index < count; ++index)
    {
        wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackage> package;
        RETURN_IF_FAILED(packages->GetAt(index, package.put()));
        wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackageId> packageId;
        RETURN_IF_FAILED(package->get_Id(packageId.put()));
        wil::unique_hstring packageFamilyName;
        RETURN_IF_FAILED(packageId->get_FamilyName(wil::out_param(packageFamilyName)));
        PCWSTR fullName{ WindowsGetStringRawBuffer(packageFamilyName.get(), nullptr) };
        auto string{ wil::make_cotaskmem_string_nothrow(fullName) };
        RETURN_IF_NULL_ALLOC(string);
        stringsFamilyNames[index] = string.release();
    }

    if (sort)
    {
        qsort(stringsFamilyNames.get(), count, sizeof(PWSTR), wil::compare_wstring_nocase);
    }

    packageFamilyNames = wistd::move(stringsFamilyNames);
    return S_OK;
}

class PackageX
{
public:
    PackageX() = default;

public:
    static HRESULT Make(ABI::Windows::ApplicationModel::IPackage* package, PackageX& packageX)
    {
        packageX.m_package = package;
        RETURN_IF_FAILED(package->QueryInterface(IID_PPV_ARGS(packageX.m_package2.put())));
        RETURN_IF_FAILED(package->QueryInterface(IID_PPV_ARGS(packageX.m_package3.put())));
        RETURN_IF_FAILED(package->QueryInterface(IID_PPV_ARGS(packageX.m_package4.put())));
        RETURN_IF_FAILED(package->QueryInterface(IID_PPV_ARGS(packageX.m_package8.put())));
        RETURN_IF_FAILED(package->QueryInterface(IID_PPV_ARGS(packageX.m_package9.put())));
        return S_OK;
    }

    ABI::Windows::ApplicationModel::IPackage* operator->()
    {
        return m_package.get();
    }

    ABI::Windows::ApplicationModel::IPackage2* package2()
    {
        return m_package2.get();
    }

    ABI::Windows::ApplicationModel::IPackage3* package3()
    {
        return m_package3.get();
    }

    ABI::Windows::ApplicationModel::IPackage4* package4()
    {
        return m_package4.get();
    }

    ABI::Windows::ApplicationModel::IPackage8* package8()
    {
        return m_package8.get();
    }

    ABI::Windows::ApplicationModel::IPackage9* package9()
    {
        return m_package9.get();
    }

private:
    wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackage> m_package;
    wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackage2> m_package2;
    wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackage3> m_package3;
    wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackage4> m_package4;
    wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackage8> m_package8;
    wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackage9> m_package9;
};

HRESULT ToPackageType(
    PackageX& package,
    ABI::Windows::Management::Deployment::PackageTypes& packageType)
{
    boolean value{};
    RETURN_IF_FAILED(package->get_IsFramework(&value));
    if (value)
    {
        packageType = ABI::Windows::Management::Deployment::PackageTypes_Framework;
        return S_OK;
    }

    RETURN_IF_FAILED(package.package2()->get_IsResourcePackage(&value));
    if (value)
    {
        packageType = ABI::Windows::Management::Deployment::PackageTypes_Resource;
        return S_OK;
    }

    RETURN_IF_FAILED(package.package4()->get_IsOptional(&value));
    if (value)
    {
        packageType = ABI::Windows::Management::Deployment::PackageTypes_Optional;
        return S_OK;
    }

    RETURN_IF_FAILED(package.package2()->get_IsBundle(&value));
    if (value)
    {
        packageType = ABI::Windows::Management::Deployment::PackageTypes_Bundle;
        return S_OK;
    }

    packageType = ABI::Windows::Management::Deployment::PackageTypes_Main;
    return S_OK;
}

constexpr auto PackageTypes_Error{ ABI::Windows::Management::Deployment::PackageTypes_Xap };
ABI::Windows::Management::Deployment::PackageTypes ToPackageTypes(PCWSTR string, PCWSTR allowed = L"*mfrbo")
{
    auto packageTypes{ ABI::Windows::Management::Deployment::PackageTypes_None };
    for (auto c = *string; c != L'\0'; c = *++string)
    {
        if (wcschr(allowed, c) == nullptr)
        {
            return PackageTypes_Error;
        }
        else if (c == L'*')
        {
            return ABI::Windows::Management::Deployment::PackageTypes_All;
        }
        else if (c == L'm')
        {
            packageTypes |= ABI::Windows::Management::Deployment::PackageTypes_Main;
        }
        else if (c == L'f')
        {
            packageTypes |= ABI::Windows::Management::Deployment::PackageTypes_Framework;
        }
        else if (c == L'r')
        {
            packageTypes |= ABI::Windows::Management::Deployment::PackageTypes_Resource;
        }
        else if (c == L'b')
        {
            packageTypes |= ABI::Windows::Management::Deployment::PackageTypes_Bundle;
        }
        else if (c == L'o')
        {
            packageTypes |= ABI::Windows::Management::Deployment::PackageTypes_Optional;
        }
        else
        {
            // Invalid
            return PackageTypes_Error;
        }
    }
    return packageTypes;
}

void PrintError(int indentLength, HRESULT hr)
{
    wil::unique_hlocal_string message{ wil::format_message_nothrow(hr) };
    wprintf(L"%*ls***ERROR 0x%08X %ls", indentLength, L"", hr, message.get());
}

void PrintError(PCWSTR prefix, HRESULT hr)
{
    wil::unique_hlocal_string message{ wil::format_message_nothrow(hr) };
    wprintf(L"%ls***ERROR 0x%08X %ls", prefix, hr, message.get());
}

void PrintKeyValueError(int keyLength, PCWSTR key, HRESULT hr)
{
    wil::unique_hlocal_string message{ wil::format_message_nothrow(hr) };
    wprintf(L"%*ls : ***ERROR 0x%08X %ls", keyLength, key, hr, message.get());
}

void PrintKeyValueError(int indentLength, int keyLength, PCWSTR key, HRESULT hr)
{
    wil::unique_hlocal_string message{ wil::format_message_nothrow(hr) };
    wprintf(L"%*ls%*ls : ***ERROR 0x%08X %ls", indentLength, L"", keyLength, key, hr, message.get());
}

void PrintKeyValueError(PCWSTR key, HRESULT hr)
{
    wil::unique_hlocal_string message{ wil::format_message_nothrow(hr) };
    wprintf(L"%-30ls : ***ERROR 0x%08X %ls", key, hr, message.get());
}

void PrintKeyValueError(PCWSTR prefix, PCWSTR key, HRESULT hr)
{
    wil::unique_hlocal_string message{ wil::format_message_nothrow(hr) };
    wprintf(L"%ls%-30ls : ***ERROR 0x%08X %ls", prefix, key, hr, message.get());
}

void PrintValue(PCWSTR key)
{
    wprintf(L"%-30ls :\n", key);
}

void PrintValue(PCWSTR prefix, PCWSTR key)
{
    wprintf(L"%ls%-30ls :\n", prefix, key);
}

void PrintValue(int indentLength, PCWSTR value)
{
    wprintf(L"%*s%ls\n", indentLength, L"", value);
}

void PrintValue(int indentLength, int keyLength, PCWSTR key)
{
    wprintf(L"%*s%*ls :\n", indentLength, L"", keyLength, key);
}

void PrintValue(int indentLength, int keyLength, PCWSTR key, PCWSTR value)
{
    wprintf(L"%*s%*ls : %ls\n", indentLength, L"", keyLength, key, value);
}

void PrintValue(int indentLength, int keyLength, PCWSTR key, const wil::unique_hstring& value)
{
    PrintValue(indentLength, keyLength, key, WindowsGetStringRawBuffer(value.get(), nullptr));
}

void PrintValue(int indentLength, int keyLength, PCWSTR key, HRESULT hr, PCWSTR value)
{
    if (FAILED(hr))
    {
        PrintKeyValueError(indentLength, keyLength, key, hr);
    }
    else
    {
        wprintf(L"%*s%*ls : %ls\n", indentLength, L"", keyLength, key, value);
    }
}

void PrintValue(int indentLength, int keyLength, PCWSTR key, HRESULT hr, const wil::unique_hstring& value)
{
    PrintValue(indentLength, keyLength, key, hr, WindowsGetStringRawBuffer(value.get(), nullptr));
}

void PrintIndexValueError(int indexLength, std::uint32_t index, HRESULT hr)
{
    wil::unique_hlocal_string message{ wil::format_message_nothrow(hr) };
    wprintf(L"#%*u : ***ERROR 0x%08X %ls", indexLength, index, hr, message.get());
}

void PrintIndex(int indentLength, std::uint32_t index)
{
    wprintf(L"%*ls#%u\n", indentLength, L"", index);
}

void PrintIndexValueError(int indentLength, int indexLength, std::uint32_t index, HRESULT hr)
{
    wil::unique_hlocal_string message{ wil::format_message_nothrow(hr) };
    wprintf(L"%*ls#%*u : ***ERROR 0x%08X %ls", indentLength, L"", indexLength, index, hr, message.get());
}

void PrintIndexValue(int indentLength, int indexLength, std::uint32_t index, HRESULT hr, PCWSTR value)
{
    if (FAILED(hr))
    {
        PrintIndexValueError(indentLength, indexLength, index, hr);
    }
    else
    {
        wprintf(L"%*s#%*u : %ls\n", indentLength, L"", indexLength, index, value);
    }
}

void PrintIndexValue(int indentLength, int keyLength, std::uint32_t index, HRESULT hr, const wil::unique_hstring& value)
{
    PrintIndexValue(indentLength, keyLength, index, hr, WindowsGetStringRawBuffer(value.get(), nullptr));
}

void PrintValue(PCWSTR key, HRESULT hr, PCWSTR value)
{
    if (FAILED(hr))
    {
        PrintKeyValueError(key, hr);
    }
    else
    {
        wprintf(L"%-30ls : %ls\n", key, value);
    }
}

void PrintValue(PCWSTR prefix, PCWSTR key, HRESULT hr, PCWSTR value)
{
    if (FAILED(hr))
    {
        PrintKeyValueError(key, hr);
    }
    else
    {
        wprintf(L"%s%-30ls : %ls\n", prefix, key, value);
    }
}

void PrintValue(PCWSTR key, HRESULT hr, const wil::unique_hstring& value)
{
    if (FAILED(hr))
    {
        PrintKeyValueError(key, hr);
    }
    else
    {
        PrintValue(key, hr, WindowsGetStringRawBuffer(value.get(), nullptr));
    }
}

constexpr int HexToDigit(wchar_t c)
{
    if ((c >= '0') && (c <= '9'))
    {
        return c - '0';
    }
    else if ((c >= 'A') && (c <= 'F'))
    {
        return c - 'A' + 10;
    }
    else if ((c >= 'a') && (c <= 'f'))
    {
        return c - 'f' + 10;
    }
    else
    {
        return -1;
    }
}

inline int HexByteToInteger(PCWSTR string)
{
    const auto hi{ HexToDigit(*string) };
    if (hi >= 0)
    {
        const auto lo{ HexToDigit(*++string) };
        if (lo > 0)
        {
            if (*++string == L'\0')
            {
                return (hi << 4) | lo;
            }
        }
    }
    return -1;
}

HRESULT TryParseInteger(PCWSTR value, std::uint32_t& integer, PCWSTR& endOfParse)
{
    wchar_t* endOfString{};
    const auto n{ wcstoul(value, &endOfString, 10) };
    endOfParse = endOfString;
    RETURN_HR_IF(E_INVALIDARG, (errno != 0));
    RETURN_HR_IF(E_INVALIDARG, n > UINT32_MAX);
    integer = static_cast<std::uint32_t>(n);
    return S_OK;
}

HRESULT TryParseInteger(PCWSTR value, std::uint16_t& integer, PCWSTR& endOfParse)
{
    wchar_t* endOfString{};
    const auto n{ wcstoul(value, &endOfString, 10) };
    endOfParse = endOfString;
    RETURN_HR_IF(E_INVALIDARG, (errno != 0));
    RETURN_HR_IF(E_INVALIDARG, n > UINT16_MAX);
    integer = static_cast<std::uint16_t>(n);
    return S_OK;
}

constexpr std::uint64_t ToVersion(
    std::uint16_t a,
    std::uint16_t b,
    std::uint16_t c,
    std::uint16_t d)
{
    return (static_cast<std::uint64_t>(a) << 48) |
           (static_cast<std::uint64_t>(b) << 32) |
           (static_cast<std::uint64_t>(c) << 16) |
           static_cast<std::uint64_t>(d);
}

HRESULT ToVersion(PCWSTR value, std::uint64_t& version, bool allowWildcard=false)
{
    if (wil::string_starts_with(value, L"0x"))
    {
        wchar_t* endOfString{};
        version = ::wcstoull(value, &endOfString, 16);
        RETURN_HR_IF(E_INVALIDARG, (errno != 0) || (endOfString && *endOfString));
    }
    else
    {
        if (allowWildcard && (value[0] == L'*') && (value[1] == L'\0'))
        {
            version = 0xFFFFFFFFFFFFFFFFllu;
        }
        else
        {
            std::uint16_t n{};
            PCWSTR endOfParse{};
            RETURN_IF_FAILED(TryParseInteger(value, n, endOfParse));
            RETURN_HR_IF(E_INVALIDARG, *endOfParse != L'.');
            version = static_cast<std::uint64_t>(n) << 48;
            value = endOfParse + 1;
            if (allowWildcard && (value[0] == L'*') && (value[1] == L'\0'))
            {
                version |= 0x0000FFFFFFFFFFFFllu;
            }
            else
            {
                RETURN_IF_FAILED(TryParseInteger(value, n, endOfParse));
                RETURN_HR_IF(E_INVALIDARG, *endOfParse != L'.');
                version |= static_cast<std::uint64_t>(n) << 32;
                value = endOfParse + 1;
                if (allowWildcard && (value[0] == L'*') && (value[1] == L'\0'))
                {
                    version |= 0x00000000FFFFFFFFllu;
                }
                else
                {
                    RETURN_IF_FAILED(TryParseInteger(value, n, endOfParse));
                    RETURN_HR_IF(E_INVALIDARG, *endOfParse != L'.');
                    version |= static_cast<std::uint64_t>(n) << 16;
                    value = endOfParse + 1;
                    if (allowWildcard && (value[0] == L'*') && (value[1] == L'\0'))
                    {
                        version |= 0x000000000000FFFFllu;
                    }
                    else
                    {
                        RETURN_IF_FAILED(TryParseInteger(value, n, endOfParse));
                        RETURN_HR_IF(E_INVALIDARG, *endOfParse != L'\0');
                        version |= static_cast<std::uint64_t>(n);
                    }
                }
            }
        }
    }
    return S_OK;
}

HRESULT ToMaxVersion(PCWSTR value, std::uint64_t& version)
{
    RETURN_IF_FAILED(ToVersion(value, version, true));
    return S_OK;
}

UINT64 ToVersion(const ABI::Windows::ApplicationModel::PackageVersion value)
{
    return (static_cast<std::uint64_t>(value.Major) << 48) |
           (static_cast<std::uint64_t>(value.Minor) << 32) |
           (static_cast<std::uint64_t>(value.Build) << 16) |
           static_cast<std::uint64_t>(value.Revision);
}

void PrintValue(int indentLength, int keyLength, PCWSTR key, HRESULT hr, const ABI::Windows::ApplicationModel::PackageVersion value)
{
    if (FAILED(hr))
    {
        PrintKeyValueError(key, hr);
    }
    else
    {
        const std::uint64_t version{ (static_cast<std::uint64_t>(value.Major) << 48) |
                                     (static_cast<std::uint64_t>(value.Minor) << 32) |
                                     (static_cast<std::uint64_t>(value.Build) << 16) |
                                     static_cast<std::uint64_t>(value.Revision) };
        wprintf(L"%*ls%*ls : %hu.%hu.%hu.%hu (0x%016llX)\n", indentLength, L"", keyLength, key, value.Major, value.Minor, value.Build, value.Revision, version);
    }
}

constexpr PCWSTR ToString(const ABI::Windows::System::ProcessorArchitecture architecture)
{
    switch (architecture)
    {
        case ABI::Windows::System::ProcessorArchitecture_X86:        return L"X86";
        case ABI::Windows::System::ProcessorArchitecture_Arm:        return L"ARM";
        case ABI::Windows::System::ProcessorArchitecture_X64:        return L"X64";
        case ABI::Windows::System::ProcessorArchitecture_Neutral:    return L"Neutral";
        case ABI::Windows::System::ProcessorArchitecture_Arm64:      return L"ARM64";
        case ABI::Windows::System::ProcessorArchitecture_X86OnArm64: return L"x86 on ARM64 (CHPE)";
        case ABI::Windows::System::ProcessorArchitecture_Unknown:    return L"Unknown";
        default: return nullptr;
    }
}

void PrintValue(int indentLength, int keyLength, PCWSTR key, HRESULT hr, const ABI::Windows::System::ProcessorArchitecture& value)
{
    if (FAILED(hr))
    {
        PrintKeyValueError(indentLength, keyLength, key, hr);
    }
    else
    {
        PCWSTR architecture{ ToString(value) };
        if (architecture)
        {
            PrintValue(indentLength, keyLength, key, architecture);
        }
        else
        {
            wprintf(L"%*ls%*ls : ??? (%d)\n", indentLength, L"", keyLength, key, value);
        }
    }
}

constexpr PCWSTR ToString(const APPX_PACKAGE_ARCHITECTURE2 architecture)
{
    static_assert(static_cast<int>(APPX_PACKAGE_ARCHITECTURE2_X86) == static_cast<int>(ABI::Windows::System::ProcessorArchitecture_X86), "APPX_PACKAGE_ARCHITECTURE2_X86 != ABI::Windows::System::ProcessorArchitecture_X86");
    static_assert(static_cast<int>(APPX_PACKAGE_ARCHITECTURE2_ARM) == static_cast<int>(ABI::Windows::System::ProcessorArchitecture_Arm), "APPX_PACKAGE_ARCHITECTURE2_ARM != ABI::Windows::System::ProcessorArchitecture_Arm");
    static_assert(static_cast<int>(APPX_PACKAGE_ARCHITECTURE2_X64) == static_cast<int>(ABI::Windows::System::ProcessorArchitecture_X64), "APPX_PACKAGE_ARCHITECTURE2_X64 != ABI::Windows::System::ProcessorArchitecture_X64");
    static_assert(static_cast<int>(APPX_PACKAGE_ARCHITECTURE2_NEUTRAL) == static_cast<int>(ABI::Windows::System::ProcessorArchitecture_Neutral), "APPX_PACKAGE_ARCHITECTURE2_NEUTRAL != ABI::Windows::System::ProcessorArchitecture_Neutral");
    static_assert(static_cast<int>(APPX_PACKAGE_ARCHITECTURE2_ARM64) == static_cast<int>(ABI::Windows::System::ProcessorArchitecture_Arm64), "APPX_PACKAGE_ARCHITECTURE2_ARM64 != ABI::Windows::System::ProcessorArchitecture_Arm64");
    static_assert(static_cast<int>(APPX_PACKAGE_ARCHITECTURE2_X86_ON_ARM64) == static_cast<int>(ABI::Windows::System::ProcessorArchitecture_X86OnArm64), "APPX_PACKAGE_ARCHITECTURE2_X86_ON_ARM64 != ABI::Windows::System::ProcessorArchitecture_X86OnArm64");
    static_assert(static_cast<int>(APPX_PACKAGE_ARCHITECTURE2_UNKNOWN) == static_cast<int>(ABI::Windows::System::ProcessorArchitecture_Unknown), "APPX_PACKAGE_ARCHITECTURE2_UNKNOWN != ABI::Windows::System::ProcessorArchitecture_Unknown");

    return ToString(static_cast<ABI::Windows::System::ProcessorArchitecture>(architecture));
}

void PrintValue(int indentLength, int keyLength, PCWSTR key, HRESULT hr, const APPX_PACKAGE_ARCHITECTURE2 value)
{
    if (FAILED(hr))
    {
        PrintKeyValueError(key, hr);
    }
    else
    {
        PCWSTR architecture{ ToString(value) };
        if (architecture)
        {
            PrintValue(indentLength, keyLength, key, architecture);
        }
        else
        {
            wprintf(L"%*ls%*ls : ??? (%d)\n", indentLength, L"", keyLength, key, value);
        }
    }
}

constexpr PCWSTR ToString(const ABI::Windows::Management::Deployment::PackageTypes packageType)
{
    switch (packageType)
    {
        case ABI::Windows::Management::Deployment::PackageTypes_Framework: return L"Framework";
        case ABI::Windows::Management::Deployment::PackageTypes_Resource:  return L"Resource";
        case ABI::Windows::Management::Deployment::PackageTypes_Optional:  return L"Optional";
        case ABI::Windows::Management::Deployment::PackageTypes_Bundle:    return L"Bundle";
        case ABI::Windows::Management::Deployment::PackageTypes_Main:      return L"Main";
        default: FAIL_FAST_HR_MSG(E_UNEXPECTED, "Unknown PackageType: %u", static_cast<std::uint32_t>(packageType));
    }
}

void PrintValue(int indentLength, int keyLength, PCWSTR key, HRESULT hr, const ABI::Windows::Management::Deployment::PackageTypes& value)
{
    if (FAILED(hr))
    {
        PrintKeyValueError(indentLength, keyLength, key, hr);
    }
    else
    {
        PCWSTR packageType{ ToString(value) };
        PrintValue(indentLength, keyLength, key, packageType);
    }
}

enum class DependencyType
{
    None        = 0,
    Framework   = 0x0001,
    HostRuntime = 0x0002,
    Optional    = 0x0004,
    Resource    = 0x0008,

    All = Framework | HostRuntime | Optional | Resource,
};
DEFINE_ENUM_FLAG_OPERATORS(DependencyType)

HRESULT ToDependencyTypes(
    PCWSTR string,
    DependencyType& dependencyTypes)
{
    dependencyTypes = DependencyType::None;

    RETURN_HR_IF_NULL(E_INVALIDARG, string);

    for (PCWSTR s = string; *s != L'\0'; ++s)
    {
        if (*s == L'*')
        {
            WI_SetAllFlags(dependencyTypes, DependencyType::Framework |
                                            DependencyType::HostRuntime |
                                            DependencyType::Optional |
                                            DependencyType::Resource);
        }
        else if (*s == L'f')
        {
            WI_SetFlag(dependencyTypes, DependencyType::Framework);
        }
        else if (*s == L'h')
        {
            WI_SetFlag(dependencyTypes, DependencyType::HostRuntime);
        }
        else if (*s == L'o')
        {
            WI_SetFlag(dependencyTypes, DependencyType::Optional);
        }
        else if (*s == L'r')
        {
            WI_SetFlag(dependencyTypes, DependencyType::Resource);
        }
        else
        {
            UnknownArgument(string);
        }
    }
    return S_OK;
}

enum class ReferenceType
{
    None        = 0,
    Framework   = 0x0001,
    HostRuntime = 0x0002,
    Optional    = 0x0004,
    Resource    = 0x0008,
    Provisioned = 0x0010,
    Pinned      = 0x0020,
    Explicit    = 0x0040,
    Uup         = 0x0080,
    Dynamic     = 0x0100,

    All = Framework | HostRuntime | Optional | Resource | Provisioned | Pinned | Explicit | Uup | Dynamic,
};
DEFINE_ENUM_FLAG_OPERATORS(ReferenceType)

HRESULT ToReferenceTypes(
    PCWSTR string,
    ReferenceType& referenceTypes)
{
    referenceTypes = ReferenceType::None;

    RETURN_HR_IF_NULL(E_INVALIDARG, string);

    for (PCWSTR s = string; *s != L'\0'; ++s)
    {
        if (*s == L'*')
        {
            WI_SetAllFlags(referenceTypes, ReferenceType::Framework |
                                           ReferenceType::HostRuntime |
                                           ReferenceType::Optional |
                                           ReferenceType::Resource |
                                           ReferenceType::Provisioned |
                                           ReferenceType::Pinned |
                                           ReferenceType::Explicit |
                                           ReferenceType::Uup |
                                           ReferenceType::Dynamic);
        }
        else if (*s == L'f')
        {
            WI_SetFlag(referenceTypes, ReferenceType::Framework);
        }
        else if (*s == L'h')
        {
            WI_SetFlag(referenceTypes, ReferenceType::HostRuntime);
        }
        else if (*s == L'o')
        {
            WI_SetFlag(referenceTypes, ReferenceType::Optional);
        }
        else if (*s == L'r')
        {
            WI_SetFlag(referenceTypes, ReferenceType::Resource);
        }
        else if (*s == L'p')
        {
            WI_SetFlag(referenceTypes, ReferenceType::Provisioned);
        }
        else if (*s == L'p')
        {
            WI_SetFlag(referenceTypes, ReferenceType::Pinned);
        }
        else if (*s == L'e')
        {
            WI_SetFlag(referenceTypes, ReferenceType::Explicit);
        }
        else if (*s == L'u')
        {
            WI_SetFlag(referenceTypes, ReferenceType::Uup);
        }
        else if (*s == L'd')
        {
            WI_SetFlag(referenceTypes, ReferenceType::Dynamic);
        }
        else
        {
            UnknownArgument(string);
        }
    }
    return S_OK;
}

enum class Status
{
    Unknown = -1,

    Ok = 0,

    NeedsRemediation     = 0x00010000,
    DependencyIssue      = 0x00010001,
    LicenseIssue         = 0x00010002,
    Modified             = 0x00010004,
    Tampered             = 0x00010008,

    NotAvailable         = 0x00020000,
    Disabled             = 0x00020010,
    DataOffline          = 0x00020020,
    PackageOffline       = 0x00020040,

    Servicing            = 0x00040000,
    DeploymentInProgress = 0x00040100,

    IsPartiallyStaged    = 0x00100000,
};
DEFINE_ENUM_FLAG_OPERATORS(Status)

void PrintValue(int indentLength, int keyLength, PCWSTR key, HRESULT hr, wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackageStatus>& packageStatus)
{
    if (FAILED(hr))
    {
        PrintKeyValueError(indentLength, keyLength, key, hr);
    }
    else
    {
        boolean value{};
        if (FAILED_LOG(hr = packageStatus->VerifyIsOK(&value)))
        {
            PrintKeyValueError(indentLength, keyLength, key, hr);
        }
        else if (value)
        {
            PrintValue(indentLength, keyLength, key, L"OK");
        }
        else
        {
            Status status{ Status::Ok };
            if (FAILED_LOG(hr = packageStatus->get_NeedsRemediation(&value)))
            {
                PrintKeyValueError(indentLength, keyLength, key, hr);
            }
            if (value)
            {
                status |= Status::NeedsRemediation;
                if (FAILED_LOG(hr = packageStatus->get_DependencyIssue(&value)))
                {
                    PrintKeyValueError(indentLength, keyLength, key, hr);
                }
                if (value)
                {
                    status |= Status::DependencyIssue;
                }
                if (FAILED_LOG(hr = packageStatus->get_LicenseIssue(&value)))
                {
                    PrintKeyValueError(indentLength, keyLength, key, hr);
                }
                if (value)
                {
                    status |= Status::LicenseIssue;
                }
                if (FAILED_LOG(hr = packageStatus->get_Modified(&value)))
                {
                    PrintKeyValueError(indentLength, keyLength, key, hr);
                }
                if (value)
                {
                    status |= Status::Modified;
                }
                if (FAILED_LOG(hr = packageStatus->get_Tampered(&value)))
                {
                    PrintKeyValueError(indentLength, keyLength, key, hr);
                }
                if (value)
                {
                    status |= Status::Tampered;
                }
            }

            if (FAILED_LOG(hr = packageStatus->get_NotAvailable(&value)))
            {
                PrintKeyValueError(indentLength, keyLength, key, hr);
            }
            if (value)
            {
                if (value)
                {
                    status |= Status::NotAvailable;
                }
                if (FAILED_LOG(hr = packageStatus->get_Disabled(&value)))
                {
                    PrintKeyValueError(indentLength, keyLength, key, hr);
                }
                if (value)
                {
                    status |= Status::Disabled;
                }
                if (FAILED_LOG(hr = packageStatus->get_DataOffline(&value)))
                {
                    PrintKeyValueError(indentLength, keyLength, key, hr);
                }
                if (value)
                {
                    status |= Status::DataOffline;
                }
                if (FAILED_LOG(hr = packageStatus->get_PackageOffline(&value)))
                {
                    PrintKeyValueError(indentLength, keyLength, key, hr);
                }
                if (value)
                {
                    status |= Status::PackageOffline;
                }
            }

            if (FAILED_LOG(hr = packageStatus->get_Servicing(&value)))
            {
                PrintKeyValueError(indentLength, keyLength, key, hr);
            }
            if (value)
            {
                if (value)
                {
                    status |= Status::Servicing;
                }
                if (FAILED_LOG(hr = packageStatus->get_DeploymentInProgress(&value)))
                {
                    PrintKeyValueError(indentLength, keyLength, key, hr);
                }
                if (value)
                {
                    status |= Status::DeploymentInProgress;
                }
            }

            wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackageStatus2> packageStatus2;
            if (FAILED_LOG(hr = packageStatus.query_to(packageStatus2.put())))
            {
                PrintKeyValueError(indentLength, keyLength, key, hr);
            }
            if (FAILED_LOG(hr = packageStatus2->get_IsPartiallyStaged(&value)))
            {
                PrintKeyValueError(indentLength, keyLength, key, hr);
            }
            if (value)
            {
                status |= Status::IsPartiallyStaged;
            }

            PrintValue(indentLength, keyLength, key);

            if (WI_IsFlagSet(status, Status::NeedsRemediation))
            {
                wprintf(L" NeedsRemediation[");
                bool needDelimiter{};
                if (WI_AreAllFlagsSet(status, Status::DependencyIssue))
                {
                    wprintf(L"DependencyIssue");
                    needDelimiter = true;
                }
                if (WI_AreAllFlagsSet(status, Status::LicenseIssue))
                {
                    if (needDelimiter)
                    {
                        wprintf(L",");
                    }
                    wprintf(L"LicenseIssue");
                    needDelimiter = true;
                }
                if (WI_AreAllFlagsSet(status, Status::Modified))
                {
                    if (needDelimiter)
                    {
                        wprintf(L",");
                    }
                    wprintf(L"Modified");
                    needDelimiter = true;
                }
                if (WI_AreAllFlagsSet(status, Status::Tampered))
                {
                    if (needDelimiter)
                    {
                        wprintf(L",");
                    }
                    wprintf(L"Tampered");
                }
                wprintf(L"]");
            }

            if (WI_IsFlagSet(status, Status::NotAvailable))
            {
                wprintf(L" NotAvailable[");
                bool needDelimiter{};
                if (WI_AreAllFlagsSet(status, Status::Disabled))
                {
                    wprintf(L"Disabled");
                    needDelimiter = true;
                }
                if (WI_AreAllFlagsSet(status, Status::DataOffline))
                {
                    if (needDelimiter)
                    {
                        wprintf(L",");
                    }
                    wprintf(L"DataOffline");
                    needDelimiter = true;
                }
                if (WI_AreAllFlagsSet(status, Status::PackageOffline))
                {
                    if (needDelimiter)
                    {
                        wprintf(L",");
                    }
                    wprintf(L"PackageOffline");
                }
                wprintf(L"]");
            }

            if (WI_IsFlagSet(status, Status::Servicing))
            {
                wprintf(L" Servicing[");
                if (WI_AreAllFlagsSet(status, Status::DeploymentInProgress))
                {
                    wprintf(L"DeploymentInProgress");
                }
                wprintf(L"]");
            }

            if (WI_IsFlagSet(status, Status::IsPartiallyStaged))
            {
                wprintf(L" IsPartiallyStaged");
            }
            wprintf(L"\n");
        }
    }
}

constexpr PCWSTR ToString(const ::PackageOrigin packageOrigin)
{
    switch (packageOrigin)
    {
        case ::PackageOrigin_Unknown:           return L"Unknown";
        case ::PackageOrigin_Unsigned:          return L"Unsigned";
        case ::PackageOrigin_Inbox:             return L"Inbox";
        case ::PackageOrigin_Store:             return L"Store";
        case ::PackageOrigin_DeveloperUnsigned: return L"DeveloperUnsigned";
        case ::PackageOrigin_DeveloperSigned:   return L"DeveloperSigned";
        case ::PackageOrigin_LineOfBusiness:    return L"LineOfBusiness";
        default: return nullptr;
    }
}

void PrintValue(int indentLength, int keyLength, PCWSTR key, HRESULT hr, const ::PackageOrigin value)
{
    if (FAILED(hr))
    {
        PrintKeyValueError(key, hr);
    }
    else
    {
        PCWSTR packageOrigin{ ToString(value) };
        if (!packageOrigin)
        {
            wprintf(L"%*ls%*ls : ??? %d\n", indentLength, L"", keyLength, key, value);
        }
        else
        {
            PrintValue(indentLength, keyLength, key, packageOrigin);
        }
    }
}

constexpr PCWSTR ToString(const ABI::Windows::ApplicationModel::PackageSignatureKind signatureKind)
{
    switch (signatureKind)
    {
        case ABI::Windows::ApplicationModel::PackageSignatureKind_None:       return L"Unknown";
        case ABI::Windows::ApplicationModel::PackageSignatureKind_Developer:  return L"Unsigned";
        case ABI::Windows::ApplicationModel::PackageSignatureKind_Enterprise: return L"Inbox";
        case ABI::Windows::ApplicationModel::PackageSignatureKind_Store:      return L"Store";
        case ABI::Windows::ApplicationModel::PackageSignatureKind_System:     return L"DeveloperUnsigned";
        default: return nullptr;
    }
}

void PrintValue(int indentLength, int keyLength, PCWSTR key, HRESULT hr, const ABI::Windows::ApplicationModel::PackageSignatureKind& value)
{
    if (FAILED(hr))
    {
        PrintKeyValueError(indentLength, keyLength, key, hr);
    }
    else
    {
        PCWSTR signatureKind{ ToString(value) };
        if (!signatureKind)
        {
            wprintf(L"%*ls%*ls : ??? %d\n", indentLength, L"", keyLength, key, value);
        }
        else
        {
            PrintValue(indentLength, keyLength, key, signatureKind);
        }
    }
}

void PrintValue(int indentLength, int keyLength, PCWSTR key, HRESULT hr, const ABI::Windows::Foundation::DateTime& value, const bool localTimeZone)
{
    if (FAILED(hr))
    {
        PrintKeyValueError(indentLength, keyLength, key, hr);
    }
    else
    {
        wil::unique_cotaskmem_string dateTime;
        hr = wil::filetime::format_filetime(wil::filetime::from_int64(value.UniversalTime), localTimeZone, dateTime);
        PrintValue(indentLength, keyLength, key, dateTime.get());
    }
}

void PrintValue(PCWSTR key, HRESULT hr, const boolean& value)
{
    if (FAILED(hr))
    {
        PrintKeyValueError(key, hr);
    }
    else
    {
        wprintf(L"%-30ls : %ls\n", key, value ? L"Yes" : L"No");
    }
}

void PrintValue(int indentLength, int keyLength, PCWSTR key, HRESULT hr, const boolean& value)
{
    PrintValue(indentLength, keyLength, key, hr, value ? L"Yes" : L"No");
}

void PrintPackages(
    int indentLength,
    int keyLength,
    PCWSTR key,
    HRESULT hr,
    ABI::Windows::Foundation::Collections::IVector<ABI::Windows::ApplicationModel::Package*>* packages)
{
    if (FAILED(hr))
    {
        PrintKeyValueError(indentLength, keyLength, key, hr);
        return;
    }

    std::uint32_t packagesCount{};
    if (FAILED_LOG(hr = packages->get_Size(&packagesCount)))
    {
        PrintKeyValueError(indentLength, keyLength, key, hr);
        return;
    }
    wprintf(L"%*ls%*ls : %u package%ls\n", indentLength, L"", keyLength, key, packagesCount, packagesCount == 1 ? L"" : L"s");

    auto allocation{ wil::make_unique_cotaskmem_nothrow<HSTRING[]>(packagesCount) };
    if (!allocation)
    {
        PrintKeyValueError(indentLength, keyLength, key, E_OUTOFMEMORY);
        return;
    }
    wil::unique_cotaskmem_array_ptr<wil::unique_hstring> packageFullNames{ allocation.release(), packagesCount };

    for (std::uint32_t index = 0; index < packagesCount; ++index)
    {
        wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackage> package;
        if (FAILED_LOG(hr = packages->GetAt(index, package.put())))
        {
            PrintKeyValueError(indentLength, keyLength, key, hr);
            continue;
        }
        wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackageId> packageId;
        if (FAILED_LOG(hr = package->get_Id(packageId.put())))
        {
            PrintKeyValueError(indentLength, keyLength, key, hr);
            continue;
        }
        wil::unique_hstring packageFullNameAsHString;
        if (FAILED_LOG(hr = packageId->get_FullName(&packageFullNames[index])))
        {
            PrintKeyValueError(indentLength, keyLength, key, hr);
            continue;
        }
    }

    qsort(packageFullNames.get(), packagesCount, sizeof(HSTRING), wil::compare_hstring_nocase);

    for (std::uint32_t index = 0; index < packagesCount; ++index)
    {
        const auto& packageFullNameAsHString{ packageFullNames[index] };
        PCWSTR packageFullName{ WindowsGetStringRawBuffer(packageFullNameAsHString, nullptr) };
        PrintValue(indentLength * 2, packageFullName);
    }
}

constexpr PCWSTR ToString(
    ABI::Windows::Management::Deployment::PackageInstallState packageInstallState)
{
    switch (packageInstallState)
    {
        case ABI::Windows::Management::Deployment::PackageInstallState_NotInstalled: return L"NotInstalled";
        case ABI::Windows::Management::Deployment::PackageInstallState_Staged:       return L"Staged";
        case ABI::Windows::Management::Deployment::PackageInstallState_Installed:    return L"Installed";
        case ABI::Windows::Management::Deployment::PackageInstallState_Paused:       return L"Paused";
        default: return nullptr;
    }
}

void PrintPackageUsers(
    ABI::Windows::Foundation::Collections::IIterable<ABI::Windows::Management::Deployment::PackageUserInformation*>* values)
{
    wil::com_ptr_nothrow<ABI::Windows::Foundation::Collections::IIterator<ABI::Windows::Management::Deployment::PackageUserInformation*>> valuesIterator;
    HRESULT hr{ LOG_IF_FAILED(values->First(&valuesIterator)) };
    if (FAILED(hr))
    {
        PrintError(4, hr);
        return;
    }

    boolean hasCurrent{};
    hr = LOG_IF_FAILED(valuesIterator->get_HasCurrent(&hasCurrent));
    if (FAILED(hr))
    {
        PrintError(4, hr);
        return;
    }

    while (hasCurrent)
    {
        wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageUserInformation> packageUserInformation;
        hr = LOG_IF_FAILED(valuesIterator->get_Current(wil::out_param(packageUserInformation)));
        if (FAILED(hr))
        {
            PrintError(4, hr);
            break;
        }
        ABI::Windows::Management::Deployment::PackageInstallState installState{};
        hr = LOG_IF_FAILED(packageUserInformation->get_InstallState(&installState));
        if (FAILED(hr))
        {
            PrintError(4, hr);
            break;
        }
        PCWSTR installStateAsString{ ToString(installState) };
        wil::unique_hstring userSecurityIdAsHString;
        hr = LOG_IF_FAILED(packageUserInformation->get_UserSecurityId(wil::out_param(userSecurityIdAsHString)));
        if (FAILED(hr))
        {
            PrintError(4, hr);
            break;
        }
        PCWSTR userSecurityIdAsString{ WindowsGetStringRawBuffer(userSecurityIdAsHString.get(), nullptr) };
        wil::unique_any_psid sid;
        wil::unique_cotaskmem_ptr<WCHAR[]> name;
        wil::unique_cotaskmem_ptr<WCHAR[]> domainName;
        if (!LOG_IF_WIN32_BOOL_FALSE(::ConvertStringSidToSidW(userSecurityIdAsString, wil::out_param(sid))))
        {
            hr = HRESULT_FROM_WIN32(GetLastError());
        }
        if (SUCCEEDED(hr))
        {
            DWORD nameCharCount{};
            DWORD domainNameCharCount{};
            SID_NAME_USE sidType{};
            hr = LOG_IF_WIN32_BOOL_FALSE(::LookupAccountSidW(nullptr, sid.get(), nullptr, &nameCharCount, nullptr, &domainNameCharCount, &sidType));
            if (SUCCEEDED(hr))
            {
                name = wistd::move(wil::make_unique_cotaskmem_nothrow<WCHAR[]>(nameCharCount));
                domainName = wistd::move(wil::make_unique_cotaskmem_nothrow<WCHAR[]>(domainNameCharCount));
                if (!name || !domainName)
                {
                    hr = LOG_HR(E_OUTOFMEMORY);
                }
                if (SUCCEEDED(hr))
                {
                    hr = LOG_IF_WIN32_BOOL_FALSE(::LookupAccountSidW(nullptr, sid.get(), name.get(), &nameCharCount, domainName.get(), &domainNameCharCount, &sidType));
                }
            }
        }
        if (SUCCEEDED(hr))
        {
            if (domainName && (domainName.get()[0] != L'\0'))
            {
                wprintf(L"    %-26ls : %ls [%ls\\%ls]\n", installStateAsString ? installStateAsString : L"???", userSecurityIdAsString, domainName.get(), name.get());
            }
            else
            {
                wprintf(L"    %-26ls : %ls [%ls]\n", installStateAsString ? installStateAsString : L"???", userSecurityIdAsString, name.get());
            }
        }
        else
        {
            wil::unique_hlocal_string message{ wil::format_message_nothrow(hr) };
            wprintf(L"    %-26ls : %ls [%ls]\n", installStateAsString ? installStateAsString : L"???", userSecurityIdAsString, message.get());
        }

        hr = LOG_IF_FAILED(valuesIterator->MoveNext(&hasCurrent));
        if (FAILED(hr))
        {
            PrintError(4, hr);
            break;
        }
    }
}

void PrintPackageRelated(
    int indentLength,
    int keyLength,
    PCWSTR key,
    ABI::Windows::ApplicationModel::IPackage9* package9,
    ABI::Windows::ApplicationModel::IFindRelatedPackagesOptions* findRelatedPackagesOptions)
{
    if (findRelatedPackagesOptions)
    {
        wil::com_ptr_nothrow<ABI::Windows::Foundation::Collections::IVector<ABI::Windows::ApplicationModel::Package*>> packages;
        const HRESULT hr{ LOG_IF_FAILED(package9->FindRelatedPackages(findRelatedPackagesOptions, packages.put())) };
        PrintPackages(indentLength, keyLength, key, hr, packages.get());
    }
}

void PrintPackagePhysicalPath(
    int indentLength,
    int keyLength,
    PCWSTR key,
    HRESULT hr,
    PCWSTR packagePath)
{
    if (FAILED(hr) || wil::string_is_null_or_empty(packagePath))
    {
        PrintValue(key);
    }
    else
    {
        wil::unique_hfile file{ ::CreateFileW(packagePath, FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr) };
        if (!file)
        {
            PrintKeyValueError(indentLength, keyLength, key, LOG_LAST_ERROR());
        }
        else
        {
            DWORD length{ GetFinalPathNameByHandleW(file.get(), nullptr, 0, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS) };
            if (length == 0)
            {
                PrintKeyValueError(indentLength, keyLength, key, LOG_LAST_ERROR());
            }
            else
            {
                auto physicalPath{ wil::make_unique_cotaskmem_nothrow<WCHAR[]>(length) };
                if (!physicalPath)
                {
                    PrintKeyValueError(indentLength, keyLength, key, E_OUTOFMEMORY);
                }
                else
                {
                    length = GetFinalPathNameByHandleW(file.get(), physicalPath.get(), length, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
                    if (length == 0)
                    {
                        PrintKeyValueError(indentLength, keyLength, key, LOG_LAST_ERROR());
                    }
                    else
                    {
                        PrintValue(indentLength, keyLength, key, S_OK, physicalPath.get());
                    }
                }
            }
        }
    }
}

void PrintPackage(
    PackageX& package,
    ABI::Windows::ApplicationModel::IPackageId* packageId,
    const bool localTimeZone,
    PCWSTR user = nullptr,
    PCWSTR currentUser = nullptr,
    ABI::Windows::Management::Deployment::IPackageManager* packageManager = nullptr,
    ABI::Windows::Management::Deployment::IPackageManager9* packageManager9 = nullptr,
    ABI::Windows::Management::Deployment::IPackageManager12* packageManager12 = nullptr,
    DependencyType dependencies = DependencyType::None,
    ReferenceType references = ReferenceType::None,
    ABI::Windows::ApplicationModel::IFindRelatedPackagesOptions* findRelatedPackagesOptions_Dependencies_Frameworks = nullptr,
    ABI::Windows::ApplicationModel::IFindRelatedPackagesOptions* findRelatedPackagesOptions_Dependencies_HostRuntimes = nullptr,
    ABI::Windows::ApplicationModel::IFindRelatedPackagesOptions* findRelatedPackagesOptions_Dependencies_Optionals = nullptr,
    ABI::Windows::ApplicationModel::IFindRelatedPackagesOptions* findRelatedPackagesOptions_Dependencies_Resources = nullptr,
    ABI::Windows::ApplicationModel::IFindRelatedPackagesOptions* findRelatedPackagesOptions_References_Frameworks = nullptr,
    ABI::Windows::ApplicationModel::IFindRelatedPackagesOptions* findRelatedPackagesOptions_References_HostRuntimes = nullptr,
    ABI::Windows::ApplicationModel::IFindRelatedPackagesOptions* findRelatedPackagesOptions_References_Optionals = nullptr,
    ABI::Windows::ApplicationModel::IFindRelatedPackagesOptions* findRelatedPackagesOptions_References_Resources = nullptr)
{
    wprintf(L"Identity\n");
    wil::unique_hstring packageFullNameHString;
    const HRESULT hrPackageFullName{ LOG_IF_FAILED(packageId->get_FullName(wil::out_param(packageFullNameHString))) };
    PCWSTR packageFullName{ WindowsGetStringRawBuffer(packageFullNameHString.get(), nullptr) };
    PrintValue(4, -26, L"PackageFullName", hrPackageFullName, packageFullName);
    wil::unique_hstring packageFamilyNameHString;
    HRESULT hrPackageFamilyName{ LOG_IF_FAILED(packageId->get_FamilyName(wil::out_param(packageFamilyNameHString))) };
    PCWSTR packageFamilyName{ WindowsGetStringRawBuffer(packageFamilyNameHString.get(), nullptr) };
    PrintValue(4, -26, L"PackageFamilyName", hrPackageFamilyName, packageFamilyName);
    wil::unique_hstring string;
    HRESULT hr{ LOG_IF_FAILED(packageId->get_Name(wil::out_param(string))) };
    PrintValue(4, -26, L"Name", hr, string);
    ABI::Windows::ApplicationModel::PackageVersion version{};
    PrintValue(4, -26, L"Version", LOG_IF_FAILED(packageId->get_Version(&version)), version);
    ABI::Windows::System::ProcessorArchitecture architecture{ ABI::Windows::System::ProcessorArchitecture_Unknown };
    PrintValue(4, -26, L"Architecture", LOG_IF_FAILED(packageId->get_Architecture(&architecture)), architecture);
    hr = LOG_IF_FAILED(packageId->get_ResourceId(wil::out_param(string)));
    PrintValue(4, -26, L"ResourceId", hr, string);
    hr = LOG_IF_FAILED(packageId->get_Publisher(wil::out_param(string)));
    PrintValue(4, -26, L"Publisher", hr, string);
    hr = LOG_IF_FAILED(packageId->get_PublisherId(wil::out_param(string)));
    PrintValue(4, -26, L"PublisherId", hr, string);

    wprintf(L"Metadata\n");
    ABI::Windows::Foundation::DateTime dateTime{};
    PrintValue(4, -26, L"InstalledDate", LOG_IF_FAILED(package.package3()->get_InstalledDate(&dateTime)), dateTime, localTimeZone);
    boolean boolean{};
    PrintValue(4, -26, L"IsDevelopmentMode", LOG_IF_FAILED(package.package2()->get_IsDevelopmentMode(&boolean)), boolean);
    ABI::Windows::Management::Deployment::PackageTypes packageType{};
    PrintValue(4, -26, L"IsStub", LOG_IF_FAILED(package.package8()->get_IsStub(&boolean)), boolean);
    PrintValue(4, -26, L"PackageType", LOG_IF_FAILED(ToPackageType(package, packageType)), packageType);
    hr = LOG_IF_FAILED(package.package9()->get_SourceUriSchemeName(wil::out_param(string)));
    PrintValue(4, -26, L"SourceUriSchemeName", hr, string);

    wprintf(L"Display\n");
    hr = LOG_IF_FAILED(package.package2()->get_DisplayName(wil::out_param(string)));
    (hr == HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) ? PrintValue(4, -26, L"DisplayName") : PrintValue(4, -26, L"DisplayName", hr, string);
    hr = LOG_IF_FAILED(package.package2()->get_Description(wil::out_param(string)));
    (hr == HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) ? PrintValue(4, -26, L"Description") : PrintValue(4, -26, L"Description", hr, string);
    hr = LOG_IF_FAILED(package.package2()->get_PublisherDisplayName(wil::out_param(string)));
    (hr == HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) ? PrintValue(4, -26, L"PublisherDisplayName") : PrintValue(4, -26, L"PublisherDisplayName", hr, string);

    wprintf(L"Location\n");
    hr = LOG_IF_FAILED(package.package8()->get_EffectivePath(wil::out_param(string)));
    PrintValue(4, -26, L"EffectivePath", hr, string);
    wil::unique_hstring installedPathHString;
    HRESULT hrInstalledPath{ LOG_IF_FAILED(package.package8()->get_InstalledPath(wil::out_param(installedPathHString))) };
    PCWSTR installedPath{ WindowsGetStringRawBuffer(installedPathHString.get(), nullptr) };
    PrintValue(4, -26, L"InstalledPath", hrInstalledPath, installedPath);
    wil::unique_hstring mutablePathHString;
    HRESULT hrMutablePath{ LOG_IF_FAILED(package.package8()->get_MutablePath(wil::out_param(mutablePathHString))) };
    PCWSTR mutablePath{ WindowsGetStringRawBuffer(installedPathHString.get(), nullptr) };
    PrintValue(4, -26, L"MutablePath", hrMutablePath, mutablePath);
    wil::unique_hstring machineExternalPathHString;
    HRESULT hrMachineExternalPath{ LOG_IF_FAILED(package.package8()->get_MachineExternalPath(wil::out_param(machineExternalPathHString))) };
    PCWSTR machineExternalPath{ WindowsGetStringRawBuffer(machineExternalPathHString.get(), nullptr) };
    PrintValue(4, -26, L"MachineExternalPath", hrMachineExternalPath, machineExternalPath);
    wil::unique_hstring userExternalPathHString;
    HRESULT hrUserExternalPath{ LOG_IF_FAILED(package.package8()->get_UserExternalPath(wil::out_param(userExternalPathHString))) };
    PCWSTR userExternalPath{ WindowsGetStringRawBuffer(userExternalPathHString.get(), nullptr) };
    PrintValue(4, -26, L"UserExternalPath", hrUserExternalPath, userExternalPath);
    wil::unique_hstring effectiveExternalPathHString;
    HRESULT hrEffectiveExternalPath{ LOG_IF_FAILED(package.package8()->get_EffectiveExternalPath(wil::out_param(effectiveExternalPathHString))) };
    PCWSTR effectiveExternalPath{ WindowsGetStringRawBuffer(effectiveExternalPathHString.get(), nullptr) };
    PrintValue(4, -26, L"EffectiveExternalPath", hrEffectiveExternalPath, effectiveExternalPath);

    wprintf(L"Physical Location\n");
    PrintPackagePhysicalPath(4, -26, L"InstalledPath", hrInstalledPath, installedPath);
    PrintPackagePhysicalPath(4, -26, L"MutablePath", hrMutablePath, mutablePath);
    PrintPackagePhysicalPath(4, -26, L"MachineExternalPath", hrMachineExternalPath, machineExternalPath);
    PrintPackagePhysicalPath(4, -26, L"UserExternalPath", hrUserExternalPath, userExternalPath);

    wprintf(L"Security\n");
    wil::unique_any_psid packageSid;
    hr = LOG_IF_FAILED(::DeriveAppContainerSidFromAppContainerName(packageFamilyName, wil::out_param(packageSid)));
    if (FAILED(hr))
    {
        PrintKeyValueError(4, -26, L"PackageSID", hr);
    }
    else
    {
        wil::unique_hlocal_string packageSidAsString;
        hr = wil::security::to_string(packageSid.get(), packageSidAsString);
        PrintValue(4, -26, L"PackageSID", hr, packageSidAsString.get());
    }

    wprintf(L"Signing\n");
    PackageOrigin packageOrigin{};
    hr = LOG_IF_FAILED(::GetStagedPackageOrigin(packageFullName, &packageOrigin));
    if (FAILED(hr))
    {
        PrintKeyValueError(4, -26, L"IsSigned", hr);
        PrintKeyValueError(4, -26, L"PackageOrigin", hr);
    }
    else
    {
        const auto isSigned{ (packageOrigin == ::PackageOrigin_Inbox) ||
                             (packageOrigin == ::PackageOrigin_Store) ||
                             (packageOrigin == ::PackageOrigin_DeveloperSigned) ||
                             (packageOrigin == ::PackageOrigin_LineOfBusiness) };
        PrintValue(4, -26, L"IsSigned", hr, isSigned);
        PrintValue(4, -26, L"PackageOrigin", hr, packageOrigin);
    }
    ABI::Windows::ApplicationModel::PackageSignatureKind signatureKind{};
    PrintValue(4, -26, L"PackageSignatureKind", LOG_IF_FAILED(package.package4()->get_SignatureKind(&signatureKind)), signatureKind);

    wprintf(L"State\n");
    if (currentUser)
    {
        PrintValue(4, -26, L"CurrentUser", currentUser);
    }
    PrintValue(4, -26, L"IsPinned", static_cast<HRESULT>(S_OK), L"? ==> https://github.com/microsoft/WindowsAppSDK/pull/6379");
    HRESULT hrIsProvisioned{ E_NOTIMPL };
    bool isProvisioned{};
    if (packageManager9)
    {
        wil::unique_cotaskmem_array_ptr<wil::unique_cotaskmem_string> provisionedPackageFamilyNames;
        hr = LOG_IF_FAILED(FindProvisionedPackageFamilyNames(packageManager9, provisionedPackageFamilyNames));
        if (FAILED(hr))
        {
            PrintKeyValueError(4, -26, L"IsProvisioned", hr);
            hrIsProvisioned = hr;
        }
        else
        {
            for (const auto& provisionedPackageFamilyName : provisionedPackageFamilyNames)
            {
                if (CompareStringOrdinal(packageFamilyName, -1, provisionedPackageFamilyName, -1, TRUE) == CSTR_EQUAL)
                {
                    isProvisioned = true;
                    break;
                }
            }
            PrintValue(4, -26, L"IsProvisioned", static_cast<HRESULT>(S_OK), isProvisioned);
        }
    }
    if (!packageFullName)
    {
        PrintKeyValueError(4, -26, L"RemovalPending", hrPackageFullName);
    }
    else if (!packageManager12)
    {
        PrintValue(4, -26, L"RemovalPending", S_OK, L"N/A (requires Windows 11 24H2 (build 26100) or newer)");
    }
    else
    {
        if (user && !currentUser)
        {
            HSTRING_HEADER userHeader{};
            HSTRING userHString{};
            hr = LOG_IF_FAILED_MSG(wil::to_hstring_reference(user, userHeader, userHString), "%ls", user);
            if (SUCCEEDED(hr))
            {
                wil::unique_process_heap_string value;
                hr = LOG_IF_FAILED(packageManager12->IsPackageRemovalPendingForUser(packageFullNameHString.get(), userHString, &boolean));
                if (SUCCEEDED(hr))
                {
                    wil::unique_any_psid userSid;
                    hr = LOG_IF_FAILED(wil::security::to_sid(user, userSid));
                    if (SUCCEEDED(hr))
                    {
                        wil::unique_process_heap_string userName;
                        hr = LOG_IF_FAILED(wil::security::to_account_name(userSid.get(), userName));
                        if (SUCCEEDED(hr))
                        {
                            hr = LOG_IF_FAILED(wil::str_printf_nothrow(value, L"{%ls [%ls]: %ls}", user, userName ? userName.get() : L"<null>", boolean ? L"Yes" : L"No"));
                        }
                    }
                }
                PrintValue(4, -26, L"RemovalPending", hr, value.get());
            }
        }
        else
        {
            PrintValue(4, -26, L"RemovalPending", LOG_IF_FAILED(packageManager12->IsPackageRemovalPending(packageFullNameHString.get(), &boolean)), boolean);
        }
    }
    wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackageStatus> status;
    PrintValue(4, -26, L"Status", LOG_IF_FAILED(package.package3()->get_Status(status.put())), status);
    if (user && !currentUser)
    {
        PrintValue(4, -26, L"User", hr, user);
    }

    bool isElevated{};
    if (SUCCEEDED_LOG(wil::security::is_elevated(isElevated)) && isElevated)
    {
        wprintf(L"Users\n");
        wil::com_ptr_nothrow<ABI::Windows::Foundation::Collections::IIterable<ABI::Windows::Management::Deployment::PackageUserInformation*>> packageUserInformations;
        hr = packageManager->FindUsers(packageFullNameHString.get(), packageUserInformations.put());
        if (FAILED(hr))
        {
            PrintError(4, hr);
        }
        else
        {
            PrintPackageUsers(packageUserInformations.get());
        }
    }

    if (dependencies != DependencyType::None)
    {
        wprintf(L"Dependencies\n");
        if (!packageFullName)
        {
            PrintKeyValueError(4, -26, L"HostRuntimeDependency", hrPackageFullName);
            PrintKeyValueError(4, -26, L"Optional", hrPackageFullName);
            PrintKeyValueError(4, -26, L"PackageDependency", hrPackageFullName);
            PrintKeyValueError(4, -26, L"Resource", hrPackageFullName);
        }
        else
        {
            PrintPackageRelated(4, -26, L"HostRuntimesDependency", package.package9(), findRelatedPackagesOptions_Dependencies_HostRuntimes);
            PrintPackageRelated(4, -26, L"Optional", package.package9(), findRelatedPackagesOptions_Dependencies_Optionals);
            PrintPackageRelated(4, -26, L"PackageDependency", package.package9(), findRelatedPackagesOptions_Dependencies_Frameworks);
            PrintPackageRelated(4, -26, L"Resource", package.package9(), findRelatedPackagesOptions_Dependencies_Resources);
        }
    }

    if (references != ReferenceType::None)
    {
        wprintf(L"References\n");
        if (WI_IsFlagSet(references, ReferenceType::Dynamic))
        {
            if (!packageFamilyName)
            {
                PrintKeyValueError(4, -26, L"HostRuntimeDependency", hrPackageFamilyName);
            }
            else
            {
                std::uint32_t packageDependencyIdsCount{};
                wil::unique_process_heap_ptr<PWSTR[]> packageDependencyIds;
                hr = FindPackageDependencies(packageFamilyName, packageDependencyIdsCount, wil::out_param(packageDependencyIds));
                if (FAILED(hr))
                {
                    PrintKeyValueError(4, -26, L"Dynamic", hr);
                }
                else
                {
                    wprintf(L"    Dynamic                    : %u PackageDependencyId%s\n", packageDependencyIdsCount, packageDependencyIdsCount == 1 ? L"" : L"s");
                    for (std::uint32_t index = 0; index < packageDependencyIdsCount; ++index)
                    {
                        PCWSTR packageDependencyId{ packageDependencyIds[index] };
                        wil::unique_process_heap_ptr<WCHAR[]> resolvedPackageFullName;
                        hr = LOG_IF_FAILED(::GetPackageDependencyResolvedToPackageFullName(packageDependencyId, wil::out_param(resolvedPackageFullName)));
                        PrintValue(8, -22, packageDependencyId, hr, resolvedPackageFullName.get());
                        if (SUCCEEDED(hr))
                        {
                            UINT32 processIdsCount{};
                            wil::unique_process_heap_ptr<DWORD[]> processIds;
                            hr = LOG_IF_FAILED(::GetProcessesUsingPackageDependency(packageDependencyId, nullptr, FALSE, &processIdsCount, wil::out_param(processIds)));
                            if (FAILED(hr))
                            {
                                PrintError(12, hr);
                            }
                            else
                            {
                                for (UINT32 processIndex = 0; processIndex < processIdsCount; ++processIndex)
                                {
                                    const auto processId{ processIds[processIndex] };
                                    wil::unique_handle processHandle{ ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId) };
                                    if (!processHandle)
                                    {
                                        LOG_LAST_ERROR();
                                        processHandle.reset(wistd::move(::OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, processId)));
                                        if (!processHandle)
                                        {
                                            hr = LOG_LAST_ERROR();
                                        }
                                    }
                                    wil::unique_process_heap_string imageName;
                                    if (processHandle)
                                    {
                                        hr = LOG_IF_FAILED(wil::QueryFullProcessImageNameW<wil::unique_process_heap_string>(processHandle.get(), 0, imageName));
                                    }
                                    if (FAILED(hr))
                                    {
                                        wil::unique_hlocal_string message{ wil::format_message_nothrow(hr) };
                                        wprintf(L"            PID %-10u : ***ERROR 0x%08X %ls", processId, hr, message.get());
                                    }
                                    else
                                    {
                                        wprintf(L"            PID %-14u : %ls\n", processId, imageName.get());
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        if (WI_IsFlagSet(references, ReferenceType::Explicit))
        {
            PrintValue(4, -26, L"Explicit", L"? ==> TODO");
        }
        if (!packageFullName)
        {
            PrintKeyValueError(4, -26, L"HostRuntimesDependency", hrPackageFullName);
            PrintKeyValueError(4, -26, L"Optional", hrPackageFullName);
            PrintKeyValueError(4, -26, L"PackageDependency", hrPackageFullName);
        }
        else
        {
            PrintPackageRelated(4, -26, L"HostRuntimesDependency", package.package9(), findRelatedPackagesOptions_References_HostRuntimes);
            PrintPackageRelated(4, -26, L"Optional", package.package9(), findRelatedPackagesOptions_References_Optionals);
            PrintPackageRelated(4, -26, L"PackageDependency", package.package9(), findRelatedPackagesOptions_References_Frameworks);
        }
        if (WI_IsFlagSet(references, ReferenceType::Pinned))
        {
            PrintValue(4, -26, L"Pinned", L"? ==> https://github.com/microsoft/WindowsAppSDK/pull/6379");
        }
        if (WI_IsFlagSet(references, ReferenceType::Provisioned))
        {
            if (FAILED(hrIsProvisioned))
            {
                PrintKeyValueError(4, -26, L"Provisioned", hrIsProvisioned);
            }
            else
            {
                PrintValue(4, -26, L"Provisioned", S_OK, isProvisioned);
            }
        }
        if (!packageFullName)
        {
            PrintKeyValueError(4, -26, L"Resource", hrPackageFullName);
        }
        else
        {
            PrintPackageRelated(4, -26, L"Resource", package.package9(), findRelatedPackagesOptions_References_Resources);
        }
        if (WI_IsFlagSet(references, ReferenceType::Uup))
        {
            PrintValue(4, -26, L"UUP", L"? ==> TODO");
        }
    }
}

HRESULT IsValidSid(PCWSTR user)
{
    wil::unique_any_psid sid;
    RETURN_IF_WIN32_BOOL_FALSE(::ConvertStringSidToSidW(user, wil::out_param(sid)));
    return S_OK;
}

HRESULT ToUser(PCWSTR user, wil::unique_hlocal_ptr<WCHAR[]>& currentUser)
{
    if (wil::string_is_null_or_empty(user) || ((user[0] == L'*') && (user[1] == L'\0')))
    {
        wil::unique_tokeninfo_ptr<TOKEN_USER> currentUserSid;
        RETURN_IF_FAILED(wil::get_token_information_nothrow(currentUserSid, GetCurrentProcessToken()));
        RETURN_IF_WIN32_BOOL_FALSE(::ConvertSidToStringSidW(currentUserSid->User.Sid, wil::out_param(currentUser)));
    }
    return S_OK;
}

HRESULT ToPackageVolume(
    PCWSTR path,
    PCWSTR name,
    ABI::Windows::Management::Deployment::IPackageManager3* packageManager3,
    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageVolume>& packageVolume,
    wil::unique_hstring& packageVolumePathHString)
{
    packageVolume.reset();
    packageVolumePathHString.reset();

    wil::com_ptr_nothrow<ABI::Windows::Foundation::Collections::IIterable<ABI::Windows::Management::Deployment::PackageVolume*>> volumes;
    if (SUCCEEDED_LOG(packageManager3->FindPackageVolumes(&volumes)) && volumes)
    {
        wil::com_ptr_nothrow<ABI::Windows::Foundation::Collections::IIterator<ABI::Windows::Management::Deployment::PackageVolume*>> volumesIterator;
        if (SUCCEEDED_LOG(volumes->First(&volumesIterator)) && volumesIterator)
        {
            boolean hasCurrent{};
            if (SUCCEEDED_LOG(volumesIterator->get_HasCurrent(&hasCurrent)))
            {
                while (hasCurrent)
                {
                    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageVolume> volume;
                    if (SUCCEEDED_LOG(volumesIterator->get_Current(&volume)) && volume)
                    {
                        wil::unique_hstring packageStorePathHString;
                        if (SUCCEEDED_LOG(volume->get_PackageStorePath(wil::out_param(packageStorePathHString))))
                        {
                            if (path)
                            {
                                PCWSTR packageStorePath{ WindowsGetStringRawBuffer(packageStorePathHString.get(), nullptr) };
                                if (packageStorePath)
                                {
                                    // Only 1 online PackageVolume can exist per drive
                                    bool isOnlineAndMatch{};
                                    if ((path[1] == L':') && (path[2] == L'\0') && wil::string_starts_with(packageStorePath, path, true))
                                    {
                                        boolean isOffline{};
                                        if (SUCCEEDED_LOG(volume->get_IsOffline(&isOffline)))
                                        {
                                            isOnlineAndMatch = !isOffline;
                                        }
                                    }
                                    if (isOnlineAndMatch || (CompareStringOrdinal(packageStorePath, -1, path, -1, TRUE) == CSTR_EQUAL))
                                    {
                                        packageVolume = wistd::move(volume);
                                        packageVolumePathHString = wistd::move(packageStorePathHString);
                                        return S_OK;
                                    }
                                }
                            }
                            if (name)
                            {
                                wil::unique_hstring volumeNameHString;
                                if (SUCCEEDED_LOG(volume->get_Name(wil::out_param(volumeNameHString))))
                                {
                                    PCWSTR volumeName{ WindowsGetStringRawBuffer(volumeNameHString.get(), nullptr) };
                                    if (volumeName)
                                    {
                                        if (CompareStringOrdinal(volumeName, -1, name, -1, TRUE) == CSTR_EQUAL)
                                        {
                                            packageVolume = wistd::move(volume);
                                            packageVolumePathHString = wistd::move(volumeNameHString);
                                            return S_OK;
                                        }
                                    }
                                }
                            }
                        }
                    }
                    if (FAILED_LOG(volumesIterator->MoveNext(&hasCurrent)))
                    {
                        break;
                    }
                }
            }
        }
    }
    RETURN_HR_MSG(HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND), "%ls", path);
}

HRESULT ToPackageVolume(
    PCWSTR path,
    PCWSTR name,
    ABI::Windows::Management::Deployment::IPackageManager3* packageManager3,
    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageVolume>& packageVolume)
{
    wil::unique_hstring packageVolumePathHString;
    RETURN_IF_FAILED(ToPackageVolume(path, name, packageManager3, packageVolume, packageVolumePathHString));
    return S_OK;
}

HRESULT ToPackageVolume(
    PCWSTR path,
    PCWSTR name,
    ABI::Windows::Management::Deployment::IPackageManager6* packageManager6,
    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageVolume>& packageVolume,
    wil::unique_hstring& packageVolumePathHString)
{
    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager3> packageManager3;
    RETURN_IF_FAILED(packageManager6->QueryInterface(IID_PPV_ARGS(packageManager3.put())));
    RETURN_IF_FAILED(ToPackageVolume(path, name, packageManager3.get(), packageVolume, packageVolumePathHString));
    return S_OK;
}

HRESULT ToPackageVolume(
    PCWSTR path,
    PCWSTR name,
    ABI::Windows::Management::Deployment::IPackageManager6* packageManager6,
    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageVolume>& packageVolume)
{
    wil::unique_hstring packageVolumePathHString;
    RETURN_IF_FAILED(ToPackageVolume(path, name, packageManager6, packageVolume, packageVolumePathHString));
    return S_OK;
}

HRESULT ToPackageVolume(
    PCWSTR path,
    PCWSTR name,
    ABI::Windows::Management::Deployment::IPackageManager9* packageManager9,
    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageVolume>& packageVolume,
    wil::unique_hstring& packageVolumePathHString)
{
    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager3> packageManager3;
    RETURN_IF_FAILED(packageManager9->QueryInterface(IID_PPV_ARGS(packageManager3.put())));
    RETURN_IF_FAILED(ToPackageVolume(path, name, packageManager3.get(), packageVolume, packageVolumePathHString));
    return S_OK;
}

HRESULT ToPackageVolume(
    PCWSTR path,
    PCWSTR name,
    ABI::Windows::Management::Deployment::IPackageManager9* packageManager9,
    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageVolume>& packageVolume)
{
    wil::unique_hstring packageVolumePathHString;
    RETURN_IF_FAILED(ToPackageVolume(path, name, packageManager9, packageVolume, packageVolumePathHString));
    return S_OK;
}

bool IsPackageFileOrUri(PCWSTR fileOrUri)
{
    return wil::string_ends_with(fileOrUri, L".msix", true) ||
           wil::string_ends_with(fileOrUri, L".msixbundle", true) ||
           wil::string_ends_with(fileOrUri, L".appx", true) ||
           wil::string_ends_with(fileOrUri, L".appxbundle", true);
}

HRESULT IsMsUupProtocol(ABI::Windows::Foundation::IUriRuntimeClass* uri, bool& isMsUup)
{
    isMsUup = false;

    wil::unique_hstring schemeName;
    RETURN_IF_FAILED(uri->get_SchemeName(wil::out_param(schemeName)));
    PCWSTR scheme{ WindowsGetStringRawBuffer(schemeName.get(), nullptr) };
    if (CompareStringOrdinal(scheme, -1, L"ms-uup:", -1, TRUE) != CSTR_EQUAL)
    {
        isMsUup = true;
    }
    return S_OK;
}

HRESULT ShowLogo()
{
    std::uint16_t major{};
    std::uint16_t minor{};
    std::uint16_t build{};
    std::uint16_t patch{};
    RETURN_IF_FAILED(wil::get_exe_version(major, minor, build, patch));
    if (patch != 0)
    {
        wprintf(MSIX_EXE_NAME L" v%hu.%hu.%hu.%hu - Copyright (C) Howard Kapustein. All rights reserved.\n", major, minor, build, patch);
    }
    else
    {
        wprintf(MSIX_EXE_NAME L" v%hu.%hu.%hu - Copyright (C) Howard Kapustein. All rights reserved.\n", major, minor, build);
    }
    return S_OK;
}

[[noreturn]] void Help(PCWSTR help = nullptr)
{
    ShowLogo();
    if (help)
    {
        wprintf(help);
    }
    else
    {
        wprintf(help_Help);
    }
    ::ExitProcess(1);
}

void HelpIf(PCWSTR arg, PCWSTR help = nullptr)
{
    if ((CompareStringOrdinal(arg, -1, L"-?", -1, FALSE) == CSTR_EQUAL) ||
        (CompareStringOrdinal(arg, -1, L"-h", -1, FALSE) == CSTR_EQUAL) ||
        (CompareStringOrdinal(arg, -1, L"--help", -1, FALSE) == CSTR_EQUAL))
    {
        Help(help);
    }
}

enum class Architecture
{
    None    = 0,
    Arm64   = 0x0001,
    X64     = 0x0002,
    X86     = 0x0004,
    Neutral = 0x0008,
    Unknown = 0x0010,
};
DEFINE_ENUM_FLAG_OPERATORS(Architecture)

HRESULT ToArchitectures(
    PCWSTR string,
    Architecture& architectures)
{
    architectures = Architecture::None;

    RETURN_HR_IF_NULL(E_INVALIDARG, string);

    for (PCWSTR s = string; *s != L'\0'; ++s)
    {
        if (*s == L'*')
        {
            WI_SetAllFlags(architectures, Architecture::Arm64 |
                                          Architecture::X64 |
                                          Architecture::X86 |
                                          Architecture::Neutral |
                                          Architecture::Unknown);
        }
        else if (*s == L'a')
        {
            WI_SetFlag(architectures, Architecture::Arm64);
        }
        else if (*s == L'6')
        {
            WI_SetFlag(architectures, Architecture::X64);
        }
        else if (*s == L'8')
        {
            WI_SetFlag(architectures, Architecture::X86);
        }
        else if (*s == L'n')
        {
            WI_SetFlag(architectures, Architecture::Neutral);
        }
        else if (*s == L'u')
        {
            WI_SetFlag(architectures, Architecture::Unknown);
        }
        else
        {
            UnknownArgument(string);
        }
    }
    return S_OK;
}

Architecture ToArchitecture(
    PCWSTR architecture)
{
    if (CompareStringOrdinal(architecture, -1, L"arm64", -1, FALSE) == CSTR_EQUAL)
    {
        return Architecture::Arm64;
    }
    else if (CompareStringOrdinal(architecture, -1, L"x64", -1, FALSE) == CSTR_EQUAL)
    {
        return Architecture::X64;
    }
    else if (CompareStringOrdinal(architecture, -1, L"x86", -1, FALSE) == CSTR_EQUAL)
    {
        return Architecture::X86;
    }
    else if (CompareStringOrdinal(architecture, -1, L"neutral", -1, FALSE) == CSTR_EQUAL)
    {
        return Architecture::Neutral;
    }
    else
    {
        return Architecture::Unknown;
    }
}

constexpr Architecture ToArchitecture(
    ABI::Windows::System::ProcessorArchitecture processorArchitecture)
{
    switch (processorArchitecture)
    {
        case ABI::Windows::System::ProcessorArchitecture_Arm64:   return Architecture::Arm64;
        case ABI::Windows::System::ProcessorArchitecture_X64:     return Architecture::X64;
        case ABI::Windows::System::ProcessorArchitecture_X86:     return Architecture::X86;
        case ABI::Windows::System::ProcessorArchitecture_Neutral: return Architecture::Neutral;
        default: return Architecture::Unknown;
    }
}

std::uint32_t ToWin32ProcessorArchitecture(
    PCWSTR architecture)
{
    if (CompareStringOrdinal(architecture, -1, L"arm64", -1, FALSE) == CSTR_EQUAL)
    {
        return PROCESSOR_ARCHITECTURE_ARM64;
    }
    else if (CompareStringOrdinal(architecture, -1, L"x64", -1, FALSE) == CSTR_EQUAL)
    {
        return PROCESSOR_ARCHITECTURE_AMD64;
    }
    else if (CompareStringOrdinal(architecture, -1, L"x86", -1, FALSE) == CSTR_EQUAL)
    {
        return PROCESSOR_ARCHITECTURE_INTEL;
    }
    else if (CompareStringOrdinal(architecture, -1, L"neutral", -1, FALSE) == CSTR_EQUAL)
    {
        return PROCESSOR_ARCHITECTURE_NEUTRAL;
    }
    else
    {
        return PROCESSOR_ARCHITECTURE_UNKNOWN;
    }
}

HRESULT Command_App_Activate(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_App_Activate };

    bool errorUI{ true };
    bool logo{ true };
    bool splashScreen{ true };
    bool prelaunch{};
    bool summary{ true };
    std::uint32_t waitTimeout{};

    int argn{ 3 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (CompareStringOrdinal(arg, -1, L"--no-error-ui", -1, FALSE) == CSTR_EQUAL)
        {
            errorUI = false;
        }
        else if (CompareStringOrdinal(arg, -1, L"--no-summary", -1, FALSE) == CSTR_EQUAL)
        {
            summary = false;
        }
        else if (CompareStringOrdinal(arg, -1, L"--no-splash-screen", -1, FALSE) == CSTR_EQUAL)
        {
            errorUI = false;
        }
        else if (CompareStringOrdinal(arg, -1, L"--prelaunch", -1, FALSE) == CSTR_EQUAL)
        {
            prelaunch = false;
        }
        else if (CompareStringOrdinal(arg, -1, L"--wait", -1, FALSE) == CSTR_EQUAL)
        {
            waitTimeout = INFINITE;
        }
        else if (wil::string_starts_with(arg, L"--wait="))
        {
            PCWSTR endOfParse{};
            if (FAILED_LOG(TryParseInteger(arg + ARRAYSIZE(L"--wait=") - 1, waitTimeout, endOfParse)) ||
                (endOfParse && (*endOfParse != L'\0')))
            {
                UnknownArgument(arg);
            }
        }
        else if (CompareStringOrdinal(arg, -1, L"--", -1, FALSE) == CSTR_EQUAL)
        {
            ++argn;
            break;
        }
        else if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else if (arg[0] != L'-')
        {
            break;
        }
        else
        {
            UnknownArgument(argv[argn]);
        }
    }
    if (argn >= argc)
    {
        Help(help_string);
    }
    PCWSTR appUserModelId{ argv[argn++] };

    PCWSTR arguments{};
    if (argn < argc)
    {
        PCWSTR commandLine{ GetCommandLineW() };
        PCWSTR string{ wcsstr(commandLine, appUserModelId) };
        if (string)
        {
            arguments = commandLine + wcslen(appUserModelId) + 1;
            while (iswblank(*arguments))
            {
                ++arguments;
            }
        }
    }

    if (logo)
    {
        ShowLogo();
    }

    ACTIVATEOPTIONS options{ AO_NONE };
    WI_SetFlagIf(options, AO_NOERRORUI, !errorUI);
    WI_SetFlagIf(options, AO_NOSPLASHSCREEN, !splashScreen);
    WI_SetFlagIf(options, AO_PRELAUNCH, prelaunch);

    wil::com_ptr_nothrow<IApplicationActivationManager> applicationActivationManager;
    RETURN_IF_FAILED(CoCreateInstance(CLSID_ApplicationActivationManager, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&applicationActivationManager)));
    DWORD processId{};
    RETURN_IF_FAILED(applicationActivationManager->ActivateApplication(appUserModelId, arguments != nullptr ? arguments: L"", options, &processId));
    if (summary)
    {
        wprintf(L"%ls is activated as process %u\n", appUserModelId, processId);
    }

    if (waitTimeout)
    {
        wil::unique_handle hProcess{ ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, processId) };
        if (!hProcess)
        {
            std::ignore = LOG_LAST_ERROR_MSG("%ls", appUserModelId);
            hProcess.reset(::OpenProcess(PROCESS_QUERY_INFORMATION | SYNCHRONIZE, FALSE, processId));
        }
        RETURN_LAST_ERROR_IF_NULL_MSG(hProcess, "%ls", appUserModelId);
        const auto rc{ ::WaitForSingleObject(hProcess.get(), waitTimeout) };
        if (rc != WAIT_OBJECT_0)
        {
            if (rc == WAIT_TIMEOUT)
            {
                RETURN_WIN32(ERROR_TIMEOUT);
            }
            RETURN_LAST_ERROR_IF_MSG(rc == WAIT_FAILED, "%ls", appUserModelId);
            RETURN_HR_MSG(E_UNEXPECTED, "%ls", appUserModelId);
        }
        DWORD exitCode{};
        RETURN_IF_WIN32_BOOL_FALSE(::GetExitCodeProcess(hProcess.get(), &exitCode));
        if (exitCode != 0)
        {
            if (summary)
            {
                wprintf(L"%ls exit code %u\n", appUserModelId, exitCode);
            }
            ::ExitProcess(exitCode);
        }
    }
    return S_OK;
}

void PrintApplication(
    ABI::Windows::ApplicationModel::Core::IAppListEntry* appListEntry,
    PCWSTR applicationUserModelId,
    PCWSTR packageRelativeApplicationId,
    PCWSTR packageFamilyName,
    PCWSTR packageFullName)
{
    wprintf(L"Identity\n");
    PrintValue(4, -30, L"AppUserModelId", applicationUserModelId);
    PrintValue(4, -30, L"PackageFamilyName", packageFamilyName);
    PrintValue(4, -30, L"PackageFullName", packageFullName);
    PrintValue(4, -30, L"PackageRelativeApplicationId", packageRelativeApplicationId);

    wprintf(L"Display\n");
    wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IAppDisplayInfo> appDisplayInfo;
    HRESULT hr{ LOG_IF_FAILED(appListEntry->get_DisplayInfo(appDisplayInfo.put())) };
    if (FAILED(hr))
    {
        PrintError(4, hr);
    }
    else
    {
        wil::unique_hstring string;
        hr = LOG_IF_FAILED(appDisplayInfo->get_DisplayName(wil::out_param(string)));
        (hr == HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) ? PrintValue(4, -30, L"DisplayName") : PrintValue(4, -30, L"DisplayName", hr, string);
        hr = LOG_IF_FAILED(appDisplayInfo->get_Description(wil::out_param(string)));
        (hr == HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) ? PrintValue(4, -30, L"Description") : PrintValue(4, -30, L"Description", hr, string);
    }

    wprintf(L"FileTypeAssociations\n");
    wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::Core::IAppListEntry4> appListEntry4;
    hr = LOG_IF_FAILED(appListEntry->QueryInterface(IID_PPV_ARGS(appListEntry4.put())));
    if (FAILED(hr))
    {
        if (hr == E_NOTIMPL)
        {
            PrintValue(4, L"N/A");
        }
        else
        {
            PrintError(4, hr);
        }
    }
    else
    {
        wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IAppInfo> appInfo;
        hr = LOG_IF_FAILED(appListEntry4->get_AppInfo(appInfo.put()));
        if (FAILED(hr))
        {
            if (hr == REGDB_E_CLASSNOTREG)
            {
                PrintValue(4, L"N/A");
            }
            else
            {
                PrintError(4, hr);
            }
        }
        else
        {
            wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IAppInfo4> appInfo4;
            hr = LOG_IF_FAILED(appInfo.query_to(appInfo4.put()));
            if (FAILED(hr))
            {
                if (hr == E_NOTIMPL)
                {
                    PrintValue(4, L"N/A");
                }
                PrintError(4, hr);
            }
            else
            {
                std::uint32_t fileExtensionsCount{};
                HSTRING* fileExtensionsArray{};
                hr = LOG_IF_FAILED(appInfo4->get_SupportedFileExtensions(&fileExtensionsCount, &fileExtensionsArray));
                if (FAILED(hr))
                {
                    PrintError(4, hr);
                }
                else if (fileExtensionsCount == 0)
                {
                    PrintValue(4, L"---");
                }
                else
                {
                    wil::unique_cotaskmem_array_ptr<HSTRING> fileExtensions;
                    fileExtensions.reset(fileExtensionsArray, fileExtensionsCount);
                    wprintf(L"   ");
                    for (const auto& fileExtension : fileExtensions)
                    {
                        PCWSTR fileExtensionAsString{ WindowsGetStringRawBuffer(fileExtension, nullptr) };
                        wprintf(L" %ls", fileExtensionAsString);
                    }
                    wprintf(L"\n");
                }
            }
        }
    }
}

HRESULT Command_App_Exists(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_App_Exists };

    enum class ApplicationDisplayFormat { Full = 0, ApplicationUserModelId = 1, Table = 2 };

    Architecture architectures{ Architecture::None };
    PCWSTR exclude_applicationUserModelId{};
    PCWSTR exclude_packageFamilyName{};
    PCWSTR exclude_packageFullName{};
    PCWSTR exclude_packageName{};
    PCWSTR exclude_packageRelativeApplicationId{};
    ApplicationDisplayFormat format{};
    PCWSTR glob_applicationUserModelId{};
    PCWSTR glob_packageFamilyName{};
    PCWSTR glob_packageFullName{};
    PCWSTR glob_packageName{};
    PCWSTR glob_packageRelativeApplicationId{};
    bool logo{ true };
    UINT64 max_version{ UINT64_MAX };
    UINT64 min_version{};
    ABI::Windows::Management::Deployment::PackageTypes packageTypes{};
    bool summary{ true };
    PCWSTR user{};

    int argn{ 3 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (wil::string_starts_with(arg, L"--architecture="))
        {
            if (FAILED_LOG(ToArchitectures(arg + (ARRAYSIZE(L"--architecture=") - 1), architectures)))
            {
                UnknownArgument(arg);
            }
        }
        else if (wil::string_starts_with(arg, L"--exclude="))
        {
            exclude_applicationUserModelId = arg + (ARRAYSIZE(L"--exclude=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--exclude:appusermodelid="))
        {
            exclude_applicationUserModelId = arg + (ARRAYSIZE(L"--exclude:appusermodelid=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--exclude:packagename="))
        {
            exclude_packageName = arg + (ARRAYSIZE(L"--exclude:packagename=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--exclude:packagefamilyname="))
        {
            exclude_packageFamilyName = arg + (ARRAYSIZE(L"--exclude:packagefamilyname=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--exclude:packagefullname="))
        {
            exclude_packageFullName = arg + (ARRAYSIZE(L"--exclude:packagefullname=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--exclude:packagerelativeapplicationid="))
        {
            exclude_packageRelativeApplicationId = arg + (ARRAYSIZE(L"--exclude:packagerelativeapplicationid=") - 1);
        }
        else if (CompareStringOrdinal(arg, -1, L"--format=full", -1, FALSE) == CSTR_EQUAL)
        {
            format = ApplicationDisplayFormat::Full;
        }
        else if (CompareStringOrdinal(arg, -1, L"--format=appusermodelid", -1, FALSE) == CSTR_EQUAL)
        {
            format = ApplicationDisplayFormat::ApplicationUserModelId;
        }
        else if (CompareStringOrdinal(arg, -1, L"--format=table", -1, FALSE) == CSTR_EQUAL)
        {
            format = ApplicationDisplayFormat::Table;
        }
        else if (wil::string_starts_with(arg, L"--glob="))
        {
            glob_applicationUserModelId = arg + (ARRAYSIZE(L"--glob=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--glob:appusermodelid="))
        {
            glob_applicationUserModelId = arg + (ARRAYSIZE(L"--glob:appusermodelid=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--glob:packagename="))
        {
            glob_packageName = arg + (ARRAYSIZE(L"--glob:packagename=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--glob:packagefamilyname="))
        {
            glob_packageFamilyName = arg + (ARRAYSIZE(L"--glob:packagefamilyname=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--glob:packagefullname="))
        {
            glob_packageFullName = arg + (ARRAYSIZE(L"--glob:packagefullname=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--glob:packagerelativeapplicationid="))
        {
            glob_packageRelativeApplicationId = arg + (ARRAYSIZE(L"--glob:packagerelativeapplicationid=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--max-version="))
        {
            if (FAILED(ToMaxVersion(arg + (ARRAYSIZE(L"--max-version=") - 1), max_version)))
            {
                UnknownArgument(arg);
            }
        }
        else if (wil::string_starts_with(arg, L"--min-version="))
        {
            if (FAILED(ToVersion(arg + (ARRAYSIZE(L"--min-version=") - 1), min_version)))
            {
                UnknownArgument(arg);
            }
        }
        else if (wil::string_starts_with(arg, L"--package-type="))
        {
            packageTypes = ToPackageTypes(arg + (ARRAYSIZE(L"--package-type=") - 1), L"*mo");
            if (packageTypes == ABI::Windows::Management::Deployment::PackageTypes_All)
            {
                packageTypes = ABI::Windows::Management::Deployment::PackageTypes_Main | ABI::Windows::Management::Deployment::PackageTypes_Optional;
            }
            else if (packageTypes == PackageTypes_Error)
            {
                UnknownArgument(arg);
            }
        }
        else if (wil::string_starts_with(arg, L"--user="))
        {
            user = arg + (ARRAYSIZE(L"--user=") - 1);
        }
        else if (CompareStringOrdinal(arg, -1, L"--no-summary", -1, FALSE) == CSTR_EQUAL)
        {
            summary = false;
        }
        else if (CompareStringOrdinal(arg, -1, L"--", -1, FALSE) == CSTR_EQUAL)
        {
            ++argn;
            break;
        }
        else if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else if (arg[0] != L'-')
        {
            break;
        }
        else
        {
            UnknownArgument(argv[argn]);
        }
    }
    if (argn < argc)
    {
        glob_applicationUserModelId = argv[argn++];
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    if (logo)
    {
        ShowLogo();
    }

    bool exists{};

    wil::com_ptr_nothrow<IInspectable> inspectablePackageManager;
    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager> packageManager;
    wil::com_ptr_nothrow<ABI::Windows::Foundation::Collections::IIterable<ABI::Windows::ApplicationModel::Package*>> iterablePackages;
    {
        RETURN_IF_FAILED(ActivateInstance(inspectablePackageManager, RuntimeClass_Windows_Management_Deployment_PackageManager));

        // Choose the optimal FindPackage*() variant given our inputs/options
        if (CompareStringOrdinal(user, -1, L"*", -1, FALSE) == CSTR_EQUAL)
        {
            // No user context i.e. all packages on the machine
            if (packageTypes == ABI::Windows::Management::Deployment::PackageTypes_None)
            {
                RETURN_IF_FAILED(inspectablePackageManager.query_to(packageManager.put()));
                RETURN_IF_FAILED(packageManager->FindPackages(iterablePackages.put()));
            }
            else
            {
                wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager2> packageManager2;
                RETURN_IF_FAILED(inspectablePackageManager.query_to(packageManager2.put()));
                RETURN_IF_FAILED(packageManager2->FindPackagesWithPackageTypes(packageTypes, iterablePackages.put()));
            }
        }
        else
        {
            // User context
            HSTRING_HEADER userHeader{};
            HSTRING userHString{};
            RETURN_IF_FAILED(wil::to_hstring_reference(user ? user : L"", userHeader, userHString));
            if (packageTypes == ABI::Windows::Management::Deployment::PackageTypes_None)
            {
                RETURN_IF_FAILED(inspectablePackageManager.query_to(packageManager.put()));
                RETURN_IF_FAILED(packageManager->FindPackagesByUserSecurityId(userHString, iterablePackages.put()));
            }
            else
            {
                wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager2> packageManager2;
                RETURN_IF_FAILED(inspectablePackageManager.query_to(packageManager2.put()));
                RETURN_IF_FAILED(packageManager2->FindPackagesByUserSecurityIdWithPackageTypes(userHString, packageTypes, iterablePackages.put()));
            }
        }
    }
    wil::com_ptr_nothrow<ABI::Windows::Foundation::Collections::IVector<ABI::Windows::ApplicationModel::Package*>> packages;
    RETURN_IF_FAILED(iterablePackages.query_to(&packages));

    std::uint32_t packagesCount{};
    RETURN_IF_FAILED(packages->get_Size(&packagesCount));
    for (std::uint32_t index = 0; index < packagesCount; ++index)
    {
        wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackage> package;
        RETURN_IF_FAILED(packages->GetAt(index, package.put()));

        wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackageId> packageId;
        RETURN_IF_FAILED(package->get_Id(packageId.put()));

        wil::unique_hstring packageFullNameAsHString;
        PCWSTR packageFullName{};
        if (!wil::string_is_null_or_empty(exclude_packageFullName) ||
            !wil::string_is_null_or_empty(glob_packageFullName) ||
            (format == ApplicationDisplayFormat::Full) ||
            (format == ApplicationDisplayFormat::Table))
        {
            RETURN_IF_FAILED(packageId->get_FullName(wil::out_param(packageFullNameAsHString)));
            packageFullName = WindowsGetStringRawBuffer(packageFullNameAsHString.get(), nullptr);

            if (!wil::string_is_null_or_empty(exclude_packageFullName))
            {
                bool match{};
                RETURN_IF_FAILED(wil::glob(packageFullName, exclude_packageFullName, match));
                if (match)
                {
                    continue;
                }
            }
            if (!wil::string_is_null_or_empty(glob_packageFullName))
            {
                bool match{};
                RETURN_IF_FAILED(wil::glob(packageFullName, glob_packageFullName, match));
                if (!match)
                {
                    continue;
                }
            }
        }

        wil::unique_hstring packageFamilyNameAsHString;
        PCWSTR packageFamilyName{};
        if (!wil::string_is_null_or_empty(exclude_packageFamilyName) ||
            !wil::string_is_null_or_empty(glob_packageFamilyName) ||
            (format == ApplicationDisplayFormat::Full) ||
            (format == ApplicationDisplayFormat::Table))
        {
            RETURN_IF_FAILED(packageId->get_FamilyName(wil::out_param(packageFamilyNameAsHString)));
            packageFamilyName = WindowsGetStringRawBuffer(packageFamilyNameAsHString.get(), nullptr);

            if (!wil::string_is_null_or_empty(exclude_packageFamilyName))
            {
                bool match{};
                RETURN_IF_FAILED(wil::glob(packageFamilyName, exclude_packageFamilyName, match));
                if (match)
                {
                    continue;
                }
            }
            if (!wil::string_is_null_or_empty(glob_packageFamilyName))
            {
                bool match{};
                RETURN_IF_FAILED(wil::glob(packageFamilyName, glob_packageFamilyName, match));
                if (!match)
                {
                    continue;
                }
            }
        }

        if (!wil::string_is_null_or_empty(exclude_packageName) || !wil::string_is_null_or_empty(glob_packageName))
        {
            wil::unique_hstring nameAsHString;
            RETURN_IF_FAILED(packageId->get_Name(wil::out_param(nameAsHString)));
            PCWSTR name{ WindowsGetStringRawBuffer(nameAsHString.get(), nullptr) };
            if (!wil::string_is_null_or_empty(exclude_packageName))
            {
                bool match{};
                RETURN_IF_FAILED(wil::glob(name, exclude_packageName, match));
                if (match)
                {
                    continue;
                }
            }
            if (!wil::string_is_null_or_empty(glob_packageName))
            {
                bool match{};
                RETURN_IF_FAILED(wil::glob(name, glob_packageName, match));
                if (!match)
                {
                    continue;
                }
            }
        }

        if ((max_version != UINT64_MAX) || (min_version != 0))
        {
            ABI::Windows::ApplicationModel::PackageVersion packageVersion{};
            RETURN_IF_FAILED(packageId->get_Version(&packageVersion));
            const auto version{ ToVersion(packageVersion) };
            if ((version < min_version) || (version > max_version))
            {
                continue;
            }
        }

        if (architectures != Architecture::None)
        {
            ABI::Windows::System::ProcessorArchitecture processorArchitecture{};
            RETURN_IF_FAILED(packageId->get_Architecture(&processorArchitecture));
            const Architecture architecture{ ToArchitecture(processorArchitecture) };
            if (WI_AreAllFlagsClear(architectures, architecture))
            {
                continue;
            }
        }

        wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackage8> package8;
        RETURN_IF_FAILED(package.query_to(package8.put()));
        wil::com_ptr_nothrow<ABI::Windows::Foundation::Collections::IVectorView<ABI::Windows::ApplicationModel::Core::AppListEntry*>> appListEntries;
        RETURN_IF_FAILED(package8->GetAppListEntries(appListEntries.put()));
        std::uint32_t appListEntriesCount{};
        RETURN_IF_FAILED(appListEntries->get_Size(&appListEntriesCount));

        for (std::uint32_t appListEntryIndex = 0; appListEntryIndex < appListEntriesCount; ++appListEntryIndex)
        {
            wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::Core::IAppListEntry> appListEntry;
            RETURN_IF_FAILED(appListEntries->GetAt(appListEntryIndex, appListEntry.put()));
            wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::Core::IAppListEntry2> appListEntry2;
            RETURN_IF_FAILED(appListEntry.query_to(appListEntry2.put()));
            wil::unique_hstring applicationUserModelIdAsHString;
            RETURN_IF_FAILED(appListEntry2->get_AppUserModelId(wil::out_param(applicationUserModelIdAsHString)));
            PCWSTR applicationUserModelId{ WindowsGetStringRawBuffer(applicationUserModelIdAsHString.get(), nullptr) };
            if (!wil::string_is_null_or_empty(exclude_applicationUserModelId))
            {
                bool match{};
                RETURN_IF_FAILED(wil::glob(applicationUserModelId, exclude_applicationUserModelId, match));
                if (match)
                {
                    continue;
                }
            }
            if (!wil::string_is_null_or_empty(glob_applicationUserModelId))
            {
                bool match{};
                RETURN_IF_FAILED(wil::glob(applicationUserModelId, glob_applicationUserModelId, match));
                if (!match)
                {
                    continue;
                }
            }
            wchar_t parsedPackageFamilyName[PACKAGE_FAMILY_NAME_MAX_LENGTH + 1]{};
            std::uint32_t parsedPackageFamilyNameLength{ ARRAYSIZE(parsedPackageFamilyName) };
            wchar_t packageRelativeApplicationId[PACKAGE_RELATIVE_APPLICATION_ID_MAX_LENGTH]{};
            std::uint32_t packageRelativeApplicationIdLength{ ARRAYSIZE(packageRelativeApplicationId) };
            RETURN_IF_WIN32_ERROR_MSG(::ParseApplicationUserModelId(applicationUserModelId, &parsedPackageFamilyNameLength, parsedPackageFamilyName, &packageRelativeApplicationIdLength, packageRelativeApplicationId), "%ls", applicationUserModelId);
            if (!wil::string_is_null_or_empty(exclude_packageRelativeApplicationId))
            {
                bool match{};
                RETURN_IF_FAILED(wil::glob(packageRelativeApplicationId, exclude_packageRelativeApplicationId, match));
                if (match)
                {
                    continue;
                }
            }
            if (!wil::string_is_null_or_empty(glob_packageRelativeApplicationId))
            {
                bool match{};
                RETURN_IF_FAILED(wil::glob(packageRelativeApplicationId, glob_packageRelativeApplicationId, match));
                if (!match)
                {
                    continue;
                }
            }

            exists = true;
            break;
        }
    }

    wprintf(L"Matching application(s)%ls found\n", exists ? L"" : L" not");

    return exists ? S_OK : S_FALSE;
}

HRESULT Command_App_List(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_App_List };

    enum class ApplicationDisplayFormat { Full = 0, ApplicationUserModelId = 1, Table = 2 };

    Architecture architectures{ Architecture::None };
    PCWSTR exclude_applicationUserModelId{};
    PCWSTR exclude_packageFamilyName{};
    PCWSTR exclude_packageFullName{};
    PCWSTR exclude_packageName{};
    PCWSTR exclude_packageRelativeApplicationId{};
    ApplicationDisplayFormat format{};
    PCWSTR glob_applicationUserModelId{};
    PCWSTR glob_packageFamilyName{};
    PCWSTR glob_packageFullName{};
    PCWSTR glob_packageName{};
    PCWSTR glob_packageRelativeApplicationId{};
    bool logo{ true };
    UINT64 max_version{ UINT64_MAX };
    UINT64 min_version{};
    ABI::Windows::Management::Deployment::PackageTypes packageTypes{};
    bool summary{ true };
    PCWSTR user{};

    int argn{ 3 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (wil::string_starts_with(arg, L"--architecture="))
        {
            if (FAILED_LOG(ToArchitectures(arg + (ARRAYSIZE(L"--architecture=") - 1), architectures)))
            {
                UnknownArgument(arg);
            }
        }
        else if (wil::string_starts_with(arg, L"--exclude="))
        {
            exclude_applicationUserModelId = arg + (ARRAYSIZE(L"--exclude=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--exclude:appusermodelid="))
        {
            exclude_applicationUserModelId = arg + (ARRAYSIZE(L"--exclude:appusermodelid=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--exclude:packagename="))
        {
            exclude_packageName = arg + (ARRAYSIZE(L"--exclude:packagename=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--exclude:packagefamilyname="))
        {
            exclude_packageFamilyName = arg + (ARRAYSIZE(L"--exclude:packagefamilyname=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--exclude:packagefullname="))
        {
            exclude_packageFullName = arg + (ARRAYSIZE(L"--exclude:packagefullname=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--exclude:packagerelativeapplicationid="))
        {
            exclude_packageRelativeApplicationId = arg + (ARRAYSIZE(L"--exclude:packagerelativeapplicationid=") - 1);
        }
        else if (CompareStringOrdinal(arg, -1, L"--format=full", -1, FALSE) == CSTR_EQUAL)
        {
            format = ApplicationDisplayFormat::Full;
        }
        else if (CompareStringOrdinal(arg, -1, L"--format=appusermodelid", -1, FALSE) == CSTR_EQUAL)
        {
            format = ApplicationDisplayFormat::ApplicationUserModelId;
        }
        else if (CompareStringOrdinal(arg, -1, L"--format=table", -1, FALSE) == CSTR_EQUAL)
        {
            format = ApplicationDisplayFormat::Table;
        }
        else if (wil::string_starts_with(arg, L"--glob="))
        {
            glob_applicationUserModelId = arg + (ARRAYSIZE(L"--glob=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--glob:appusermodelid="))
        {
            glob_applicationUserModelId = arg + (ARRAYSIZE(L"--glob:appusermodelid=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--glob:packagename="))
        {
            glob_packageName = arg + (ARRAYSIZE(L"--glob:packagename=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--glob:packagefamilyname="))
        {
            glob_packageFamilyName = arg + (ARRAYSIZE(L"--glob:packagefamilyname=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--glob:packagefullname="))
        {
            glob_packageFullName = arg + (ARRAYSIZE(L"--glob:packagefullname=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--glob:packagerelativeapplicationid="))
        {
            glob_packageRelativeApplicationId = arg + (ARRAYSIZE(L"--glob:packagerelativeapplicationid=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--max-version="))
        {
            if (FAILED(ToMaxVersion(arg + (ARRAYSIZE(L"--max-version=") - 1), max_version)))
            {
                UnknownArgument(arg);
            }
        }
        else if (wil::string_starts_with(arg, L"--min-version="))
        {
            if (FAILED(ToVersion(arg + (ARRAYSIZE(L"--min-version=") - 1), min_version)))
            {
                UnknownArgument(arg);
            }
        }
        else if (wil::string_starts_with(arg, L"--package-type="))
        {
            packageTypes = ToPackageTypes(arg + (ARRAYSIZE(L"--package-type=") - 1), L"*mo");
            if (packageTypes == ABI::Windows::Management::Deployment::PackageTypes_All)
            {
                packageTypes = ABI::Windows::Management::Deployment::PackageTypes_Main | ABI::Windows::Management::Deployment::PackageTypes_Optional;
            }
            else if (packageTypes == PackageTypes_Error)
            {
                UnknownArgument(arg);
            }
        }
        else if (wil::string_starts_with(arg, L"--user="))
        {
            user = arg + (ARRAYSIZE(L"--user=") - 1);
        }
        else if (CompareStringOrdinal(arg, -1, L"--no-summary", -1, FALSE) == CSTR_EQUAL)
        {
            summary = false;
        }
        else if (CompareStringOrdinal(arg, -1, L"--", -1, FALSE) == CSTR_EQUAL)
        {
            ++argn;
            break;
        }
        else if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else if (arg[0] != L'-')
        {
            break;
        }
        else
        {
            UnknownArgument(argv[argn]);
        }
    }
    if (argn < argc)
    {
        glob_applicationUserModelId = argv[argn++];
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    if (logo)
    {
        ShowLogo();
    }

    std::uint32_t countDisplayed{};
    std::uint32_t countPackages{};

    if (format == ApplicationDisplayFormat::Table)
    {
        wprintf(L"AppUserModelId                                               PackageFullName\n"
                L"------------------------------------------------------------ ---------------\n");
    }

    wil::com_ptr_nothrow<IInspectable> inspectablePackageManager;
    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager> packageManager;
    wil::com_ptr_nothrow<ABI::Windows::Foundation::Collections::IIterable<ABI::Windows::ApplicationModel::Package*>> iterablePackages;
    {
        RETURN_IF_FAILED(ActivateInstance(inspectablePackageManager, RuntimeClass_Windows_Management_Deployment_PackageManager));

        // Choose the optimal FindPackage*() variant given our inputs/options
        if (CompareStringOrdinal(user, -1, L"*", -1, FALSE) == CSTR_EQUAL)
        {
            // No user context i.e. all packages on the machine
            if (packageTypes == ABI::Windows::Management::Deployment::PackageTypes_None)
            {
                RETURN_IF_FAILED(inspectablePackageManager.query_to(packageManager.put()));
                RETURN_IF_FAILED(packageManager->FindPackages(iterablePackages.put()));
            }
            else
            {
                wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager2> packageManager2;
                RETURN_IF_FAILED(inspectablePackageManager.query_to(packageManager2.put()));
                RETURN_IF_FAILED(packageManager2->FindPackagesWithPackageTypes(packageTypes, iterablePackages.put()));
            }
        }
        else
        {
            // User context
            HSTRING_HEADER userHeader{};
            HSTRING userHString{};
            RETURN_IF_FAILED(wil::to_hstring_reference(user ? user : L"", userHeader, userHString));
            if (packageTypes == ABI::Windows::Management::Deployment::PackageTypes_None)
            {
                RETURN_IF_FAILED(inspectablePackageManager.query_to(packageManager.put()));
                RETURN_IF_FAILED(packageManager->FindPackagesByUserSecurityId(userHString, iterablePackages.put()));
            }
            else
            {
                wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager2> packageManager2;
                RETURN_IF_FAILED(inspectablePackageManager.query_to(packageManager2.put()));
                RETURN_IF_FAILED(packageManager2->FindPackagesByUserSecurityIdWithPackageTypes(userHString, packageTypes, iterablePackages.put()));
            }
        }
    }
    wil::com_ptr_nothrow<ABI::Windows::Foundation::Collections::IVector<ABI::Windows::ApplicationModel::Package*>> packages;
    RETURN_IF_FAILED(iterablePackages.query_to(&packages));

    std::uint32_t packagesCount{};
    RETURN_IF_FAILED(packages->get_Size(&packagesCount));
    for (std::uint32_t index = 0; index < packagesCount; ++index)
    {
        wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackage> package;
        RETURN_IF_FAILED(packages->GetAt(index, package.put()));

        wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackageId> packageId;
        RETURN_IF_FAILED(package->get_Id(packageId.put()));

        wil::unique_hstring packageFullNameAsHString;
        PCWSTR packageFullName{};
        if (!wil::string_is_null_or_empty(exclude_packageFullName) ||
            !wil::string_is_null_or_empty(glob_packageFullName) ||
            (format == ApplicationDisplayFormat::Full) ||
            (format == ApplicationDisplayFormat::Table))
        {
            RETURN_IF_FAILED(packageId->get_FullName(wil::out_param(packageFullNameAsHString)));
            packageFullName = WindowsGetStringRawBuffer(packageFullNameAsHString.get(), nullptr);

            if (!wil::string_is_null_or_empty(exclude_packageFullName))
            {
                bool match{};
                RETURN_IF_FAILED(wil::glob(packageFullName, exclude_packageFullName, match));
                if (match)
                {
                    continue;
                }
            }
            if (!wil::string_is_null_or_empty(glob_packageFullName))
            {
                bool match{};
                RETURN_IF_FAILED(wil::glob(packageFullName, glob_packageFullName, match));
                if (!match)
                {
                    continue;
                }
            }
        }

        wil::unique_hstring packageFamilyNameAsHString;
        PCWSTR packageFamilyName{};
        if (!wil::string_is_null_or_empty(exclude_packageFamilyName) ||
            !wil::string_is_null_or_empty(glob_packageFamilyName) ||
            (format == ApplicationDisplayFormat::Full) ||
            (format == ApplicationDisplayFormat::Table))
        {
            RETURN_IF_FAILED(packageId->get_FamilyName(wil::out_param(packageFamilyNameAsHString)));
            packageFamilyName = WindowsGetStringRawBuffer(packageFamilyNameAsHString.get(), nullptr);

            if (!wil::string_is_null_or_empty(exclude_packageFamilyName))
            {
                bool match{};
                RETURN_IF_FAILED(wil::glob(packageFamilyName, exclude_packageFamilyName, match));
                if (match)
                {
                    continue;
                }
            }
            if (!wil::string_is_null_or_empty(glob_packageFamilyName))
            {
                bool match{};
                RETURN_IF_FAILED(wil::glob(packageFamilyName, glob_packageFamilyName, match));
                if (!match)
                {
                    continue;
                }
            }
        }

        if (!wil::string_is_null_or_empty(exclude_packageName) || !wil::string_is_null_or_empty(glob_packageName))
        {
            wil::unique_hstring nameAsHString;
            RETURN_IF_FAILED(packageId->get_Name(wil::out_param(nameAsHString)));
            PCWSTR name{ WindowsGetStringRawBuffer(nameAsHString.get(), nullptr) };
            if (!wil::string_is_null_or_empty(exclude_packageName))
            {
                bool match{};
                RETURN_IF_FAILED(wil::glob(name, exclude_packageName, match));
                if (match)
                {
                    continue;
                }
            }
            if (!wil::string_is_null_or_empty(glob_packageName))
            {
                bool match{};
                RETURN_IF_FAILED(wil::glob(name, glob_packageName, match));
                if (!match)
                {
                    continue;
                }
            }
        }

        if ((max_version != UINT64_MAX) || (min_version != 0))
        {
            ABI::Windows::ApplicationModel::PackageVersion packageVersion{};
            RETURN_IF_FAILED(packageId->get_Version(&packageVersion));
            const auto version{ ToVersion(packageVersion) };
            if ((version < min_version) || (version > max_version))
            {
                continue;
            }
        }

        if (architectures != Architecture::None)
        {
            ABI::Windows::System::ProcessorArchitecture processorArchitecture{};
            RETURN_IF_FAILED(packageId->get_Architecture(&processorArchitecture));
            const Architecture architecture{ ToArchitecture(processorArchitecture) };
            if (WI_AreAllFlagsClear(architectures, architecture))
            {
                continue;
            }
        }

        ++countPackages;

        wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackage8> package8;
        RETURN_IF_FAILED(package.query_to(package8.put()));
        wil::com_ptr_nothrow<ABI::Windows::Foundation::Collections::IVectorView<ABI::Windows::ApplicationModel::Core::AppListEntry*>> appListEntries;
        RETURN_IF_FAILED(package8->GetAppListEntries(appListEntries.put()));
        std::uint32_t appListEntriesCount{};
        RETURN_IF_FAILED(appListEntries->get_Size(&appListEntriesCount));

        for (std::uint32_t appListEntryIndex = 0; appListEntryIndex < appListEntriesCount; ++appListEntryIndex)
        {
            wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::Core::IAppListEntry> appListEntry;
            RETURN_IF_FAILED(appListEntries->GetAt(appListEntryIndex, appListEntry.put()));
            wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::Core::IAppListEntry2> appListEntry2;
            RETURN_IF_FAILED(appListEntry.query_to(appListEntry2.put()));
            wil::unique_hstring applicationUserModelIdAsHString;
            RETURN_IF_FAILED(appListEntry2->get_AppUserModelId(wil::out_param(applicationUserModelIdAsHString)));
            PCWSTR applicationUserModelId{ WindowsGetStringRawBuffer(applicationUserModelIdAsHString.get(), nullptr) };
            if (!wil::string_is_null_or_empty(exclude_applicationUserModelId))
            {
                bool match{};
                RETURN_IF_FAILED(wil::glob(applicationUserModelId, exclude_applicationUserModelId, match));
                if (match)
                {
                    continue;
                }
            }
            if (!wil::string_is_null_or_empty(glob_applicationUserModelId))
            {
                bool match{};
                RETURN_IF_FAILED(wil::glob(applicationUserModelId, glob_applicationUserModelId, match));
                if (!match)
                {
                    continue;
                }
            }
            wchar_t parsedPackageFamilyName[PACKAGE_FAMILY_NAME_MAX_LENGTH + 1]{};
            std::uint32_t parsedPackageFamilyNameLength{ ARRAYSIZE(parsedPackageFamilyName) };
            wchar_t packageRelativeApplicationId[PACKAGE_RELATIVE_APPLICATION_ID_MAX_LENGTH]{};
            std::uint32_t packageRelativeApplicationIdLength{ ARRAYSIZE(packageRelativeApplicationId) };
            RETURN_IF_WIN32_ERROR_MSG(::ParseApplicationUserModelId(applicationUserModelId, &parsedPackageFamilyNameLength, parsedPackageFamilyName, &packageRelativeApplicationIdLength, packageRelativeApplicationId), "%ls", applicationUserModelId);
            if (!wil::string_is_null_or_empty(exclude_packageRelativeApplicationId))
            {
                bool match{};
                RETURN_IF_FAILED(wil::glob(packageRelativeApplicationId, exclude_packageRelativeApplicationId, match));
                if (match)
                {
                    continue;
                }
            }
            if (!wil::string_is_null_or_empty(glob_packageRelativeApplicationId))
            {
                bool match{};
                RETURN_IF_FAILED(wil::glob(packageRelativeApplicationId, glob_packageRelativeApplicationId, match));
                if (!match)
                {
                    continue;
                }
            }

            ++countDisplayed;

            if (format == ApplicationDisplayFormat::Full)
            {
                wprintf(L"#%u\n", countDisplayed);
                PrintApplication(appListEntry.get(), applicationUserModelId, packageRelativeApplicationId, packageFamilyName, packageFullName);
                wprintf(L"\n");
            }
            else if (format == ApplicationDisplayFormat::ApplicationUserModelId)
            {
                wprintf(L"%ls\n", applicationUserModelId);
            }
            else if (format == ApplicationDisplayFormat::Table)
            {
                wprintf(L"%-60ls %ls\n", applicationUserModelId, packageFullName);
            }
        }
    }

    if (summary)
    {
        wprintf(L"%u application%ls in %u package%ls\n", countDisplayed, countDisplayed == 1 ? L"" : L"s", countPackages, countPackages == 1 ? L"" : L"s");
    }

    return S_OK;
}

HRESULT Command_App_Run(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_App_Run };

    bool absolutePath{};
    std::uint32_t color{};
    bool consoleNew{};
    bool consoleNone{};
    PCWSTR currentDirectory{};
    PCWSTR desktop{};
    std::uint32_t forceFeedback{};
    bool logo{ true };
    bool newProcessGroup{};
    PCWSTR packageFamilyName{};
    bool pinning{ true };
    DWORD priority{};
    std::uint32_t positionHeight{};
    std::uint32_t positionLeft{};
    std::uint32_t positionTop{};
    std::uint32_t positionWidth{};
    std::uint16_t showWindow{ 0xFFFF };
    std::uint32_t sizeColumns{};
    std::uint32_t sizeRows{};
    bool summary{ true };
    PCWSTR title{};
    bool untrusted{};
    std::uint32_t waitTimeout{};
    std::uint32_t waitForInputIdleTimeout{ INFINITE };
    bool verbose{};

    int argn{ 3 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (CompareStringOrdinal(arg, -1, L"--absolute-path", -1, FALSE) == CSTR_EQUAL)
        {
            absolutePath = true;
        }
        else if (wil::string_starts_with(arg, L"--color="))
        {
            const auto n{ HexByteToInteger(arg + (ARRAYSIZE(L"--color=") - 1)) };
            if (color < 0)
            {
                UnknownArgument(arg);
            }
            color = static_cast<std::uint32_t>(n);
        }
        else if (CompareStringOrdinal(arg, -1, L"--console=new", -1, FALSE) == CSTR_EQUAL)
        {
            consoleNew = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--console=none", -1, FALSE) == CSTR_EQUAL)
        {
            consoleNone = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--force-feedback=off", -1, FALSE) == CSTR_EQUAL)
        {
            forceFeedback = STARTF_FORCEOFFFEEDBACK;
        }
        else if (CompareStringOrdinal(arg, -1, L"--force-feedback=on", -1, FALSE) == CSTR_EQUAL)
        {
            forceFeedback = STARTF_FORCEONFEEDBACK;
        }
        else if (wil::string_starts_with(arg, L"--current-directory="))
        {
            currentDirectory = arg + (ARRAYSIZE(L"--current-directory=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--desktop="))
        {
            desktop = arg + (ARRAYSIZE(L"--desktop=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--idle="))
        {
            PCWSTR endOfParse{};
            if (FAILED_LOG(TryParseInteger(arg + ARRAYSIZE(L"--idle=") - 1, waitForInputIdleTimeout, endOfParse)) ||
                (endOfParse && (*endOfParse != L'\0')))
            {
                UnknownArgument(arg);
            }
        }
        else if (CompareStringOrdinal(arg, -1, L"--max", -1, FALSE) == CSTR_EQUAL)
        {
            showWindow = SW_MAXIMIZE;
        }
        else if (CompareStringOrdinal(arg, -1, L"--min", -1, FALSE) == CSTR_EQUAL)
        {
            showWindow = SW_MINIMIZE;
        }
        else if (CompareStringOrdinal(arg, -1, L"--new-process-group", -1, FALSE) == CSTR_EQUAL)
        {
            newProcessGroup = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--no-pinning", -1, FALSE) == CSTR_EQUAL)
        {
            pinning = false;
        }
        else if (CompareStringOrdinal(arg, -1, L"--no-summary", -1, FALSE) == CSTR_EQUAL)
        {
            summary = false;
        }
        else if (wil::string_starts_with(arg, L"--package="))
        {
            packageFamilyName = arg + (ARRAYSIZE(L"--package=") - 1);
            absolutePath = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--priority=above-normal", -1, FALSE) == CSTR_EQUAL)
        {
            priority = ABOVE_NORMAL_PRIORITY_CLASS;
        }
        else if (CompareStringOrdinal(arg, -1, L"--priority=below-normal", -1, FALSE) == CSTR_EQUAL)
        {
            priority = BELOW_NORMAL_PRIORITY_CLASS;
        }
        else if (CompareStringOrdinal(arg, -1, L"--priority=high", -1, FALSE) == CSTR_EQUAL)
        {
            priority = HIGH_PRIORITY_CLASS;
        }
        else if (CompareStringOrdinal(arg, -1, L"--priority=idle", -1, FALSE) == CSTR_EQUAL)
        {
            priority = IDLE_PRIORITY_CLASS;
        }
        else if (CompareStringOrdinal(arg, -1, L"--priority=normal", -1, FALSE) == CSTR_EQUAL)
        {
            priority = NORMAL_PRIORITY_CLASS;
        }
        else if (CompareStringOrdinal(arg, -1, L"--priority=realtime", -1, FALSE) == CSTR_EQUAL)
        {
            priority = REALTIME_PRIORITY_CLASS;
        }
        else if (wil::string_starts_with(arg, L"--position="))
        {
            PCWSTR endOfParse{};
            if (FAILED_LOG(TryParseInteger(arg + ARRAYSIZE(L"--position=") - 1, positionLeft, endOfParse)) ||
                (endOfParse && (*endOfParse != L',')))
            {
                UnknownArgument(arg);
            }
            if (FAILED_LOG(TryParseInteger(endOfParse + 1, positionTop, endOfParse)) ||
                (endOfParse && (*endOfParse != L',')))
            {
                UnknownArgument(arg);
            }
            if (FAILED_LOG(TryParseInteger(endOfParse + 1, positionWidth, endOfParse)) ||
                (endOfParse && (*endOfParse != L',')))
            {
                UnknownArgument(arg);
            }
            if (FAILED_LOG(TryParseInteger(endOfParse + 1, positionHeight, endOfParse)) ||
                (endOfParse && (*endOfParse != L'\0')))
            {
                UnknownArgument(arg);
            }
        }
        else if (CompareStringOrdinal(arg, -1, L"--show=force-minimize", -1, FALSE) == CSTR_EQUAL)
        {
            showWindow = SW_FORCEMINIMIZE;
        }
        else if (CompareStringOrdinal(arg, -1, L"--show=maximize", -1, FALSE) == CSTR_EQUAL)
        {
            showWindow = SW_MAXIMIZE;
        }
        else if (CompareStringOrdinal(arg, -1, L"--show=minimize", -1, FALSE) == CSTR_EQUAL)
        {
            showWindow = SW_MINIMIZE;
        }
        else if (CompareStringOrdinal(arg, -1, L"--show=normal", -1, FALSE) == CSTR_EQUAL)
        {
            showWindow = SW_NORMAL;
        }
        else if (CompareStringOrdinal(arg, -1, L"--show=restore", -1, FALSE) == CSTR_EQUAL)
        {
            showWindow = SW_RESTORE;
        }
        else if (CompareStringOrdinal(arg, -1, L"--show=show", -1, FALSE) == CSTR_EQUAL)
        {
            showWindow = SW_SHOW;
        }
        else if (CompareStringOrdinal(arg, -1, L"--show=show-minimize-no-activate", -1, FALSE) == CSTR_EQUAL)
        {
            showWindow = SW_SHOWMINNOACTIVE;
        }
        else if (CompareStringOrdinal(arg, -1, L"--show=show-minimize", -1, FALSE) == CSTR_EQUAL)
        {
            showWindow = SW_SHOWMINIMIZED;
        }
        else if (CompareStringOrdinal(arg, -1, L"--show=show-no-activate", -1, FALSE) == CSTR_EQUAL)
        {
            showWindow = SW_SHOWNOACTIVATE;
        }
        else if (wil::string_starts_with(arg, L"--size="))
        {
            PCWSTR endOfParse{};
            if (FAILED_LOG(TryParseInteger(arg + ARRAYSIZE(L"--size=") - 1, sizeRows, endOfParse)) ||
                (endOfParse && (*endOfParse != L',')))
            {
                UnknownArgument(arg);
            }
            if (FAILED_LOG(TryParseInteger(endOfParse + 1, sizeColumns, endOfParse)) ||
                (endOfParse && (*endOfParse != L'\0')))
            {
                UnknownArgument(arg);
            }
        }
        else if (wil::string_starts_with(arg, L"--title="))
        {
            title = arg + (ARRAYSIZE(L"--title=") - 1);
        }
        else if (CompareStringOrdinal(arg, -1, L"--untrusted", -1, FALSE) == CSTR_EQUAL)
        {
            untrusted = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--wait", -1, FALSE) == CSTR_EQUAL)
        {
            waitTimeout = INFINITE;
        }
        else if (wil::string_starts_with(arg, L"--wait="))
        {
            PCWSTR endOfParse{};
            if (FAILED_LOG(TryParseInteger(arg + ARRAYSIZE(L"--wait=") - 1, waitTimeout, endOfParse)) ||
                (endOfParse && (*endOfParse != L'\0')))
            {
                UnknownArgument(arg);
            }
        }
        else if (CompareStringOrdinal(arg, -1, L"--verbose", -1, FALSE) == CSTR_EQUAL)
        {
            verbose = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--", -1, FALSE) == CSTR_EQUAL)
        {
            ++argn;
            break;
        }
        else if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else if (arg[0] != L'-')
        {
            break;
        }
        else
        {
            UnknownArgument(argv[argn]);
        }
    }
    if (argn >= argc)
    {
        Help(help_string);
    }
    PCWSTR command{ argv[argn++] };

    if (logo)
    {
        ShowLogo();
    }

    PCWSTR commandLine{ GetCommandLineW() };
    PCWSTR commandIneCommandLine{ wcsstr(commandLine, command) };
    RETURN_HR_IF_NULL_MSG(E_UNEXPECTED, commandIneCommandLine, "%ls not in '%ls'", command, commandLine);
    commandLine = commandIneCommandLine;

    wil::unique_process_heap_string commandLineBuffer;
    if (absolutePath)
    {
        wil::unique_cotaskmem_string localAppData;
        RETURN_IF_FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_NO_PACKAGE_REDIRECTION, nullptr, wil::out_param(localAppData)));
        if (packageFamilyName)
        {
            RETURN_IF_FAILED(wil::str_printf_nothrow(commandLineBuffer, L"%ls\\Microsoft\\WindowsApps\\%ls\\%ls", localAppData.get(), packageFamilyName, commandLine));
        }
        else
        {
            RETURN_IF_FAILED(wil::str_printf_nothrow(commandLineBuffer, L"%ls\\Microsoft\\WindowsApps\\%ls", localAppData.get(), commandLine));
        }
        commandLine = commandLineBuffer.get();
    }

    DWORD creationFlags{ priority | forceFeedback };
    WI_SetFlagIf(creationFlags, CREATE_NEW_CONSOLE, consoleNew);
    WI_SetFlagIf(creationFlags, CREATE_NO_WINDOW, consoleNone);
    WI_SetFlagIf(creationFlags, CREATE_NEW_PROCESS_GROUP, newProcessGroup);
    STARTUPINFOW startupInfo{ sizeof(startupInfo) };
    startupInfo.lpDesktop = const_cast<PWSTR>(desktop);
    startupInfo.lpTitle = const_cast<PWSTR>(title);
    if (positionLeft)
    {
        startupInfo.dwX = positionLeft;
        startupInfo.dwY = positionTop;
        WI_SetFlag(startupInfo.dwFlags, STARTF_USEPOSITION);
    }
    if (positionWidth)
    {
        startupInfo.dwXSize = positionWidth;
        startupInfo.dwYSize = positionHeight;
        WI_SetFlag(startupInfo.dwFlags, STARTF_USESIZE);
    }
    if (sizeColumns)
    {
        startupInfo.dwXCountChars = sizeColumns;
        startupInfo.dwYCountChars = sizeRows;
        WI_SetFlag(startupInfo.dwFlags, STARTF_USECOUNTCHARS);
    }
    if (color >= 0)
    {
        startupInfo.dwFillAttribute = static_cast<DWORD>(color & 0x00FF);
        WI_SetFlag(startupInfo.dwFlags, STARTF_USEFILLATTRIBUTE);
    }
    if (showWindow != 0xFFFF)
    {
        startupInfo.wShowWindow = showWindow;
        WI_SetFlag(startupInfo.dwFlags, STARTF_USESHOWWINDOW);
    }
    WI_SetFlagIf(startupInfo.dwFlags, STARTF_PREVENTPINNING, !pinning);
    WI_SetFlagIf(startupInfo.dwFlags, STARTF_UNTRUSTEDSOURCE, untrusted);
    wil::unique_process_information processInformation;
    if (verbose)
    {
        wprintf(L"CommandLine     : %ls\n"
                L"Color           : 0x%X\n"
                L"CreationFlags   : 0x%X\n"
                L"CurrentDirectory: %ls\n"
                L"Desktop         : %ls\n"
                L"Pinning         : %ls\n"
                L"Position        : %u,%u,%u,%u\n"
                L"ScreenBuffer    : %u,%u\n"
                L"StartupInfoFlags: 0x%X\n"
                L"Title           : %ls\n"
                L"Untrusted       : %ls\n",
                commandLine, color, creationFlags, currentDirectory ? currentDirectory : L"",
                desktop ? desktop : L"", pinning ? L"Yes" : L"No",
                positionLeft, positionTop, positionWidth, positionHeight, sizeColumns, sizeRows,
                startupInfo.dwFlags, title ? title : L"", untrusted ? L"Yes" : L"No");
    }
    RETURN_IF_WIN32_BOOL_FALSE(::CreateProcessW(nullptr, const_cast<PWSTR>(commandLine), nullptr, nullptr, FALSE, creationFlags, nullptr, currentDirectory, &startupInfo, &processInformation));
#if TODO_app_run_CREATEPROCESS
    --environemnt=<FILE> lpEnvironment
    creationFlags = CREATE_BREAKAWAY_FROM_JOB CREATE_DEFAULT_ERROR_MODE CREATE_PRESERVE_CODE_AUTHZ_LEVEL CREATE_SECURE_PROCESS CREATE_UNICODE_ENVIRONMENT DETACHED_PROCESS
    startupInfo = .dwFlags=STARTF_USESTDHANDLES{.hStdInput .hStdOutput .hStdError}
                  .dwFlags=STARTF_TITLEISAPPID
    --parent-affinity .dwFlags=INHERIT_PARENT_AFFINITY
    --affinity=hex => CreateProcess(...dwFlags=CREATE_SUSPENDED...); SetProcessAffinityMask(pi.hProcess,hex); ResumeThread(pi.hThread)
                      if !SetProcessAffinityMask() then TerminateProcess(pi.hProcess,1);
                      SetProcessAffinityMask requires PROCESS_SET_INFORMATION access
    --no-child-processes PROC_THREAD_ATTRIBUTE_CHILD_PROCESS_POLICY + PROCESS_CREATION_CHILD_PROCESS_RESTRICTED
#endif
#if TODO_app_run_SHELLEXECUTE
    --elevated = ShellExecute(runas...)
    SHELLEXECUTEINFOW
    fMask = SEE_MASK_HMONITOR SEE_MASK_NOZONECHECKS
    lpVerb = open | runas
    lpFile = exe
    lpParameters
    lpDirectory
    nShow = SW_NORMAL SW_SHOWMINIMIZED SW_MAXIMIZE SW_SHOWNOACTIVATE SW_SHOWMINNOACTIVE SW_SHOWNA
    seiex.hMonitor = EnumDisplayMonitors(nullptr, nullptr, monitorEnumProc, pdata) GetMonitorInfoExW(hMonitor,&MONITORINFOEXW) .szDevice="name" WI_IsFlagSet(.dwFlags,MONITORINFOF_PRIMARY)
#endif // TODO_app_run_SHELLEXECUTE
    if (summary)
    {
        wprintf(L"%ls is activated as process %u\n", command, processInformation.dwProcessId);
    }

    if (waitForInputIdleTimeout != INFINITE)
    {
        const auto rc{ ::WaitForInputIdle(processInformation.hProcess, waitForInputIdleTimeout) };
        if (rc)
        {
            RETURN_HR_IF(HRESULT_FROM_WIN32(ERROR_TIMEOUT), rc == WAIT_TIMEOUT);
            RETURN_HR_IF(E_FAIL, rc == WAIT_FAILED);
            RETURN_HR_MSG(E_UNEXPECTED, "%u", rc);
        }
    }

    if (waitTimeout)
    {
        const auto rc{ ::WaitForSingleObject(processInformation.hProcess, waitTimeout) };
        if (rc != WAIT_OBJECT_0)
        {
            if (rc == WAIT_TIMEOUT)
            {
                RETURN_WIN32(ERROR_TIMEOUT);
            }
            RETURN_LAST_ERROR_IF_MSG(rc == WAIT_FAILED, "%ls", command);
            RETURN_HR_MSG(E_UNEXPECTED, "%ls", command);
        }
        DWORD exitCode{};
        RETURN_IF_WIN32_BOOL_FALSE(::GetExitCodeProcess(processInformation.hProcess, &exitCode));
        if (exitCode != 0)
        {
            if (summary)
            {
                wprintf(L"%ls exit code %u\n", command, exitCode);
            }
            ::ExitProcess(exitCode);
        }
        if (verbose)
        {
            wprintf(L"ExitCode: 0\n");
        }
    }
    return S_OK;
}

HRESULT Command_App(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_App };

    if (argc < 3)
    {
        Help(help_string);
    }

    PCWSTR command{ argv[2] };
    if (CompareStringOrdinal(command, -1, L"activate", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_App_Activate(argc, argv));
    }
    else if (CompareStringOrdinal(command, -1, L"exists", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_App_Exists(argc, argv));
    }
    else if (CompareStringOrdinal(command, -1, L"list", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_App_List(argc, argv));
    }
    else if (CompareStringOrdinal(command, -1, L"run", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_App_Run(argc, argv));
    }
    else
    {
        Help(help_string);
    }
    return S_OK;
}

HRESULT Command_Certificate_Add(PCWSTR filename)
{
    constexpr auto help_string{ help_Command_Certificate_Add };

    HelpIf(filename, help_string);

    MSIX::Signing::AddResult result{};
    if (MSIX::IsPackage(filename))
    {
        wil::com_ptr_nothrow<IAppxPackageReader> packageReader;
        RETURN_IF_FAILED_MSG(MSIX::Packaging::Package::Reader::Open(filename, packageReader), "%ls", filename);
        RETURN_IF_FAILED_MSG(MSIX::Signing::AddCertificate(packageReader.get(), result), "%ls", filename);
    }
    else if (MSIX::IsBundle(filename))
    {
        wil::com_ptr_nothrow<IAppxBundleReader> bundleReader;
        RETURN_IF_FAILED_MSG(MSIX::Packaging::Package::Reader::Open(filename, bundleReader), "%ls", filename);
        RETURN_IF_FAILED_MSG(MSIX::Signing::AddCertificate(bundleReader.get(), result), "%ls", filename);
    }

    if (result == MSIX::Signing::AddResult::Installed)
    {
        wprintf(L"Certificate from '%ls' added to the system\n", filename);
        return S_OK;
    }
    else if (result == MSIX::Signing::AddResult::AlreadyTrusted)
    {
        wprintf(L"Certificate from '%ls' is already trusted\n", filename);
        return S_FALSE;
    }
    else
    {
        wprintf(L"'%ls' is not signed\n", filename);
        return SCARD_E_NO_SUCH_CERTIFICATE;
    }
}

HRESULT Command_Certificate_Exists(PCWSTR filename)
{
    constexpr auto help_string{ help_Command_Certificate_Exists };

    HelpIf(filename, help_string);

    bool isInstalled{};
    if (wil::string_starts_with(filename, L"0x"))
    {
        const size_t thumbprintLength{ wcslen(filename + 2) };
        RETURN_HR_IF(E_INVALIDARG, (thumbprintLength % 2) != 0);
        const size_t thumbprintSize{ thumbprintLength / 2 };
        wistd::unique_ptr<BYTE[]> thumbprint{ new (std::nothrow) BYTE[thumbprintSize] };
        RETURN_IF_NULL_ALLOC(thumbprint);
        RETURN_IF_FAILED(wil::parse_hexstring(filename + 2, thumbprintSize, thumbprint.get()));
        RETURN_IF_FAILED_MSG(MSIX::Signing::IsCertificateInstalled(thumbprintSize, thumbprint.get(), isInstalled), "%ls", filename);
        wprintf(L"Certificate with thumbprint '%ls' is%ls installed\n", filename + 2, isInstalled ? L"" : L" not");
    }
    else
    {
        if (MSIX::IsPackage(filename))
        {
            wil::com_ptr_nothrow<IAppxPackageReader> packageReader;
            RETURN_IF_FAILED_MSG(MSIX::Packaging::Package::Reader::Open(filename, packageReader), "%ls", filename);
            RETURN_IF_FAILED_MSG(MSIX::Signing::IsCertificateInstalled(packageReader.get(), isInstalled), "%ls", filename);
        }
        else if (MSIX::IsBundle(filename))
        {
            wil::com_ptr_nothrow<IAppxBundleReader> bundleReader;
            RETURN_IF_FAILED_MSG(MSIX::Packaging::Package::Reader::Open(filename, bundleReader), "%ls", filename);
            RETURN_IF_FAILED_MSG(MSIX::Signing::IsCertificateInstalled(bundleReader.get(), isInstalled), "%ls", filename);
        }
        else
        {
            UnknownFileType(filename);
        }
        wprintf(L"Certificate from '%ls' is%ls installed\n", filename, isInstalled ? L"" : L" not");
    }

    return isInstalled ? S_OK : S_FALSE;
}

// Writes a byte blob as an uppercase hex string. Set bigEndian to reverse the
// bytes for little-endian fields such as a certificate serial number.
void PrintCertificateHexBytes(const BYTE* data, DWORD size, bool bigEndian)
{
    for (DWORD i = 0; i < size; ++i)
    {
        wprintf(L"%02X", data[bigEndian ? (size - 1 - i) : i]);
    }
}

// Writes a certificate name (Subject or Issuer) as an X.500 distinguished name
HRESULT PrintCertificateName(PCWSTR label, PCERT_NAME_BLOB nameBlob)
{
    const DWORD chars{ CertNameToStrW(X509_ASN_ENCODING, nameBlob, CERT_X500_NAME_STR, nullptr, 0) };
    if (chars <= 1)
    {
        wprintf(L"%ls(none)\n", label);
        return S_OK;
    }
    auto buffer{ wil::make_unique_cotaskmem_nothrow<WCHAR[]>(chars) };
    RETURN_IF_NULL_ALLOC(buffer);
    CertNameToStrW(X509_ASN_ENCODING, nameBlob, CERT_X500_NAME_STR, buffer.get(), chars);
    wprintf(L"%ls%ls\n", label, buffer.get());
    return S_OK;
}

// Writes a certificate validity timestamp (stored in UTC) in ISO-like form
void PrintCertificateFileTime(PCWSTR label, const FILETIME& fileTime)
{
    SYSTEMTIME utc{};
    if (FileTimeToSystemTime(&fileTime, &utc))
    {
        wprintf(L"%ls%04hu-%02hu-%02hu %02hu:%02hu:%02hu UTC\n", label,
                utc.wYear, utc.wMonth, utc.wDay, utc.wHour, utc.wMinute, utc.wSecond);
    }
    else
    {
        wprintf(L"%ls(unknown)\n", label);
    }
}

// Writes whether the certificate is valid for code signing and lists its
// Enhanced Key Usages (EKUs). A certificate carrying no EKU restriction is
// valid for all uses.
HRESULT PrintCertificateEnhancedKeyUsage(PCCERT_CONTEXT certificate)
{
    DWORD usageSize{};
    wil::unique_cotaskmem_ptr<BYTE[]> usageBuffer;
    PCERT_ENHKEY_USAGE usage{};
    if (CertGetEnhancedKeyUsage(certificate, 0, nullptr, &usageSize) && (usageSize > 0))
    {
        usageBuffer = wil::make_unique_cotaskmem_nothrow<BYTE[]>(usageSize);
        RETURN_IF_NULL_ALLOC(usageBuffer);
        if (CertGetEnhancedKeyUsage(certificate, 0, reinterpret_cast<PCERT_ENHKEY_USAGE>(usageBuffer.get()), &usageSize))
        {
            usage = reinterpret_cast<PCERT_ENHKEY_USAGE>(usageBuffer.get());
        }
    }

    bool codeSigning{ false };
    if (usage)
    {
        for (DWORD i = 0; i < usage->cUsageIdentifier; ++i)
        {
            const PCSTR oid{ usage->rgpszUsageIdentifier[i] };
            if (oid && (strcmp(oid, szOID_PKIX_KP_CODE_SIGNING) == 0))
            {
                codeSigning = true;
                break;
            }
        }
    }
    wprintf(L"  Code signing: %ls\n", codeSigning ? L"Yes" : L"No");

    if (!usage || (usage->cUsageIdentifier == 0))
    {
        wprintf(L"  EKU(s):       (none; valid for all uses)\n");
        return S_OK;
    }

    wprintf(L"  EKU(s):\n");
    for (DWORD i = 0; i < usage->cUsageIdentifier; ++i)
    {
        const PCSTR oid{ usage->rgpszUsageIdentifier[i] };
        if (!oid)
        {
            continue;
        }
        const PCCRYPT_OID_INFO oidInfo{ CryptFindOIDInfo(CRYPT_OID_INFO_OID_KEY,
            const_cast<PSTR>(oid), CRYPT_ENHKEY_USAGE_OID_GROUP_ID) };
        if (oidInfo && oidInfo->pwszName)
        {
            wprintf(L"    %ls (%hs)\n", oidInfo->pwszName, oid);
        }
        else
        {
            wprintf(L"    %hs\n", oid);
        }
    }
    return S_OK;
}

// Writes the interesting fields of a certificate to the console
HRESULT PrintCertificate(PCCERT_CONTEXT certificate)
{
    RETURN_HR_IF_NULL(E_INVALIDARG, certificate);
    const PCERT_INFO info{ certificate->pCertInfo };

    RETURN_IF_FAILED(PrintCertificateName(L"  Subject:      ", &info->Subject));
    RETURN_IF_FAILED(PrintCertificateName(L"  Issuer:       ", &info->Issuer));

    wprintf(L"  Serial:       ");
    PrintCertificateHexBytes(info->SerialNumber.pbData, info->SerialNumber.cbData, true);
    wprintf(L"\n");

    BYTE thumbprint[20]{};
    DWORD thumbprintSize{ sizeof(thumbprint) };
    if (CertGetCertificateContextProperty(certificate, CERT_SHA1_HASH_PROP_ID, thumbprint, &thumbprintSize))
    {
        wprintf(L"  Thumbprint:   ");
        PrintCertificateHexBytes(thumbprint, thumbprintSize, false);
        wprintf(L"\n");
    }

    PrintCertificateFileTime(L"  Valid from:   ", info->NotBefore);
    PrintCertificateFileTime(L"  Valid to:     ", info->NotAfter);

    // CertVerifyTimeValidity(nullptr, ...) compares NotBefore/NotAfter against the
    // current time, returning 0 only when now is within the validity window
    const bool isValid{ CertVerifyTimeValidity(nullptr, info) == 0 };
    wprintf(L"  Is valid:     %ls\n", isValid ? L"Yes" : L"No (Expired)");

    PCSTR algorithmOid{ info->SignatureAlgorithm.pszObjId };
    if (algorithmOid)
    {
        const PCCRYPT_OID_INFO algorithmInfo{ CryptFindOIDInfo(CRYPT_OID_INFO_OID_KEY,
            const_cast<PSTR>(algorithmOid), CRYPT_SIGN_ALG_OID_GROUP_ID) };
        if (algorithmInfo && algorithmInfo->pwszName)
        {
            wprintf(L"  Algorithm:    %ls (%hs)\n", algorithmInfo->pwszName, algorithmOid);
        }
        else
        {
            wprintf(L"  Algorithm:    %hs\n", algorithmOid);
        }
    }

    DWORD keyProvSize{};
    const bool hasPrivateKey{ CertGetCertificateContextProperty(certificate, CERT_KEY_PROV_INFO_PROP_ID, nullptr, &keyProvSize) != FALSE };
    wprintf(L"  Private key:  %ls\n", hasPrivateKey ? L"Yes" : L"No");

    RETURN_IF_FAILED(PrintCertificateEnhancedKeyUsage(certificate));
    return S_OK;
}

HRESULT Command_Certificate_List(PCWSTR filename)
{
    constexpr auto help_string{ help_Command_Certificate_List };

    HelpIf(filename, help_string);

    const auto isPackage{ MSIX::IsPackage(filename) };
    if (!isPackage && !MSIX::IsBundle(filename))
    {
        UnknownFileType(filename);
    }

    // Classify where the package's trust comes from (read-only; no elevation needed)
    MSIX::SignatureOrigin origin{ MSIX::SignatureOrigin::Unsigned };
    wil::com_ptr_nothrow<IAppxPackageReader> packageReader;
    wil::com_ptr_nothrow<IAppxBundleReader> bundleReader;
    if (isPackage)
    {
        RETURN_IF_FAILED_MSG(MSIX::Packaging::Package::Reader::Open(filename, packageReader), "%ls", filename);
        RETURN_IF_FAILED_MSG(MSIX::Signing::DetectSignatureOrigin(packageReader.get(), origin), "%ls", filename);
    }
    else
    {
        RETURN_IF_FAILED_MSG(MSIX::Packaging::Package::Reader::Open(filename, bundleReader), "%ls", filename);
        RETURN_IF_FAILED_MSG(MSIX::Signing::DetectSignatureOrigin(bundleReader.get(), origin), "%ls", filename);
    }

    wprintf(L"Package: %ls\n", filename);
    wprintf(L"Origin:  %ls\n", MSIX::ToString(origin));

    if (origin == MSIX::SignatureOrigin::Unsigned)
    {
        wprintf(L"No certificate to list (package is unsigned)\n");
        return S_OK;
    }

    // Extract and display the leaf (signing) certificate carried in the package
    wil::unique_cert_context signingCertificate;
    const HRESULT signerHr{
        isPackage ?
        MSIX::Signing::GetSigningCertificate(packageReader.get(), signingCertificate) :
        MSIX::Signing::GetSigningCertificate(bundleReader.get(), signingCertificate) };
    RETURN_IF_FAILED_MSG(signerHr, "%ls", filename);
    if ((signerHr == S_FALSE) || !signingCertificate)
    {
        wprintf(L"No certificate to list\n");
        return S_OK;
    }

    RETURN_IF_FAILED(PrintCertificate(signingCertificate.get()));
    return S_OK;
}

HRESULT Command_Certificate_Remove(PCWSTR filename)
{
    constexpr auto help_string{ help_Command_Certificate_Remove };

    HelpIf(filename, help_string);

    HRESULT hr{};
    if (wil::string_starts_with(filename, L"0x"))
    {
        const size_t thumbprintLength{ wcslen(filename + 2) };
        RETURN_HR_IF(E_INVALIDARG, (thumbprintLength % 2) != 0);
        const size_t thumbprintSize{ thumbprintLength / 2 };
        wistd::unique_ptr<BYTE[]> thumbprint{ new (std::nothrow) BYTE[thumbprintSize] };
        RETURN_IF_NULL_ALLOC(thumbprint);
        RETURN_IF_FAILED(wil::parse_hexstring(filename + 2, thumbprintSize, thumbprint.get()));
        RETURN_IF_FAILED_MSG(hr = MSIX::Signing::RemoveCertificate(thumbprintSize, thumbprint.get()), "%ls", filename);
    }
    else if (MSIX::IsPackage(filename))
    {
        wil::com_ptr_nothrow<IAppxPackageReader> packageReader;
        RETURN_IF_FAILED_MSG(MSIX::Packaging::Package::Reader::Open(filename, packageReader), "%ls", filename);
        RETURN_IF_FAILED_MSG(hr = MSIX::Signing::RemoveCertificate(packageReader.get()), "%ls", filename);
    }
    else if (MSIX::IsBundle(filename))
    {
        wil::com_ptr_nothrow<IAppxBundleReader> bundleReader;
        RETURN_IF_FAILED_MSG(MSIX::Packaging::Package::Reader::Open(filename, bundleReader), "%ls", filename);
        RETURN_IF_FAILED_MSG(hr = MSIX::Signing::RemoveCertificate(bundleReader.get()), "%ls", filename);
    }
    else
    {
        UnknownFileType(filename);
    }
    wprintf(L"Certificate with thumbprint '%ls' %ls\n", filename + 2, (hr == S_OK ? L"is removed" : (hr == S_FALSE ? L"is not found" : L"???")));
    return S_OK;
}

HRESULT Command_Certificate(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Certificate };

    if (argc < 3)
    {
        Help(help_string);
    }

    PCWSTR action{ argv[2] };
    HRESULT (*command)(PCWSTR){};
    PCWSTR commandHelp{};
    if (CompareStringOrdinal(action, -1, L"add", -1, FALSE) == CSTR_EQUAL)
    {
        command = Command_Certificate_Add;
        commandHelp = help_Command_Certificate_Add;
    }
    else if (CompareStringOrdinal(action, -1, L"exists", -1, FALSE) == CSTR_EQUAL)
    {
        command = Command_Certificate_Exists;
        commandHelp = help_Command_Certificate_Exists;
    }
    else if (CompareStringOrdinal(action, -1, L"list", -1, FALSE) == CSTR_EQUAL)
    {
        command = Command_Certificate_List;
        commandHelp = help_Command_Certificate_List;
    }
    else if (CompareStringOrdinal(action, -1, L"remove", -1, FALSE) == CSTR_EQUAL)
    {
        command = Command_Certificate_Remove;
        commandHelp = help_Command_Certificate_Remove;
    }
    else
    {
        Help(help_string);
    }

    if (argc < 4)
    {
        Help(commandHelp);
    }
    PCWSTR filename{ argv[3] };
    HelpIf(filename, help_string);

    bool logo{ true };

    int argn{ 4 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, commandHelp);
        if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else
        {
            UnknownArgument(arg);
        }
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    if (logo)
    {
        ShowLogo();
    }

    return command(filename);
}

void PrintFile(PCWSTR name, std::uint64_t sizeUncompressed, std::uint64_t sizeCompressed, std::uint32_t countBlocks)
{
    const std::uint32_t ratio{
        (sizeCompressed == 0) || (sizeUncompressed == 0) ?
            0u :
            static_cast<std::uint32_t>((sizeCompressed * 100 + (sizeCompressed - 1)) / sizeUncompressed)
    };
    wprintf(L"%10llu  %10llu %3u%%  %6u  %ls\n", sizeUncompressed, sizeCompressed, ratio, countBlocks, name);
}

void PrintFile(PCWSTR name, std::uint64_t sizeUncompressed, std::uint64_t sizeCompressed)
{
    const std::uint32_t ratio{
        (sizeCompressed == 0) || (sizeUncompressed == 0) ?
            0u :
            static_cast<std::uint32_t>((sizeCompressed * 100 + (sizeCompressed - 1)) / sizeUncompressed)
    };
    wprintf(L"%10llu  %10llu %3u%%     ---  %ls\n", sizeUncompressed, sizeCompressed, ratio, name);
}

void PrintFile(PCWSTR name, std::uint64_t sizeUncompressed)
{
    wprintf(L"%10llu         ---  ---     ---  %ls\n", sizeUncompressed, name);
}

HRESULT AddToArray(
    wil::unique_cotaskmem_array_ptr<wil::unique_cotaskmem_string>& array,
    PCWSTR value)
{
    RETURN_HR_IF_NULL(E_INVALIDARG, value);
    RETURN_HR_IF(E_INVALIDARG, *value == L'\0');

    auto string{ wil::make_cotaskmem_string_nothrow(value) };
    RETURN_IF_NULL_ALLOC(string);

    const auto oldSize{ array.size() };
    const auto newSize{ oldSize + 1 };
    auto storage{ wil::make_unique_cotaskmem_nothrow<PWSTR[]>(newSize) };
    RETURN_IF_NULL_ALLOC(storage);

    wil::unique_cotaskmem_array_ptr<wil::unique_cotaskmem_string> newArray(storage.release(), newSize);

    for (size_t index = 0; index < oldSize; ++index)
    {
        newArray[index] = std::exchange(array[index], nullptr);
    }
    newArray[oldSize] = string.release();

    array = wistd::move(newArray);
    return S_OK;
}

bool IsInArray(
    const wil::unique_cotaskmem_array_ptr<wil::unique_cotaskmem_string>& array,
    PCWSTR value)
{
    if (value && (*value != L'\0'))
    {
        for (size_t index = 0; index < array.size(); ++index)
        {
            if (CompareStringOrdinal(array[index], -1, value, -1, FALSE) == CSTR_EQUAL)
            {
                return true;
            }
        }
    }

    return false;
}

HRESULT IsGlobMatch(
    PCWSTR string,
    const wil::unique_cotaskmem_array_ptr<wil::unique_cotaskmem_string>& globInclude,
    const wil::unique_cotaskmem_array_ptr<wil::unique_cotaskmem_string>& globExclude,
    bool& isMatch)
{
    isMatch = false;

    if (globExclude)
    {
        for (PCWSTR glob : globExclude)
        {
            bool match{};
            RETURN_IF_FAILED(wil::glob(string, glob, match));
            if (match)
            {
                return S_OK;
            }
        }
    }

    if (globInclude)
    {
        for (PCWSTR glob : globInclude)
        {
            bool match{};
            RETURN_IF_FAILED(wil::glob(string, glob, match));
            if (match)
            {
                isMatch = true;
                return S_OK;
            }
        }
        return S_OK;
    }

    isMatch = true;
    return S_OK;
}

HRESULT Command_Extension_App_List(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Extension_App_List };

    enum class ExtensionDisplayFormat { Full = 0, Id = 1, Table = 2 };

    Architecture architectures{ Architecture::None };
    PCWSTR exclude_applicationUserModelId{};
    PCWSTR exclude_id{};
    PCWSTR exclude_packageFamilyName{};
    PCWSTR exclude_packageFullName{};
    PCWSTR exclude_packageName{};
    ExtensionDisplayFormat format{};
    PCWSTR glob_applicationUserModelId{};
    PCWSTR glob_id{};
    PCWSTR glob_packageFamilyName{};
    PCWSTR glob_packageFullName{};
    PCWSTR glob_packageName{};
    bool logo{ true };
    UINT64 max_version{ UINT64_MAX };
    UINT64 min_version{};
    ABI::Windows::Management::Deployment::PackageTypes packageTypes{};
    bool summary{ true };
    bool timeZoneIsLocal{ true };

    int argn{ 4 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (wil::string_starts_with(arg, L"--architecture="))
        {
            if (FAILED_LOG(ToArchitectures(arg + (ARRAYSIZE(L"--architecture=") - 1), architectures)))
            {
                UnknownArgument(arg);
            }
        }
        else if (wil::string_starts_with(arg, L"--exclude="))
        {
            exclude_id = arg + (ARRAYSIZE(L"--exclude=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--exclude:appusermodelid="))
        {
            exclude_applicationUserModelId = arg + (ARRAYSIZE(L"--exclude:appusermodelid=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--exclude:id="))
        {
            exclude_id = arg + (ARRAYSIZE(L"--exclude:id=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--exclude:packagename="))
        {
            exclude_packageName = arg + (ARRAYSIZE(L"--exclude:packagename=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--exclude:packagefamilyname="))
        {
            exclude_packageFamilyName = arg + (ARRAYSIZE(L"--exclude:packagefamilyname=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--exclude:packagefullname="))
        {
            exclude_packageFullName = arg + (ARRAYSIZE(L"--exclude:packagefullname=") - 1);
        }
        else if (CompareStringOrdinal(arg, -1, L"--format=full", -1, FALSE) == CSTR_EQUAL)
        {
            format = ExtensionDisplayFormat::Full;
        }
        else if (CompareStringOrdinal(arg, -1, L"--format=id", -1, FALSE) == CSTR_EQUAL)
        {
            format = ExtensionDisplayFormat::Id;
        }
        else if (CompareStringOrdinal(arg, -1, L"--format=table", -1, FALSE) == CSTR_EQUAL)
        {
            format = ExtensionDisplayFormat::Table;
        }
        else if (wil::string_starts_with(arg, L"--glob="))
        {
            glob_id = arg + (ARRAYSIZE(L"--glob=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--glob:appusermodelid="))
        {
            glob_applicationUserModelId = arg + (ARRAYSIZE(L"--glob:appusermodelid=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--glob:id="))
        {
            glob_id = arg + (ARRAYSIZE(L"--glob:id=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--glob:packagename="))
        {
            glob_packageName = arg + (ARRAYSIZE(L"--glob:packagename=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--glob:packagefamilyname="))
        {
            glob_packageFamilyName = arg + (ARRAYSIZE(L"--glob:packagefamilyname=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--glob:packagefullname="))
        {
            glob_packageFullName = arg + (ARRAYSIZE(L"--glob:packagefullname=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--max-version="))
        {
            if (FAILED(ToMaxVersion(arg + (ARRAYSIZE(L"--max-version=") - 1), max_version)))
            {
                UnknownArgument(arg);
            }
        }
        else if (wil::string_starts_with(arg, L"--min-version="))
        {
            if (FAILED(ToVersion(arg + (ARRAYSIZE(L"--min-version=") - 1), min_version)))
            {
                UnknownArgument(arg);
            }
        }
        else if (wil::string_starts_with(arg, L"--package-type="))
        {
            packageTypes = ToPackageTypes(arg + (ARRAYSIZE(L"--package-type=") - 1), L"*mo");
            if (packageTypes == ABI::Windows::Management::Deployment::PackageTypes_All)
            {
                packageTypes = ABI::Windows::Management::Deployment::PackageTypes_Main | ABI::Windows::Management::Deployment::PackageTypes_Optional;
            }
            else if (packageTypes == PackageTypes_Error)
            {
                UnknownArgument(arg);
            }
        }
        else if (CompareStringOrdinal(arg, -1, L"--timezone=local", -1, FALSE) == CSTR_EQUAL)
        {
            timeZoneIsLocal = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--timezone=utc", -1, FALSE) == CSTR_EQUAL)
        {
            timeZoneIsLocal = false;
        }
        else if (CompareStringOrdinal(arg, -1, L"--no-summary", -1, FALSE) == CSTR_EQUAL)
        {
            summary = false;
        }
        else if (CompareStringOrdinal(arg, -1, L"--", -1, FALSE) == CSTR_EQUAL)
        {
            ++argn;
            break;
        }
        else if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else if (arg[0] != L'-')
        {
            break;
        }
        else
        {
            UnknownArgument(argv[argn]);
        }
    }
    if (argn >= argc)
    {
        Help(help_string);
    }
    PCWSTR name{ argv[argn++] };
    if (argn < argc)
    {
        glob_id = argv[argn++];
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    if (logo)
    {
        ShowLogo();
    }

    std::uint32_t countDisplayed{};

    if (format == ExtensionDisplayFormat::Table)
    {
        wprintf(L"AppUserModelId                                               Id\n"
                L"------------------------------------------------------------ --\n");
    }

    wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::AppExtensions::IAppExtensionCatalogStatics> appExtensionCatalogStatics;
    RETURN_IF_FAILED(GetActivationFactory(appExtensionCatalogStatics, RuntimeClass_Windows_ApplicationModel_AppExtensions_AppExtensionCatalog));

    HSTRING_HEADER nameHeader{};
    HSTRING nameHString{};
    RETURN_IF_FAILED(wil::to_hstring_reference(name, nameHeader, nameHString));

    wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::AppExtensions::IAppExtensionCatalog> appExtensionCatalog;
    RETURN_IF_FAILED(appExtensionCatalogStatics->Open(nameHString, appExtensionCatalog.put()));

    wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::AppExtensions::IAppExtensionCatalog2> appExtensionCatalog2;
    RETURN_IF_FAILED(appExtensionCatalog.query_to(appExtensionCatalog2.put()));

    wil::com_ptr_nothrow<ABI::Windows::Foundation::Collections::IVectorView<ABI::Windows::ApplicationModel::AppExtensions::AppExtension*>> extensions;
    RETURN_IF_FAILED(appExtensionCatalog2->FindAll(extensions.put()));
    std::uint32_t extensionsCount{};
    RETURN_IF_FAILED(extensions->get_Size(&extensionsCount));

    for (std::uint32_t extensionIndex = 0; extensionIndex < extensionsCount; ++extensionIndex)
    {
        wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::AppExtensions::IAppExtension> extension;
        RETURN_IF_FAILED(extensions->GetAt(extensionIndex, extension.put()));

        wil::unique_hstring idAsHString;
        RETURN_IF_FAILED(extension->get_Id(wil::out_param(idAsHString)));
        PCWSTR id{ WindowsGetStringRawBuffer(idAsHString.get(), nullptr) };
        if (!wil::string_is_null_or_empty(exclude_id) || !wil::string_is_null_or_empty(glob_id))
        {
            if (!wil::string_is_null_or_empty(exclude_id))
            {
                bool match{};
                RETURN_IF_FAILED(wil::glob(id, exclude_id, match));
                if (match)
                {
                    continue;
                }
            }
            if (!wil::string_is_null_or_empty(glob_id))
            {
                bool match{};
                RETURN_IF_FAILED(wil::glob(id, glob_id, match));
                if (!match)
                {
                    continue;
                }
            }
        }

        wil::unique_hstring applicationUserModelIdAsHString;
        PCWSTR applicationUserModelId{};
        if (!wil::string_is_null_or_empty(exclude_applicationUserModelId) ||
            !wil::string_is_null_or_empty(glob_applicationUserModelId) ||
            (format == ExtensionDisplayFormat::Full) ||
            (format == ExtensionDisplayFormat::Table))
        {
            wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::AppExtensions::IAppExtension2> extension2;
#if TODO_EXTENSION_APP_LIST_IAPPEXTENSION2
            HRESULT hr{ LOG_IF_FAILED(extension.query_to(extension2.put())) };
            if (SUCCEEDED(hr))
            {
                RETURN_IF_FAILED(extension2->get_AppUserModelId(wil::out_param(applicationUserModelIdAsHString)));
            }
            else if (hr == E_NOTIMPL)
            {
                wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IAppInfo> appInfo;
                RETURN_IF_FAILED(extension->get_AppInfo(appInfo.put()));
                RETURN_IF_FAILED(appInfo->get_AppUserModelId(wil::out_param(applicationUserModelIdAsHString)));
            }
            else
            {
                RETURN_HR(hr);
            }
#lse
            wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IAppInfo> appInfo;
            RETURN_IF_FAILED(extension->get_AppInfo(appInfo.put()));
            RETURN_IF_FAILED(appInfo->get_AppUserModelId(wil::out_param(applicationUserModelIdAsHString)));
#endif
            applicationUserModelId = WindowsGetStringRawBuffer(applicationUserModelIdAsHString.get(), nullptr);
            if (!wil::string_is_null_or_empty(exclude_applicationUserModelId) || !wil::string_is_null_or_empty(glob_applicationUserModelId))
            {
                if (!wil::string_is_null_or_empty(exclude_applicationUserModelId))
                {
                    bool match{};
                    RETURN_IF_FAILED(wil::glob(applicationUserModelId, exclude_applicationUserModelId, match));
                    if (match)
                    {
                        continue;
                    }
                }
                if (!wil::string_is_null_or_empty(glob_applicationUserModelId))
                {
                    bool match{};
                    RETURN_IF_FAILED(wil::glob(applicationUserModelId, glob_applicationUserModelId, match));
                    if (!match)
                    {
                        continue;
                    }
                }
            }
        }

        wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackage> package;
        RETURN_IF_FAILED(extension->get_Package(package.put()));
        wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackageId> packageId;
        RETURN_IF_FAILED(package->get_Id(packageId.put()));

        wil::unique_hstring packageFamilyNameAsHString;
        PCWSTR packageFamilyName{};
        if (!wil::string_is_null_or_empty(exclude_packageFamilyName) ||
            !wil::string_is_null_or_empty(glob_packageFamilyName) ||
            (format == ExtensionDisplayFormat::Full))
        {
            RETURN_IF_FAILED(packageId->get_FamilyName(wil::out_param(packageFamilyNameAsHString)));
            packageFamilyName = WindowsGetStringRawBuffer(packageFamilyNameAsHString.get(), nullptr);
            if (!wil::string_is_null_or_empty(exclude_packageFamilyName) || !wil::string_is_null_or_empty(glob_packageFamilyName))
            {
                if (!wil::string_is_null_or_empty(exclude_packageFamilyName))
                {
                    bool match{};
                    RETURN_IF_FAILED(wil::glob(packageFamilyName, exclude_packageFamilyName, match));
                    if (match)
                    {
                        continue;
                    }
                }
                if (!wil::string_is_null_or_empty(glob_packageFamilyName))
                {
                    bool match{};
                    RETURN_IF_FAILED(wil::glob(packageFamilyName, glob_packageFamilyName, match));
                    if (!match)
                    {
                        continue;
                    }
                }
            }
        }

        wil::unique_hstring packageFullNameAsHString;
        PCWSTR packageFullName{};
        if (!wil::string_is_null_or_empty(exclude_packageFullName) ||
            !wil::string_is_null_or_empty(glob_packageFullName) ||
            (format == ExtensionDisplayFormat::Full))
        {
            RETURN_IF_FAILED(packageId->get_FullName(wil::out_param(packageFullNameAsHString)));
            packageFullName = WindowsGetStringRawBuffer(packageFullNameAsHString.get(), nullptr);
            if (!wil::string_is_null_or_empty(exclude_packageFullName) || !wil::string_is_null_or_empty(glob_packageFullName))
            {
                if (!wil::string_is_null_or_empty(exclude_packageFullName))
                {
                    bool match{};
                    RETURN_IF_FAILED(wil::glob(packageFullName, exclude_packageFullName, match));
                    if (match)
                    {
                        continue;
                    }
                }
                if (!wil::string_is_null_or_empty(glob_packageFullName))
                {
                    bool match{};
                    RETURN_IF_FAILED(wil::glob(packageFullName, glob_packageFullName, match));
                    if (!match)
                    {
                        continue;
                    }
                }
            }
        }

        if (!wil::string_is_null_or_empty(exclude_packageName) || !wil::string_is_null_or_empty(glob_packageName))
        {
            wil::unique_hstring packageNameAsHString;
            RETURN_IF_FAILED(packageId->get_Name(wil::out_param(packageNameAsHString)));
            PCWSTR packageName{ WindowsGetStringRawBuffer(packageNameAsHString.get(), nullptr) };
            if (!wil::string_is_null_or_empty(exclude_packageName) || !wil::string_is_null_or_empty(glob_packageName))
            {
                if (!wil::string_is_null_or_empty(exclude_packageName))
                {
                    bool match{};
                    RETURN_IF_FAILED(wil::glob(packageName, exclude_packageName, match));
                    if (match)
                    {
                        continue;
                    }
                }
                if (!wil::string_is_null_or_empty(glob_packageName))
                {
                    bool match{};
                    RETURN_IF_FAILED(wil::glob(packageName, glob_packageName, match));
                    if (!match)
                    {
                        continue;
                    }
                }
            }
        }

        if ((max_version != UINT64_MAX) || (min_version != 0))
        {
            ABI::Windows::ApplicationModel::PackageVersion packageVersion{};
            RETURN_IF_FAILED(packageId->get_Version(&packageVersion));
            const auto version{ ToVersion(packageVersion) };
            if ((version < min_version) || (version > max_version))
            {
                continue;
            }
        }

        if (architectures != Architecture::None)
        {
            ABI::Windows::System::ProcessorArchitecture processorArchitecture{};
            RETURN_IF_FAILED(packageId->get_Architecture(&processorArchitecture));
            const Architecture architecture{ ToArchitecture(processorArchitecture) };
            if (WI_AreAllFlagsClear(architectures, architecture))
            {
                continue;
            }
        }

        ++countDisplayed;

        if (format == ExtensionDisplayFormat::Full)
        {
            PrintIndex(0, countDisplayed);
            wprintf(L"Identity\n");
            PrintValue(4, -26, L"Id", id);
            PrintValue(4, -26, L"Name", name);
            PrintValue(4, -26, L"AppUserModelId", applicationUserModelId);
            PrintValue(4, -26, L"PackageFamilyName", packageFamilyName);
            PrintValue(4, -26, L"PackageFullName", packageFullName);

            wprintf(L"DisplayInfo\n");
            wil::unique_hstring string;
            HRESULT hr{ extension->get_DisplayName(wil::out_param(string)) };
            PrintValue(4, -26, L"DisplayName", hr, string);
            hr = extension->get_Description(wil::out_param(string));
            PrintValue(4, -26, L"Description", hr, string);

            wprintf(L"Location\n");
            wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::AppExtensions::IAppExtension3> extension3;
            hr = extension.query_to(extension3.put());
            if (SUCCEEDED(hr))
            {
                hr = LOG_IF_FAILED(extension3->GetPublicPath(wil::out_param(string)));
            }
            else if (hr == E_NOTIMPL)
            {
                wil::com_ptr_nothrow<ABI::Windows::Foundation::IAsyncOperation<ABI::Windows::Storage::StorageFolder*>> operation;
                if (SUCCEEDED(hr = LOG_IF_FAILED(extension->GetPublicFolderAsync(operation.put()))))
                {
                    if (SUCCEEDED(hr = LOG_IF_FAILED(wil::wait_for_completion_nothrow(operation.get()))))
                    {
                        wil::com_ptr_nothrow<ABI::Windows::Storage::IStorageFolder> folder;
                        if (SUCCEEDED(hr = LOG_IF_FAILED(operation->GetResults(folder.put()))))
                        {
                            wil::com_ptr_nothrow<ABI::Windows::Storage::IStorageItem> item;
                            if (SUCCEEDED(hr = LOG_IF_FAILED(folder.query_to(item.put()))))
                            {
                                hr = LOG_IF_FAILED(item->get_Path(wil::out_param(string)));
                            }
                        }
                    }
                }
            }
            PrintValue(4, -26, L"PublicPath", hr, string);

            wprintf(L"Properties\n");
            wil::com_ptr_nothrow<ABI::Windows::Foundation::Collections::IPropertySet> propertySet;
            if (extension3)
            {
                hr = LOG_IF_FAILED(extension3->GetExtensionProperties(propertySet.put()));
            }
            else
            {
                wil::com_ptr_nothrow<ABI::Windows::Foundation::IAsyncOperation<ABI::Windows::Foundation::Collections::IPropertySet*>> operation;
                if (SUCCEEDED(hr = LOG_IF_FAILED(extension->GetExtensionPropertiesAsync(operation.put()))))
                {
                    if (SUCCEEDED(hr = LOG_IF_FAILED(wil::wait_for_completion_nothrow(operation.get()))))
                    {
                        hr = LOG_IF_FAILED(operation->GetResults(propertySet.put()));
                    }
                }
            }
            if (SUCCEEDED(hr))
            {
                hr = LOG_IF_FAILED(msixcli::winrt::dump_propertyset(propertySet.get(), timeZoneIsLocal, 1, msixcli::winrt::max_dump_depth + 1));
            }
            if (FAILED(hr))
            {
                PrintError(4, hr);
            }

            wprintf(L"\n");
        }
        else if (format == ExtensionDisplayFormat::Id)
        {
            wprintf(L"%ls\n", id);
        }
        else if (format == ExtensionDisplayFormat::Table)
        {
            wprintf(L"%-60ls %ls\n", applicationUserModelId, id);
        }
    }

    if (summary)
    {
        wprintf(L"%u extension%ls\n", countDisplayed, countDisplayed == 1 ? L"" : L"s");
    }

    return S_OK;
}

HRESULT Command_Extension_App(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Extension_App };

    if (argc < 4)
    {
        Help(help_string);
    }

    PCWSTR command{ argv[3] };
    if (CompareStringOrdinal(command, -1, L"list", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Extension_App_List(argc, argv));
    }
    else
    {
        Help(help_string);
    }
    return S_OK;
}

HRESULT Command_Extension_Package_List(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Extension_Package_List };

    enum class ExtensionDisplayFormat { Full = 0, Id = 1, Table = 2 };

    Architecture architectures{ Architecture::None };
    PCWSTR exclude_id{};
    PCWSTR exclude_packageFamilyName{};
    PCWSTR exclude_packageFullName{};
    PCWSTR exclude_packageName{};
    ExtensionDisplayFormat format{};
    PCWSTR glob_id{};
    PCWSTR glob_packageFamilyName{};
    PCWSTR glob_packageFullName{};
    PCWSTR glob_packageName{};
    bool logo{ true };
    UINT64 max_version{ UINT64_MAX };
    UINT64 min_version{};
    ABI::Windows::Management::Deployment::PackageTypes packageTypes{};
    bool summary{ true };
    bool timeZoneIsLocal{ true };

    int argn{ 4 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (wil::string_starts_with(arg, L"--architecture="))
        {
            if (FAILED_LOG(ToArchitectures(arg + (ARRAYSIZE(L"--architecture=") - 1), architectures)))
            {
                UnknownArgument(arg);
            }
        }
        else if (wil::string_starts_with(arg, L"--exclude="))
        {
            exclude_id = arg + (ARRAYSIZE(L"--exclude=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--exclude:id="))
        {
            exclude_id = arg + (ARRAYSIZE(L"--exclude:id=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--exclude:packagename="))
        {
            exclude_packageName = arg + (ARRAYSIZE(L"--exclude:packagename=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--exclude:packagefamilyname="))
        {
            exclude_packageFamilyName = arg + (ARRAYSIZE(L"--exclude:packagefamilyname=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--exclude:packagefullname="))
        {
            exclude_packageFullName = arg + (ARRAYSIZE(L"--exclude:packagefullname=") - 1);
        }
        else if (CompareStringOrdinal(arg, -1, L"--format=full", -1, FALSE) == CSTR_EQUAL)
        {
            format = ExtensionDisplayFormat::Full;
        }
        else if (CompareStringOrdinal(arg, -1, L"--format=id", -1, FALSE) == CSTR_EQUAL)
        {
            format = ExtensionDisplayFormat::Id;
        }
        else if (CompareStringOrdinal(arg, -1, L"--format=table", -1, FALSE) == CSTR_EQUAL)
        {
            format = ExtensionDisplayFormat::Table;
        }
        else if (wil::string_starts_with(arg, L"--glob="))
        {
            glob_id = arg + (ARRAYSIZE(L"--glob=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--glob:id="))
        {
            glob_id = arg + (ARRAYSIZE(L"--glob:id=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--glob:packagename="))
        {
            glob_packageName = arg + (ARRAYSIZE(L"--glob:packagename=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--glob:packagefamilyname="))
        {
            glob_packageFamilyName = arg + (ARRAYSIZE(L"--glob:packagefamilyname=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--glob:packagefullname="))
        {
            glob_packageFullName = arg + (ARRAYSIZE(L"--glob:packagefullname=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--max-version="))
        {
            if (FAILED(ToMaxVersion(arg + (ARRAYSIZE(L"--max-version=") - 1), max_version)))
            {
                UnknownArgument(arg);
            }
        }
        else if (wil::string_starts_with(arg, L"--min-version="))
        {
            if (FAILED(ToVersion(arg + (ARRAYSIZE(L"--min-version=") - 1), min_version)))
            {
                UnknownArgument(arg);
            }
        }
        else if (wil::string_starts_with(arg, L"--package-type="))
        {
            packageTypes = ToPackageTypes(arg + (ARRAYSIZE(L"--package-type=") - 1), L"*mfro");
            if (packageTypes == ABI::Windows::Management::Deployment::PackageTypes_All)
            {
                packageTypes = ABI::Windows::Management::Deployment::PackageTypes_Main |
                               ABI::Windows::Management::Deployment::PackageTypes_Framework |
                               ABI::Windows::Management::Deployment::PackageTypes_Resource |
                               ABI::Windows::Management::Deployment::PackageTypes_Optional;
            }
            else if (packageTypes == PackageTypes_Error)
            {
                UnknownArgument(arg);
            }
        }
        else if (CompareStringOrdinal(arg, -1, L"--timezone=local", -1, FALSE) == CSTR_EQUAL)
        {
            timeZoneIsLocal = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--timezone=utc", -1, FALSE) == CSTR_EQUAL)
        {
            timeZoneIsLocal = false;
        }
        else if (CompareStringOrdinal(arg, -1, L"--no-summary", -1, FALSE) == CSTR_EQUAL)
        {
            summary = false;
        }
        else if (CompareStringOrdinal(arg, -1, L"--", -1, FALSE) == CSTR_EQUAL)
        {
            ++argn;
            break;
        }
        else if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else if (arg[0] != L'-')
        {
            break;
        }
        else
        {
            UnknownArgument(argv[argn]);
        }
    }
    if (argn >= argc)
    {
        Help(help_string);
    }
    PCWSTR name{ argv[argn++] };
    if (argn < argc)
    {
        glob_id = argv[argn++];
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    if (logo)
    {
        ShowLogo();
    }

    std::uint32_t countDisplayed{};

    if (format == ExtensionDisplayFormat::Table)
    {
        wprintf(L"Id                                                                       PackageFullName\n"
                L"------------------------------------------------------------------------ ---------------\n");
    }

    wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::PackageExtensions::IPackageExtensionCatalogStatics> packageExtensionCatalogStatics;
    RETURN_IF_FAILED(GetActivationFactory(packageExtensionCatalogStatics, RuntimeClass_Windows_ApplicationModel_PackageExtensions_PackageExtensionCatalog));

    HSTRING_HEADER nameHeader{};
    HSTRING nameHString{};
    RETURN_IF_FAILED(wil::to_hstring_reference(name, nameHeader, nameHString));

    wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::PackageExtensions::IPackageExtensionCatalog> packageExtensionCatalog;
    RETURN_IF_FAILED(packageExtensionCatalogStatics->Open(nameHString, packageExtensionCatalog.put()));

    wil::com_ptr_nothrow<ABI::Windows::Foundation::Collections::IVectorView<ABI::Windows::ApplicationModel::PackageExtensions::PackageExtension*>> extensions;
    RETURN_IF_FAILED(packageExtensionCatalog->FindAll(extensions.put()));
    std::uint32_t extensionsCount{};
    RETURN_IF_FAILED(extensions->get_Size(&extensionsCount));

    for (std::uint32_t extensionIndex = 0; extensionIndex < extensionsCount; ++extensionIndex)
    {
        wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::PackageExtensions::IPackageExtension> extension;
        RETURN_IF_FAILED(extensions->GetAt(extensionIndex, extension.put()));

        wil::unique_hstring idAsHString;
        RETURN_IF_FAILED(extension->get_Id(wil::out_param(idAsHString)));
        PCWSTR id{ WindowsGetStringRawBuffer(idAsHString.get(), nullptr) };
        if (!wil::string_is_null_or_empty(exclude_id) || !wil::string_is_null_or_empty(glob_id))
        {
            if (!wil::string_is_null_or_empty(exclude_id))
            {
                bool match{};
                RETURN_IF_FAILED(wil::glob(id, exclude_id, match));
                if (match)
                {
                    continue;
                }
            }
            if (!wil::string_is_null_or_empty(glob_id))
            {
                bool match{};
                RETURN_IF_FAILED(wil::glob(id, glob_id, match));
                if (!match)
                {
                    continue;
                }
            }
        }

        wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackage> package;
        RETURN_IF_FAILED(extension->get_Package(package.put()));
        wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackageId> packageId;
        RETURN_IF_FAILED(package->get_Id(packageId.put()));

        wil::unique_hstring packageFamilyNameAsHString;
        PCWSTR packageFamilyName{};
        if (!wil::string_is_null_or_empty(exclude_packageFamilyName) ||
            !wil::string_is_null_or_empty(glob_packageFamilyName) ||
            (format == ExtensionDisplayFormat::Full))
        {
            RETURN_IF_FAILED(packageId->get_FamilyName(wil::out_param(packageFamilyNameAsHString)));
            packageFamilyName = WindowsGetStringRawBuffer(packageFamilyNameAsHString.get(), nullptr);
            if (!wil::string_is_null_or_empty(exclude_packageFamilyName) || !wil::string_is_null_or_empty(glob_packageFamilyName))
            {
                if (!wil::string_is_null_or_empty(exclude_packageFamilyName))
                {
                    bool match{};
                    RETURN_IF_FAILED(wil::glob(packageFamilyName, exclude_packageFamilyName, match));
                    if (match)
                    {
                        continue;
                    }
                }
                if (!wil::string_is_null_or_empty(glob_packageFamilyName))
                {
                    bool match{};
                    RETURN_IF_FAILED(wil::glob(packageFamilyName, glob_packageFamilyName, match));
                    if (!match)
                    {
                        continue;
                    }
                }
            }
        }

        wil::unique_hstring packageFullNameAsHString;
        PCWSTR packageFullName{};
        if (!wil::string_is_null_or_empty(exclude_packageFullName) ||
            !wil::string_is_null_or_empty(glob_packageFullName) ||
            (format == ExtensionDisplayFormat::Full) ||
            (format == ExtensionDisplayFormat::Table))
        {
            RETURN_IF_FAILED(packageId->get_FullName(wil::out_param(packageFullNameAsHString)));
            packageFullName = WindowsGetStringRawBuffer(packageFullNameAsHString.get(), nullptr);
            if (!wil::string_is_null_or_empty(exclude_packageFullName) || !wil::string_is_null_or_empty(glob_packageFullName))
            {
                if (!wil::string_is_null_or_empty(exclude_packageFullName))
                {
                    bool match{};
                    RETURN_IF_FAILED(wil::glob(packageFullName, exclude_packageFullName, match));
                    if (match)
                    {
                        continue;
                    }
                }
                if (!wil::string_is_null_or_empty(glob_packageFullName))
                {
                    bool match{};
                    RETURN_IF_FAILED(wil::glob(packageFullName, glob_packageFullName, match));
                    if (!match)
                    {
                        continue;
                    }
                }
            }
        }

        if (!wil::string_is_null_or_empty(exclude_packageName) || !wil::string_is_null_or_empty(glob_packageName))
        {
            wil::unique_hstring packageNameAsHString;
            RETURN_IF_FAILED(packageId->get_Name(wil::out_param(packageNameAsHString)));
            PCWSTR packageName{ WindowsGetStringRawBuffer(packageNameAsHString.get(), nullptr) };
            if (!wil::string_is_null_or_empty(exclude_packageName) || !wil::string_is_null_or_empty(glob_packageName))
            {
                if (!wil::string_is_null_or_empty(exclude_packageName))
                {
                    bool match{};
                    RETURN_IF_FAILED(wil::glob(packageName, exclude_packageName, match));
                    if (match)
                    {
                        continue;
                    }
                }
                if (!wil::string_is_null_or_empty(glob_packageName))
                {
                    bool match{};
                    RETURN_IF_FAILED(wil::glob(packageName, glob_packageName, match));
                    if (!match)
                    {
                        continue;
                    }
                }
            }
        }

        if ((max_version != UINT64_MAX) || (min_version != 0))
        {
            ABI::Windows::ApplicationModel::PackageVersion packageVersion{};
            RETURN_IF_FAILED(packageId->get_Version(&packageVersion));
            const auto version{ ToVersion(packageVersion) };
            if ((version < min_version) || (version > max_version))
            {
                continue;
            }
        }

        if (architectures != Architecture::None)
        {
            ABI::Windows::System::ProcessorArchitecture processorArchitecture{};
            RETURN_IF_FAILED(packageId->get_Architecture(&processorArchitecture));
            const Architecture architecture{ ToArchitecture(processorArchitecture) };
            if (WI_AreAllFlagsClear(architectures, architecture))
            {
                continue;
            }
        }

        ++countDisplayed;

        if (format == ExtensionDisplayFormat::Full)
        {
            PrintIndex(0, countDisplayed);
            wprintf(L"Identity\n");
            PrintValue(4, -26, L"Id", id);
            PrintValue(4, -26, L"Name", name);
            PrintValue(4, -26, L"PackageFamilyName", packageFamilyName);
            PrintValue(4, -26, L"PackageFullName", packageFullName);

            wprintf(L"DisplayInfo\n");
            wil::unique_hstring string;
            HRESULT hr{ extension->get_DisplayName(wil::out_param(string)) };
            PrintValue(4, -26, L"DisplayName", hr, string);
            hr = extension->get_Description(wil::out_param(string));
            PrintValue(4, -26, L"Description", hr, string);

            wprintf(L"Location\n");
            hr = LOG_IF_FAILED(extension->GetPublicPath(wil::out_param(string)));
            PrintValue(4, -26, L"PublicPath", hr, string);

            wprintf(L"Properties\n");
            wil::com_ptr_nothrow<ABI::Windows::Foundation::Collections::IPropertySet> propertySet;
            if (SUCCEEDED(hr = LOG_IF_FAILED(extension->GetExtensionProperties(propertySet.put()))))
            {
                hr = LOG_IF_FAILED(msixcli::winrt::dump_propertyset(propertySet.get(), timeZoneIsLocal, 1, msixcli::winrt::max_dump_depth + 1));
            }
            if (FAILED(hr))
            {
                PrintError(4, hr);
            }

            wprintf(L"\n");
        }
        else if (format == ExtensionDisplayFormat::Id)
        {
            wprintf(L"%ls\n", id);
        }
        else if (format == ExtensionDisplayFormat::Table)
        {
            wprintf(L"%-72ls %ls\n", id, packageFullName);
        }
    }

    if (summary)
    {
        wprintf(L"%u extension%ls\n", countDisplayed, countDisplayed == 1 ? L"" : L"s");
    }

    return S_OK;
}

HRESULT Command_Extension_Package(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Extension_Package };

    if (argc < 4)
    {
        Help(help_string);
    }

    PCWSTR command{ argv[3] };
    if (CompareStringOrdinal(command, -1, L"list", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Extension_Package_List(argc, argv));
    }
    else
    {
        Help(help_string);
    }
    return S_OK;
}

HRESULT Command_Extension(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Extension };

    if (argc < 3)
    {
        Help(help_string);
    }

    PCWSTR command{ argv[2] };
    if (CompareStringOrdinal(command, -1, L"app", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Extension_App(argc, argv));
    }
    else if (CompareStringOrdinal(command, -1, L"package", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Extension_Package(argc, argv));
    }
    else
    {
        Help(help_string);
    }
    return S_OK;
}

HRESULT Command_File_Exists(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_File_Exists };

    if (argc < 4)
    {
        Help(help_string);
    }

    PCWSTR filename{ argv[3] };
    HelpIf(filename, help_string);

    bool exists{};
    wil::unique_cotaskmem_array_ptr<wil::unique_cotaskmem_string> globExclude;
    wil::unique_cotaskmem_array_ptr<wil::unique_cotaskmem_string> globInclude;
    bool logo{ true };

    int argn{ 4 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (wil::string_starts_with(arg, L"--exclude="))
        {
            PCWSTR pattern{ arg + (ARRAYSIZE(L"--exclude=") - 1) };
            if (wil::string_is_null_or_empty(pattern))
            {
                UnknownArgument(arg);
            }
            RETURN_IF_FAILED(AddToArray(globExclude, pattern));
        }
        else if (wil::string_starts_with(arg, L"--glob="))
        {
            PCWSTR pattern{ arg + (ARRAYSIZE(L"--glob=") - 1) };
            if (wil::string_is_null_or_empty(pattern))
            {
                UnknownArgument(arg);
            }
            RETURN_IF_FAILED(AddToArray(globInclude, pattern));
        }
        else if (CompareStringOrdinal(arg, -1, L"--", -1, FALSE) == CSTR_EQUAL)
        {
            ++argn;
            break;
        }
        else if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else if (arg[0] != L'-')
        {
            break;
        }
        else
        {
            UnknownArgument(argv[argn]);
        }
    }
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        if (wil::string_is_null_or_empty(arg))
        {
            UnknownArgument(arg);
        }
        RETURN_IF_FAILED(AddToArray(globInclude, arg));
    }

    if (logo)
    {
        ShowLogo();
    }

    wil::com_ptr_nothrow<IAppxPackageReader> packageReader;
    wil::com_ptr_nothrow<IAppxBundleReader> bundleReader;
    wil::com_ptr_nothrow<IAppxBlockMapReader> blockMapReader;
    if (MSIX::IsPackage(filename))
    {
        RETURN_IF_FAILED_MSG(MSIX::Packaging::Package::Reader::Open(filename, packageReader), "%ls", filename);
        RETURN_IF_FAILED(packageReader->GetBlockMap(&blockMapReader));
    }
    else if (MSIX::IsBundle(filename))
    {
        RETURN_IF_FAILED_MSG(MSIX::Packaging::Package::Reader::Open(filename, bundleReader), "%ls", filename);
        RETURN_IF_FAILED(bundleReader->GetBlockMap(&blockMapReader));
    }
    else
    {
        UnknownFileType(filename);
    }

    if (packageReader)
    {
        for (const auto type : MSIX::Packaging::s_packageFootprintFileTypes)
        {
            PCWSTR name{ MSIX::Packaging::s_packageFileNames[type] };

            bool match{};
            RETURN_IF_FAILED(IsGlobMatch(name, globInclude, globExclude, match));
            if (!match)
            {
                continue;
            }

            // AppxBlockMap.xml and AppxSignature.p7x sizes aren't available via the block map
            if ((type == APPX_FOOTPRINT_FILE_TYPE_BLOCKMAP) || (type == APPX_FOOTPRINT_FILE_TYPE_SIGNATURE))
            {
                wil::com_ptr_nothrow<IAppxFile> footprintFile;
                const HRESULT hr{ packageReader->GetFootprintFile(type, &footprintFile) };
                if (SUCCEEDED(hr))
                {
                    exists = true;
                    break;
                }
                else
                {
                    RETURN_HR_IF_MSG(hr, hr != HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND), "%ls not in %ls", name, filename);
                }
            }
            else
            {
                wil::com_ptr_nothrow<IAppxBlockMapFile> blockMapFile;
                const HRESULT hr{ blockMapReader->GetFile(filename, &blockMapFile) };
                if (SUCCEEDED(hr))
                {
                    exists = true;
                    break;
                }
            }
        }
    }
    else if (bundleReader)
    {
        for (const auto type : MSIX::Packaging::s_bundleFootprintFileTypes)
        {
            PCWSTR name{ MSIX::Packaging::s_bundleFileNames[type] };

            bool match{};
            RETURN_IF_FAILED(IsGlobMatch(name, globInclude, globExclude, match));
            if (!match)
            {
                continue;
            }

            // AppxBlockMap.xml and AppxSignature.p7x sizes aren't available via the block map
            if ((type == APPX_BUNDLE_FOOTPRINT_FILE_TYPE_BLOCKMAP) || (type == APPX_BUNDLE_FOOTPRINT_FILE_TYPE_SIGNATURE))
            {
                wil::com_ptr_nothrow<IAppxFile> footprintFile;
                const HRESULT hr{ bundleReader->GetFootprintFile(type, &footprintFile) };
                if (SUCCEEDED(hr))
                {
                    exists = true;
                    break;
                }
                else
                {
                    RETURN_HR_IF_MSG(hr, hr != HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND), "%ls not in %ls", name, filename);
                }
            }
            else
            {
                wil::com_ptr_nothrow<IAppxBlockMapFile> blockMapFile;
                const HRESULT hr{ blockMapReader->GetFile(filename, &blockMapFile) };
                if (SUCCEEDED(hr))
                {
                    exists = true;
                    break;
                }
            }
        }
    }
    if (!exists)
    {
        wil::com_ptr_nothrow<IAppxBlockMapFilesEnumerator> filesEnumerator;
        RETURN_IF_FAILED(blockMapReader->GetFiles(&filesEnumerator));
        BOOL hasCurrent{};
        RETURN_IF_FAILED(filesEnumerator->GetHasCurrent(&hasCurrent));
        while (hasCurrent)
        {
            wil::com_ptr_nothrow<IAppxBlockMapFile> blockMapFile;
            RETURN_IF_FAILED(filesEnumerator->GetCurrent(&blockMapFile));
            wil::unique_cotaskmem_ptr<WCHAR[]> name;
            RETURN_IF_FAILED(blockMapFile->GetName(wil::out_param(name)));
            bool match{};
            RETURN_IF_FAILED(IsGlobMatch(name.get(), globInclude, globExclude, match));
            if (match)
            {
                exists = true;
                break;
            }
            RETURN_IF_FAILED(filesEnumerator->MoveNext(&hasCurrent));
        }
    }

    wprintf(L"Matching file(s)%ls found in %ls\n", exists ? L"" : L" not", filename);

    return exists ? S_OK : S_FALSE;
}

enum class PromptToReplaceResult
{
    Unknown = 0,
    Yes     = 1,
    No      = 2,
    All     = 3,
    None    = 4,
    Rename  = 5,
};

HRESULT PromptToReplace(
    PCWSTR filename,
    PromptToReplaceResult& promptResult,
    wil::unique_process_heap_string& newFilename)
{
    for (;;)
    {
        wprintf(L"replace %ls? [y]es, [n]o, [A]ll, [N]one, [r]ename: ", filename);
        fflush(stdout);
        wil::unique_process_heap_string line;
        RETURN_IF_FAILED(ReadLine(line));
        if (line && (line.get()[0] != L'\0') && (line.get()[1] == L'\0'))
        {
            switch (line.get()[0])
            {
                case L'y':
                {
                    promptResult = PromptToReplaceResult::Yes;
                    return S_OK;
                }
                case L'n':
                {
                    promptResult = PromptToReplaceResult::No;
                    return S_OK;
                }
                case L'A':
                {
                    promptResult = PromptToReplaceResult::All;
                    return S_OK;
                }
                case L'N':
                {
                    promptResult = PromptToReplaceResult::None;
                    return S_OK;
                }
                case L'r':
                {
                    promptResult = PromptToReplaceResult::Rename;
                    for (;;)
                    {
                        wprintf(L"new name: ");
                        RETURN_IF_FAILED(ReadLine(line));
                        if (line.get()[0] != L'\0')
                        {
                            newFilename = wistd::move(line);
                            return S_OK;
                        }
                    }
                }
                default:
                {
                    break;
                }
            }
        }
        wprintf(L"error:  invalid response [%ls]\n", (line && (line.get()[0] != L'\0')) ? line.get() : L"{ENTER}");
    }

/*TODO

UNZIP
replace Microsoft.UI.Composition.OSSupport.dll? [y]es, [n]o, [A]ll, [N]one, [r]ename:  NULL

7z
Would you like to replace the existing file:
  Path:     .\Microsoft.UI.Composition.OSSupport.dll
  Size:     63392 bytes (62 KiB)
  Modified: 2022-04-28 23:48:14
with the file from archive:
  Path:     Microsoft.UI.Composition.OSSupport.dll
  Size:     63392 bytes (62 KiB)
  Modified: 2022-04-29 00:48:14
? (Y)es / (N)o / (A)lways / (S)kip all / A(u)to rename all / (Q)uit?

-aoa — overwrite all existing files without prompting.
-aos — skip existing files.
-aou — auto-rename the extracted file (e.g., name.txt ? name_1.txt).
-aot — auto-rename the existing file instead
*/
}

enum class IfExists
{
    Error = 0,
    Ignore = 1,
    Overwrite = 2,
    Prompt = 3,
};

HRESULT CreateStream(
    PCWSTR filename,
    IfExists& ifExists,
    _COM_Outptr_ IStream** outputStream)
{
    *outputStream = nullptr;

    wil::unique_process_heap_string renamedNewFilename;
    auto disposition{ ifExists == IfExists::Overwrite ? CREATE_ALWAYS : CREATE_NEW };
    for (;;)
    {
        const auto hr{ LOG_IF_FAILED_MSG(msixcli::StreamOverFile::CreateWriter(outputStream, filename, disposition), "%ls", filename) };
        if (SUCCEEDED(hr))
        {
            return S_OK;
        }
        else if ((ifExists == IfExists::Ignore) && (hr == HRESULT_FROM_WIN32(ERROR_FILE_EXISTS)))
        {
            return S_OK;
        }
        else if (ifExists == IfExists::Prompt)
        {
            auto promptResult{ PromptToReplaceResult::Unknown };
            wil::unique_process_heap_string newFilename;
            RETURN_IF_FAILED(PromptToReplace(filename, promptResult, newFilename));
            switch (promptResult)
            {
                case PromptToReplaceResult::Yes:
                {
                    disposition = CREATE_ALWAYS;
                    break;
                }
                case PromptToReplaceResult::No:
                {
                    return S_OK;
                }
                case PromptToReplaceResult::All:
                {
                    disposition = CREATE_ALWAYS;
                    ifExists = IfExists::Overwrite;
                    break;
                }
                case PromptToReplaceResult::None:
                {
                    ifExists = IfExists::Ignore;
                    return S_OK;
                }
                case PromptToReplaceResult::Rename:
                {
                    renamedNewFilename = wistd::move(newFilename);
                    filename = renamedNewFilename.get();
                    wprintf(L"  extracting %ls\n", filename);
                    disposition = CREATE_NEW;
                    break;
                }
                default: RETURN_HR_MSG(E_UNEXPECTED, "%d %ls", promptResult, filename);
            }
        }
        else
        {
            RETURN_HR(hr);
        }
    }
}

HRESULT ExtractFile(
    PWSTR name,
    IAppxFile* file,
    PCWSTR output,
    IfExists& ifExists,
    bool preallocate,
    wil::unique_cotaskmem_array_ptr<wil::unique_cotaskmem_string>& pathsCreated,
    IAppxBlockMapReader* blockMapReader,
    std::uint32_t& totalFiles,
    std::uint32_t* totalBlocks,
    std::uint64_t* totalSizeUncompressed,
    std::uint64_t* totalSizeCompressed,
    std::uint64_t* totalSizeUncompressedNoCompressedSize)
{
    wprintf(L"Extracting %ls\n", name);

    wil::unique_hlocal_string filenameBuffer;
    PWSTR filename{ name };
    if (output)
    {
        const DWORD flags{ PATHCCH_ALLOW_LONG_PATHS | PATHCCH_FORCE_ENABLE_LONG_NAME_PROCESS };
        RETURN_IF_FAILED(PathAllocCombine(output, name, flags, filenameBuffer.put()));
        filename = filenameBuffer.get();
    }

    PWSTR lastBackslash{ wcsrchr(filename, L'\\') };
    if (lastBackslash)
    {
        *lastBackslash = L'\0';
        if (!IsInArray(pathsCreated, filename))
        {
            RETURN_IF_FAILED(wil::CreateDirectoryDeepNoThrow(filename));
            RETURN_IF_FAILED(AddToArray(pathsCreated, filename));
        }
        *lastBackslash = L'\\';
    }

    std::uint64_t fileSize{};
    RETURN_IF_FAILED(file->GetSize(&fileSize));
    ULARGE_INTEGER fileSizeAsLargeInteger{};
    fileSizeAsLargeInteger.QuadPart = fileSize;

    wil::com_ptr_nothrow<IStream> outputStream;
    RETURN_IF_FAILED(CreateStream(filename, ifExists, outputStream.put()));
    if (!outputStream)
    {
        wprintf(L"  skipping %ls\n", filename);
        return S_OK;
    }

    wil::com_ptr_nothrow<IStream> fileStream;
    RETURN_IF_FAILED(file->GetStream(fileStream.put()));

    if (preallocate)
    {
        RETURN_IF_FAILED(outputStream->SetSize(fileSizeAsLargeInteger));
        ULARGE_INTEGER bytesRead{};
        ULARGE_INTEGER bytesWritten{};
        RETURN_IF_FAILED(fileStream->CopyTo(outputStream.get(), fileSizeAsLargeInteger, &bytesRead, &bytesWritten));
        RETURN_HR_IF(STG_E_READFAULT, bytesRead.QuadPart != fileSize);
        RETURN_HR_IF(STG_E_WRITEFAULT, bytesWritten.QuadPart != fileSize);
    }
    else
    {
        RETURN_IF_FAILED(fileStream->CopyTo(outputStream.get(), fileSizeAsLargeInteger, nullptr, nullptr));
    }

    if ((totalBlocks || totalSizeCompressed) && blockMapReader)
    {
        wil::com_ptr_nothrow<IAppxBlockMapFile> blockMapFile;
        RETURN_IF_FAILED(blockMapReader->GetFile(name, blockMapFile.put()));
        if (totalSizeUncompressed)
        {
            std::uint64_t size{};
            RETURN_IF_FAILED(blockMapFile->GetUncompressedSize(&size));
            *totalSizeUncompressed += size;
        }

        wil::com_ptr_nothrow<IAppxBlockMapBlocksEnumerator> blocksEnumerator;
        RETURN_IF_FAILED(blockMapFile->GetBlocks(&blocksEnumerator));
        BOOL hasCurrent{};
        RETURN_IF_FAILED(blocksEnumerator->GetHasCurrent(&hasCurrent));
        while (hasCurrent)
        {
            wil::com_ptr_nothrow<IAppxBlockMapBlock> block;
            RETURN_IF_FAILED(blocksEnumerator->GetCurrent(&block));
            if (totalBlocks)
            {
                ++*totalBlocks;
            }
            if (totalSizeCompressed)
            {
                std::uint32_t size{};
                RETURN_IF_FAILED(block->GetCompressedSize(&size));
                *totalSizeCompressed += size;
            }
            RETURN_IF_FAILED(blocksEnumerator->MoveNext(&hasCurrent));
        }
    }
    else if (totalSizeUncompressed)
    {
        std::uint64_t size{};
        RETURN_IF_FAILED(file->GetSize(&size));
        APPX_COMPRESSION_OPTION compressionOption{};
        RETURN_IF_FAILED(file->GetCompressionOption(&compressionOption));
        if (compressionOption == APPX_COMPRESSION_OPTION_NONE)
        {
            *totalSizeUncompressed += size;
            *totalSizeCompressed += size;
        }
        else
        {
            totalSizeUncompressedNoCompressedSize += size;
        }
    }

    ++totalFiles;

    return S_OK;
}

HRESULT ExtractFile(
    IAppxFile* file,
    PCWSTR output,
    IfExists& ifExists,
    bool preallocate,
    wil::unique_cotaskmem_array_ptr<wil::unique_cotaskmem_string>& pathsCreated,
    IAppxBlockMapReader* blockMapReader,
    std::uint32_t& totalFiles,
    std::uint32_t* totalBlocks,
    std::uint64_t* totalSizeUncompressed,
    std::uint64_t* totalSizeCompressed,
    std::uint64_t* totalSizeUncompressedNoCompressedSize,
    const wil::unique_cotaskmem_array_ptr<wil::unique_cotaskmem_string>& globInclude,
    const wil::unique_cotaskmem_array_ptr<wil::unique_cotaskmem_string>& globExclude)
{
    wil::unique_cotaskmem_ptr<WCHAR[]> name;
    RETURN_IF_FAILED(file->GetName(wil::out_param(name)));

    if (globInclude || globExclude)
    {
        bool match{};
        RETURN_IF_FAILED(IsGlobMatch(name.get(), globInclude, globExclude, match));
        if (!match)
        {
            return S_OK;;
        }
    }

    RETURN_IF_FAILED(ExtractFile(name.get(), file, output, ifExists, preallocate, pathsCreated,
                                 blockMapReader, totalFiles, totalBlocks, totalSizeUncompressed, totalSizeCompressed,
                                 totalSizeUncompressedNoCompressedSize));
    return S_OK;
}

HRESULT ExtractFiles(
    IAppxFilesEnumerator* payloadFiles,
    PCWSTR output,
    IfExists& ifExists,
    bool preallocate,
    wil::unique_cotaskmem_array_ptr<wil::unique_cotaskmem_string>& pathsCreated,
    IAppxBlockMapReader* blockMapReader,
    std::uint32_t& countFiles,
    std::uint32_t* totalBlocks,
    std::uint64_t* totalSizeUncompressed,
    std::uint64_t* totalSizeCompressed,
    std::uint64_t* totalSizeUncompressedNoCompressedSize,
    const wil::unique_cotaskmem_array_ptr<wil::unique_cotaskmem_string>& globInclude,
    const wil::unique_cotaskmem_array_ptr<wil::unique_cotaskmem_string>& globExclude)
{
    BOOL hasCurrent{};
    RETURN_IF_FAILED(payloadFiles->GetHasCurrent(&hasCurrent));
    while (hasCurrent)
    {
        wil::com_ptr_nothrow<IAppxFile> file;
        RETURN_IF_FAILED(payloadFiles->GetCurrent(file.put()));
        RETURN_IF_FAILED(ExtractFile(file.get(), output, ifExists, preallocate, pathsCreated,
                                     blockMapReader, countFiles, totalBlocks, totalSizeUncompressed, totalSizeCompressed,
                                     totalSizeUncompressedNoCompressedSize, globInclude, globExclude));

        RETURN_IF_FAILED(payloadFiles->MoveNext(&hasCurrent));
    }
    return S_OK;
}

HRESULT Command_File_Extract(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_File_Extract };

    if (argc < 4)
    {
        Help(help_string);
    }

    PCWSTR filename{ argv[3] };
    HelpIf(filename, help_string);

    bool preallocate{ true };
    bool footprintFiles{ true };
    wil::unique_cotaskmem_array_ptr<wil::unique_cotaskmem_string> globExclude;
    wil::unique_cotaskmem_array_ptr<wil::unique_cotaskmem_string> globInclude;
    auto ifExists{ IfExists::Error };
    bool header{ true };
    bool logo{ true };
    PCWSTR output{};
    bool payloadFiles{ true };
    bool summary{ true };

    int argn{ 4 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (wil::string_starts_with(arg, L"--exclude="))
        {
            PCWSTR pattern{ arg + (ARRAYSIZE(L"--exclude=") - 1) };
            if (wil::string_is_null_or_empty(pattern))
            {
                UnknownArgument(arg);
            }
            RETURN_IF_FAILED(AddToArray(globExclude, pattern));
        }
        else if (wil::string_starts_with(arg, L"--glob="))
        {
            PCWSTR pattern{ arg + (ARRAYSIZE(L"--glob=") - 1) };
            if (wil::string_is_null_or_empty(pattern))
            {
                UnknownArgument(arg);
            }
            RETURN_IF_FAILED(AddToArray(globInclude, pattern));
        }
        else if (CompareStringOrdinal(arg, -1, L"--no-footprint-files", -1, FALSE) == CSTR_EQUAL)
        {
            footprintFiles = false;
        }
        else if (CompareStringOrdinal(arg, -1, L"--if-exists=error", -1, FALSE) == CSTR_EQUAL)
        {
            ifExists = IfExists::Error;
        }
        else if (CompareStringOrdinal(arg, -1, L"--if-exists=ignore", -1, FALSE) == CSTR_EQUAL)
        {
            ifExists = IfExists::Ignore;
        }
        else if (CompareStringOrdinal(arg, -1, L"--if-exists=overwrite", -1, FALSE) == CSTR_EQUAL)
        {
            ifExists = IfExists::Overwrite;
        }
        else if (CompareStringOrdinal(arg, -1, L"--if-exists=prompt", -1, FALSE) == CSTR_EQUAL)
        {
            ifExists = IfExists::Prompt;
        }
        else if (CompareStringOrdinal(arg, -1, L"--no-header", -1, FALSE) == CSTR_EQUAL)
        {
            header = false;
        }
        else if (CompareStringOrdinal(arg, -1, L"--no-payload-files", -1, FALSE) == CSTR_EQUAL)
        {
            payloadFiles = false;
        }
        else if (CompareStringOrdinal(arg, -1, L"--no-preallocate", -1, FALSE) == CSTR_EQUAL)
        {
            preallocate = false;
        }
        else if (CompareStringOrdinal(arg, -1, L"--no-summary", -1, FALSE) == CSTR_EQUAL)
        {
            summary = false;
        }
        else if (CompareStringOrdinal(arg, -1, L"-o", -1, FALSE) == CSTR_EQUAL)
        {
            ifExists = IfExists::Overwrite;
        }
        else if (wil::string_starts_with(arg, L"--output="))
        {
            output = arg + (ARRAYSIZE(L"--output=") - 1);
        }
        else if (CompareStringOrdinal(arg, -1, L"--", -1, FALSE) == CSTR_EQUAL)
        {
            ++argn;
            break;
        }
        else if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else if (arg[0] != L'-')
        {
            break;
        }
        else
        {
            UnknownArgument(argv[argn]);
        }
    }
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        if (wil::string_is_null_or_empty(arg))
        {
            UnknownArgument(arg);
        }
        RETURN_IF_FAILED(AddToArray(globInclude, arg));
    }

    if (logo)
    {
        ShowLogo();
    }

    wil::com_ptr_nothrow<IAppxPackageReader> packageReader;
    wil::com_ptr_nothrow<IAppxBundleReader> bundleReader;
    wil::com_ptr_nothrow<IAppxBlockMapReader> blockMapReader;
    if (MSIX::IsPackage(filename))
    {
        RETURN_IF_FAILED_MSG(MSIX::Packaging::Package::Reader::Open(filename, packageReader), "%ls", filename);
        RETURN_IF_FAILED(packageReader->GetBlockMap(&blockMapReader));
    }
    else if (MSIX::IsBundle(filename))
    {
        RETURN_IF_FAILED_MSG(MSIX::Packaging::Package::Reader::Open(filename, bundleReader), "%ls", filename);
        RETURN_IF_FAILED(bundleReader->GetBlockMap(&blockMapReader));
    }
    else
    {
        RETURN_HR_MSG(E_INVALIDARG, "%ls", filename);
    }

    // wil::CreateDirectoryDeepNoThrow() doesn't handle relative paths
    // so set output=CurrentDirectory if it's not set
    wil::unique_process_heap_string currentDirectory;
    if (!output)
    {
        RETURN_IF_FAILED(wil::GetCurrentDirectoryW(currentDirectory));
        output = currentDirectory.get();
    }

    wil::unique_cotaskmem_array_ptr<wil::unique_cotaskmem_string> pathsCreated;

    if (header)
    {
        wprintf(L"File: %ls\n", filename);
    }

    std::uint32_t countFiles{};
    std::uint32_t totalBlocks{};
    std::uint64_t totalSizeUncompressed{};
    std::uint64_t totalSizeCompressed{};
    std::uint64_t totalSizeUncompressedNoCompressedSize{};

    if (packageReader)
    {
        if (footprintFiles)
        {
            for (const auto type : MSIX::Packaging::s_packageFootprintFileTypes)
            {
                PCWSTR name{ MSIX::Packaging::s_packageFileNames[type] };

                wil::com_ptr_nothrow<IAppxFile> footprintFile;
                const HRESULT hr{ packageReader->GetFootprintFile(type, &footprintFile) };
                if (SUCCEEDED(hr))
                {
                    // AppxBlockMap.xml, AppxSignature.p7x and AppxMetadata\CodeIntegrity.cat aren't listed in the blockmap
                    if ((type == APPX_FOOTPRINT_FILE_TYPE_BLOCKMAP) || (type == APPX_FOOTPRINT_FILE_TYPE_SIGNATURE) || (type == APPX_FOOTPRINT_FILE_TYPE_CODEINTEGRITY))
                    {
                        RETURN_IF_FAILED(ExtractFile(footprintFile.get(), output, ifExists, preallocate, pathsCreated,
                                                     nullptr, countFiles, &totalBlocks, &totalSizeUncompressed, &totalSizeCompressed,
                                                     &totalSizeUncompressedNoCompressedSize, globInclude, globExclude));
                    }
                    else
                    {
                        RETURN_IF_FAILED(ExtractFile(footprintFile.get(), output, ifExists, preallocate, pathsCreated,
                                                     blockMapReader.get(), countFiles, &totalBlocks, &totalSizeUncompressed, &totalSizeCompressed,
                                                     &totalSizeUncompressedNoCompressedSize, globInclude, globExclude));
                    }
                }
                else
                {
                    RETURN_HR_IF_MSG(hr, hr != HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND), "%ls not in %ls", name, filename);
                }
            }
        }
        if (payloadFiles)
        {
            wil::com_ptr_nothrow<IAppxFilesEnumerator> files;
            RETURN_IF_FAILED(packageReader->GetPayloadFiles(files.put()));
            RETURN_IF_FAILED(ExtractFiles(files.get(), output, ifExists, preallocate, pathsCreated,
                                          blockMapReader.get(), countFiles, &totalBlocks, &totalSizeUncompressed, &totalSizeCompressed,
                                          &totalSizeUncompressedNoCompressedSize, globInclude, globExclude));
        }
    }
    else if (bundleReader)
    {
        if (footprintFiles)
        {
            for (const auto type : MSIX::Packaging::s_bundleFootprintFileTypes)
            {
                PCWSTR name{ MSIX::Packaging::s_bundleFileNames[type] };

                wil::com_ptr_nothrow<IAppxFile> footprintFile;
                const HRESULT hr{ bundleReader->GetFootprintFile(type, &footprintFile) };
                if (SUCCEEDED(hr))
                {
                    // AppxBlockMap.xml, AppxSignature.p7x and AppxMetadata\CodeIntegrity.cat aren't listed in the blockmap
                    if ((type == APPX_BUNDLE_FOOTPRINT_FILE_TYPE_BLOCKMAP) || (type == APPX_BUNDLE_FOOTPRINT_FILE_TYPE_SIGNATURE))
                    {
                        RETURN_IF_FAILED(ExtractFile(footprintFile.get(), output, ifExists, preallocate, pathsCreated,
                                                     nullptr, countFiles, &totalBlocks, &totalSizeUncompressed, &totalSizeCompressed,
                                                     &totalSizeUncompressedNoCompressedSize, globInclude, globExclude));
                    }
                    else
                    {
                        RETURN_IF_FAILED(ExtractFile(footprintFile.get(), output, ifExists, preallocate, pathsCreated,
                                                     blockMapReader.get(), countFiles, &totalBlocks, &totalSizeUncompressed, &totalSizeCompressed,
                                                     &totalSizeUncompressedNoCompressedSize, globInclude, globExclude));
                    }
                }
                else
                {
                    RETURN_HR_IF_MSG(hr, hr != HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND), "%ls not in %ls", name, filename);
                }
            }
        }
        if (payloadFiles)
        {
            wil::com_ptr_nothrow<IAppxFilesEnumerator> files;
            RETURN_IF_FAILED(bundleReader->GetPayloadPackages(files.put()));
            RETURN_IF_FAILED(ExtractFiles(files.get(), output, ifExists, preallocate, pathsCreated,
                                          nullptr, countFiles, &totalBlocks, &totalSizeUncompressed, &totalSizeCompressed,
                                          &totalSizeUncompressedNoCompressedSize, globInclude, globExclude));
        }
    }

    if (summary)
    {
        const std::uint32_t rawRatio{
            (totalSizeCompressed == 0) || (totalSizeUncompressed == 0) ?
                0u :
                static_cast<std::uint32_t>((totalSizeCompressed * 100 + (totalSizeCompressed - 1)) / totalSizeUncompressed)
        };
        const auto ratio{ rawRatio == 100 ? 99 : rawRatio };
        wprintf(L"\n"
                L"Files     : %u\n"
                L"Blocks    : %u\n"
                L"Size      : %llu\n"
                L"Compressed: %llu (%u%%)\n",
                countFiles, totalBlocks, totalSizeUncompressed + totalSizeUncompressedNoCompressedSize, totalSizeCompressed, ratio);
    }

    return S_OK;
}

HRESULT ListFileInBlockMap(
    PCWSTR name,
    IAppxBlockMapReader* blockMapReader,
    PCWSTR filename,
    std::uint32_t& countFiles,
    std::uint32_t& totalBlocks,
    std::uint64_t& totalSizeUncompressed,
    std::uint64_t& totalSizeCompressed)
{
    wil::com_ptr_nothrow<IAppxBlockMapFile> blockMapFile;
    const HRESULT hr{ blockMapReader->GetFile(filename, blockMapFile.put()) };
    if (SUCCEEDED(hr))
    {
        std::uint64_t sizeUncompressed{};
        RETURN_IF_FAILED(blockMapFile->GetUncompressedSize(&sizeUncompressed));
        totalSizeUncompressed += sizeUncompressed;

        std::uint64_t sizeCompressed{};
        wil::com_ptr_nothrow<IAppxBlockMapBlocksEnumerator> blocksEnumerator;
        RETURN_IF_FAILED(blockMapFile->GetBlocks(&blocksEnumerator));
        std::uint32_t countBlocks{};
        BOOL hasCurrentBlock{};
        RETURN_IF_FAILED(blocksEnumerator->GetHasCurrent(&hasCurrentBlock));
        while (hasCurrentBlock)
        {
            wil::com_ptr_nothrow<IAppxBlockMapBlock> block;
            RETURN_IF_FAILED(blocksEnumerator->GetCurrent(&block));
            ++countBlocks;
            UINT32 blockSizeCompressed{};
            RETURN_IF_FAILED(block->GetCompressedSize(&blockSizeCompressed));
            sizeCompressed += blockSizeCompressed;
            RETURN_IF_FAILED(blocksEnumerator->MoveNext(&hasCurrentBlock));
        }
        totalSizeCompressed += sizeCompressed;
        ++countFiles;
        totalBlocks += countBlocks;
        PrintFile(name, sizeUncompressed, sizeCompressed, countBlocks);
    }
    else
    {
        RETURN_HR_IF_MSG(hr, hr != HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND), "%ls not in %ls", name, filename);
    }
    return S_OK;
}

HRESULT Command_File_List(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_File_List };

    if (argc < 4)
    {
        Help(help_string);
    }

    PCWSTR filename{ argv[3] };
    HelpIf(filename, help_string);

    bool footprintFiles{ true };
    wil::unique_cotaskmem_array_ptr<wil::unique_cotaskmem_string> globExclude;
    wil::unique_cotaskmem_array_ptr<wil::unique_cotaskmem_string> globInclude;
    bool header{ true };
    bool logo{ true };
    bool payloadFiles{ true };
    bool summary{ true };

    int argn{ 4 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (wil::string_starts_with(arg, L"--exclude="))
        {
            PCWSTR pattern{ arg + (ARRAYSIZE(L"--exclude=") - 1) };
            if (wil::string_is_null_or_empty(pattern))
            {
                UnknownArgument(arg);
            }
            RETURN_IF_FAILED(AddToArray(globExclude, pattern));
        }
        else if (wil::string_starts_with(arg, L"--glob="))
        {
            PCWSTR pattern{ arg + (ARRAYSIZE(L"--glob=") - 1) };
            if (wil::string_is_null_or_empty(pattern))
            {
                UnknownArgument(arg);
            }
            RETURN_IF_FAILED(AddToArray(globInclude, pattern));
        }
        else if (CompareStringOrdinal(arg, -1, L"--no-footprint-files", -1, FALSE) == CSTR_EQUAL)
        {
            footprintFiles = false;
        }
        else if (CompareStringOrdinal(arg, -1, L"--no-header", -1, FALSE) == CSTR_EQUAL)
        {
            header = false;
        }
        else if (CompareStringOrdinal(arg, -1, L"--no-payload-files", -1, FALSE) == CSTR_EQUAL)
        {
            payloadFiles = false;
        }
        else if (CompareStringOrdinal(arg, -1, L"--no-summary", -1, FALSE) == CSTR_EQUAL)
        {
            summary = false;
        }
        else if (CompareStringOrdinal(arg, -1, L"--", -1, FALSE) == CSTR_EQUAL)
        {
            ++argn;
            break;
        }
        else if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else if (arg[0] != L'-')
        {
            break;
        }
        else
        {
            UnknownArgument(argv[argn]);
        }
    }
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        if (wil::string_is_null_or_empty(arg))
        {
            UnknownArgument(arg);
        }
        RETURN_IF_FAILED(AddToArray(globInclude, arg));
    }

    if (logo)
    {
        ShowLogo();
    }

    wil::com_ptr_nothrow<IAppxPackageReader> packageReader;
    wil::com_ptr_nothrow<IAppxBundleReader> bundleReader;
    wil::com_ptr_nothrow<IAppxBlockMapReader> blockMapReader;
    wil::unique_cotaskmem_ptr<WCHAR[]> packageFullName;
    if (MSIX::IsPackage(filename))
    {
        RETURN_IF_FAILED_MSG(MSIX::Packaging::Package::Reader::Open(filename, packageReader), "%ls", filename);
        RETURN_IF_FAILED(packageReader->GetBlockMap(&blockMapReader));
        if (header)
        {
            RETURN_IF_FAILED(MSIX::Packaging::Package::Reader::PackageToPackageFullName(packageReader.get(), packageFullName));
        }
    }
    else if (MSIX::IsBundle(filename))
    {
        RETURN_IF_FAILED_MSG(MSIX::Packaging::Package::Reader::Open(filename, bundleReader), "%ls", filename);
        RETURN_IF_FAILED(bundleReader->GetBlockMap(&blockMapReader));
        if (header)
        {
            RETURN_IF_FAILED(MSIX::Packaging::Package::Reader::PackageToPackageFullName(bundleReader.get(), packageFullName));
        }
    }
    else
    {
        RETURN_HR_MSG(E_INVALIDARG, "%ls", filename);
    }

    if (header)
    {
        wprintf(L"\n"
                L"PackageFullName: %ls\n", packageFullName.get());
    }

    wprintf(L"\n"
            L"   Size     Compressed Cmpr  Blocks  Name\n"
            L"----------  ---------- ----  ------  ----\n");

    std::uint32_t countFiles{};
    std::uint32_t totalBlocks{};
    std::uint64_t totalSizeUncompressed{};
    std::uint64_t totalSizeCompressed{};
    std::uint64_t totalSizeUncompressedNoCompressedSize{};

    if (footprintFiles)
    {
        if (packageReader)
        {
            for (const auto type : MSIX::Packaging::s_packageFootprintFileTypes)
            {
                PCWSTR name{ MSIX::Packaging::s_packageFileNames[type] };

                bool match{};
                RETURN_IF_FAILED(IsGlobMatch(name, globInclude, globExclude, match));
                if (!match)
                {
                    continue;
                }

                // AppxBlockMap.xml and AppxSignature.p7x sizes aren't available via the block map
                if ((type == APPX_FOOTPRINT_FILE_TYPE_BLOCKMAP) || (type == APPX_FOOTPRINT_FILE_TYPE_SIGNATURE))
                {
                    wil::com_ptr_nothrow<IAppxFile> footprintFile;
                    const HRESULT hr{ packageReader->GetFootprintFile(type, footprintFile.put()) };
                    if (SUCCEEDED(hr))
                    {
                        wil::com_ptr_nothrow<IStream> stream;
                        RETURN_IF_FAILED(footprintFile->GetStream(&stream));
                        STATSTG stat{};
                        RETURN_IF_FAILED(stream->Stat(&stat, STATFLAG_NONAME));
                        const std::uint64_t sizeUncompressed{ stat.cbSize.QuadPart };
                        totalSizeUncompressedNoCompressedSize += sizeUncompressed;
                        // Packaging API doesn't expose the compressed size
                        //TODO Read the .msix as a ZIP file and examine the CentralDirectory entry
                        ++countFiles;
                        // These files have no blocks as they're not in the blockmap
                        PrintFile(name, sizeUncompressed);
                    }
                    else
                    {
                        RETURN_HR_IF_MSG(hr, hr != HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND), "%ls not in %ls", name, filename);
                    }
                }
                else
                {
                    RETURN_IF_FAILED(ListFileInBlockMap(name, blockMapReader.get(), filename,
                        countFiles, totalBlocks, totalSizeUncompressed, totalSizeCompressed));
                }
            }
        }
        else if (bundleReader)
        {
            for (const auto type : MSIX::Packaging::s_bundleFootprintFileTypes)
            {
                PCWSTR name{ MSIX::Packaging::s_bundleFileNames[type] };

                bool match{};
                RETURN_IF_FAILED(IsGlobMatch(name, globInclude, globExclude, match));
                if (!match)
                {
                    continue;
                }

                // AppxBlockMap.xml and AppxSignature.p7x sizes aren't available via the block map
                if ((type == APPX_BUNDLE_FOOTPRINT_FILE_TYPE_BLOCKMAP) || (type == APPX_BUNDLE_FOOTPRINT_FILE_TYPE_SIGNATURE))
                {
                    wil::com_ptr_nothrow<IAppxFile> footprintFile;
                    const HRESULT hr{ bundleReader->GetFootprintFile(type, footprintFile.put()) };
                    if (SUCCEEDED(hr))
                    {
                        wil::com_ptr_nothrow<IStream> stream;
                        RETURN_IF_FAILED(footprintFile->GetStream(&stream));
                        STATSTG stat{};
                        RETURN_IF_FAILED(stream->Stat(&stat, STATFLAG_NONAME));
                        const std::uint64_t sizeUncompressed{ stat.cbSize.QuadPart };
                        totalSizeUncompressedNoCompressedSize += sizeUncompressed;
                        // Packaging API doesn't expose the compressed size
                        //TODO Read the .msix as a ZIP file and examine the CentralDirectory entry
                        ++countFiles;
                        // These files have no blocks as they're not in the blockmap
                        PrintFile(name, sizeUncompressed);
                    }
                    else
                    {
                        RETURN_HR_IF_MSG(hr, hr != HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND), "%ls not in %ls", name, filename);
                    }
                }
                else
                {
                    RETURN_IF_FAILED(ListFileInBlockMap(name, blockMapReader.get(), filename,
                        countFiles, totalBlocks, totalSizeUncompressed, totalSizeCompressed));
                }
            }
        }
    }
    if (payloadFiles)
    {
        wil::com_ptr_nothrow<IAppxBlockMapFilesEnumerator> filesEnumerator;
        RETURN_IF_FAILED(blockMapReader->GetFiles(&filesEnumerator));
        BOOL hasCurrent{};
        RETURN_IF_FAILED(filesEnumerator->GetHasCurrent(&hasCurrent));
        while (hasCurrent)
        {
            wil::com_ptr_nothrow<IAppxBlockMapFile> blockMapFile;
            RETURN_IF_FAILED(filesEnumerator->GetCurrent(&blockMapFile));
            wil::unique_cotaskmem_ptr<WCHAR[]> name;
            RETURN_IF_FAILED(blockMapFile->GetName(wil::out_param(name)));
            bool match{};
            RETURN_IF_FAILED(IsGlobMatch(name.get(), globInclude, globExclude, match));
            if (match)
            {
                std::uint64_t sizeUncompressed{};
                RETURN_IF_FAILED(blockMapFile->GetUncompressedSize(&sizeUncompressed));
                totalSizeUncompressed += sizeUncompressed;
                std::uint64_t sizeCompressed{};
                wil::com_ptr_nothrow<IAppxBlockMapBlocksEnumerator> blocksEnumerator;
                RETURN_IF_FAILED(blockMapFile->GetBlocks(&blocksEnumerator));
                std::uint32_t countBlocks{};
                BOOL hasCurrentBlock{};
                RETURN_IF_FAILED(blocksEnumerator->GetHasCurrent(&hasCurrentBlock));
                while (hasCurrentBlock)
                {
                    wil::com_ptr_nothrow<IAppxBlockMapBlock> block;
                    RETURN_IF_FAILED(blocksEnumerator->GetCurrent(&block));
                    ++countBlocks;
                    UINT32 blockCompressedSize{};
                    RETURN_IF_FAILED(block->GetCompressedSize(&blockCompressedSize));
                    sizeCompressed += blockCompressedSize;
                    RETURN_IF_FAILED(blocksEnumerator->MoveNext(&hasCurrentBlock));
                }
                totalSizeCompressed += sizeCompressed;
                ++countFiles;
                totalBlocks += countBlocks;
                PrintFile(name.get(), sizeUncompressed, sizeCompressed, countBlocks);
            }
            RETURN_IF_FAILED(filesEnumerator->MoveNext(&hasCurrent));
        }
        if (bundleReader)
        {
            wil::com_ptr_nothrow<IAppxFilesEnumerator> packages;
            RETURN_IF_FAILED(bundleReader->GetPayloadPackages(&packages));
            RETURN_IF_FAILED(packages->GetHasCurrent(&hasCurrent));
            while (hasCurrent)
            {
                wil::com_ptr_nothrow<IAppxFile> file;
                RETURN_IF_FAILED(packages->GetCurrent(&file));
                wil::unique_cotaskmem_ptr<WCHAR[]> name;
                RETURN_IF_FAILED(file->GetName(wil::out_param(name)));
                bool match{};
                RETURN_IF_FAILED(IsGlobMatch(name.get(), globInclude, globExclude, match));
                if (match)
                {
                    std::uint64_t sizeUncompressed{};
                    RETURN_IF_FAILED(file->GetSize(&sizeUncompressed));
                    wil::com_ptr_nothrow<IAppxBundleReader2> bundleReader2;
                    const HRESULT hr{ bundleReader.query_to(bundleReader2.put()) };
                    if (SUCCEEDED(hr))
                    {
                        //TODO replace following with GetFootprintFile + GetPayloadFiles + totalSizeCompressed + totalBlocks
                        //     and totalSizeUncompressed += sizeUncompressed;
                        ++countFiles;
                        APPX_COMPRESSION_OPTION compressionOption{};
                        RETURN_IF_FAILED(file->GetCompressionOption(&compressionOption));
                        if (compressionOption == APPX_COMPRESSION_OPTION_NONE)
                        {
                            totalSizeUncompressed += sizeUncompressed;
                            totalSizeCompressed += sizeUncompressed;
                            PrintFile(name.get(), sizeUncompressed, sizeUncompressed);
                        }
                        else
                        {
                            totalSizeUncompressedNoCompressedSize += sizeUncompressed;
                            PrintFile(name.get(), sizeUncompressed);
                        }
                    }
                    else
                    {
                        RETURN_HR_IF_MSG(hr, hr != E_NOINTERFACE, "%ls in %ls", name.get(), filename);
                        ++countFiles;
                        APPX_COMPRESSION_OPTION compressionOption{};
                        RETURN_IF_FAILED(file->GetCompressionOption(&compressionOption));
                        if (compressionOption == APPX_COMPRESSION_OPTION_NONE)
                        {
                            totalSizeUncompressed += sizeUncompressed;
                            totalSizeCompressed += sizeUncompressed;
                            PrintFile(name.get(), sizeUncompressed, sizeUncompressed);
                        }
                        else
                        {
                            totalSizeUncompressedNoCompressedSize += sizeUncompressed;
                            PrintFile(name.get(), sizeUncompressed);
                        }
                    }
                }
                RETURN_IF_FAILED(packages->MoveNext(&hasCurrent));
            }
        }
    }

    if (summary)
    {
        const std::uint32_t ratio{
            (totalSizeCompressed == 0) || (totalSizeUncompressed == 0) ?
                0u :
                static_cast<std::uint32_t>((totalSizeCompressed * 100 + (totalSizeCompressed - 1)) / totalSizeUncompressed)
        };
        wprintf(L"----------  ---------- ----  ------  ----\n"
                L"%10llu  %10llu %3u%%  %6u  %u file%ls\n",
                totalSizeUncompressed + totalSizeUncompressedNoCompressedSize, totalSizeCompressed, ratio, totalBlocks,
                countFiles, countFiles == 1 ? L"" : L"s");
    }

    return S_OK;
}

enum class MetadataInclude
{
    None                    = 0,
    Identity                = 0x0001,
    Metadata                = 0x0002,
    Display                 = 0x0004,
    Security                = 0x0008,
    Applications            = 0x0010,
    PackageDependencies     = 0x0020,
    MainPackageDependencies = 0x0040,
    DeviceCapabilities      = 0x0080,
    Resources               = 0x0100,
    Error                   = 0x08000000,

    All = Applications | Metadata | Display | Security | Identity | PackageDependencies | MainPackageDependencies | DeviceCapabilities | Resources
};
DEFINE_ENUM_FLAG_OPERATORS(MetadataInclude)

MetadataInclude ToMetadataInclude(PCWSTR string)
{
    auto metadataInclude{ MetadataInclude::None };
    for (auto c = *string; c != L'\0'; c = *++string)
    {
        if (c == L'*')
        {
            return MetadataInclude::All;
        }
        else if (c == L'i')
        {
            metadataInclude |= MetadataInclude::Identity;
        }
        else if (c == L'm')
        {
            metadataInclude |= MetadataInclude::Metadata;
        }
        else if (c == L'd')
        {
            metadataInclude |= MetadataInclude::Display;
        }
        else if (c == L's')
        {
            metadataInclude |= MetadataInclude::Security;
        }
        else if (c == L'a')
        {
            metadataInclude |= MetadataInclude::Applications;
        }
        else if (c == L'p')
        {
            metadataInclude |= MetadataInclude::PackageDependencies;
        }
        else if (c == L'm')
        {
            metadataInclude |= MetadataInclude::MainPackageDependencies;
        }
        else if (c == L'v')
        {
            metadataInclude |= MetadataInclude::DeviceCapabilities;
        }
        else if (c == L'r')
        {
            metadataInclude |= MetadataInclude::Resources;
        }
        else
        {
            // Invalid
            return MetadataInclude::Error;
        }
    }
    return metadataInclude;
}

HRESULT Command_File_Metadata(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_File_Metadata };

    if (argc < 4)
    {
        Help(help_string);
    }

    PCWSTR filename{ argv[3] };
    HelpIf(filename, help_string);

    MetadataInclude include{ MetadataInclude::All };
    bool logo{ true };

    int argn{ 4 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (wil::string_starts_with(arg, L"--include="))
        {
            include = ToMetadataInclude(arg + (ARRAYSIZE(L"--include=") - 1));
            if (include == MetadataInclude::Error)
            {
                UnknownArgument(arg);
            }
        }
        else if (CompareStringOrdinal(arg, -1, L"--", -1, FALSE) == CSTR_EQUAL)
        {
            ++argn;
            break;
        }
        else if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else if (arg[0] != L'-')
        {
            break;
        }
        else
        {
            UnknownArgument(argv[argn]);
        }
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    if (logo)
    {
        ShowLogo();
    }

    wil::com_ptr_nothrow<IAppxManifestReader> manifestReader;
    wil::com_ptr_nothrow<IAppxBundleManifestReader> bundleManifestReader;
    wil::com_ptr_nothrow<IAppxManifestPackageId> manifestPackageId;
    wil::com_ptr_nothrow<IAppxManifestProperties> manifestProperties;
    if (MSIX::IsPackage(filename))
    {
        wil::com_ptr_nothrow<IAppxPackageReader> packageReader;
        RETURN_IF_FAILED_MSG(MSIX::Packaging::Package::Reader::Open(filename, packageReader), "%ls", filename);
        RETURN_IF_FAILED(packageReader->GetManifest(&manifestReader));
        RETURN_IF_FAILED(manifestReader->GetPackageId(&manifestPackageId));
        RETURN_IF_FAILED(manifestReader->GetProperties(&manifestProperties));
    }
    else if (MSIX::IsBundle(filename))
    {
        wil::com_ptr_nothrow<IAppxBundleReader> bundleReader;
        RETURN_IF_FAILED_MSG(MSIX::Packaging::Package::Reader::Open(filename, bundleReader), "%ls", filename);
        RETURN_IF_FAILED(bundleReader->GetManifest(&bundleManifestReader));
        RETURN_IF_FAILED(bundleManifestReader->GetPackageId(&manifestPackageId));
    }
    else
    {
        RETURN_HR_MSG(E_INVALIDARG, "%ls", filename);
    }

    if (WI_IsFlagSet(include, MetadataInclude::Identity))
    {
        wprintf(L"Identity\n");
        wil::unique_cotaskmem_ptr<WCHAR[]> string;
        HRESULT hr{ manifestPackageId->GetPackageFullName(wil::out_param(string)) };
        PrintValue(4, -26, L"PackageFullName", hr, string.get());
        wil::unique_cotaskmem_ptr<WCHAR[]> packageFamilyName;
        hr = manifestPackageId->GetPackageFamilyName(wil::out_param(packageFamilyName));
        PrintValue(4, -26, L"PackageFamilyName", hr, packageFamilyName.get());
        hr = manifestPackageId->GetName(wil::out_param(string));
        PrintValue(4, -26, L"Name", hr, string.get());
        std::uint64_t version{};
        hr = manifestPackageId->GetVersion(&version);
        const auto packageVersion{ reinterpret_cast<ABI::Windows::ApplicationModel::PackageVersion*>(&version) };
        PrintValue(4, -26, L"Version", hr, *packageVersion);
        wil::com_ptr_nothrow<IAppxManifestPackageId2> manifestPackageId2;
        RETURN_IF_FAILED(manifestPackageId.query_to(manifestPackageId2.put()));
        APPX_PACKAGE_ARCHITECTURE2 architecture{ APPX_PACKAGE_ARCHITECTURE2_UNKNOWN };
        hr = manifestPackageId2->GetArchitecture2(&architecture);
        PrintValue(4, -26, L"Architecture", hr, architecture);
        hr = manifestPackageId->GetResourceId(wil::out_param(string));
        PrintValue(4, -26, L"ResourceId", hr, string ? string.get() : L"");
        hr = manifestPackageId->GetPublisher(wil::out_param(string));
        PrintValue(4, -26, L"Publisher", hr, string.get());
        wchar_t name[PACKAGE_NAME_MAX_LENGTH + 1]{};
        std::uint32_t nameLength{ ARRAYSIZE(name) };
        wchar_t publisherId[PACKAGE_PUBLISHERID_MAX_LENGTH + 1]{};
        std::uint32_t publisherIdLength{ ARRAYSIZE(publisherId) };
        hr = HRESULT_FROM_WIN32(::PackageNameAndPublisherIdFromFamilyName(packageFamilyName.get(), &nameLength, name, &publisherIdLength, publisherId));
        PrintValue(4, -26, L"PublisherId", hr, publisherId);
    }

    if (WI_IsFlagSet(include, MetadataInclude::Metadata))
    {
        if (manifestProperties)
        {
            wprintf(L"Metadata\n");
            BOOL boolean{};
            HRESULT hr{ manifestProperties->GetBoolValue(L"AllowExecution", &boolean) };
            if (hr == E_INVALIDARG)
            {
                PrintValue(4, -26, L"AllowExecution", L"(default)");
            }
            else
            {
                PrintValue(4, -26, L"AllowExecution", hr, !!boolean);
            }
            PCWSTR packageType{};
            if (bundleManifestReader)
            {
                packageType = L"Bundle";
            }
            else
            {
                if (SUCCEEDED(hr = LOG_IF_FAILED(manifestProperties->GetBoolValue(L"Framework", &boolean))) && !!boolean)
                {
                    packageType = L"Framework";
                }
                else if (SUCCEEDED(hr = LOG_IF_FAILED(manifestProperties->GetBoolValue(L"ResourcePackage", &boolean))) && !!boolean)
                {
                    packageType = L"Resource";
                }
                else if (SUCCEEDED(hr = LOG_IF_FAILED(manifestProperties->GetBoolValue(L"ResourcePackage", &boolean))) && !!boolean)
                {
                    wil::com_ptr_nothrow<IAppxManifestReader4> manifestReader4;
                    RETURN_IF_FAILED(manifestReader.query_to(manifestReader4.put()));
                    wil::com_ptr_nothrow<IAppxManifestOptionalPackageInfo> manifestOptionalPackageInfo;
                    if (SUCCEEDED(hr = LOG_IF_FAILED(manifestReader4->GetOptionalPackageInfo(&manifestOptionalPackageInfo))))
                    {
                        if (SUCCEEDED(hr = LOG_IF_FAILED(manifestOptionalPackageInfo->GetIsOptionalPackage(&boolean))) && !!boolean)
                        {
                            packageType = L"Optional";
                        }
                        else
                        {
                            packageType = L"Main";
                        }
                    }
                }
            }
            PrintValue(4, -26, L"PackageType", hr, packageType);
        }
    }

    if (WI_IsFlagSet(include, MetadataInclude::Display))
    {
        if (manifestProperties)
        {
            wprintf(L"Display\n");
            wil::unique_cotaskmem_ptr<WCHAR[]> string;
            HRESULT hr{ manifestProperties->GetStringValue(L"DisplayName", wil::out_param(string)) };
            PrintValue(4, -26, L"DisplayName", hr, string ? string.get() : L"");
            hr = manifestProperties->GetStringValue(L"Description", wil::out_param(string));
            PrintValue(4, -26, L"Description", hr, string ? string.get() : L"");
            hr = manifestProperties->GetStringValue(L"PublisherDisplayName", wil::out_param(string));
            PrintValue(4, -26, L"PublisherDisplayName", hr, string ? string.get() : L"");
        }
    }

    if (WI_IsFlagSet(include, MetadataInclude::Security))
    {
        if (manifestProperties)
        {
            wprintf(L"Security\n");
            BOOL boolean{};
            HRESULT hr{ manifestProperties->GetBoolValue(L"TrustedLaunch", &boolean) };
            if (hr == E_INVALIDARG)
            {
                hr = S_OK;
                boolean = FALSE;
            }
            PrintValue(4, -26, L"TrustedLaunch", hr, !!boolean);
        }
    }

    if (manifestReader)
    {
        if (WI_IsFlagSet(include, MetadataInclude::Applications))
        {
            wil::com_ptr_nothrow<IAppxManifestApplicationsEnumerator> manifestApplicationsEnumerator;
            RETURN_IF_FAILED(manifestReader->GetApplications(&manifestApplicationsEnumerator));
            if (manifestApplicationsEnumerator)
            {
                wprintf(L"Applications\n");
                wil::com_ptr_nothrow<IAppxManifestApplicationsEnumerator> applications;
                RETURN_IF_FAILED(manifestReader->GetApplications(wil::out_param(applications)));
                std::uint32_t index{};
                BOOL hasCurrent{};
                RETURN_IF_FAILED(applications->GetHasCurrent(&hasCurrent));
                while (hasCurrent)
                {
                    PrintIndex(4, ++index);
                    wil::com_ptr_nothrow<IAppxManifestApplication> application;
                    RETURN_IF_FAILED(applications->GetCurrent(wil::out_param(application)));
                    wil::unique_cotaskmem_ptr<WCHAR[]> string;
                    HRESULT hr{ application->GetAppUserModelId(wil::out_param(string)) };
                    PrintValue(4, -26, L"AppUserModelId", hr, string ? string.get() : L"");
                    hr = application->GetStringValue(L"DisplayName", wil::out_param(string));
                    PrintValue(4, -26, L"DisplayName", hr, string ? string.get() : L"");
                    hr = application->GetStringValue(L"Description", wil::out_param(string));
                    PrintValue(4, -26, L"Description", hr, string ? string.get() : L"");
                    hr = application->GetStringValue(L"Executable", wil::out_param(string));
                    PrintValue(4, -26, L"ID", hr, string ? string.get() : L"");
                    RETURN_IF_FAILED(applications->MoveNext(&hasCurrent));
                }
            }
        }

        if (WI_IsFlagSet(include, MetadataInclude::PackageDependencies))
        {
            wil::com_ptr_nothrow<IAppxManifestPackageDependenciesEnumerator> dependencies;
            RETURN_IF_FAILED(manifestReader->GetPackageDependencies(&dependencies));
            if (dependencies)
            {
                wprintf(L"Dependencies\n");
                std::uint32_t index{};
                BOOL hasCurrent{};
                RETURN_IF_FAILED(dependencies->GetHasCurrent(&hasCurrent));
                while (hasCurrent)
                {
                    PrintIndex(4, ++index);
                    wil::com_ptr_nothrow<IAppxManifestPackageDependency> dependency;
                    RETURN_IF_FAILED(dependencies->GetCurrent(wil::out_param(dependency)));
                    wil::unique_cotaskmem_ptr<WCHAR[]> string;
                    HRESULT hr{ dependency->GetName(wil::out_param(string)) };
                    PrintValue(4, -26, L"Name", hr, string ? string.get() : L"");
                    hr = dependency->GetPublisher(wil::out_param(string));
                    PrintValue(4, -26, L"Publisher", hr, string ? string.get() : L"");
                    std::uint64_t version{};
                    hr = dependency->GetMinVersion(&version);
                    const auto minVersion{ reinterpret_cast<ABI::Windows::ApplicationModel::PackageVersion*>(&version) };
                    PrintValue(4, -26, L"MinVersion", hr, *minVersion);
                    RETURN_IF_FAILED(dependencies->MoveNext(&hasCurrent));
                }
            }
        }

        if (WI_IsFlagSet(include, MetadataInclude::MainPackageDependencies))
        {
            wil::com_ptr_nothrow<IAppxManifestReader5> manifestReader5;
            RETURN_IF_FAILED(manifestReader.query_to(manifestReader5.put()));
            wil::com_ptr_nothrow<IAppxManifestMainPackageDependenciesEnumerator> mainPackageDependencies;
            RETURN_IF_FAILED(manifestReader5->GetMainPackageDependencies(&mainPackageDependencies));
            if (mainPackageDependencies)
            {
                wprintf(L"MainPackageDependencies\n");
                std::uint32_t index{};
                BOOL hasCurrent{};
                RETURN_IF_FAILED(mainPackageDependencies->GetHasCurrent(&hasCurrent));
                while (hasCurrent)
                {
                    wil::com_ptr_nothrow<IAppxManifestMainPackageDependency> dependency;
                    RETURN_IF_FAILED(mainPackageDependencies->GetCurrent(wil::out_param(dependency)));
                    PrintIndex(4, ++index);
                    wil::unique_cotaskmem_ptr<WCHAR[]> string;
                    HRESULT hr{ dependency->GetPackageFamilyName(wil::out_param(string)) };
                    PrintValue(4, -26, L"PackageFamilyName", hr, string ? string.get() : L"");
                    hr = dependency->GetName(wil::out_param(string));
                    PrintValue(4, -26, L"Name", hr, string ? string.get() : L"");
                    hr = dependency->GetPublisher(wil::out_param(string));
                    PrintValue(4, -26, L"Publisher", hr, string ? string.get() : L"");
                    RETURN_IF_FAILED(mainPackageDependencies->MoveNext(&hasCurrent));
                }
            }
        }

        if (WI_IsFlagSet(include, MetadataInclude::DeviceCapabilities))
        {
            wil::com_ptr_nothrow<IAppxManifestDeviceCapabilitiesEnumerator> deviceCapability;
            RETURN_IF_FAILED(manifestReader->GetDeviceCapabilities(&deviceCapability));
            if (deviceCapability)
            {
                wprintf(L"DeviceCapabilities\n");
                std::uint32_t index{};
                BOOL hasCurrent{};
                RETURN_IF_FAILED(deviceCapability->GetHasCurrent(&hasCurrent));
                while (hasCurrent)
                {
                    PrintIndex(4, ++index);
                    wil::unique_cotaskmem_ptr<WCHAR[]> string;
                    HRESULT hr{ deviceCapability->GetCurrent(wil::out_param(string)) };
                    PrintValue(4, -26, L"Capability", hr, string.get());
                    RETURN_IF_FAILED(deviceCapability->MoveNext(&hasCurrent));
                }
            }
        }

        //TODO IAppxManifestOptionalPackageInfo

        if (WI_IsFlagSet(include, MetadataInclude::Resources))
        {
            wil::com_ptr_nothrow<IAppxManifestResourcesEnumerator> resource;
            RETURN_IF_FAILED(manifestReader->GetResources(&resource));
            if (resource)
            {
                wprintf(L"Resources\n");
                std::uint32_t index{};
                BOOL hasCurrent{};
                RETURN_IF_FAILED(resource->GetHasCurrent(&hasCurrent));
                while (hasCurrent)
                {
                    wil::unique_cotaskmem_ptr<WCHAR[]> string;
                    HRESULT hr{ resource->GetCurrent(wil::out_param(string)) };
                    PrintIndexValue(4, -25, ++index, hr, string.get());
                    RETURN_IF_FAILED(resource->MoveNext(&hasCurrent));
                }
            }
        }

        //TODO IAppxManifestTargetDeviceFamily
    }

    //TODO IAppxBundleManifestPackageInfo
    //TODO IAppxBundleReader::GetPayloadPackages

    return S_OK;
}

HRESULT Command_File(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_File };

    if (argc < 3)
    {
        Help(help_string);
    }

    PCWSTR command{ argv[2] };
    if (CompareStringOrdinal(command, -1, L"exists", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_File_Exists(argc, argv));
    }
    else if (CompareStringOrdinal(command, -1, L"extract", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_File_Extract(argc, argv));
    }
    else if (CompareStringOrdinal(command, -1, L"list", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_File_List(argc, argv));
    }
    else if (CompareStringOrdinal(command, -1, L"metadata", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_File_Metadata(argc, argv));
    }
    else
    {
        Help(help_string);
    }
    return S_OK;
}


HRESULT Command_Help_Commands_Tree(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Help_Commands_Tree };

    bool logo{};
    bool ascii{};

    int argn{ 4 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (CompareStringOrdinal(arg, -1, L"--ascii", -1, FALSE) == CSTR_EQUAL)
        {
            ascii = true;
        }
        else
        {
            UnknownArgument(arg);
        }
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    if (logo)
    {
        ShowLogo();
    }

    if (ascii)
    {
        wprintf(command_Tree_message_ascii);
    }
    else
    {
        _setmode(_fileno(stdout), _O_U16TEXT);
        wprintf(command_Tree_message_utf16);
    }

    return S_OK;
}

HRESULT Command_Help_Commands(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Help_Commands };

    if (argc < 4)
    {
        Help(help_string);
    }

    PCWSTR command{ argv[3] };
    if (CompareStringOrdinal(command, -1, L"tree", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Help_Commands_Tree(argc, argv));
    }
    else
    {
        Help(help_string);
    }
    return S_OK;
}

HRESULT Command_Help(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Help };

    if (argc < 3)
    {
        Help(help_string);
    }

    PCWSTR command{ argv[2] };
    if (CompareStringOrdinal(command, -1, L"commands", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Help_Commands(argc, argv));
    }
    else
    {
        Help(help_string);
    }
    return S_OK;
}

HRESULT Command_Package_Add(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Package_Add };

    if (argc < 4)
    {
        Help(help_string);
    }

    PCWSTR package{ argv[3] };
    HelpIf(package, help_string);

    bool logo{ true };
    bool allowUnsigned{};
    bool defer{};
    wil::com_ptr_nothrow<ABI::Windows::Foundation::Collections::IVector<ABI::Windows::Foundation::Uri*>> dependencies;
    bool developerMode{};
    PCWSTR externalLocation{};
    bool force{};
    bool limitToExisting{};
    bool retainFilesOnFailure{};
    bool smartScreen{};
    bool stageInPlace{};
    auto priority{ ABI::Windows::Management::Deployment::PackageOperationPriority_Normal };
    auto stub{ ABI::Windows::Management::Deployment::StubPackageOption_Default };
    PCWSTR target{};

    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IAddPackageOptions> addPackageOptions;
    {
        wil::com_ptr_nothrow<IInspectable> inspectable;
        RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_Management_Deployment_AddPackageOptions));
        RETURN_IF_FAILED(inspectable.query_to(addPackageOptions.put()));
    }
    RETURN_IF_FAILED(addPackageOptions->get_DependencyPackageUris(dependencies.put()));

    int argn{ 4 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (CompareStringOrdinal(arg, -1, L"--allow-unsigned", -1, FALSE) == CSTR_EQUAL)
        {
            allowUnsigned = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--defer", -1, FALSE) == CSTR_EQUAL)
        {
            defer = true;
        }
        else if (wil::string_starts_with(arg, L"--dependency="))
        {
            PCWSTR dependency{ arg + (ARRAYSIZE(L"--dependency=") - 1) };
            wil::com_ptr_nothrow<ABI::Windows::Foundation::IUriRuntimeClass> uri;
            RETURN_IF_FAILED(wil::to_uri(dependency, uri));
            RETURN_IF_FAILED(dependencies->Append(uri.get()));
        }
        else if (CompareStringOrdinal(arg, -1, L"--developer-mode", -1, FALSE) == CSTR_EQUAL)
        {
            developerMode = true;
        }
        else if (wil::string_starts_with(arg, L"--external-location="))
        {
            externalLocation = arg + (ARRAYSIZE(L"--externalLocation=") - 1);
        }
        else if (CompareStringOrdinal(arg, -1, L"--force", -1, FALSE) == CSTR_EQUAL)
        {
            force = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--limit-to-existing", -1, FALSE) == CSTR_EQUAL)
        {
            limitToExisting = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--priority=low", -1, FALSE) == CSTR_EQUAL)
        {
            priority = ABI::Windows::Management::Deployment::PackageOperationPriority_Low;
        }
        else if (CompareStringOrdinal(arg, -1, L"--priority=normal", -1, FALSE) == CSTR_EQUAL)
        {
            priority = ABI::Windows::Management::Deployment::PackageOperationPriority_Normal;
        }
        else if (CompareStringOrdinal(arg, -1, L"--priority=high", -1, FALSE) == CSTR_EQUAL)
        {
            priority = ABI::Windows::Management::Deployment::PackageOperationPriority_High;
        }
        else if (CompareStringOrdinal(arg, -1, L"--retain-files-on-failure", -1, FALSE) == CSTR_EQUAL)
        {
            retainFilesOnFailure = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--smartscreen", -1, FALSE) == CSTR_EQUAL)
        {
            smartScreen = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--stage-in-place", -1, FALSE) == CSTR_EQUAL)
        {
            stageInPlace = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--stub=default", -1, FALSE) == CSTR_EQUAL)
        {
            stub = ABI::Windows::Management::Deployment::StubPackageOption_Default;
        }
        else if (CompareStringOrdinal(arg, -1, L"--stub=full", -1, FALSE) == CSTR_EQUAL)
        {
            stub = ABI::Windows::Management::Deployment::StubPackageOption_InstallFull;
        }
        else if (CompareStringOrdinal(arg, -1, L"--stub=stub", -1, FALSE) == CSTR_EQUAL)
        {
            stub = ABI::Windows::Management::Deployment::StubPackageOption_InstallStub;
        }
        else if (CompareStringOrdinal(arg, -1, L"--stub=preference", -1, FALSE) == CSTR_EQUAL)
        {
            stub = ABI::Windows::Management::Deployment::StubPackageOption_UsePreference;
        }
        else if (wil::string_starts_with(arg, L"--target="))
        {
            target = arg + (ARRAYSIZE(L"--target=") - 1);
        }
        else if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else
        {
            UnknownArgument(arg);
        }
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IAddPackageOptions2> addPackageOptions2;
    if (limitToExisting)
    {
        const HRESULT hr{ addPackageOptions.query_to(addPackageOptions2.put()) };
        if (hr == E_NOTIMPL)
        {
            UnsupportedArgument(L"----limit-to-existing requires Windows 11 22H2 (build 22621) or newer");
        }
        else
        {
            RETURN_IF_FAILED(hr);
        }
    }

    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IAddPackageOptions3> addPackageOptions3;
    if (priority != ABI::Windows::Management::Deployment::PackageOperationPriority_Normal)
    {
        const HRESULT hr{ addPackageOptions.query_to(addPackageOptions3.put()) };
        if (hr == E_NOTIMPL)
        {
            UnsupportedArgument(L"--priority=<PRIORITY> requires Windows 11 24H2 (build 26100) or newer");
        }
        else
        {
            RETURN_IF_FAILED(hr);
        }
    }

    if (logo)
    {
        ShowLogo();
    }

    wil::com_ptr_nothrow<ABI::Windows::Foundation::IUriRuntimeClass> packageUri;
    RETURN_IF_FAILED(wil::to_uri(package, packageUri));
    wil::unique_hstring uriPath;
    RETURN_IF_FAILED(packageUri->get_Path(wil::out_param(uriPath)));
    PCWSTR path{ WindowsGetStringRawBuffer(uriPath.get(), nullptr) };
    bool isAppInstallerFile{ wil::string_ends_with(path, L".appinstaller", true) };

    wil::com_ptr_nothrow<__FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_Windows__CManagement__CDeployment__CDeploymentProgress> deploymentOperation;
    if (isAppInstallerFile)
    {
        wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager6> packageManager6;
        {
            wil::com_ptr_nothrow<IInspectable> inspectable;
            RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_Management_Deployment_PackageManager));
            RETURN_IF_FAILED(inspectable.query_to(packageManager6.put()));
        }

        ABI::Windows::Management::Deployment::AddPackageByAppInstallerOptions appInstallerOptions{};
        WI_SetFlagIf(appInstallerOptions, ABI::Windows::Management::Deployment::AddPackageByAppInstallerOptions_ForceTargetAppShutdown, force);
        WI_SetFlagIf(appInstallerOptions, ABI::Windows::Management::Deployment::AddPackageByAppInstallerOptions_LimitToExistingPackages, limitToExisting);

        wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageVolume> targetVolume;
        if (target)
        {
            RETURN_IF_FAILED(ToPackageVolume(target, nullptr, packageManager6.get(), targetVolume));
        }

        if (smartScreen)
        {
            RETURN_IF_FAILED(packageManager6->RequestAddPackageByAppInstallerFileAsync(packageUri.get(), appInstallerOptions, targetVolume.get(), deploymentOperation.put()));
        }
        else
        {
            RETURN_IF_FAILED(packageManager6->AddPackageByAppInstallerFileAsync(packageUri.get(), appInstallerOptions, targetVolume.get(), deploymentOperation.put()));
        }
    }
    else
    {
        wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager9> packageManager9;
        {
            wil::com_ptr_nothrow<IInspectable> inspectable;
            RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_Management_Deployment_PackageManager));
            RETURN_IF_FAILED(inspectable.query_to(packageManager9.put()));
        }

        if (allowUnsigned)
        {
            RETURN_IF_FAILED(addPackageOptions->put_AllowUnsigned(true));
        }
        if (developerMode)
        {
            RETURN_IF_FAILED(addPackageOptions->put_DeveloperMode(true));
        }
        if (externalLocation)
        {
            wil::com_ptr_nothrow<ABI::Windows::Foundation::IUriRuntimeClass> externalLocationUri;
            RETURN_IF_FAILED(wil::to_uri(package, externalLocationUri));
            RETURN_IF_FAILED(addPackageOptions->put_ExternalLocationUri(externalLocationUri.get()));
        }
        if (retainFilesOnFailure)
        {
            RETURN_IF_FAILED(addPackageOptions->put_RetainFilesOnFailure(true));
        }
        if (stageInPlace)
        {
            RETURN_IF_FAILED(addPackageOptions->put_StageInPlace(true));
        }
        if (stub != ABI::Windows::Management::Deployment::StubPackageOption_Default)
        {
            RETURN_IF_FAILED(addPackageOptions->put_StubPackageOption(stub));
        }
        if (target)
        {
            wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageVolume> targetVolume;
            RETURN_IF_FAILED(ToPackageVolume(target, nullptr, packageManager9.get(), targetVolume));
            RETURN_IF_FAILED(addPackageOptions->put_TargetVolume(targetVolume.get()));
        }
        if (limitToExisting)
        {
            RETURN_IF_FAILED(addPackageOptions2->put_LimitToExistingPackages(true));
        }
        if (priority != ABI::Windows::Management::Deployment::PackageOperationPriority_Normal)
        {
            RETURN_IF_FAILED(addPackageOptions3->put_PackageOperationPriority(priority));
        }

        // Time to make the donuts...
        RETURN_IF_FAILED(packageManager9->AddPackageByUriAsync(packageUri.get(), addPackageOptions.get(), deploymentOperation.put()));
    }
    PCWSTR errorText{};
    wil::unique_hstring errorTextHString{};
    HRESULT extendedError{};
    GUID activityId{};
    RETURN_IF_FAILED(MSIX::Deployment::GetResults(deploymentOperation.get(), errorText, errorTextHString, extendedError, activityId));
    wprintf(L"'%ls' is added\n", package);

    return S_OK;
}

HRESULT Command_Package_Identity(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Package_Identity };

    if (argc < 4)
    {
        Help(help_string);
    }

    PWSTR name{};
    PWSTR publisher{};
    PCWSTR packageFullName{};
    PCWSTR packageFamilyName{};
    PACKAGE_VERSION version{};
    std::uint32_t architecture{ PROCESSOR_ARCHITECTURE_UNKNOWN };
    PWSTR resourceId{};
    bool publisherId{};
    bool logo{ true };

    int argn{ 3 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (CompareStringOrdinal(arg, -1, L"--publisherid", -1, FALSE) == CSTR_EQUAL)
        {
            publisherId = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--", -1, FALSE) == CSTR_EQUAL)
        {
            ++argn;
            break;
        }
        else if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else if (arg[0] != L'-')
        {
            break;
        }
    }
    if (argn >= argc)
    {
        Help(help_string);
    }
    if (::VerifyPackageFullName(argv[argn]) == ERROR_SUCCESS)
    {
        packageFullName = argv[argn++];
    }
    else if (::VerifyPackageFamilyName(argv[argn]) == ERROR_SUCCESS)
    {
        packageFamilyName = argv[argn++];
        if (argn < argc)
        {
            std::uint64_t version64{};
            if (SUCCEEDED(ToVersion(argv[argn], version64)))
            {
                version.Version = version64;
                ++argn;
            }
        }
        if (argn < argc)
        {
            architecture = ToWin32ProcessorArchitecture(argv[argn]);
            if (architecture != PROCESSOR_ARCHITECTURE_UNKNOWN)
            {
                ++argn;
            }
        }
        if (argn < argc)
        {
            if (wcslen(argv[argn]) > PACKAGE_RESOURCEID_MAX_LENGTH)
            {
                UnknownArgument(argv[argn]);
            }
            resourceId = argv[argn++];
        }
    }
    else
    {
        name = argv[argn++];
        if (argn < argc)
        {
            publisher = argv[argn++];
        }
        if (argn < argc)
        {
            std::uint64_t version64{};
            if (SUCCEEDED(ToVersion(argv[argn], version64)))
            {
                version.Version = version64;
                ++argn;
            }
        }
        if (argn < argc)
        {
            architecture = ToWin32ProcessorArchitecture(argv[argn]);
            if (architecture != PROCESSOR_ARCHITECTURE_UNKNOWN)
            {
                ++argn;
            }
        }
        if (argn < argc)
        {
            if (wcslen(argv[argn]) > PACKAGE_RESOURCEID_MAX_LENGTH)
            {
                UnknownArgument(argv[argn]);
            }
            resourceId = argv[argn++];
        }
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    PACKAGE_ID packageId{};
    PACKAGE_ID* packageIdentity{};
    BYTE packageIdentityBuffer[sizeof(packageId) + (PACKAGE_NAME_MAX_LENGTH + 1 +
                                                    PACKAGE_RESOURCEID_MAX_LENGTH + 1 +
                                                    PACKAGE_PUBLISHERID_MAX_LENGTH + 1) * sizeof(WCHAR)]{};
    wchar_t packageFamilyNameBuffer[PACKAGE_FAMILY_NAME_MAX_LENGTH + 1]{};
    wchar_t packageFullNameBuffer[PACKAGE_FULL_NAME_MAX_LENGTH + 1]{};
    wchar_t packageNameBuffer[PACKAGE_NAME_MAX_LENGTH + 1]{};
    wchar_t packagePublisherIdBuffer[PACKAGE_PUBLISHERID_MAX_LENGTH + 1]{};
    if (packageFullName)
    {
        std::uint32_t packageIdentityBufferLength{ sizeof(packageIdentityBuffer) };
        RETURN_IF_WIN32_ERROR(::PackageIdFromFullName(packageFullName, PACKAGE_INFORMATION_BASIC, &packageIdentityBufferLength, packageIdentityBuffer));
        packageIdentity = reinterpret_cast<PACKAGE_ID*>(packageIdentityBuffer);

        std::uint32_t packageFamilyNameBufferLength{ sizeof(packageFamilyNameBuffer) };
        RETURN_IF_WIN32_ERROR(::PackageFamilyNameFromId(packageIdentity, &packageFamilyNameBufferLength, packageFamilyNameBuffer));
        packageFamilyName = reinterpret_cast<PCWSTR>(packageFamilyNameBuffer);
    }
    else if (packageFamilyName)
    {
        std::uint32_t packageNameBufferLength{ sizeof(packageNameBuffer) };
        std::uint32_t packagePublisherIdBufferLength{ sizeof(packagePublisherIdBuffer) };
        RETURN_IF_WIN32_ERROR(::PackageNameAndPublisherIdFromFamilyName (packageFamilyName, &packageNameBufferLength, packageNameBuffer, &packagePublisherIdBufferLength, packagePublisherIdBuffer));
        packageIdentity = &packageId;
        auto& pi{ *packageIdentity };
        pi.name = packageNameBuffer;
        pi.publisherId = packagePublisherIdBuffer;
        pi.processorArchitecture = (architecture == PROCESSOR_ARCHITECTURE_UNKNOWN ? PROCESSOR_ARCHITECTURE_NEUTRAL : architecture);
        pi.version = version;
        pi.resourceId = resourceId;

        std::uint32_t packageFullNameBufferLength{ sizeof(packageFullNameBuffer) };
        RETURN_IF_WIN32_ERROR(::PackageFullNameFromId(packageIdentity, &packageFullNameBufferLength, packageFullNameBuffer));
        packageFullName = reinterpret_cast<PCWSTR>(packageFullNameBuffer);
    }
    else
    {
        packageIdentity = &packageId;
        auto& pi{ *packageIdentity };
        pi.name = name;
        if (publisherId)
        {
            pi.publisherId = publisher;
        }
        else
        {
            pi.publisher = publisher;
        }
        pi.processorArchitecture = architecture;
        pi.version = version;
        pi.resourceId = resourceId;

        std::uint32_t packageFullNameBufferLength{ sizeof(packageFullNameBuffer) };
        RETURN_IF_WIN32_ERROR(::PackageFullNameFromId(packageIdentity, &packageFullNameBufferLength, packageFullNameBuffer));
        packageFullName = packageFullNameBuffer;

        std::uint32_t packageFamilyNameBufferLength{ sizeof(packageFamilyNameBuffer) };
        RETURN_IF_WIN32_ERROR(::PackageFamilyNameFromId(packageIdentity, &packageFamilyNameBufferLength, packageFamilyNameBuffer));
        packageFamilyName = packageFamilyNameBuffer;
    }

    wil::unique_any_psid packageSid;
    RETURN_IF_FAILED(::DeriveAppContainerSidFromAppContainerName(packageFamilyName, wil::out_param(packageSid)));
    wil::unique_hlocal_string packageSidAsString;
    RETURN_IF_FAILED(wil::security::to_string(packageSid.get(), packageSidAsString));

    wprintf(L"PackageFullName   : %ls\n", packageFullName);
    wprintf(L"PackageFamilyName : %ls\n", packageFamilyName);
    wprintf(L"PackageSID        : %ls\n", packageSidAsString.get());
    wprintf(L"Name              : %ls\n", packageIdentity->name ? packageIdentity->name : L"");
    wprintf(L"Version           : %hu.%hu.%hu.%hu\n", packageIdentity->version.Major, packageIdentity->version.Minor, packageIdentity->version.Build, packageIdentity->version.Revision);
    wprintf(L"Architecture      : %ls\n", ToString(static_cast<ABI::Windows::System::ProcessorArchitecture>(packageIdentity->processorArchitecture)));
    wprintf(L"ResourceId        : %ls\n", packageIdentity->resourceId ? packageIdentity->resourceId : L"");
    wprintf(L"Publisher         : %ls\n", packageIdentity->publisher ? packageIdentity->publisher : L"");
    wprintf(L"PublisherId       : %ls\n", packageIdentity->publisherId ? packageIdentity->publisherId : L"");

    return S_OK;
}

HRESULT Command_Package_List(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Package_List };

    enum class PackageDisplayFormat { Full = 0, PackageFullName = 1, PackageFamilyName = 2 };

    Architecture architectures{ Architecture::None };
    DependencyType dependencies{ DependencyType::All };
    bool dependenciesParameter{};
    PackageDisplayFormat format{};
    PCWSTR glob_name{};
    PCWSTR glob_packageFamilyName{};
    PCWSTR glob_packageFullName{};
    bool logo{ true };
    UINT64 max_version{ UINT64_MAX };
    UINT64 min_version{};
    ABI::Windows::Management::Deployment::PackageTypes packageTypes{};
    ReferenceType references{ ReferenceType::All };
    bool references_parameter{};
    bool summary{ true };
    bool timeZoneIsLocal{ true };
    PCWSTR user{};

    int argn{ 3 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (wil::string_starts_with(arg, L"--architecture="))
        {
            if (FAILED_LOG(ToArchitectures(arg + (ARRAYSIZE(L"--architecture=") - 1), architectures)))
            {
                UnknownArgument(arg);
            }
        }
        else if (CompareStringOrdinal(arg, -1, L"--dependencies", -1, FALSE) == CSTR_EQUAL)
        {
            dependencies = DependencyType::All;
            dependenciesParameter = true;
        }
        else if (wil::string_starts_with(arg, L"--dependencies:"))
        {
            if (FAILED_LOG(ToDependencyTypes(arg + (ARRAYSIZE(L"--dependencies:") - 1), dependencies)))
            {
                UnknownArgument(arg);
            }
            dependenciesParameter = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--format=full", -1, FALSE) == CSTR_EQUAL)
        {
            format = PackageDisplayFormat::Full;
        }
        else if (CompareStringOrdinal(arg, -1, L"--format=packagefamilyname", -1, FALSE) == CSTR_EQUAL)
        {
            format = PackageDisplayFormat::PackageFamilyName;
        }
        else if (CompareStringOrdinal(arg, -1, L"--format=packagefullname", -1, FALSE) == CSTR_EQUAL)
        {
            format = PackageDisplayFormat::PackageFullName;
        }
        else if (wil::string_starts_with(arg, L"--glob="))
        {
            glob_name = arg + (ARRAYSIZE(L"--glob=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--glob:name="))
        {
            glob_name = arg + (ARRAYSIZE(L"--glob:name=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--glob:packagefamilyname="))
        {
            glob_packageFamilyName = arg + (ARRAYSIZE(L"--glob:packagefamilyname=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--glob:packagefullname="))
        {
            glob_packageFullName = arg + (ARRAYSIZE(L"--glob:packagefullname=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--max-version="))
        {
            if (FAILED(ToMaxVersion(arg + (ARRAYSIZE(L"--max-version=") - 1), max_version)))
            {
                UnknownArgument(arg);
            }
        }
        else if (wil::string_starts_with(arg, L"--min-version="))
        {
            if (FAILED(ToVersion(arg + (ARRAYSIZE(L"--min-version=") - 1), min_version)))
            {
                UnknownArgument(arg);
            }
        }
        else if (CompareStringOrdinal(arg, -1, L"--no-dependencies", -1, FALSE) == CSTR_EQUAL)
        {
            dependencies = DependencyType::None;
            dependenciesParameter = false;
        }
        else if (CompareStringOrdinal(arg, -1, L"--no-references", -1, FALSE) == CSTR_EQUAL)
        {
            references = ReferenceType::None;
        }
        else if (wil::string_starts_with(arg, L"--package-type="))
        {
            packageTypes = ToPackageTypes(arg + (ARRAYSIZE(L"--package-type=") - 1));
            if (packageTypes == PackageTypes_Error)
            {
                UnknownArgument(arg);
            }
        }
        else if (CompareStringOrdinal(arg, -1, L"--references", -1, FALSE) == CSTR_EQUAL)
        {
            references = ReferenceType::All;
        }
        else if (wil::string_starts_with(arg, L"--references:"))
        {
            if (FAILED_LOG(ToReferenceTypes(arg + (ARRAYSIZE(L"--references:") - 1), references)))
            {
                UnknownArgument(arg);
            }
        }
        else if (CompareStringOrdinal(arg, -1, L"--timezone=local", -1, FALSE) == CSTR_EQUAL)
        {
            timeZoneIsLocal = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--timezone=utc", -1, FALSE) == CSTR_EQUAL)
        {
            timeZoneIsLocal = false;
        }
        else if (wil::string_starts_with(arg, L"--user="))
        {
            user = arg + (ARRAYSIZE(L"--user=") - 1);
            if ((user[0] != L'*') && (user[1] != L'\0'))
            {
                if (!IsValidSid(user))
                {
                    UnknownArgument(arg);
                }
            }
        }
        else if (CompareStringOrdinal(arg, -1, L"--no-summary", -1, FALSE) == CSTR_EQUAL)
        {
            summary = false;
        }
        else if (CompareStringOrdinal(arg, -1, L"--", -1, FALSE) == CSTR_EQUAL)
        {
            ++argn;
            break;
        }
        else if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else if (arg[0] != L'-')
        {
            break;
        }
        else
        {
            UnknownArgument(argv[argn]);
        }
    }
    if (argn < argc)
    {
        glob_name = argv[argn++];
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    wil::unique_tokeninfo_ptr<TOKEN_USER> currentUserSid;
    RETURN_IF_FAILED(wil::get_token_information_nothrow(currentUserSid, GetCurrentProcessToken()));
    wil::unique_hlocal_ptr<WCHAR[]> currentUser;
    RETURN_IF_WIN32_BOOL_FALSE(::ConvertSidToStringSidW(currentUserSid->User.Sid, wil::out_param(currentUser)));
    if (CompareStringOrdinal(user, -1, currentUser.get(), -1, TRUE) == CSTR_EQUAL)
    {
        currentUser.reset();
    }

    if ((dependencies != DependencyType::None) && user && !currentUser)
    {
        if (dependenciesParameter)
        {
            wprintf(L"Error 0x00000001: Incompatible argument\n"
                    L"    Full command line: '%ls'\n"
                    L"Argument: --dependencies and --user=<SID> are not compatible\n",
                    GetCommandLine());
            ::ExitProcess(1);
        }
        else
        {
            dependencies = DependencyType::None;
        }
    }

    wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IFindRelatedPackagesOptions> findRelatedPackagesOptions_References;
    if (WI_IsAnyFlagSet(references, ReferenceType::Framework | ReferenceType::HostRuntime | ReferenceType::Optional | ReferenceType::Resource))
    {
        wil::com_ptr_nothrow<IInspectable> inspectable;
        const HRESULT hr{ ActivateInstance(inspectable, RuntimeClass_Windows_ApplicationModel_FindRelatedPackagesOptions) };
        if (hr == REGDB_E_CLASSNOTREG)
        {
            if (references_parameter)
            {
                UnsupportedArgument(L"--references=<f|h|o|r> requires Windows 11 22H2 (build 22621) or newer");
            }
            else
            {
                WI_ClearAllFlags(references, ReferenceType::Framework | ReferenceType::HostRuntime | ReferenceType::Optional | ReferenceType::Resource);
            }
        }
        else
        {
            RETURN_IF_FAILED(hr);
        }
    }

    if (logo)
    {
        ShowLogo();
    }

    std::uint32_t countDisplayed{};

    wil::com_ptr_nothrow<IInspectable> inspectablePackageManager;
    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager> packageManager;
    wil::com_ptr_nothrow<ABI::Windows::Foundation::Collections::IIterable<ABI::Windows::ApplicationModel::Package*>> iterablePackages;
    {
        RETURN_IF_FAILED(ActivateInstance(inspectablePackageManager, RuntimeClass_Windows_Management_Deployment_PackageManager));

        // Choose the optimal FindPackage*() variant given our inputs/options
        if (CompareStringOrdinal(user, -1, L"*", -1, FALSE) == CSTR_EQUAL)
        {
            // No user context i.e. all packages on the machine
            if (packageTypes == ABI::Windows::Management::Deployment::PackageTypes_None)
            {
                RETURN_IF_FAILED(inspectablePackageManager.query_to(packageManager.put()));
                RETURN_IF_FAILED(packageManager->FindPackages(iterablePackages.put()));
            }
            else
            {
                wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager2> packageManager2;
                RETURN_IF_FAILED(inspectablePackageManager.query_to(packageManager2.put()));
                RETURN_IF_FAILED(packageManager2->FindPackagesWithPackageTypes(packageTypes, iterablePackages.put()));
            }
        }
        else
        {
            // User context
            HSTRING_HEADER userHeader{};
            HSTRING userHString{};
            RETURN_IF_FAILED(wil::to_hstring_reference(user ? user : L"", userHeader, userHString));
            if (packageTypes == ABI::Windows::Management::Deployment::PackageTypes_None)
            {
                RETURN_IF_FAILED(inspectablePackageManager.query_to(packageManager.put()));
                RETURN_IF_FAILED(packageManager->FindPackagesByUserSecurityId(userHString, iterablePackages.put()));
            }
            else
            {
                wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager2> packageManager2;
                RETURN_IF_FAILED(inspectablePackageManager.query_to(packageManager2.put()));
                RETURN_IF_FAILED(packageManager2->FindPackagesByUserSecurityIdWithPackageTypes(userHString, packageTypes, iterablePackages.put()));
            }
        }
    }
    wil::com_ptr_nothrow<ABI::Windows::Foundation::Collections::IVector<ABI::Windows::ApplicationModel::Package*>> packages;
    RETURN_IF_FAILED(iterablePackages.query_to(&packages));

    wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IFindRelatedPackagesOptions> findRelatedPackagesOptions_Dependencies_Frameworks;
    if (WI_IsFlagSet(dependencies, DependencyType::Framework))
    {
        wil::com_ptr_nothrow<IInspectable> inspectable;
        RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_ApplicationModel_FindRelatedPackagesOptions));
        RETURN_IF_FAILED(inspectable.query_to(findRelatedPackagesOptions_Dependencies_Frameworks.put()));
        RETURN_IF_FAILED(findRelatedPackagesOptions_Dependencies_Frameworks->put_Relationship(ABI::Windows::ApplicationModel::PackageRelationship_Dependencies));
        RETURN_IF_FAILED(findRelatedPackagesOptions_Dependencies_Frameworks->put_IncludeFrameworks(true));
    }
    wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IFindRelatedPackagesOptions> findRelatedPackagesOptions_Dependencies_HostRuntimes;
    if (WI_IsFlagSet(dependencies, DependencyType::HostRuntime))
    {
        wil::com_ptr_nothrow<IInspectable> inspectable;
        RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_ApplicationModel_FindRelatedPackagesOptions));
        RETURN_IF_FAILED(inspectable.query_to(findRelatedPackagesOptions_Dependencies_HostRuntimes.put()));
        RETURN_IF_FAILED(findRelatedPackagesOptions_Dependencies_HostRuntimes->put_Relationship(ABI::Windows::ApplicationModel::PackageRelationship_Dependencies));
        RETURN_IF_FAILED(findRelatedPackagesOptions_Dependencies_HostRuntimes->put_IncludeHostRuntimes(ABI::Windows::ApplicationModel::PackageRelationship_Dependents));
    }
    wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IFindRelatedPackagesOptions> findRelatedPackagesOptions_Dependencies_Optionals;
    if (WI_IsFlagSet(dependencies, DependencyType::Optional))
    {
        wil::com_ptr_nothrow<IInspectable> inspectable;
        RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_ApplicationModel_FindRelatedPackagesOptions));
        RETURN_IF_FAILED(inspectable.query_to(findRelatedPackagesOptions_Dependencies_Optionals.put()));
        RETURN_IF_FAILED(findRelatedPackagesOptions_Dependencies_Optionals->put_Relationship(ABI::Windows::ApplicationModel::PackageRelationship_Dependencies));
        RETURN_IF_FAILED(findRelatedPackagesOptions_Dependencies_Optionals->put_IncludeOptionals(ABI::Windows::ApplicationModel::PackageRelationship_Dependents));
    }
    wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IFindRelatedPackagesOptions> findRelatedPackagesOptions_Dependencies_Resources;
    if (WI_IsFlagSet(dependencies, DependencyType::Resource))
    {
        wil::com_ptr_nothrow<IInspectable> inspectable;
        RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_ApplicationModel_FindRelatedPackagesOptions));
        RETURN_IF_FAILED(inspectable.query_to(findRelatedPackagesOptions_Dependencies_Resources.put()));
        RETURN_IF_FAILED(findRelatedPackagesOptions_Dependencies_Resources->put_Relationship(ABI::Windows::ApplicationModel::PackageRelationship_Dependencies));
        RETURN_IF_FAILED(findRelatedPackagesOptions_Dependencies_Resources->put_IncludeResources(ABI::Windows::ApplicationModel::PackageRelationship_Dependents));
    }

    wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IFindRelatedPackagesOptions> findRelatedPackagesOptions_References_Frameworks;
    if (WI_IsFlagSet(references, ReferenceType::Framework))
    {
        if (findRelatedPackagesOptions_References)
        {
            findRelatedPackagesOptions_References_Frameworks = wistd::move(findRelatedPackagesOptions_References);
        }
        else
        {
            wil::com_ptr_nothrow<IInspectable> inspectable;
            RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_ApplicationModel_FindRelatedPackagesOptions));
            RETURN_IF_FAILED(inspectable.query_to(findRelatedPackagesOptions_References_Frameworks.put()));
        }
        RETURN_IF_FAILED(findRelatedPackagesOptions_References_Frameworks->put_Relationship(ABI::Windows::ApplicationModel::PackageRelationship_Dependents));
        RETURN_IF_FAILED(findRelatedPackagesOptions_References_Frameworks->put_IncludeFrameworks(true));
    }
    wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IFindRelatedPackagesOptions> findRelatedPackagesOptions_References_HostRuntimes;
    if (WI_IsFlagSet(references, ReferenceType::HostRuntime))
    {
        if (findRelatedPackagesOptions_References)
        {
            findRelatedPackagesOptions_References_HostRuntimes = wistd::move(findRelatedPackagesOptions_References);
        }
        else
        {
            wil::com_ptr_nothrow<IInspectable> inspectable;
            RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_ApplicationModel_FindRelatedPackagesOptions));
            RETURN_IF_FAILED(inspectable.query_to(findRelatedPackagesOptions_References_HostRuntimes.put()));
        }
        RETURN_IF_FAILED(findRelatedPackagesOptions_References_HostRuntimes->put_Relationship(ABI::Windows::ApplicationModel::PackageRelationship_Dependents));
        RETURN_IF_FAILED(findRelatedPackagesOptions_References_HostRuntimes->put_IncludeHostRuntimes(ABI::Windows::ApplicationModel::PackageRelationship_Dependents));
    }
    wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IFindRelatedPackagesOptions> findRelatedPackagesOptions_References_Optionals;
    if (WI_IsFlagSet(references, ReferenceType::Optional))
    {
        if (findRelatedPackagesOptions_References)
        {
            findRelatedPackagesOptions_References_Optionals = wistd::move(findRelatedPackagesOptions_References);
        }
        else
        {
            wil::com_ptr_nothrow<IInspectable> inspectable;
            RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_ApplicationModel_FindRelatedPackagesOptions));
            RETURN_IF_FAILED(inspectable.query_to(findRelatedPackagesOptions_References_Optionals.put()));
        }
        RETURN_IF_FAILED(findRelatedPackagesOptions_References_Optionals->put_Relationship(ABI::Windows::ApplicationModel::PackageRelationship_Dependents));
        RETURN_IF_FAILED(findRelatedPackagesOptions_References_Optionals->put_IncludeOptionals(ABI::Windows::ApplicationModel::PackageRelationship_Dependents));
    }
    wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IFindRelatedPackagesOptions> findRelatedPackagesOptions_References_Resources;
    if (WI_IsFlagSet(references, ReferenceType::Resource))
    {
        if (findRelatedPackagesOptions_References)
        {
            findRelatedPackagesOptions_References_Resources = wistd::move(findRelatedPackagesOptions_References);
        }
        else
        {
            wil::com_ptr_nothrow<IInspectable> inspectable;
            RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_ApplicationModel_FindRelatedPackagesOptions));
            RETURN_IF_FAILED(inspectable.query_to(findRelatedPackagesOptions_References_Resources.put()));
        }
        RETURN_IF_FAILED(findRelatedPackagesOptions_References_Resources->put_Relationship(ABI::Windows::ApplicationModel::PackageRelationship_Dependents));
        RETURN_IF_FAILED(findRelatedPackagesOptions_References_Resources->put_IncludeResources(ABI::Windows::ApplicationModel::PackageRelationship_Dependents));
    }

    std::uint32_t packagesCount{};
    RETURN_IF_FAILED(packages->get_Size(&packagesCount));
    for (std::uint32_t index = 0; index < packagesCount; ++index)
    {
        wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackage> package;
        RETURN_IF_FAILED(packages->GetAt(index, package.put()));

        wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackageId> packageId;
        RETURN_IF_FAILED(package->get_Id(packageId.put()));

        wil::unique_hstring packageFullNameAsHString;
        PCWSTR packageFullName{};
        if (!wil::string_is_null_or_empty(glob_packageFullName) ||
            (format == PackageDisplayFormat::PackageFullName))
        {
            RETURN_IF_FAILED(packageId->get_FullName(wil::out_param(packageFullNameAsHString)));
            packageFullName = WindowsGetStringRawBuffer(packageFullNameAsHString.get(), nullptr);
        }

        wil::unique_hstring packageFamilyNameAsHString;
        PCWSTR packageFamilyName{};
        if (!wil::string_is_null_or_empty(glob_packageFamilyName) ||
            (format == PackageDisplayFormat::PackageFamilyName))
        {
            RETURN_IF_FAILED(packageId->get_FamilyName(wil::out_param(packageFamilyNameAsHString)));
            packageFamilyName = WindowsGetStringRawBuffer(packageFamilyNameAsHString.get(), nullptr);
        }

        if (!wil::string_is_null_or_empty(glob_name) ||
            !wil::string_is_null_or_empty(glob_packageFullName) ||
            !wil::string_is_null_or_empty(glob_packageFamilyName))
        {
            if (!wil::string_is_null_or_empty(glob_packageFullName))
            {
                bool match{};
                RETURN_IF_FAILED(wil::glob(packageFullName, glob_packageFullName, match));
                if (!match)
                {
                    continue;
                }
            }

            if (!wil::string_is_null_or_empty(glob_packageFamilyName))
            {
                bool match{};
                RETURN_IF_FAILED(wil::glob(packageFamilyName, glob_packageFamilyName, match));
                if (!match)
                {
                    continue;
                }
            }

            if (!wil::string_is_null_or_empty(glob_packageFamilyName))
            {
                bool match{};
                RETURN_IF_FAILED(wil::glob(packageFamilyName, glob_packageFamilyName, match));
                if (!match)
                {
                    continue;
                }
            }

            if (!wil::string_is_null_or_empty(glob_name))
            {
                wil::unique_hstring nameAsHString;
                RETURN_IF_FAILED(packageId->get_Name(wil::out_param(nameAsHString)));
                PCWSTR name{ WindowsGetStringRawBuffer(nameAsHString.get(), nullptr) };
                if (name)
                {
                    bool match{};
                    RETURN_IF_FAILED(wil::glob(name, glob_name, match));
                    if (!match)
                    {
                        continue;
                    }
                }
            }
        }

        if ((max_version != UINT64_MAX) || (min_version != 0))
        {
            ABI::Windows::ApplicationModel::PackageVersion packageVersion{};
            RETURN_IF_FAILED(packageId->get_Version(&packageVersion));
            const auto version{ ToVersion(packageVersion) };
            if ((version < min_version) || (version > max_version))
            {
                continue;
            }
        }

        if (architectures != Architecture::None)
        {
            ABI::Windows::System::ProcessorArchitecture processorArchitecture{};
            RETURN_IF_FAILED(packageId->get_Architecture(&processorArchitecture));
            const Architecture architecture{ ToArchitecture(processorArchitecture) };
            if (WI_AreAllFlagsClear(architectures, architecture))
            {
                continue;
            }
        }

        ++countDisplayed;

        if (format == PackageDisplayFormat::Full)
        {
            wprintf(L"#%u\n", countDisplayed);
            PackageX packageX;
            RETURN_IF_FAILED(PackageX::Make(package.get(), packageX));
            wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager9> packageManager9;
            wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager12> packageManager12;
            if (!packageManager)
            {
                RETURN_IF_FAILED(inspectablePackageManager.query_to(packageManager.put()));
            }
            HRESULT hr{ LOG_IF_FAILED(inspectablePackageManager.query_to(&packageManager9)) };
            if (SUCCEEDED(hr))
            {
                hr = LOG_IF_FAILED(inspectablePackageManager.query_to(&packageManager12));
            }
            if (hr == E_NOINTERFACE)
            {
                hr = S_OK;
            }
            PrintPackage(packageX, packageId.get(), timeZoneIsLocal, user, currentUser.get(), packageManager.get(), packageManager9.get(), packageManager12.get(),
                         dependencies, references,
                         findRelatedPackagesOptions_Dependencies_Frameworks.get(), findRelatedPackagesOptions_Dependencies_HostRuntimes.get(),
                         findRelatedPackagesOptions_Dependencies_Optionals.get(), findRelatedPackagesOptions_Dependencies_Resources.get(),
                         findRelatedPackagesOptions_References_Frameworks.get(), findRelatedPackagesOptions_References_HostRuntimes.get(),
                         findRelatedPackagesOptions_References_Optionals.get(), findRelatedPackagesOptions_References_Resources.get());
            wprintf(L"\n");
        }
        else if (format == PackageDisplayFormat::PackageFullName)
        {
            wprintf(L"%ls\n", packageFullName);
        }
        else if (format == PackageDisplayFormat::PackageFamilyName)
        {
            wprintf(L"%ls\n", packageFamilyName);
        }
    }

    if (summary)
    {
        wprintf(L"%u package%ls\n", countDisplayed, countDisplayed == 1 ? L"" : L"s");
    }

    return S_OK;
}

HRESULT Command_Package_Move(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Package_Move };

    if (argc < 5)
    {
        Help(help_string);
    }

    PCWSTR packageFullName{ argv[3] };
    HelpIf(packageFullName, help_string);
    PCWSTR target{ argv[4] };
    HelpIf(target, help_string);

    bool logo{ true };
    bool force{};
    bool retainFilesOnFailure{};

    int argn{ 5 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (CompareStringOrdinal(arg, -1, L"--force", -1, FALSE) == CSTR_EQUAL)
        {
            force = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--retain-files-on-failure", -1, FALSE) == CSTR_EQUAL)
        {
            retainFilesOnFailure = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else
        {
            UnknownArgument(arg);
        }
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    if (logo)
    {
        ShowLogo();
    }

    HSTRING_HEADER packageFullNameHeader{};
    HSTRING packageFullNameHString{};
    RETURN_IF_FAILED(wil::to_hstring_reference(packageFullName, packageFullNameHeader, packageFullNameHString));

    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager3> packageManager3;
    {
        wil::com_ptr_nothrow<IInspectable> inspectable;
        RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_Management_Deployment_PackageManager));
        RETURN_IF_FAILED(inspectable.query_to(packageManager3.put()));
    }

    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageVolume> targetVolume;
    wil::unique_hstring packageVolumePathHString;
    RETURN_IF_FAILED(ToPackageVolume(target, nullptr, packageManager3.get(), targetVolume, packageVolumePathHString));

    auto deploymentOptions{ ABI::Windows::Management::Deployment::DeploymentOptions_None };
    WI_SetFlagIf(deploymentOptions, ABI::Windows::Management::Deployment::DeploymentOptions_ForceTargetApplicationShutdown, force);
    WI_SetFlagIf(deploymentOptions, ABI::Windows::Management::Deployment::DeploymentOptions_RetainFilesOnFailure, retainFilesOnFailure);

    wil::com_ptr_nothrow<__FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_Windows__CManagement__CDeployment__CDeploymentProgress> deploymentOperation;
    RETURN_IF_FAILED(packageManager3->MovePackageToVolumeAsync(packageFullNameHString, deploymentOptions, targetVolume.get(), deploymentOperation.put()));
    PCWSTR errorText{};
    wil::unique_hstring errorTextHString{};
    HRESULT extendedError{};
    GUID activityId{};
    RETURN_IF_FAILED(MSIX::Deployment::GetResults(deploymentOperation.get(), errorText, errorTextHString, extendedError, activityId));
    PCWSTR packageVolumePath{ WindowsGetStringRawBuffer(packageVolumePathHString.get(), nullptr) };
    wprintf(L"'%ls' is moved to %ls\n", packageFullName, packageVolumePath);

    return S_OK;
}

HRESULT Command_Package_Register(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Package_Register };

    if (argc < 4)
    {
        Help(help_string);
    }

    PCWSTR package{ argv[3] };
    HelpIf(package, help_string);

    bool logo{ true };
    bool allowUnsigned{};
    bool defer{};
    wil::winrt::vector_hstring dependenciesNames;
    bool developerMode{};
    PCWSTR externalLocation{};
    bool force{};
    bool stageInPlace{};
    PCWSTR appDataTarget{};

    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IRegisterPackageOptions> registerPackageOptions;
    {
        wil::com_ptr_nothrow<IInspectable> inspectable;
        RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_Management_Deployment_RegisterPackageOptions));
        RETURN_IF_FAILED(inspectable.query_to(registerPackageOptions.put()));
    }

    int argn{ 4 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (CompareStringOrdinal(arg, -1, L"--allow-unsigned", -1, FALSE) == CSTR_EQUAL)
        {
            allowUnsigned = true;
        }
        else if (wil::string_starts_with(arg, L"--appdata-target="))
        {
            appDataTarget = arg + (ARRAYSIZE(L"--appdata-target=") - 1);
        }
        else if (CompareStringOrdinal(arg, -1, L"--defer", -1, FALSE) == CSTR_EQUAL)
        {
            defer = true;
        }
        else if (wil::string_starts_with(arg, L"--dependency="))
        {
            PCWSTR dependency{ arg + (ARRAYSIZE(L"--dependency=") - 1) };
            HSTRING_HEADER dependencyHeader{};
            HSTRING dependencyHString{};
            RETURN_IF_FAILED(wil::to_hstring_reference(dependency, dependencyHeader, dependencyHString));
            RETURN_IF_FAILED(dependenciesNames.push_back(dependencyHString));
        }
        else if (CompareStringOrdinal(arg, -1, L"--developer-mode", -1, FALSE) == CSTR_EQUAL)
        {
            developerMode = true;
        }
        else if (wil::string_starts_with(arg, L"--external-location="))
        {
            externalLocation = arg + (ARRAYSIZE(L"--externalLocation=") - 1);
        }
        else if (CompareStringOrdinal(arg, -1, L"--force", -1, FALSE) == CSTR_EQUAL)
        {
            force = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--stage-in-place", -1, FALSE) == CSTR_EQUAL)
        {
            stageInPlace = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else
        {
            UnknownArgument(arg);
        }
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    if (logo)
    {
        ShowLogo();
    }

    PCWSTR packageFamilyName{};
    PCWSTR packageFullName{};
    PCWSTR packagePath{};
    wil::unique_process_heap_string packagePathBuffer;
    wil::com_ptr_nothrow<ABI::Windows::Foundation::IUriRuntimeClass> packageUri;
    if (::VerifyPackageFullName(package) == ERROR_SUCCESS)
    {
        packageFullName = package;
    }
    else if (::VerifyPackageFamilyName(package) == ERROR_SUCCESS)
    {
        packageFamilyName = package;
    }
    else
    {
        bool isDirectory{};
        bool isFile{};
        if (SUCCEEDED(wil::file_exists(package, isDirectory, isFile)))
        {
            if (isFile)
            {
                packagePath = package;
            }
            else
            {
                RETURN_IF_FAILED(wil::str_printf_nothrow(packagePathBuffer, L"%ls\\AppxManifest.xml", package));
                bool exists{};
                if (SUCCEEDED(wil::is_regular_file(packagePathBuffer.get(), exists)) && exists)
                {
                    packagePath = packagePathBuffer.get();
                }
                else if (SUCCEEDED(wil::to_uri(package, packageUri)))
                {
                    bool isMsUup{};
                    RETURN_IF_FAILED(IsMsUupProtocol(packageUri.get(), isMsUup));
                    if (!isMsUup)
                    {
                        packageUri.reset();
                    }
                }
            }
        }
    }
    if (!packageFullName && !packageFamilyName && !packageUri)
    {
        UnknownArgument(package);
    }
    wprintf(L"Registering '%ls'...\n", packagePath ? packagePath : package);

    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager9> packageManager9;
    {
        wil::com_ptr_nothrow<IInspectable> inspectable;
        RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_Management_Deployment_PackageManager));
        RETURN_IF_FAILED(inspectable.query_to(packageManager9.put()));
    }

    auto deploymentOptions{ ABI::Windows::Management::Deployment::DeploymentOptions_None };
    if (allowUnsigned)
    {
        if (packageFullName)
        {
            UnsupportedArgument(L"--allow-unsigned not supported if PACKAGE=PackageFullName");
        }
        RETURN_IF_FAILED(registerPackageOptions->put_AllowUnsigned(true));
    }
    if (defer)
    {
        if (packageFullName)
        {
            UnsupportedArgument(L"--allow-unsigned not supported if PACKAGE=PackageFullName");
        }
        RETURN_IF_FAILED(registerPackageOptions->put_DeferRegistrationWhenPackagesAreInUse(true));
    }
    if (force)
    {
        if (packageFullName)
        {
            WI_SetFlag(deploymentOptions, ABI::Windows::Management::Deployment::DeploymentOptions_ForceTargetApplicationShutdown);
        }
        else
        {
            RETURN_IF_FAILED(registerPackageOptions->put_ForceTargetAppShutdown(true));
        }
    }
    if (developerMode)
    {
        if (packageFullName)
        {
            WI_SetFlag(deploymentOptions, ABI::Windows::Management::Deployment::DeploymentOptions_DevelopmentMode);
        }
        else
        {
            RETURN_IF_FAILED(registerPackageOptions->put_DeveloperMode(true));
        }
    }
    if (externalLocation)
    {
        if (packageFullName)
        {
            UnsupportedArgument(L"--allow-unsigned not supported if PACKAGE=PackageFullName");
        }
        wil::com_ptr_nothrow<ABI::Windows::Foundation::IUriRuntimeClass> externalLocationUri;
        RETURN_IF_FAILED(wil::to_uri(package, externalLocationUri));
        RETURN_IF_FAILED(registerPackageOptions->put_ExternalLocationUri(externalLocationUri.get()));
    }
    if (appDataTarget)
    {
        if (packageFullName)
        {
            UnsupportedArgument(L"--allow-unsigned not supported if PACKAGE=PackageFullName");
        }
        wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageVolume> appDataVolume;
        RETURN_IF_FAILED(ToPackageVolume(appDataTarget, nullptr, packageManager9.get(), appDataVolume));
        RETURN_IF_FAILED(registerPackageOptions->put_AppDataVolume(appDataVolume.get()));
    }

    wil::com_ptr_nothrow<__FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_Windows__CManagement__CDeployment__CDeploymentProgress> deploymentOperation;
    if (packageFullName)
    {
        wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager2> packageManager2;
        RETURN_IF_FAILED(packageManager9.query_to(packageManager2.put()));
        HSTRING_HEADER packageFullNameHeader{};
        HSTRING packageFullNameHString{};
        RETURN_IF_FAILED(wil::to_hstring_reference(packageFullName, packageFullNameHeader, packageFullNameHString));
        RETURN_IF_FAILED(packageManager2->RegisterPackageByFullNameAsync(packageFullNameHString, dependenciesNames.get(), deploymentOptions, deploymentOperation.put()));
    }
    else if (packageFamilyName)
    {
        wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager5> packageManager5;
        RETURN_IF_FAILED(packageManager9.query_to(packageManager5.put()));
        HSTRING_HEADER packageFamilyNameHeader{};
        HSTRING packageFamilyNameHString{};
        RETURN_IF_FAILED(wil::to_hstring_reference(packageFamilyName, packageFamilyNameHeader, packageFamilyNameHString));
        RETURN_IF_FAILED(packageManager5->RegisterPackageByFamilyNameAndOptionalPackagesAsync(packageFamilyNameHString, dependenciesNames.get(), deploymentOptions, nullptr, nullptr, deploymentOperation.put()));
    }
    else
    {
        wil::com_ptr_nothrow<ABI::Windows::Foundation::Collections::IVector<ABI::Windows::Foundation::Uri*>> dependenciesUris;
        RETURN_IF_FAILED(registerPackageOptions->get_DependencyPackageUris(dependenciesUris.put()));
        for (std::uint32_t index = 0; index < dependenciesNames.size(); ++index)
        {
            auto dependency{ dependenciesNames[index] };
            wil::com_ptr_nothrow<ABI::Windows::Foundation::IUriRuntimeClass> uri;
            RETURN_IF_FAILED(wil::to_uri(::WindowsGetStringRawBuffer(dependency, nullptr), uri));
            RETURN_IF_FAILED(dependenciesUris->Append(uri.get()));
        }
        RETURN_IF_FAILED(packageManager9->RegisterPackageByUriAsync(packageUri.get(), registerPackageOptions.get(), deploymentOperation.put()));
    }
    PCWSTR errorText{};
    wil::unique_hstring errorTextHString{};
    HRESULT extendedError{};
    GUID activityId{};
    RETURN_IF_FAILED(MSIX::Deployment::GetResults(deploymentOperation.get(), errorText, errorTextHString, extendedError, activityId));
    wprintf(L"%ls is registered\n", packagePath ? packagePath : package);

    return S_OK;
}

HRESULT Command_Package_Remove(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Package_Remove };

    if (argc < 4)
    {
        Help(help_string);
    }

    PCWSTR package{ argv[3] };
    HelpIf(package, help_string);

    bool allUsers{};
    bool defer{};
    bool logo{ true };
    bool preserveApplicationData{};

    int argn{ 4 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (CompareStringOrdinal(arg, -1, L"--all-users", -1, FALSE) == CSTR_EQUAL)
        {
            allUsers = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--defer", -1, FALSE) == CSTR_EQUAL)
        {
            defer = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--preserve-application-data", -1, FALSE) == CSTR_EQUAL)
        {
            preserveApplicationData = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else
        {
            UnknownArgument(arg);
        }
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    if (logo)
    {
        ShowLogo();
    }

    PCWSTR packageFullName{};
    PCWSTR packageFamilyName{};
    wil::unique_cotaskmem_ptr<WCHAR[]> packageFullNameBuffer;
    wil::com_ptr_nothrow<ABI::Windows::Foundation::IUriRuntimeClass> packageUri;
    bool exists{};
    if (::VerifyPackageFullName(package) == ERROR_SUCCESS)
    {
        packageFullName = package;
    }
    else if (::VerifyPackageFamilyName(package) == ERROR_SUCCESS)
    {
        packageFamilyName = package;
    }
    else if (SUCCEEDED(wil::is_regular_file(package, exists)) && exists)
    {
        RETURN_IF_FAILED(MSIX::Packaging::Package::Reader::PackageToPackageFullName(package, packageFullNameBuffer));
        packageFullName = packageFullNameBuffer.get();
    }
    else if (SUCCEEDED(wil::to_uri(package, packageUri)))
    {
        bool isMsUup{};
        RETURN_IF_FAILED(IsMsUupProtocol(packageUri.get(), isMsUup));
        if (!isMsUup)
        {
            packageUri.reset();
        }
    }
    if (!packageFullName && !packageFamilyName && !packageUri)
    {
        UnknownArgument(package);
    }
    wprintf(L"Removing '%ls'...\n", packageFullName ? packageFullName : package);

    HSTRING_HEADER packageFullNameHeader{};
    HSTRING packageFullNameHString{};
    RETURN_IF_FAILED(wil::to_hstring_reference(packageFullName, packageFullNameHeader, packageFullNameHString));

    wil::com_ptr_nothrow<IInspectable> inspectable;
    RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_Management_Deployment_PackageManager));
    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager2> packageManager2;
    RETURN_IF_FAILED(inspectable.query_to(packageManager2.put()));

    ABI::Windows::Management::Deployment::RemovalOptions removalOptions{};
    WI_SetFlagIf(removalOptions, ABI::Windows::Management::Deployment::RemovalOptions_RemoveForAllUsers, allUsers);
    WI_SetFlagIf(removalOptions, ABI::Windows::Management::Deployment::RemovalOptions_DeferRemovalWhenPackagesAreInUse, defer);
    WI_SetFlagIf(removalOptions, ABI::Windows::Management::Deployment::RemovalOptions_PreserveApplicationData, preserveApplicationData);

    wil::com_ptr_nothrow<__FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_Windows__CManagement__CDeployment__CDeploymentProgress> deploymentOperation;
    RETURN_IF_FAILED(packageManager2->RemovePackageWithOptionsAsync(packageFullNameHString, removalOptions, deploymentOperation.put()));
    PCWSTR errorText{};
    wil::unique_hstring errorTextHString{};
    HRESULT extendedError{};
    GUID activityId{};
    RETURN_IF_FAILED(MSIX::Deployment::GetResults(deploymentOperation.get(), errorText, errorTextHString, extendedError, activityId));
    wprintf(L"'%ls' is removed\n", packageFullName);

    return S_OK;
}

HRESULT Command_Package_Stage(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Package_Stage };

    if (argc < 4)
    {
        Help(help_string);
    }

    PCWSTR package{ argv[3] };
    HelpIf(package, help_string);

    bool logo{ true };
    bool allowUnsigned{};
    bool developerMode{};
    PCWSTR externalLocation{};
    bool retainFilesOnFailure{};
    bool stageInPlace{};
    auto priority{ ABI::Windows::Management::Deployment::PackageOperationPriority_Normal };
    auto stub{ ABI::Windows::Management::Deployment::StubPackageOption_Default };
    PCWSTR target{};

    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IStagePackageOptions> stagePackageOptions;
    {
        wil::com_ptr_nothrow<IInspectable> inspectable;
        RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_Management_Deployment_StagePackageOptions));
        RETURN_IF_FAILED(inspectable.query_to(stagePackageOptions.put()));
    }
    wil::com_ptr_nothrow<ABI::Windows::Foundation::Collections::IVector<ABI::Windows::Foundation::Uri*>> dependencies;
    RETURN_IF_FAILED(stagePackageOptions->get_DependencyPackageUris(dependencies.put()));

    int argn{ 4 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (CompareStringOrdinal(arg, -1, L"--allow-unsigned", -1, FALSE) == CSTR_EQUAL)
        {
            allowUnsigned = true;
        }
        else if (wil::string_starts_with(arg, L"--dependency="))
        {
            PCWSTR dependency{ arg + (ARRAYSIZE(L"--dependency=") - 1) };
            wil::com_ptr_nothrow<ABI::Windows::Foundation::IUriRuntimeClass> uri;
            RETURN_IF_FAILED(wil::to_uri(dependency, uri));
            RETURN_IF_FAILED(dependencies->Append(uri.get()));
        }
        else if (CompareStringOrdinal(arg, -1, L"--developer-mode", -1, FALSE) == CSTR_EQUAL)
        {
            developerMode = true;
        }
        else if (wil::string_starts_with(arg, L"--external-location="))
        {
            externalLocation = arg + (ARRAYSIZE(L"--externalLocation=") - 1);
        }
        else if (CompareStringOrdinal(arg, -1, L"--priority=low", -1, FALSE) == CSTR_EQUAL)
        {
            priority = ABI::Windows::Management::Deployment::PackageOperationPriority_Low;
        }
        else if (CompareStringOrdinal(arg, -1, L"--priority=normal", -1, FALSE) == CSTR_EQUAL)
        {
            priority = ABI::Windows::Management::Deployment::PackageOperationPriority_Normal;
        }
        else if (CompareStringOrdinal(arg, -1, L"--priority=high", -1, FALSE) == CSTR_EQUAL)
        {
            priority = ABI::Windows::Management::Deployment::PackageOperationPriority_High;
        }
        else if (CompareStringOrdinal(arg, -1, L"--retain-files-on-failure", -1, FALSE) == CSTR_EQUAL)
        {
            retainFilesOnFailure = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--stage-in-place", -1, FALSE) == CSTR_EQUAL)
        {
            stageInPlace = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--stub=default", -1, FALSE) == CSTR_EQUAL)
        {
            stub = ABI::Windows::Management::Deployment::StubPackageOption_Default;
        }
        else if (CompareStringOrdinal(arg, -1, L"--stub=full", -1, FALSE) == CSTR_EQUAL)
        {
            stub = ABI::Windows::Management::Deployment::StubPackageOption_InstallFull;
        }
        else if (CompareStringOrdinal(arg, -1, L"--stub=stub", -1, FALSE) == CSTR_EQUAL)
        {
            stub = ABI::Windows::Management::Deployment::StubPackageOption_InstallStub;
        }
        else if (CompareStringOrdinal(arg, -1, L"--stub=preference", -1, FALSE) == CSTR_EQUAL)
        {
            stub = ABI::Windows::Management::Deployment::StubPackageOption_UsePreference;
        }
        else if (wil::string_starts_with(arg, L"--target="))
        {
            target = arg + (ARRAYSIZE(L"--target=") - 1);
        }
        else if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else
        {
            UnknownArgument(arg);
        }
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IStagePackageOptions3> stagePackageOptions3;
    if (priority != ABI::Windows::Management::Deployment::PackageOperationPriority_Normal)
    {
        const HRESULT hr{ stagePackageOptions.query_to(stagePackageOptions3.put()) };
        if (hr == E_NOTIMPL)
        {
            UnsupportedArgument(L"--priority=<PRIORITY> requires Windows 11 24H2 (build 26100) or newer");
        }
        else
        {
            RETURN_IF_FAILED(hr);
        }
    }

    if (logo)
    {
        ShowLogo();
    }

    wil::com_ptr_nothrow<ABI::Windows::Foundation::IUriRuntimeClass> packageUri;
    RETURN_IF_FAILED(wil::to_uri(package, packageUri));

    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager9> packageManager9;
    {
        wil::com_ptr_nothrow<IInspectable> inspectable;
        RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_Management_Deployment_PackageManager));
        RETURN_IF_FAILED(inspectable.query_to(packageManager9.put()));
    }

    if (allowUnsigned)
    {
        RETURN_IF_FAILED(stagePackageOptions->put_AllowUnsigned(true));
    }
    if (developerMode)
    {
        RETURN_IF_FAILED(stagePackageOptions->put_DeveloperMode(true));
    }
    if (externalLocation)
    {
        wil::com_ptr_nothrow<ABI::Windows::Foundation::IUriRuntimeClass> externalLocationUri;
        RETURN_IF_FAILED(wil::to_uri(package, externalLocationUri));
        RETURN_IF_FAILED(stagePackageOptions->put_ExternalLocationUri(externalLocationUri.get()));
    }
    if (stageInPlace)
    {
        RETURN_IF_FAILED(stagePackageOptions->put_StageInPlace(true));
    }
    if (stub != ABI::Windows::Management::Deployment::StubPackageOption_Default)
    {
        RETURN_IF_FAILED(stagePackageOptions->put_StubPackageOption(stub));
    }
    if (target)
    {
        wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageVolume> targetVolume;
        RETURN_IF_FAILED(ToPackageVolume(target, nullptr, packageManager9.get(), targetVolume));
        RETURN_IF_FAILED(stagePackageOptions->put_TargetVolume(targetVolume.get()));
    }
    if (priority != ABI::Windows::Management::Deployment::PackageOperationPriority_Normal)
    {
        RETURN_IF_FAILED(stagePackageOptions3->put_PackageOperationPriority(priority));
    }

    wil::com_ptr_nothrow<__FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_Windows__CManagement__CDeployment__CDeploymentProgress> deploymentOperation;
    RETURN_IF_FAILED(packageManager9->StagePackageByUriAsync(packageUri.get(), stagePackageOptions.get(), deploymentOperation.put()));
    PCWSTR errorText{};
    wil::unique_hstring errorTextHString{};
    HRESULT extendedError{};
    GUID activityId{};
    RETURN_IF_FAILED(MSIX::Deployment::GetResults(deploymentOperation.get(), errorText, errorTextHString, extendedError, activityId));
    wprintf(L"'%ls' is staged\n", package);

    return S_OK;
}

HRESULT ToPackageStatusToModify(PCWSTR string, ABI::Windows::Management::Deployment::PackageStatus& status)
{
    status = ABI::Windows::Management::Deployment::PackageStatus_OK;

    RETURN_HR_IF_NULL(E_INVALIDARG, string);

    for (PCWSTR s = string; *s != L'\0';)
    {
        if (wil::string_starts_with(s, L"disabled"))
        {
            WI_SetFlag(status, ABI::Windows::Management::Deployment::PackageStatus_Disabled);
            s += ARRAYSIZE(L"disabled") - 1;
        }
        else if (wil::string_starts_with(s, L"licenseissue"))
        {
            WI_SetFlag(status, ABI::Windows::Management::Deployment::PackageStatus_LicenseIssue);
            s += ARRAYSIZE(L"licenseissue") - 1;
        }
        else if (wil::string_starts_with(s, L"modified"))
        {
            WI_SetFlag(status, ABI::Windows::Management::Deployment::PackageStatus_Modified);
            s += ARRAYSIZE(L"modified") - 1;
        }
        else if (wil::string_starts_with(s, L"tampered"))
        {
            WI_SetFlag(status, ABI::Windows::Management::Deployment::PackageStatus_Tampered);
            s += ARRAYSIZE(L"tampered") - 1;
        }
        else
        {
            UnknownArgument(string);
        }
        if (*s)
        {
            if (*s++ != L',')
            {
                UnknownArgument(string);
            }
        }
    }
    return S_OK;
}

HRESULT ClearOrSetPackageStatus(PCWSTR packageFullName, ABI::Windows::Management::Deployment::PackageStatus packageStatus, bool setStatus)
{
    HSTRING_HEADER packageFullNameHeader{};
    HSTRING packageFullNameHString{};
    RETURN_IF_FAILED(wil::to_hstring_reference(packageFullName, packageFullNameHeader, packageFullNameHString));

    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager3> packageManager3;
    {
        wil::com_ptr_nothrow<IInspectable> inspectable;
        RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_Management_Deployment_PackageManager));
        RETURN_IF_FAILED(inspectable.query_to(packageManager3.put()));
    }

    if (setStatus)
    {
        RETURN_IF_FAILED(packageManager3->SetPackageStatus(packageFullNameHString, packageStatus));
    }
    else
    {
        RETURN_IF_FAILED(packageManager3->ClearPackageStatus(packageFullNameHString, packageStatus));
    }
    return S_OK;
}

HRESULT ClearPackageStatus(PCWSTR packageFullName, ABI::Windows::Management::Deployment::PackageStatus packageStatus)
{
    RETURN_IF_FAILED(ClearOrSetPackageStatus(packageFullName, packageStatus, false));
    return S_OK;
}

HRESULT SetPackageStatus(PCWSTR packageFullName, ABI::Windows::Management::Deployment::PackageStatus packageStatus)
{
    RETURN_IF_FAILED(ClearOrSetPackageStatus(packageFullName, packageStatus, true));
    return S_OK;
}

HRESULT Command_Package_Status_Clear(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Package_Status_Clear };

    if (argc < 6)
    {
        Help(help_string);
    }

    PCWSTR package{ argv[4] };
    HelpIf(package, help_string);
    PCWSTR status{ argv[5] };
    HelpIf(status, help_string);

    bool logo{ true };

    int argn{ 6 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else
        {
            UnknownArgument(arg);
        }
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    auto packageStatus{ ABI::Windows::Management::Deployment::PackageStatus_OK };
    RETURN_IF_FAILED(ToPackageStatusToModify(status, packageStatus));

    if (logo)
    {
        ShowLogo();
    }

    PCWSTR packageFullName{};
    wil::unique_cotaskmem_ptr<WCHAR[]> packageFullNameBuffer;
    if (::VerifyPackageFullName(package) == ERROR_SUCCESS)
    {
        packageFullName = package;
    }
    else if (IsPackageFileOrUri(package))
    {
        RETURN_IF_FAILED(MSIX::Packaging::Package::Reader::PackageToPackageFullName(package, packageFullNameBuffer));
        packageFullName = packageFullNameBuffer.get();
    }
    else
    {
        UnknownArgument(package);
    }
    RETURN_IF_FAILED(ClearPackageStatus(packageFullName, packageStatus));
    wprintf(L"Package '%ls' cleared status %ls\n", packageFullName, status);
    return S_OK;
}

HRESULT Command_Package_Status_Set(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Package_Status_Set };

    if (argc < 6)
    {
        Help(help_string);
    }

    PCWSTR package{ argv[4] };
    HelpIf(package, help_string);
    PCWSTR status{ argv[5] };
    HelpIf(status, help_string);

    bool logo{ true };

    int argn{ 6 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else
        {
            UnknownArgument(arg);
        }
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    auto packageStatus{ ABI::Windows::Management::Deployment::PackageStatus_OK };
    RETURN_IF_FAILED(ToPackageStatusToModify(status, packageStatus));

    if (logo)
    {
        ShowLogo();
    }

    HSTRING_HEADER packageFullNameHeader{};
    HSTRING packageFullNameHString{};
    RETURN_IF_FAILED(wil::to_hstring_reference(package, packageFullNameHeader, packageFullNameHString));

    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager3> packageManager3;
    {
        wil::com_ptr_nothrow<IInspectable> inspectable;
        RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_Management_Deployment_PackageManager));
        RETURN_IF_FAILED(inspectable.query_to(packageManager3.put()));
    }

    PCWSTR packageFullName{};
    wil::unique_cotaskmem_ptr<WCHAR[]> packageFullNameBuffer;
    if (::VerifyPackageFullName(package) == ERROR_SUCCESS)
    {
        packageFullName = package;
    }
    else if (IsPackageFileOrUri(package))
    {
        RETURN_IF_FAILED(MSIX::Packaging::Package::Reader::PackageToPackageFullName(package, packageFullNameBuffer));
        packageFullName = packageFullNameBuffer.get();
    }
    else
    {
        UnknownArgument(package);
    }
    RETURN_IF_FAILED(SetPackageStatus(packageFullName, packageStatus));
    wprintf(L"Package '%ls' set status %ls\n", packageFullName, status);
    return S_OK;
}

HRESULT Command_Package_Status(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Package_Status };

    if (argc < 4)
    {
        Help(help_string);
    }

    PCWSTR command{ argv[3] };
    if (CompareStringOrdinal(command, -1, L"clear", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Package_Status_Clear(argc, argv));
    }
    else if (CompareStringOrdinal(command, -1, L"set", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Package_Status_Set(argc, argv));
    }
    else
    {
        Help(help_string);
    }
    return S_OK;
}

HRESULT Command_Package_Verify(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Package_Verify };

    if (argc < 4)
    {
        Help(help_string);
    }

    PCWSTR packageFullName{ argv[3] };
    HelpIf(packageFullName, help_string);

    bool logo{ true };

    int argn{ 4 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else
        {
            UnknownArgument(arg);
        }
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    if (logo)
    {
        ShowLogo();
    }

    HSTRING_HEADER packageFullNameHeader{};
    HSTRING packageFullNameHString{};
    RETURN_IF_FAILED(wil::to_hstring_reference(packageFullName, packageFullNameHeader, packageFullNameHString));

    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager> packageManager;
    {
        wil::com_ptr_nothrow<IInspectable> inspectable;
        RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_Management_Deployment_PackageManager));
        RETURN_IF_FAILED(inspectable.query_to(packageManager.put()));
    }

    wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackage4> package4;
    {
        wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackage> package;
        RETURN_IF_FAILED(packageManager->FindPackageByPackageFullName(packageFullNameHString, package.put()));
        RETURN_IF_FAILED(package.query_to(package4.put()));
    }
    wil::com_ptr_nothrow<ABI::Windows::Foundation::__FIAsyncOperation_1_boolean_t> operation;
    RETURN_IF_FAILED(package4->VerifyContentIntegrityAsync(operation.put()));
    boolean verified{};
    RETURN_IF_FAILED(wil::wait_for_completion_nothrow(operation.get(), &verified));
    wprintf(L"Package '%ls' integrity is%ls modified\n", packageFullName, verified ? L" NOT" : L"");
    return verified ? S_OK : S_FALSE;
}

HRESULT Command_Package(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Package };

    if (argc < 3)
    {
        Help(help_string);
    }

    PCWSTR command{ argv[2] };
    if (CompareStringOrdinal(command, -1, L"add", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Package_Add(argc, argv));
    }
    else if (CompareStringOrdinal(command, -1, L"identity", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Package_Identity(argc, argv));
    }
    else if (CompareStringOrdinal(command, -1, L"list", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Package_List(argc, argv));
    }
    else if (CompareStringOrdinal(command, -1, L"move", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Package_Move(argc, argv));
    }
    else if (CompareStringOrdinal(command, -1, L"register", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Package_Register(argc, argv));
    }
    else if (CompareStringOrdinal(command, -1, L"remove", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Package_Remove(argc, argv));
    }
    else if (CompareStringOrdinal(command, -1, L"stage", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Package_Stage(argc, argv));
    }
    else if (CompareStringOrdinal(command, -1, L"status", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Package_Status(argc, argv));
    }
    else if (CompareStringOrdinal(command, -1, L"verify", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Package_Verify(argc, argv));
    }
    else
    {
        Help(help_string);
    }
    return S_OK;
}

HRESULT Command_Provision_Add(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Provision_Add };

    if (argc < 4)
    {
        Help(help_string);
    }

    PCWSTR packageFamilyName{ argv[3] };
    HelpIf(packageFamilyName, help_string);

    bool deferRegistration{ true };
    bool logo{ true };

    int argn{ 4 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (CompareStringOrdinal(arg, -1, L"--defer-registration", -1, FALSE) == CSTR_EQUAL)
        {
            deferRegistration = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else
        {
            UnknownArgument(arg);
        }
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageAllUserProvisioningOptions> packageAllUserProvisioningOptions;
    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageAllUserProvisioningOptions2> packageAllUserProvisioningOptions2;
    if (deferRegistration)
    {
        wil::com_ptr_nothrow<IInspectable> inspectable;
        HRESULT hr{ ActivateInstance(inspectable, RuntimeClass_Windows_Management_Deployment_PackageAllUserProvisioningOptions) };
        if (SUCCEEDED(hr))
        {
            if (SUCCEEDED(hr = inspectable.query_to(packageAllUserProvisioningOptions.put())))
            {
                hr = inspectable.query_to(packageAllUserProvisioningOptions2.put());
            }
        }
        if (hr == E_NOTIMPL)
        {
            UnsupportedArgument(L"--defer requires Windows 11 24H2 (build 26100) or newer");
        }
        else
        {
            RETURN_IF_FAILED(hr);
        }
    }

    if (logo)
    {
        ShowLogo();
    }

    HSTRING_HEADER packageFamilyNameHeader{};
    HSTRING packageFamilyNameHString{};
    RETURN_IF_FAILED(wil::to_hstring_reference(packageFamilyName, packageFamilyNameHeader, packageFamilyNameHString));

    wil::com_ptr_nothrow<__FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_Windows__CManagement__CDeployment__CDeploymentProgress> deploymentOperation;
    if (deferRegistration)
    {
        RETURN_IF_FAILED(packageAllUserProvisioningOptions2->put_DeferAutomaticRegistration(true));
        wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager10> packageManager10;
        {
            wil::com_ptr_nothrow<IInspectable> inspectable;
            RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_Management_Deployment_PackageManager));
            RETURN_IF_FAILED(inspectable.query_to(packageManager10.put()));
        }
        RETURN_IF_FAILED(packageManager10->ProvisionPackageForAllUsersWithOptionsAsync(packageFamilyNameHString, packageAllUserProvisioningOptions.get(), deploymentOperation.put()));
    }
    else
    {
        wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager6> packageManager6;
        {
            wil::com_ptr_nothrow<IInspectable> inspectable;
            RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_Management_Deployment_PackageManager));
            RETURN_IF_FAILED(inspectable.query_to(packageManager6.put()));
        }
        RETURN_IF_FAILED(packageManager6->ProvisionPackageForAllUsersAsync(packageFamilyNameHString, deploymentOperation.put()));
    }
    PCWSTR errorText{};
    wil::unique_hstring errorTextHString{};
    HRESULT extendedError{};
    GUID activityId{};
    RETURN_IF_FAILED(MSIX::Deployment::GetResults(deploymentOperation.get(), errorText, errorTextHString, extendedError, activityId));
    wprintf(L"Package family '%ls' is provisioned\n", packageFamilyName);

    return S_OK;
}

HRESULT Command_Provision_List(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Provision_List };

    enum class PackageDisplayFormat { PackageFamilyName = 0, Full = 1 };

    bool logo{ true };
    PackageDisplayFormat format{};
    PCWSTR glob{};
    UINT64 max_version{ UINT64_MAX };
    UINT64 min_version{};
    bool summary{ true };
    bool timeZoneIsLocal{ true };

    int argn{ 3 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (CompareStringOrdinal(arg, -1, L"--format=full", -1, FALSE) == CSTR_EQUAL)
        {
            format = PackageDisplayFormat::Full;
        }
        else if (CompareStringOrdinal(arg, -1, L"--format=packagefamilyname", -1, FALSE) == CSTR_EQUAL)
        {
            format = PackageDisplayFormat::PackageFamilyName;
        }
        else if (wil::string_starts_with(arg, L"--glob="))
        {
            glob = arg + (ARRAYSIZE(L"--glob=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--max-version="))
        {
            if (FAILED(ToMaxVersion(arg + (ARRAYSIZE(L"--max-version=") - 1), max_version)))
            {
                UnknownArgument(arg);
            }
        }
        else if (wil::string_starts_with(arg, L"--min-version="))
        {
            if (FAILED(ToVersion(arg + (ARRAYSIZE(L"--min-version=") - 1), min_version)))
            {
                UnknownArgument(arg);
            }
        }
        else if (CompareStringOrdinal(arg, -1, L"--timezone=local", -1, FALSE) == CSTR_EQUAL)
        {
            timeZoneIsLocal = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--timezone=utc", -1, FALSE) == CSTR_EQUAL)
        {
            timeZoneIsLocal = false;
        }
        else if (CompareStringOrdinal(arg, -1, L"--no-summary", -1, FALSE) == CSTR_EQUAL)
        {
            summary = false;
        }
        else if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else
        {
            UnknownArgument(arg);
        }
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    if (logo)
    {
        ShowLogo();
    }

    std::uint32_t countDisplayed{};

    wil::com_ptr_nothrow<ABI::Windows::Foundation::Collections::IVector<ABI::Windows::ApplicationModel::Package*>> packages;
    {
        wil::com_ptr_nothrow<IInspectable> inspectable;
        RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_Management_Deployment_PackageManager));
        wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager9> packageManager9;
        RETURN_IF_FAILED(inspectable.query_to(packageManager9.put()));
        RETURN_IF_FAILED(packageManager9->FindProvisionedPackages(packages.put()));
    }
    std::uint32_t packagesCount{};
    RETURN_IF_FAILED(packages->get_Size(&packagesCount));
    for (std::uint32_t index = 0; index < packagesCount; ++index)
    {
        wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackage> package;
        RETURN_IF_FAILED(packages->GetAt(index, package.put()));
        wil::com_ptr_nothrow<ABI::Windows::ApplicationModel::IPackageId> packageId;
        RETURN_IF_FAILED(package->get_Id(packageId.put()));
        wil::unique_hstring packageFamilyName;
        RETURN_IF_FAILED(packageId->get_FamilyName(wil::out_param(packageFamilyName)));
        PCWSTR familyName{ WindowsGetStringRawBuffer(packageFamilyName.get(), nullptr) };
        if (glob)
        {
            bool match{};
            RETURN_IF_FAILED(wil::glob(familyName, glob, match));
            if (!match)
            {
                continue;
            }
        }
        if ((max_version != UINT64_MAX) || (min_version != 0))
        {
            ABI::Windows::ApplicationModel::PackageVersion packageVersion{};
            RETURN_IF_FAILED(packageId->get_Version(&packageVersion));
            const auto version{ ToVersion(packageVersion) };
            if ((version < min_version) || (version > max_version))
            {
                continue;
            }
        }

        ++countDisplayed;

        if (format == PackageDisplayFormat::Full)
        {
            wprintf(L"#%u\n", countDisplayed);
            PackageX packageX;
            RETURN_IF_FAILED(PackageX::Make(package.get(), packageX));
            PrintPackage(packageX, packageId.get(), timeZoneIsLocal);
            wprintf(L"\n");
        }
        else
        {
            wprintf(L"%ls\n", familyName);
        }
    }

    if (summary)
    {
        wprintf(L"%u package%ls\n", countDisplayed, countDisplayed == 1 ? L"" : L"s");
    }

    return S_OK;
}

HRESULT Command_Provision_Remove(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Provision_Remove };

    if (argc < 4)
    {
        Help(help_string);
    }

    PCWSTR packageFamilyName{ argv[3] };
    HelpIf(packageFamilyName, help_string);

    bool logo{ true };

    int argn{ 4 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else
        {
            UnknownArgument(arg);
        }
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    if (logo)
    {
        ShowLogo();
    }

    HSTRING_HEADER packageFamilyNameHeader{};
    HSTRING packageFamilyNameHString{};
    RETURN_IF_FAILED(wil::to_hstring_reference(packageFamilyName, packageFamilyNameHeader, packageFamilyNameHString));

    wil::com_ptr_nothrow<__FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_Windows__CManagement__CDeployment__CDeploymentProgress> deploymentOperation;
    {
        wil::com_ptr_nothrow<IInspectable> inspectable;
        RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_Management_Deployment_PackageManager));
        wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager8> packageManager8;
        RETURN_IF_FAILED(inspectable.query_to(packageManager8.put()));
        RETURN_IF_FAILED(packageManager8->DeprovisionPackageForAllUsersAsync(packageFamilyNameHString, deploymentOperation.put()));
    }
    PCWSTR errorText{};
    wil::unique_hstring errorTextHString{};
    HRESULT extendedError{};
    GUID activityId{};
    RETURN_IF_FAILED(MSIX::Deployment::GetResults(deploymentOperation.get(), errorText, errorTextHString, extendedError, activityId));
    wprintf(L"Package family '%ls' is deprovisioned\n", packageFamilyName);

    return S_OK;
}

HRESULT Command_Provision(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Provision };

    if (argc < 3)
    {
        Help(help_string);
    }

    PCWSTR command{ argv[2] };
    if (CompareStringOrdinal(command, -1, L"add", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Provision_Add(argc, argv));
    }
    else if (CompareStringOrdinal(command, -1, L"list", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Provision_List(argc, argv));
    }
    else if (CompareStringOrdinal(command, -1, L"remove", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Provision_Remove(argc, argv));
    }
    else
    {
        Help(help_string);
    }
    return S_OK;
}

enum class ShortcutTargetType
{
    Unknown = 0,
    File,
    ApplicationUserModelId,
    URL,
};


HRESULT Command_Shortcut_Add(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Shortcut_Add };

    if (argc < 5)
    {
        Help(help_string);
    }

    bool logo{ true };
    PCWSTR file{ argv[3] };
    HelpIf(file, help_string);
    PCWSTR target{ argv[4] };
    HelpIf(target, help_string);

    PCWSTR arguments{};
    PCWSTR description{};
    wil::unique_cotaskmem_string iconPathBuffer;
    PCWSTR iconPath{};
    int iconIndex{};
    bool runAsAdministrator{};
    int showCommand{};
    auto targetType{ ShortcutTargetType::Unknown };
    PCWSTR workingDirectory{};

    int argn{ 5 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (wil::string_starts_with(arg, L"--arguments="))
        {
            arguments = arg + (ARRAYSIZE(L"--arguments=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--description="))
        {
            description = arg + (ARRAYSIZE(L"--description=") - 1);
        }
        else if (wil::string_starts_with(arg, L"--icon="))
        {
            iconPath = arg + (ARRAYSIZE(L"--icon=") - 1);
            PCWSTR delimiter{ wcsrchr(iconPath, L',') };
            if (delimiter)
            {
                for (PCWSTR p = delimiter + 1; *delimiter; ++delimiter)
                {
                    const auto c{ *p };
                    if ((c < L'0') || (L'9' < c))
                    {
                        UnknownArgument(arg);
                    }
                    iconIndex = iconIndex * 10 + static_cast<int>(c - L'0');
                }
                iconPathBuffer = wil::make_cotaskmem_string_nothrow(iconPath, delimiter - iconPath);
                RETURN_IF_NULL_ALLOC(iconPathBuffer);
                iconPath = iconPathBuffer.get();
            }
        }
        else if (CompareStringOrdinal(arg, -1, L"--run-as-administrator", -1, FALSE) == CSTR_EQUAL)
        {
            runAsAdministrator = true;
        }
        else if (CompareStringOrdinal(arg, -1, L"--show=min", -1, FALSE) == CSTR_EQUAL)
        {
            showCommand = SW_SHOWMINNOACTIVE;
        }
        else if (CompareStringOrdinal(arg, -1, L"--show=max", -1, FALSE) == CSTR_EQUAL)
        {
            showCommand = SW_SHOWMAXIMIZED;
        }
        else if (CompareStringOrdinal(arg, -1, L"--show=normal", -1, FALSE) == CSTR_EQUAL)
        {
            showCommand = SW_SHOWNORMAL;
        }
        else if (CompareStringOrdinal(arg, -1, L"--target=file", -1, FALSE) == CSTR_EQUAL)
        {
            targetType = ShortcutTargetType::File;
        }
        else if (CompareStringOrdinal(arg, -1, L"--target=app", -1, FALSE) == CSTR_EQUAL)
        {
            targetType = ShortcutTargetType::ApplicationUserModelId;
        }
        else if (CompareStringOrdinal(arg, -1, L"--target=url", -1, FALSE) == CSTR_EQUAL)
        {
            targetType = ShortcutTargetType::URL;
        }
        else if (wil::string_starts_with(arg, L"--working-directory="))
        {
            workingDirectory = arg + (ARRAYSIZE(L"--working-directory=") - 1);
        }
        else if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else
        {
            UnknownArgument(arg);
        }
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    if (targetType == ShortcutTargetType::Unknown)
    {
        if (wil::string_ends_with(file, L".url", true))
        {
            targetType = ShortcutTargetType::URL;
        }
        else if (::VerifyApplicationUserModelId(target) == ERROR_SUCCESS)
        {
            targetType = ShortcutTargetType::ApplicationUserModelId;
        }
        else
        {
            targetType = ShortcutTargetType::File;
        }
    }
    else if (targetType == ShortcutTargetType::ApplicationUserModelId)
    {
        if (::VerifyApplicationUserModelId(target) != ERROR_SUCCESS)
        {
            UnknownArgument(target);
        }
    }

    if (targetType == ShortcutTargetType::URL)
    {
        if (arguments || description || runAsAdministrator || showCommand || workingDirectory)
        {
            Help(help_string);
        }
    }

    if (logo)
    {
        ShowLogo();
    }

    wil::com_ptr_nothrow<IPersistFile> persistFile;
    if (targetType == ShortcutTargetType::URL)
    {
        wil::com_ptr_nothrow<IUniformResourceLocatorW> url;
        RETURN_IF_FAILED(CoCreateInstance(CLSID_InternetShortcut, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&url)));

        if (iconPath)
        {
            wil::com_ptr_nothrow<IPropertySetStorage> propertySetStorage;
            RETURN_IF_FAILED(url.query_to(&propertySetStorage));
            wil::com_ptr_nothrow<IPropertyStorage> propertyStorage;
            HRESULT hr = propertySetStorage->Open(FMTID_Intshcut, STGM_READWRITE | STGM_SHARE_EXCLUSIVE, &propertyStorage);
            if (hr == STG_E_FILENOTFOUND)
            {
                RETURN_IF_FAILED(propertySetStorage->Create(FMTID_Intshcut, nullptr, PROPSETFLAG_DEFAULT,
                                                        STGM_READWRITE | STGM_SHARE_EXCLUSIVE, &propertyStorage));
            }
            else
            {
                RETURN_IF_FAILED(hr);
            }

            PROPSPEC propertySpec[2]{};
            PROPVARIANT propertyVariant[2]{};
            ULONG propertyCount{};
            if (iconPath)
            {
                propertySpec[propertyCount].ulKind = PRSPEC_PROPID;
                propertySpec[propertyCount].propid = PID_IS_ICONFILE;
                propertyVariant[propertyCount].vt = VT_LPWSTR;
                propertyVariant[propertyCount].pwszVal = const_cast<PWSTR>(iconPath);
                ++propertyCount;
            }
            if (iconIndex)
            {
                propertySpec[propertyCount].ulKind = PRSPEC_PROPID;
                propertySpec[propertyCount].propid = PID_IS_ICONINDEX;
                propertyVariant[propertyCount].vt = VT_I4;
                propertyVariant[propertyCount].lVal = iconIndex;
                ++propertyCount;
            }
            RETURN_IF_FAILED(propertyStorage->WriteMultiple(propertyCount, propertySpec, propertyVariant, 0));
            RETURN_IF_FAILED(propertyStorage->Commit(STGC_DEFAULT));
        }

        RETURN_IF_FAILED(url.query_to(&persistFile));
    }
    else
    {
        wil::com_ptr_nothrow<IShellLinkW> shellLink;
        RETURN_IF_FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&shellLink)));

        if (targetType == ShortcutTargetType::ApplicationUserModelId)
        {
            wil::unique_cotaskmem_string parseName;
            RETURN_IF_FAILED(wil::str_printf_nothrow(parseName, L"shell:AppsFolder\\%ls", target));

            wil::unique_cotaskmem_ptr<ITEMIDLIST_ABSOLUTE> pidl;
            RETURN_IF_FAILED(SHParseDisplayName(parseName.get(), nullptr, wil::out_param(pidl), 0, nullptr));
            RETURN_IF_FAILED(shellLink->SetIDList(pidl.get()));

            wil::com_ptr_nothrow<IPropertyStore> propertyStore;
            RETURN_IF_FAILED(shellLink.query_to(&propertyStore));
            RETURN_IF_FAILED(wil::set_property_store_value(propertyStore, PKEY_AppUserModel_ID, target));
            RETURN_IF_FAILED(propertyStore->Commit());
        }
        else
        {
            RETURN_IF_FAILED(shellLink->SetPath(target));
        }

        if (arguments)
        {
            RETURN_IF_FAILED(shellLink->SetArguments(arguments));
        }
        if (description)
        {
            RETURN_IF_FAILED(shellLink->SetDescription(description));
        }
        if (iconPath)
        {
            RETURN_IF_FAILED(shellLink->SetIconLocation(iconPath, iconIndex));
        }
        if (showCommand)
        {
            RETURN_IF_FAILED(shellLink->SetShowCmd(showCommand));
        }
        if (workingDirectory)
        {
            RETURN_IF_FAILED(shellLink->SetWorkingDirectory(workingDirectory));
        }

        if (runAsAdministrator)
        {
            wil::com_ptr_nothrow<IShellLinkDataList> dataList;
            RETURN_IF_FAILED(shellLink.query_to(&dataList));
            DWORD flags{};
            RETURN_IF_FAILED(dataList->GetFlags(&flags));
            flags |= SLDF_RUNAS_USER;
            RETURN_IF_FAILED(dataList->SetFlags(flags));
        }

        RETURN_IF_FAILED(shellLink.query_to(&persistFile));
    }
    RETURN_IF_FAILED(persistFile->Save(file, TRUE));
    wprintf(L"Shortcut '%ls' is created\n", file);

    return S_OK;
}

HRESULT Command_Shortcut(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Shortcut };

    if (argc < 3)
    {
        Help(help_string);
    }

    PCWSTR command{ argv[2] };
    if (CompareStringOrdinal(command, -1, L"add", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Shortcut_Add(argc, argv));
    }
    else
    {
        Help(help_string);
    }
    return S_OK;
}

HRESULT Command_Tool_PropertySheet_Install(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Tool_PropertySheet_Install };

    if (argc < 4)
    {
        Help(help_string);
    }

    bool confirm{};
    bool logo{ true };
    PCWSTR path{};

    int argn{ 4 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (CompareStringOrdinal(arg, -1, L"--confirm", -1, FALSE) == CSTR_EQUAL)
        {
            confirm = true;
        }
        else if (wil::string_starts_with(arg, L"--path="))
        {
            path = arg + (ARRAYSIZE(L"--path=") - 1);
        }
        else if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else
        {
            UnknownArgument(arg);
        }
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    if (!confirm)
    {
        Help(help_string);
    }

    if (logo)
    {
        ShowLogo();
    }

    wil::unique_process_heap_string filename;
    PCWSTR dllFilename{};
    if (path)
    {
        dllFilename = path;
    }
    else
    {
        wil::unique_process_heap_string exePath;
        RETURN_IF_FAILED(wil::exe_path(exePath));
        RETURN_IF_FAILED(wil::str_printf_nothrow(filename, L"%ls\\MSIXPropertySheet.dll", exePath.get()));
        dllFilename = filename.get();
    }
    wil::unique_hmodule dll{ ::LoadLibraryExW(dllFilename, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH) };
    RETURN_LAST_ERROR_IF_NULL_MSG(dll, "%ls", dllFilename);
    auto* function{ ::GetProcAddress(dll.get(), "DllRegisterServer") };
    auto dllRegisterServer{ reinterpret_cast<HRESULT(__stdcall*)(void)>(function) };
    RETURN_IF_FAILED(dllRegisterServer());
    wprintf(L"MSIX property sheet DLL '%ls' is installed\n", dllFilename);

    return S_OK;
}

HRESULT Command_Tool_PropertySheet_List(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Tool_PropertySheet_List };

    if (argc < 4)
    {
        Help(help_string);
    }

    bool logo{ true };

    int argn{ 4 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else
        {
            UnknownArgument(arg);
        }
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    if (logo)
    {
        ShowLogo();
    }

    // {8B6E4D93-1364-4bb9-BA15-5FC64B56BFB4}
    constexpr GUID CLSID_MSIXPropertySheet{ 0x8b6e4d93, 0x1364, 0x4bb9, { 0xba, 0x15, 0x5f, 0xc6, 0x4b, 0x56, 0xbf, 0xb4 } };

    wchar_t clsidAsString[39]{}; // GUID string is always 39 chars including null terminator
    RETURN_HR_IF(E_UNEXPECTED, StringFromGUID2(CLSID_MSIXPropertySheet, clsidAsString, ARRAYSIZE(clsidAsString)) == 0);

    {
        wil::unique_cotaskmem_string subkey;
        RETURN_IF_FAILED(wil::str_printf_nothrow(subkey, L"Software\\Classes\\CLSID\\%s", clsidAsString));

        wil::unique_hkey regkeyClsid;
        RETURN_IF_FAILED(wil::reg::try_open_unique_key_nothrow(HKEY_LOCAL_MACHINE, subkey.get(), regkeyClsid, wil::reg::key_access::read));
        if (!regkeyClsid)
        {
            wprintf(L"MSIX property sheet extension is not installed\n");
            return S_FALSE;
        }
        wil::unique_hkey regkeyInprocServer32;
        RETURN_IF_FAILED(wil::reg::try_open_unique_key_nothrow(regkeyClsid.get(), L"InprocServer32", regkeyInprocServer32, wil::reg::key_access::read));
        wil::unique_cotaskmem_string filename;
        if (regkeyInprocServer32)
        {
            RETURN_IF_FAILED(wil::reg::get_value_string_nothrow(regkeyInprocServer32.get(), nullptr, filename));
        }
        wprintf(L"MSIX property sheet extension '%ls' is installed\n", filename ? filename.get() : L"<null>");
    }
    {
        wprintf(L"Supported File Types:\n");
        PCWSTR fileTypes[]{ L".appx", L".appxbundle", L".msix", L".msixbundle" };
        for (PCWSTR fileType : fileTypes)
        {
            wil::unique_cotaskmem_string subkey;
            RETURN_IF_FAILED(wil::str_printf_nothrow(subkey, L"Software\\Classes\\SystemFileAssociations\\%s\\shellex\\PropertySheetHandlers\\MSIXPropertySheet", fileType));
            wil::unique_hkey regkey;
            RETURN_IF_FAILED_MSG(wil::reg::try_open_unique_key_nothrow(HKEY_LOCAL_MACHINE, subkey.get(), regkey, wil::reg::key_access::read), "%ls", subkey.get());
            bool isEnabled{};
            if (regkey)
            {
                wil::unique_cotaskmem_string installedClsidAsString;
                RETURN_IF_FAILED(wil::reg::get_value_string_nothrow(regkey.get(), nullptr, installedClsidAsString));
                isEnabled = (CompareStringOrdinal(installedClsidAsString.get(), -1, clsidAsString, -1, TRUE) == CSTR_EQUAL);
            }
            PrintValue(4, -26, fileType, S_OK, isEnabled);
        }
    }

    return S_OK;
}

HRESULT Command_Tool_PropertySheet_Uninstall(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Tool_PropertySheet_Uninstall };

    if (argc < 4)
    {
        Help(help_string);
    }

    bool confirm{};
    bool logo{ true };
    PCWSTR path{};

    int argn{ 4 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (CompareStringOrdinal(arg, -1, L"--confirm", -1, FALSE) == CSTR_EQUAL)
        {
            confirm = true;
        }
        else if (wil::string_starts_with(arg, L"--path="))
        {
            path = arg + (ARRAYSIZE(L"--path=") - 1);
        }
        else if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else
        {
            UnknownArgument(arg);
        }
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    if (!confirm)
    {
        Help(help_string);
    }

    if (logo)
    {
        ShowLogo();
    }

    wil::unique_process_heap_string filename;
    PCWSTR dllFilename{};
    if (path)
    {
        dllFilename = path;
    }
    else
    {
        wil::unique_process_heap_string exePath;
        RETURN_IF_FAILED(wil::exe_path(exePath));
        RETURN_IF_FAILED(wil::str_printf_nothrow(filename, L"%ls\\MSIXPropertySheet.dll", exePath.get()));
        dllFilename = filename.get();
    }
    wil::unique_hmodule dll{ ::LoadLibraryExW(dllFilename, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH) };
    RETURN_LAST_ERROR_IF_NULL_MSG(dll, "%ls", dllFilename);
    auto* function{ ::GetProcAddress(dll.get(), "DllUnregisterServer") };
    auto dllUnregisterServer{ reinterpret_cast<HRESULT(__stdcall*)(void)>(function) };
    RETURN_IF_FAILED(dllUnregisterServer());
    wprintf(L"MSIX property sheet DLL '%ls' is uninstalled\n", dllFilename);

    return S_OK;
}

HRESULT Command_Tool_PropertySheet(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Tool_PropertySheet };

    if (argc < 4)
    {
        Help(help_string);
    }

    PCWSTR command{ argv[3] };
    if (CompareStringOrdinal(command, -1, L"install", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Tool_PropertySheet_Install(argc, argv));
    }
    else if (CompareStringOrdinal(command, -1, L"list", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Tool_PropertySheet_List(argc, argv));
    }
    else if (CompareStringOrdinal(command, -1, L"uninstall", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Tool_PropertySheet_Uninstall(argc, argv));
    }
    else
    {
        Help(help_string);
    }
    return S_OK;
}

HRESULT Command_Tool(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Tool };

    if (argc < 3)
    {
        Help(help_string);
    }

    PCWSTR command{ argv[2] };
    if (CompareStringOrdinal(command, -1, L"propertysheet", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Tool_PropertySheet(argc, argv));
    }
    else
    {
        Help(help_string);
    }
    return S_OK;
}

HRESULT Command_Version(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Version };

    if (argc < 2)
    {
        Help(help_string);
    }

    bool logo{ true };

    int argn{ 2 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else
        {
            UnknownArgument(arg);
        }
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    if (logo)
    {
        ShowLogo();
    }

    std::uint16_t major{};
    std::uint16_t minor{};
    std::uint16_t build{};
    std::uint16_t patch{};
    RETURN_IF_FAILED(wil::get_exe_version(major, minor, build, patch));
    if (patch == 0)
    {
        wprintf(L"%hu.%hu.%hu\n", major, minor, build);
    }
    else
    {
        wprintf(L"%hu.%hu.%hu.%hu\n", major, minor, build, patch);
    }
    return S_OK;
}

void PrintVolumeValue(PCWSTR key, HRESULT hr, PCWSTR value)
{
    if (FAILED(hr))
    {
        PrintKeyValueError(key, hr);
    }
    else
    {
        wprintf(L"%-30ls : %ls\n", key, value);
    }
}

void PrintVolumeValue(PCWSTR key, HRESULT hr, const wil::unique_hstring& value)
{
    if (FAILED(hr))
    {
        PrintKeyValueError(key, hr);
    }
    else
    {
        PrintVolumeValue(key, hr, WindowsGetStringRawBuffer(value.get(), nullptr));
    }
}

void PrintVolumeValue(PCWSTR key, HRESULT hr, const boolean& value)
{
    if (FAILED(hr))
    {
        PrintKeyValueError(key, hr);
    }
    else
    {
        wprintf(L"%-30ls : %ls\n", key, value ? L"Yes" : L"No");
    }
}

constexpr PCWSTR ToDriveTypeString(UINT driveType)
{
    constexpr PCWSTR driveTypes[]{ L"Unknown", L"No volume mounted at path", L"Removable", L"Fixed", L"Remote", L"CD-ROM", L"RAM disk" };
    return driveType < ARRAYSIZE(driveTypes) ? driveTypes[driveType] : L"???";
}

void PrintVolume(wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageVolume>& volume)
{
    if (!volume)
    {
        return;
    }

    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageVolume2> volume2;
    const HRESULT hrVolume2{ LOG_IF_FAILED(volume.query_to(volume2.put())) };

    wil::unique_hstring string;
    HRESULT hr{ LOG_IF_FAILED(volume->get_PackageStorePath(wil::out_param(string))) };
    PrintValue(0, -30, L"Path", hr, string);
    boolean isOffline{};
    HRESULT hrIsOffline{ LOG_IF_FAILED(volume->get_IsOffline(&isOffline)) };
    if (FAILED(hrIsOffline))
    {
        PrintKeyValueError(4, -26, L"AvailableSpace", hrIsOffline);
    }
    else if (isOffline)
    {
        PrintValue(4, -26, L"AvailableSpace", L"--Offline--");
    }
    else if (FAILED(hrVolume2))
    {
        PrintKeyValueError(4, -26, L"AvailableSpace", hrVolume2);
    }
    else
    {
        std::uint64_t availableSpace{};
        wil::com_ptr_nothrow<ABI::Windows::Foundation::__FIAsyncOperation_1_UINT64_t> operation;
        hr = LOG_IF_FAILED(volume2->GetAvailableSpaceAsync(operation.put()));
        if (SUCCEEDED(hr))
        {
            hr = LOG_IF_FAILED(wil::wait_for_completion_nothrow(operation.get(), &availableSpace));
        }
        if (FAILED(hr))
        {
            PrintKeyValueError(4, -26, L"AvailableSpace", hr);
        }
        else
        {
            PCWSTR units{};
            const std::uint64_t kb{ 1024 };
            const std::uint64_t mb{ kb * 1024 };
            const std::uint64_t gb{ mb * 1024 };
            const std::uint64_t tb{ gb * 1024 };
            if (availableSpace > tb)
            {
                availableSpace /= tb;
                units = L"TB";
            }
            else if (availableSpace > gb)
            {
                availableSpace /= gb;
                units = L"GB";
            }
            else if (availableSpace > mb)
            {
                availableSpace /= mb;
                units = L"MB";
            }
            else if (availableSpace > kb)
            {
                availableSpace /= kb;
                units = L"KB";
            }
            else
            {
                units = L"bytes";
            }
            wprintf(L"    %-26ls : %llu %ls\n", L"AvailableSpace", availableSpace, units);
        }
    }
    if (FAILED(hrIsOffline))
    {
        PrintKeyValueError(4, -26, L"DriveType", hrIsOffline);
        PrintKeyValueError(4, -26, L"FileSystem", hrIsOffline);
    }
    else if (isOffline)
    {
        PrintValue(4, -26, L"DriveType", L"--Offline--");
        PrintValue(4, -26, L"FileSystem", L"--Offline--");
    }
    else
    {
        PCWSTR path{ WindowsGetStringRawBuffer(string.get(), nullptr) };
        WCHAR volumeName[]{ path[0], L':', L'\\', L'\0' };
        PrintValue(4, -26, L"DriveType", ToDriveTypeString(::GetDriveTypeW(volumeName)));
        WCHAR fileSystemName[MAX_PATH + 1]{};
        DWORD fileSystemNameSize{ ARRAYSIZE(fileSystemName) };
        if (!LOG_IF_WIN32_BOOL_FALSE_MSG(::GetVolumeInformation(volumeName, nullptr, 0, nullptr, nullptr, nullptr, fileSystemName, fileSystemNameSize), "%ls", volumeName))
        {
            hr = HRESULT_FROM_WIN32(GetLastError());
        }
        PrintValue(4, -26, L"FileSystem", hr, fileSystemName);
    }
    hr = LOG_IF_FAILED(volume->get_MountPoint(wil::out_param(string)));
    PrintValue(4, -26, L"MountPoint", hr, string);
    hr = LOG_IF_FAILED(volume->get_Name(wil::out_param(string)));
    PrintValue(4, -26, L"Name", hr, string);
    PrintValue(4, -26, L"State", hrIsOffline, isOffline ? L"Offline" : L"Online");
    boolean boolean{};
    hr = LOG_IF_FAILED(volume2->get_IsFullTrustPackageSupported(&boolean));
    PrintValue(4, -26, L"SupportsFullTrustPackages", hr, boolean);
    hr = LOG_IF_FAILED(volume->get_SupportsHardLinks(&boolean));
    PrintValue(4, -26, L"SupportsHardLinks", hr, boolean);
    hr = LOG_IF_FAILED(volume->get_IsSystemVolume(&boolean));
    PrintValue(4, -26, L"SystemVolume", hr, boolean);
}

HRESULT Command_Volume_Add(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Volume_Add };

    if (argc < 4)
    {
        Help(help_string);
    }

    PCWSTR path{ argv[3] };
    HelpIf(path, help_string);

    bool logo{ true };

    int argn{ 4 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else
        {
            UnknownArgument(arg);
        }
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    if (logo)
    {
        ShowLogo();
    }

    HSTRING_HEADER pathHeader{};
    HSTRING pathHString{};
    RETURN_IF_FAILED(wil::to_hstring_reference(path, pathHeader, pathHString));

    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager3> packageManager3;
    {
        wil::com_ptr_nothrow<IInspectable> inspectable;
        RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_Management_Deployment_PackageManager));
        RETURN_IF_FAILED(inspectable.query_to(packageManager3.put()));
    }

    wil::com_ptr_nothrow<__FIAsyncOperation_1_Windows__CManagement__CDeployment__CPackageVolume> operation;
    RETURN_IF_FAILED(packageManager3->AddPackageVolumeAsync(pathHString, operation.put()));
    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageVolume> volume;
    RETURN_IF_FAILED(wil::wait_for_completion_nothrow(operation.get(), wil::out_param(volume)));

    PCWSTR packageStorePathAlreadyExistsOnDriveButPathDiffers{};
    wil::unique_hstring packageStorePathHString;
    HRESULT hr{ LOG_IF_FAILED(volume->get_PackageStorePath(wil::out_param(packageStorePathHString))) };
    if (SUCCEEDED(hr))
    {
        packageStorePathAlreadyExistsOnDriveButPathDiffers = WindowsGetStringRawBuffer(packageStorePathHString.get(), nullptr);
        if (CompareStringOrdinal(packageStorePathAlreadyExistsOnDriveButPathDiffers, -1, path, -1, TRUE) == CSTR_EQUAL)
        {
            packageStorePathAlreadyExistsOnDriveButPathDiffers = nullptr;
        }
    }
    if (packageStorePathAlreadyExistsOnDriveButPathDiffers)
    {
        wprintf(L"PackageVolume already exists at '%ls'\n", packageStorePathAlreadyExistsOnDriveButPathDiffers);
    }
    else
    {
        wprintf(L"PackageVolume '%ls' is added\n", path);
    }
    PrintVolume(volume);
    return packageStorePathAlreadyExistsOnDriveButPathDiffers ? S_OK : S_FALSE;
}

HRESULT Command_Volume_List(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Volume_List };

    enum class PackageDisplayFormat { Full = 0, PackageFullName = 1, PackageFamilyName = 2 };

    bool logo{ true };
    bool summary{ true };

    int argn{ 3 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (CompareStringOrdinal(arg, -1, L"--no-summary", -1, FALSE) == CSTR_EQUAL)
        {
            summary = false;
        }
        else if (CompareStringOrdinal(arg, -1, L"--", -1, FALSE) == CSTR_EQUAL)
        {
            ++argn;
            break;
        }
        else if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else if (arg[0] != L'-')
        {
            break;
        }
        else
        {
            UnknownArgument(argv[argn]);
        }
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    if (logo)
    {
        ShowLogo();
    }

    std::uint32_t countDisplayed{};

    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager3> packageManager3;
    {
        wil::com_ptr_nothrow<IInspectable> inspectable;
        RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_Management_Deployment_PackageManager));
        RETURN_IF_FAILED(inspectable.query_to(packageManager3.put()));
    }

    wil::com_ptr_nothrow<ABI::Windows::Foundation::Collections::IIterable<ABI::Windows::Management::Deployment::PackageVolume*>> volumes;
    RETURN_IF_FAILED(packageManager3->FindPackageVolumes(&volumes));
    if (volumes)
    {
        wil::com_ptr_nothrow<ABI::Windows::Foundation::Collections::IIterator<ABI::Windows::Management::Deployment::PackageVolume*>> volumesIterator;
        RETURN_IF_FAILED(volumes->First(&volumesIterator));
        if (volumesIterator)
        {
            boolean hasCurrent{};
            RETURN_IF_FAILED(volumesIterator->get_HasCurrent(&hasCurrent));
            while (hasCurrent)
            {
                wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageVolume> volume;
                RETURN_IF_FAILED(volumesIterator->get_Current(&volume));
                wprintf(L"#%u\n", countDisplayed);
                PrintVolume(volume);
                ++countDisplayed;
                if (FAILED_LOG(volumesIterator->MoveNext(&hasCurrent)))
                {
                    break;
                }
            }
        }
    }

    if (summary)
    {
        wprintf(L"%u volume%ls\n", countDisplayed, countDisplayed == 1 ? L"" : L"s");
    }

    return S_OK;
}

HRESULT Command_Volume_Default_Get(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Volume_Default_Get };

    if (argc < 4)
    {
        Help(help_string);
    }

    bool logo{ true };

    int argn{ 4 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else
        {
            UnknownArgument(arg);
        }
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    if (logo)
    {
        ShowLogo();
    }

    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager3> packageManager3;
    {
        wil::com_ptr_nothrow<IInspectable> inspectable;
        RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_Management_Deployment_PackageManager));
        RETURN_IF_FAILED(inspectable.query_to(packageManager3.put()));
    }

    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageVolume> packageVolume;
    RETURN_IF_FAILED(packageManager3->GetDefaultPackageVolume(wil::out_param(packageVolume)));
    PrintVolume(packageVolume);
    return S_OK;
}
HRESULT Command_Volume_Default_Set(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Volume_Default_Set };

    if (argc < 5)
    {
        Help(help_string);
    }

    PCWSTR volumeNameOrPath{ argv[4] };
    HelpIf(volumeNameOrPath, help_string);

    bool logo{ true };

    int argn{ 5 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else
        {
            UnknownArgument(arg);
        }
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    if (logo)
    {
        ShowLogo();
    }

    HSTRING_HEADER volumeNameOrPathHeader{};
    HSTRING volumeNameOrPathHString{};
    RETURN_IF_FAILED(wil::to_hstring_reference(volumeNameOrPath, volumeNameOrPathHeader, volumeNameOrPathHString));

    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager3> packageManager3;
    {
        wil::com_ptr_nothrow<IInspectable> inspectable;
        RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_Management_Deployment_PackageManager));
        RETURN_IF_FAILED(inspectable.query_to(packageManager3.put()));
    }

    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageVolume> volume;
    wil::unique_hstring volumePathHString;
    RETURN_IF_FAILED(ToPackageVolume(volumeNameOrPath, volumeNameOrPath, packageManager3.get(), volume, volumePathHString));
    PrintVolume(volume);
    RETURN_IF_FAILED(packageManager3->SetDefaultPackageVolume(volume.get()));
    PCWSTR packageStorePath{ WindowsGetStringRawBuffer(volumePathHString.get(), nullptr) };
    wprintf(L"PackageVolume '%ls' is the default\n", packageStorePath);
    return S_OK;
}

HRESULT Command_Volume_Default(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Volume_Default };

    if (argc < 4)
    {
        Help(help_string);
    }

    PCWSTR command{ argv[3] };
    if (CompareStringOrdinal(command, -1, L"get", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Volume_Default_Get(argc, argv));
    }
    else if (CompareStringOrdinal(command, -1, L"set", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Volume_Default_Set(argc, argv));
    }
    else
    {
        Help(help_string);
    }
    return S_OK;
}

HRESULT SetPackageVolumeOfflineOrOnline(PCWSTR volumeNameOrPath, bool online)
{
    HSTRING_HEADER volumeNameOrPathHeader{};
    HSTRING volumeNameOrPathHString{};
    RETURN_IF_FAILED(wil::to_hstring_reference(volumeNameOrPath, volumeNameOrPathHeader, volumeNameOrPathHString));

    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager3> packageManager3;
    {
        wil::com_ptr_nothrow<IInspectable> inspectable;
        RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_Management_Deployment_PackageManager));
        RETURN_IF_FAILED(inspectable.query_to(packageManager3.put()));
    }

    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageVolume> volume;
    wil::unique_hstring volumePathHString;
    RETURN_IF_FAILED(ToPackageVolume(volumeNameOrPath, volumeNameOrPath, packageManager3.get(), volume, volumePathHString));
    PrintVolume(volume);
    wil::com_ptr_nothrow<__FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_Windows__CManagement__CDeployment__CDeploymentProgress> deploymentOperation;
    if (online)
    {
        RETURN_IF_FAILED(packageManager3->SetPackageVolumeOnlineAsync(volume.get(), deploymentOperation.put()));
    }
    else
    {
        RETURN_IF_FAILED(packageManager3->SetPackageVolumeOfflineAsync(volume.get(), deploymentOperation.put()));
    }
    PCWSTR errorText{};
    wil::unique_hstring errorTextHString{};
    HRESULT extendedError{};
    GUID activityId{};
    RETURN_IF_FAILED(MSIX::Deployment::GetResults(deploymentOperation.get(), errorText, errorTextHString, extendedError, activityId));
    PCWSTR packageStorePath{ WindowsGetStringRawBuffer(volumePathHString.get(), nullptr) };
    wprintf(L"PackageVolume '%ls' is %ls\n", packageStorePath, online ? L"online" : L"offline");
    return S_OK;
}

HRESULT SetPackageVolumeOffline(PCWSTR volumeNameOrPath)
{
    RETURN_IF_FAILED(SetPackageVolumeOfflineOrOnline(volumeNameOrPath, false));
    return S_OK;
}

HRESULT SetPackageVolumeOnline(PCWSTR volumeNameOrPath)
{
    RETURN_IF_FAILED(SetPackageVolumeOfflineOrOnline(volumeNameOrPath, true));
    return S_OK;
}

HRESULT Command_Volume_Offline(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Volume_Offline };

    if (argc < 4)
    {
        Help(help_string);
    }

    PCWSTR volumeNameOrPath{ argv[3] };
    HelpIf(volumeNameOrPath, help_string);

    bool logo{ true };

    int argn{ 4 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else
        {
            UnknownArgument(arg);
        }
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    if (logo)
    {
        ShowLogo();
    }

    RETURN_IF_FAILED(SetPackageVolumeOffline(volumeNameOrPath));
    return S_OK;
}

HRESULT Command_Volume_Online(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Volume_Online };

    if (argc < 4)
    {
        Help(help_string);
    }

    PCWSTR volumeNameOrPath{ argv[3] };
    HelpIf(volumeNameOrPath, help_string);

    bool logo{ true };

    int argn{ 4 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else
        {
            UnknownArgument(arg);
        }
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    if (logo)
    {
        ShowLogo();
    }

    RETURN_IF_FAILED(SetPackageVolumeOnline(volumeNameOrPath));
    return S_OK;
}

HRESULT Command_Volume_Remove(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Volume_Remove };

    if (argc < 4)
    {
        Help(help_string);
    }

    PCWSTR volumeNameOrPath{ argv[3] };
    HelpIf(volumeNameOrPath, help_string);

    bool logo{ true };

    int argn{ 4 };
    for (; argn < argc; ++argn)
    {
        PCWSTR arg{ argv[argn] };
        HelpIf(arg, help_string);
        if (CompareStringOrdinal(arg, -1, L"--benchmark", -1, FALSE) == CSTR_EQUAL)
        {
            g_benchmark = true;
        }
        else if ((CompareStringOrdinal(arg, -1, L"-nologo", -1, FALSE) == CSTR_EQUAL) ||
                 (CompareStringOrdinal(arg, -1, L"--no-logo", -1, FALSE) == CSTR_EQUAL))
        {
            logo = false;
        }
        else
        {
            UnknownArgument(arg);
        }
    }
    if (argn < argc)
    {
        UnknownArgument(argv[argn]);
    }

    if (logo)
    {
        ShowLogo();
    }

    HSTRING_HEADER volumeNameOrPathHeader{};
    HSTRING volumeNameOrPathHString{};
    RETURN_IF_FAILED(wil::to_hstring_reference(volumeNameOrPath, volumeNameOrPathHeader, volumeNameOrPathHString));

    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageManager3> packageManager3;
    {
        wil::com_ptr_nothrow<IInspectable> inspectable;
        RETURN_IF_FAILED(ActivateInstance(inspectable, RuntimeClass_Windows_Management_Deployment_PackageManager));
        RETURN_IF_FAILED(inspectable.query_to(packageManager3.put()));
    }

    wil::com_ptr_nothrow<ABI::Windows::Management::Deployment::IPackageVolume> volume;
    wil::unique_hstring volumePathHString;
    RETURN_IF_FAILED(ToPackageVolume(volumeNameOrPath, volumeNameOrPath, packageManager3.get(), volume, volumePathHString));
    PrintVolume(volume);
    wil::com_ptr_nothrow<__FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_Windows__CManagement__CDeployment__CDeploymentProgress> deploymentOperation;
    RETURN_IF_FAILED(packageManager3->RemovePackageVolumeAsync(volume.get(), deploymentOperation.put()));
    PCWSTR errorText{};
    wil::unique_hstring errorTextHString{};
    HRESULT extendedError{};
    GUID activityId{};
    RETURN_IF_FAILED(MSIX::Deployment::GetResults(deploymentOperation.get(), errorText, errorTextHString, extendedError, activityId));
    PCWSTR packageStorePath{ WindowsGetStringRawBuffer(volumePathHString.get(), nullptr) };
    wprintf(L"PackageVolume '%ls' is removed\n", packageStorePath);
    return S_OK;
}

HRESULT Command_Volume(int argc, wchar_t* argv[])
{
    constexpr auto help_string{ help_Command_Volume };

    if (argc < 3)
    {
        Help(help_string);
    }

    PCWSTR command{ argv[2] };
    if (CompareStringOrdinal(command, -1, L"add", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Volume_Add(argc, argv));
    }
    else if (CompareStringOrdinal(command, -1, L"default", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Volume_Default(argc, argv));
    }
    else if (CompareStringOrdinal(command, -1, L"list", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Volume_List(argc, argv));
    }
    else if (CompareStringOrdinal(command, -1, L"offline", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Volume_Offline(argc, argv));
    }
    else if (CompareStringOrdinal(command, -1, L"online", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Volume_Online(argc, argv));
    }
    else if (CompareStringOrdinal(command, -1, L"remove", -1, FALSE) == CSTR_EQUAL)
    {
        RETURN_IF_FAILED(Command_Volume_Remove(argc, argv));
    }
    else
    {
        Help(help_string);
    }
    return S_OK;
}

HRESULT MessageOnError(HRESULT hr)
{
    if (FAILED(hr))
    {
        wil::unique_hlocal_string message{ wil::format_message_nothrow(hr) };
        wprintf(L"Error 0x%08X: %ls", hr, message.get());
    }
    return hr;
}

int Main(int argc, wchar_t* argv[])
{
    auto com_init{ wil::CoInitializeEx_failfast() };

    if (argc < 2)
    {
        Help();
    }

    // Parse the command line
    int argn{ 1 };
    PCWSTR arg{ argv[argn] };
    HelpIf(arg);

    if (CompareStringOrdinal(arg, -1, L"app", -1, FALSE) == CSTR_EQUAL)
    {
        return MessageOnError(Command_App(argc, argv));
    }
    else if (CompareStringOrdinal(arg, -1, L"certificate", -1, FALSE) == CSTR_EQUAL)
    {
        return MessageOnError(Command_Certificate(argc, argv));
    }
    else if (CompareStringOrdinal(arg, -1, L"extension", -1, FALSE) == CSTR_EQUAL)
    {
        return MessageOnError(Command_Extension(argc, argv));
    }
    else if (CompareStringOrdinal(arg, -1, L"file", -1, FALSE) == CSTR_EQUAL)
    {
        return MessageOnError(Command_File(argc, argv));
    }
    else if (CompareStringOrdinal(arg, -1, L"help", -1, FALSE) == CSTR_EQUAL)
    {
        return MessageOnError(Command_Help(argc, argv));
    }
    else if (CompareStringOrdinal(arg, -1, L"package", -1, FALSE) == CSTR_EQUAL)
    {
        return MessageOnError(Command_Package(argc, argv));
    }
    else if (CompareStringOrdinal(arg, -1, L"provision", -1, FALSE) == CSTR_EQUAL)
    {
        return MessageOnError(Command_Provision(argc, argv));
    }
    else if (CompareStringOrdinal(arg, -1, L"shortcut", -1, FALSE) == CSTR_EQUAL)
    {
        return MessageOnError(Command_Shortcut(argc, argv));
    }
    else if (CompareStringOrdinal(arg, -1, L"tool", -1, FALSE) == CSTR_EQUAL)
    {
        return MessageOnError(Command_Tool(argc, argv));
    }
    else if (CompareStringOrdinal(arg, -1, L"version", -1, FALSE) == CSTR_EQUAL)
    {
        return MessageOnError(Command_Version(argc, argv));
    }
    else if (CompareStringOrdinal(arg, -1, L"volume", -1, FALSE) == CSTR_EQUAL)
    {
        return MessageOnError(Command_Volume(argc, argv));
    }
    else
    {
        Help();
    }
}

int wmain(int argc, wchar_t* argv[])
{
    LARGE_INTEGER benchmarkFrequency{};
    const HRESULT hrBenchmarkFrequency{ LOG_IF_WIN32_BOOL_FALSE(::QueryPerformanceFrequency(&benchmarkFrequency)) };
    LARGE_INTEGER benchmarkStart{};
    const HRESULT hrBenchmarkStart{ LOG_IF_WIN32_BOOL_FALSE(::QueryPerformanceCounter(&benchmarkStart)) };

    const auto exitCode{ Main(argc, argv) };

    LARGE_INTEGER benchmarkStop{};
    const HRESULT hrBenchmarkStop{ LOG_IF_WIN32_BOOL_FALSE(::QueryPerformanceCounter(&benchmarkStop)) };

    if (g_benchmark)
    {
        if (FAILED_LOG(hrBenchmarkFrequency))
        {
            wprintf(L"BENCHMARK: ***ERROR 0x%08X\n", hrBenchmarkFrequency);
        }
        else if (FAILED_LOG(hrBenchmarkStart))
        {
            wprintf(L"BENCHMARK: ***ERROR 0x%08X\n", hrBenchmarkStart);
        }
        else if (FAILED_LOG(hrBenchmarkStop))
        {
            wprintf(L"BENCHMARK: ***ERROR 0x%08X\n", hrBenchmarkStop);
        }
        else
        {
            const auto elapsedTicks{ benchmarkStop.QuadPart - benchmarkStart.QuadPart };
            const auto remainingTicks{ elapsedTicks % benchmarkFrequency.QuadPart };
            const auto microseconds{ remainingTicks * 1'000'000 / benchmarkFrequency.QuadPart };
            const auto seconds{ elapsedTicks / benchmarkFrequency.QuadPart };
            const auto minutes{ seconds / 60 };
            const auto hours{ minutes / 24 };
            wprintf(L"\nElapsed: %lld:%lld:%lld.%06lld seconds\n", hours, minutes % 60, seconds % 60, microseconds);
        }
    }

    return exitCode;
}
