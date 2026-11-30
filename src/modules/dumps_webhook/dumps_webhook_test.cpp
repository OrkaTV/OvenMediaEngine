//==============================================================================
//
//  OvenMediaEngine
//
//  Copyright (c) 2026 AirenSoft. All rights reserved.
//
//==============================================================================

#include <gtest/gtest.h>

#include "dumps_webhook.h"

TEST(DumpsWebhook, MakesStartedEventBody)
{
	auto dump = std::make_shared<info::Dump>();
	dump->SetId("recording-1");
	dump->SetStreamName("output");
	dump->SetOutputPath("/recordings/output");
	dump->SetUserData("asset-42");
	dump->SetPlaylists({"playlist.m3u8"});
	dump->SetEnabled(true);

	auto body = DumpsWebhook::MakeMessageBody(
		info::VHostAppName("default", "app"),
		"output",
		PublisherType::Hls,
		DumpsWebhook::Event::Started,
		dump,
		true);
	auto object = ov::Json::Parse(body);

	ASSERT_FALSE(object.IsNull());
	auto &root = object.GetJsonValue();
	EXPECT_EQ(root["event"].asString(), "started");
	EXPECT_TRUE(root["success"].asBool());
	EXPECT_EQ(root["publisher"].asString(), "hls");
	EXPECT_EQ(root["virtualHost"].asString(), "default");
	EXPECT_EQ(root["application"].asString(), "app");
	EXPECT_EQ(root["stream"].asString(), "output");
	EXPECT_EQ(root["dump"]["id"].asString(), "recording-1");
	EXPECT_EQ(root["dump"]["outputPath"].asString(), "/recordings/output");
	EXPECT_TRUE(root["dump"]["enabled"].asBool());
}

TEST(DumpsWebhook, MakesFailedStoppedEventBody)
{
	auto dump = std::make_shared<info::Dump>();
	dump->SetId("recording-2");
	dump->SetStreamName("output");
	dump->SetOutputPath("/recordings/output");
	dump->SetEnabled(false);

	auto body = DumpsWebhook::MakeMessageBody(
		info::VHostAppName("default", "app"),
		"output",
		PublisherType::LLHls,
		DumpsWebhook::Event::Stopped,
		dump,
		false);
	auto object = ov::Json::Parse(body);

	ASSERT_FALSE(object.IsNull());
	auto &root = object.GetJsonValue();
	EXPECT_EQ(root["event"].asString(), "stopped");
	EXPECT_FALSE(root["success"].asBool());
	EXPECT_EQ(root["publisher"].asString(), "llhls");
	EXPECT_FALSE(root["dump"]["enabled"].asBool());
}
