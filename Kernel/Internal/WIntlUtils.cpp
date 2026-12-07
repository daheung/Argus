#include "WIntlUtils.h"

namespace Argus::WIntl
{
NTSTATUS ImageNtHeader(PVOID InBase, ULONG64 InSize, UWIntlImageNtHeaders* OutHeaders)
{
    NTSTATUS Status = RtlImageNtHeaderEx(0, InBase, InSize, &OutHeaders->Headers);
    if (!NT_SUCCESS(Status))
    {
        OutHeaders->Headers = NULL;
        return Status;
    }

    ULONG64 Size;
    Size  = PtrOffset(InBase, OutHeaders->Headers);
    Size += RTL_SIZEOF_THROUGH_FIELD(IMAGE_NT_HEADERS, FileHeader);
    Size += OutHeaders->Headers->FileHeader.SizeOfOptionalHeader;

    if (Size > InSize)
    {
        OutHeaders->Headers = NULL;
        return STATUS_INVALID_IMAGE_FORMAT;
    }

    return STATUS_SUCCESS;
}
}