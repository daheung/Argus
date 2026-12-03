#pragma once

#include <fltKernel.h>

class FWriteOperation
{
public:
	static FLT_PREOP_CALLBACK_STATUS FLTAPI OnPreOperationCallback(PFLT_CALLBACK_DATA Data,
		PCFLT_RELATED_OBJECTS Objects, PVOID* CompletionContext);

	static FLT_POSTOP_CALLBACK_STATUS FLTAPI OnPostOperationCallback(PFLT_CALLBACK_DATA Data,
		PCFLT_RELATED_OBJECTS Objects, PVOID CompletionContext, FLT_POST_OPERATION_FLAGS Flags);
};
