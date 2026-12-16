#pragma once

#include <ntifs.h>

namespace Argus::KernelLogging
{
	enum class ELogVerbosity : UCHAR
	{
		Fatal, Error, Warning, Display, Log, Verbose, VeryVerbose
	};

	template<ELogVerbosity Default, ELogVerbosity Maximum>
	struct TLogCategory
	{
		static_assert(Default <= Maximum);
		static constexpr ELogVerbosity CompileTimeLimit = Maximum;

		const char* const Name;
		volatile LONG Threshold = static_cast<LONG>(Default);

		bool IsEnabled(ELogVerbosity Level) const noexcept
		{
			return Level <= Maximum && static_cast<LONG>(Level) <= ReadNoFence(&Threshold);
		}

		void SetVerbosity(ELogVerbosity Level) noexcept
		{
			InterlockedExchange(&Threshold, static_cast<LONG>(Level <= Maximum ? Level : Maximum));
		}
	};

	void Write(const char* Category, ELogVerbosity Level, _Printf_format_string_ const char* Format, ...) noexcept;
}

#define ARGUS_LOG_CATEGORY_TYPE(Default, Maximum) \
	::Argus::KernelLogging::TLogCategory<::Argus::KernelLogging::ELogVerbosity::Default, \
		::Argus::KernelLogging::ELogVerbosity::Maximum>

#define ARGUS_DECLARE_LOG_CATEGORY_EXTERN(Category, Default, Maximum) \
	extern ARGUS_LOG_CATEGORY_TYPE(Default, Maximum) Category
#define ARGUS_DEFINE_LOG_CATEGORY(Category) decltype(Category) Category{ #Category }
#define ARGUS_DEFINE_LOG_CATEGORY_STATIC(Category, Default, Maximum) \
	static ARGUS_LOG_CATEGORY_TYPE(Default, Maximum) Category{ #Category }

// Use literal formats without a trailing newline. Disabled calls do not evaluate their arguments.
#define ARGUS_LOG(Category, Verbosity, Format, ...) \
	do { \
		constexpr auto ArgusLogLevel = ::Argus::KernelLogging::ELogVerbosity::Verbosity; \
		if constexpr (ArgusLogLevel <= decltype(Category)::CompileTimeLimit) \
		{ \
			if ((Category).IsEnabled(ArgusLogLevel)) \
			{ \
				::Argus::KernelLogging::Write((Category).Name, ArgusLogLevel, Format "\n", ##__VA_ARGS__); \
			} \
		} \
	} while (0)

ARGUS_DECLARE_LOG_CATEGORY_EXTERN(LogDriver		  , Log, VeryVerbose);
ARGUS_DECLARE_LOG_CATEGORY_EXTERN(LogWIntl		  , Log, VeryVerbose);
ARGUS_DECLARE_LOG_CATEGORY_EXTERN(LogMinifilter	  , Log, VeryVerbose);
ARGUS_DECLARE_LOG_CATEGORY_EXTERN(LogVolume		  , Log, VeryVerbose);
ARGUS_DECLARE_LOG_CATEGORY_EXTERN(LogProcess	  , Log, VeryVerbose);
ARGUS_DECLARE_LOG_CATEGORY_EXTERN(LogObject		  , Log, VeryVerbose);
ARGUS_DECLARE_LOG_CATEGORY_EXTERN(LogImage		  , Log, VeryVerbose);
ARGUS_DECLARE_LOG_CATEGORY_EXTERN(LogFile		  , Log, VeryVerbose);
ARGUS_DECLARE_LOG_CATEGORY_EXTERN(LogSecurity	  , Log, VeryVerbose);
ARGUS_DECLARE_LOG_CATEGORY_EXTERN(LogQueue		  , Log, VeryVerbose);
ARGUS_DECLARE_LOG_CATEGORY_EXTERN(LogPerformance  , Log, VeryVerbose);
ARGUS_DECLARE_LOG_CATEGORY_EXTERN(LogDeviceControl, Log, VeryVerbose);
