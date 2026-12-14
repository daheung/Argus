#pragma once

#include "Core/Public/Misc/Defines.h"
#include "Agent/Public/Misc/Defines.h"

#pragma comment(lib, "Ole32.lib")

class GuidUtil
{
public:
    NODISCARD static FORCEINLINE GUID Create()
    {
        GUID Guid{};
        if (FAILED(CoCreateGuid(&Guid)))
        {
            throw std::runtime_error("GUID creation failed");
        }

        return Guid;
    }

    NODISCARD static FORCEINLINE std::wstring ToString(const GUID& guid)
    {
        wchar_t Buffer[39]{};
        if (StringFromGUID2(guid, Buffer, 39) == 0)
        {
            throw std::runtime_error("GUID conversion failed");
        }

        return std::wstring(Buffer);
    }

    NODISCARD static FORCEINLINE GUID FromString(const std::wstring& str)
    {
        GUID Guid{};
        if (FAILED(CLSIDFromString(str.c_str(), &Guid)))
        {
            throw std::invalid_argument("Invalid GUID");
        }

        return Guid;
    }

    NODISCARD static FORCEINLINE bool Equals(const GUID& a, const GUID& b)
    {
        return IsEqualGUID(a, b);
    }

    NODISCARD static FORCEINLINE bool IsEmpty(const GUID& guid)
    {
        return IsEqualGUID(guid, GUID{});
    }
};