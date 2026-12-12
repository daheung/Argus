#pragma once

#include "Core/Public/Misc/Types.h"
#include "Core/Public/Misc/Defines.h"
#include "Core/Public/Math/MathFwd.h"
#include "Core/Public/Templates/Template.h"

#include <fltKernel.h>
#include <ntifs.h>
#include <wdm.h>
#include <wdmsec.h>
#include <dontuse.h>
#include <ntimage.h>


#include "Core/Public/Memory/Memory.h"

#define MAJOR_VERSION 0x01
#define MINOR_VERSION 0x06
#define PATCH_VERSION 0x00

#if !defined(NDEBUG)
	#define DEBUG
	#define _DEBUG
#endif
