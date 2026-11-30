//==============================================================================
//
//  OvenMediaEngine
//
//  Copyright (c) 2026 AirenSoft. All rights reserved.
//
//==============================================================================
#pragma once

#include <base/info/application.h>
#include <base/info/dump.h>
#include <base/ovlibrary/ovlibrary.h>

class DumpsWebhook
{
public:
	enum class Event
	{
		Started,
		Stopped
	};

	static void Notify(const info::Application &application_info,
					   const ov::String &stream_name,
					   PublisherType publisher_type,
					   Event event,
					   const std::shared_ptr<const info::Dump> &dump,
					   bool success = true);

	static ov::String MakeMessageBody(const info::VHostAppName &vhost_app_name,
									  const ov::String &stream_name,
									  PublisherType publisher_type,
									  Event event,
									  const std::shared_ptr<const info::Dump> &dump,
									  bool success);

private:
	static const char *StringFromEvent(Event event);
	static const char *StringFromPublisher(PublisherType publisher_type);
};
