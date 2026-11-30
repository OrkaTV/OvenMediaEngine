//==============================================================================
//
//  OvenMediaEngine
//
//  Copyright (c) 2026 AirenSoft. All rights reserved.
//
//==============================================================================

#include "dumps_webhook.h"

#include <modules/http/client/http_client.h>
#include <modules/json_serdes/dump.h>
#include <modules/task_pool/task_pool.h>

#define OV_LOG_TAG "DumpsWebhook"

const char *DumpsWebhook::StringFromEvent(Event event)
{
	switch (event)
	{
		case Event::Started:
			return "started";
		case Event::Stopped:
			return "stopped";
	}

	return "unknown";
}

const char *DumpsWebhook::StringFromPublisher(PublisherType publisher_type)
{
	switch (publisher_type)
	{
		case PublisherType::Hls:
			return "hls";
		case PublisherType::LLHls:
			return "llhls";
		default:
			return "unknown";
	}
}

ov::String DumpsWebhook::MakeMessageBody(const info::VHostAppName &vhost_app_name,
										 const ov::String &stream_name,
										 PublisherType publisher_type,
										 Event event,
										 const std::shared_ptr<const info::Dump> &dump,
										 bool success)
{
	if (dump == nullptr)
	{
		return "";
	}

	Json::Value root;
	root["event"] = StringFromEvent(event);
	root["success"] = success;
	root["time"] = ov::Converter::ToISO8601String(std::chrono::system_clock::now()).CStr();
	root["publisher"] = StringFromPublisher(publisher_type);
	root["virtualHost"] = vhost_app_name.GetVHostName().CStr();
	root["application"] = vhost_app_name.GetAppName().CStr();
	root["stream"] = stream_name.CStr();
	root["dump"] = serdes::JsonFromDumpInfo(dump);

	return ov::Converter::ToString(root);
}

void DumpsWebhook::Notify(const info::Application &application_info,
						  const ov::String &stream_name,
						  PublisherType publisher_type,
						  Event event,
						  const std::shared_ptr<const info::Dump> &dump,
						  bool success)
{
	const auto config = application_info.GetConfig().GetDumpsWebhook();
	if (config.IsEnabled() == false || dump == nullptr)
	{
		return;
	}

	auto control_server_url = ov::Url::Parse(config.GetControlServerUrl());
	if (control_server_url == nullptr)
	{
		logte("Invalid control server URL: %s", config.GetControlServerUrl().CStr());
		return;
	}

	auto body = MakeMessageBody(application_info.GetVHostAppName(), stream_name, publisher_type, event, dump, success);
	if (body.IsEmpty())
	{
		logte("Could not make a webhook body for dump '%s'", dump->GetId().CStr());
		return;
	}

	auto url = control_server_url->ToUrlString(true);
	auto secret_key = config.GetSecretKey();
	auto timeout_msec = config.GetTimeout();
	auto event_name = ov::String(StringFromEvent(event));
	auto dump_id = dump->GetId();

	bool posted = ov::TaskPool::GetInstance()->PostDedicated(
		"DumpsWebhook",
		[url, secret_key, timeout_msec, body, event_name, dump_id]() {
			auto digest = ov::MessageDigest::ComputeHmac(
				ov::CryptoAlgorithm::Sha1,
				secret_key.ToData(false),
				body.ToData(false));
			if (digest == nullptr)
			{
				logte("Could not create a signature for the '%s' event of dump '%s'",
					  event_name.CStr(), dump_id.CStr());
				return;
			}

			auto client = std::make_shared<http::clnt::HttpClient>();
			client->SetMethod(http::Method::Post);
			client->SetBlockingMode(ov::BlockingMode::Blocking);
			client->SetConnectionTimeout(timeout_msec);
			client->SetRecvTimeout(timeout_msec);
			client->SetRequestHeader("X-OME-Signature", ov::Base64::Encode(digest, true));
			client->SetRequestHeader("Content-Type", "application/json");
			client->SetRequestHeader("Accept", "application/json");
			client->SetRequestBody(body);

			client->Request(
				url,
				[event_name, dump_id](http::StatusCode status_code,
									  const std::shared_ptr<ov::Data> &,
									  const std::shared_ptr<const ov::Error> &error) {
					if (error != nullptr)
					{
						logte("The '%s' webhook for dump '%s' failed: %s",
							  event_name.CStr(), dump_id.CStr(), error->GetMessage().CStr());
						return;
					}

					auto code = static_cast<uint16_t>(status_code);
					if (code < 200 || code >= 300)
					{
						logte("The '%s' webhook for dump '%s' returned HTTP %u",
							  event_name.CStr(), dump_id.CStr(), code);
					}
				});
		});

	if (posted == false)
	{
		logte("Could not queue the '%s' webhook for dump '%s'", event_name.CStr(), dump_id.CStr());
	}
}
