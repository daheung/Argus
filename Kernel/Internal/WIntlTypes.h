#pragma once

#include "Kernel/Internal/Native/NtPlatform.h"
#include "Kernel/Public/Containers/KrnlStringView.h"

struct FWIntlDynamicModuleDescriptor
{
    USHORT Class;
    UNICODE_STRING Name;
    //FStringView Name;
    BOOLEAN Valid;
    USHORT Machine;
    ULONG TimeDateStamp;
    ULONG SizeOfImage;
};

union UWIntlImageNtHeaders
{
    PIMAGE_NT_HEADERS Headers;
    PIMAGE_NT_HEADERS32 Headers32;
    PIMAGE_NT_HEADERS64 Headers64;
};
