#include "Agent/Private/Logging/AgentLog.h"
#include "Agent/Private/Notify/ImageThreadEvents.h"

namespace Argus::Agent
{
	void LogThreadNotify(const DeviceControl::FThreadNotifyRecord& Record)
	{
		auto* Binary = FReplyLogBatch::GetBinary();
		if (!Binary)
		{
			return;
		}
		const FThreadLogRecord Event{Record.ProcessId, Record.ThreadId};
		switch (Record.NotifyType)
		{
		case Notify::EThreadNotifyType::Created:
			Binary->Append(ELogEventType::ThreadCreate, Record.CreatedAt, Event);
			break;
		case Notify::EThreadNotifyType::Exited:
			Binary->Append(ELogEventType::ThreadExit, Record.ExitedAt, Event);
			break;
		default:
			Log(stderr, 0, "WARN", "thread.unknown_notification", "type=%u", static_cast<unsigned>(Record.NotifyType));
			break;
		}
	}

	void LogImageNotify(const DeviceControl::FImageNotifySlot& Slot)
	{
		auto* Binary = FReplyLogBatch::GetBinary();
		if (!Binary)
		{
			return;
		}
		const auto& Record = Slot.Record;
		FImageLoadLogRecord Event{};
		Event.ProcessId = Record.ProcessId;
		Event.ImageSize = Record.ImageSize;
		Event.ImageBaseAddress = Record.ImageBaseAddress;
		const uint32 Bytes = Record.ImageFileNameBytes;
		if (Bytes > sizeof(Slot.ImageFileName) || Bytes % sizeof(wchar_t) != 0)
		{
			// Keep the fixed fields, but never copy a malformed string into the batch.
			Log(stderr, 0, "WARN", "image.invalid_name_length", "bytes=%u", Bytes);
			Binary->Append(ELogEventType::ImageLoad, Record.LoadedAt, Event);
			return;
		}
		Binary->Append(ELogEventType::ImageLoad, Record.LoadedAt, Event,
			{{Event.Image, Slot.ImageFileName, Bytes}});
	}
}
