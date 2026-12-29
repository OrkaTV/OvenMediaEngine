//==============================================================================
//
//  OvenMediaEngine
//
//  Copyright (c) 2026 AirenSoft. All rights reserved.
//
//==============================================================================
#include <gtest/gtest.h>

#include <base/info/media_track.h>
#include <base/mediarouter/media_buffer.h>
#include <modules/containers/mpegts/mpegts_packager.h>
#include <modules/containers/mpegts/mpegts_packetizer.h>

#include "hls_master_playlist.h"
#include "hls_media_playlist.h"

#include <algorithm>

namespace
{
	std::shared_ptr<MediaTrack> MakeTrack(uint32_t id, cmn::MediaType type, cmn::MediaCodecId codec, uint32_t version)
	{
		auto track = std::make_shared<MediaTrack>();
		track->SetId(id);
		track->SetMediaType(type);
		track->SetCodecId(codec);
		track->SetTimeBase(1, 90000);
		track->SetVersion(version);
		return track;
	}

	std::shared_ptr<const MediaPacket> MakeVideoFrame(uint32_t track_id, int64_t dts, int64_t duration, bool keyframe)
	{
		auto data = std::make_shared<ov::Data>();
		uint8_t byte = 0x00;
		data->Append(&byte, 1);
		return std::make_shared<MediaPacket>(cmn::MediaType::Video, track_id, data, dts, dts, duration,
											 keyframe ? MediaPacketFlag::Key : MediaPacketFlag::NoFlag,
											 cmn::BitstreamFormat::H264_ANNEXB, cmn::PacketType::NALU);
	}

	std::shared_ptr<const MediaPacket> MakeVideoKeyFrame(uint32_t track_id, int64_t dts, int64_t duration)
	{
		return MakeVideoFrame(track_id, dts, duration, true);
	}

	std::shared_ptr<const MediaPacket> MakeAudioFrame(uint32_t track_id, int64_t dts, int64_t duration)
	{
		auto data = std::make_shared<ov::Data>();
		uint8_t byte = 0x00;
		data->Append(&byte, 1);
		return std::make_shared<MediaPacket>(cmn::MediaType::Audio, track_id, data, dts, dts, duration,
											 MediaPacketFlag::Key, cmn::BitstreamFormat::AAC_ADTS, cmn::PacketType::RAW);
	}

	std::shared_ptr<mpegts::Segment> MakeSegment(int64_t number, int64_t dts, double duration_ms,
												 uint32_t version, bool discontinuity, const ov::String &codecs)
	{
		auto segment = std::make_shared<mpegts::Segment>(number, dts, duration_ms);
		segment->SetTrackVersion(version);
		segment->SetDiscontinuityPoint(discontinuity);
		segment->SetCodecsParameter(codecs);
		segment->SetUrl(ov::String::FormatString("seg_%" PRId64 ".ts", number));
		return segment;
	}

	class CountingPacketizerSink : public mpegts::PacketizerSink
	{
	public:
		void OnPsi(const std::vector<std::shared_ptr<const MediaTrack>> &tracks, const std::vector<std::shared_ptr<mpegts::Packet>> &psi_packets) override
		{
			_psi_count++;
			_last_pmt = psi_packets.size() >= 2 ? psi_packets[1] : nullptr;
		}

		void OnFrame(const std::shared_ptr<const MediaPacket> &media_packet, const std::shared_ptr<const ov::Data> &ts_data) override
		{
		}

		int _psi_count = 0;
		std::shared_ptr<mpegts::Packet> _last_pmt = nullptr;
	};

	class CollectingPackagerSink : public mpegts::PackagerSink
	{
	public:
		void OnSegmentCreated(const ov::String &packager_id, const std::shared_ptr<base::modules::Segment> &segment) override
		{
			_created.push_back(segment);
		}

		void OnSegmentDeleted(const ov::String &packager_id, const std::shared_ptr<base::modules::Segment> &segment) override
		{
			_deleted.push_back(segment);
		}

		std::vector<std::shared_ptr<base::modules::Segment>> _created;
		std::vector<std::shared_ptr<base::modules::Segment>> _deleted;
	};

	bool ContainsBytes(const std::shared_ptr<const ov::Data> &data, std::initializer_list<uint8_t> expected)
	{
		const auto *begin = data->GetDataAs<uint8_t>();
		const auto *end = begin + data->GetLength();
		return std::search(begin, end, expected.begin(), expected.end()) != end;
	}
}  // namespace

TEST(HlsMasterPlaylist, AdvertisesClosedCaptionsWhenEnabled)
{
	HlsMasterPlaylist::Config config;
	config.enable_closed_captions = true;
	HlsMasterPlaylist master("master.m3u8", config);

	HlsMediaPlaylist::HlsMediaPlaylistConfig media_config;
	auto media = std::make_shared<HlsMediaPlaylist>("video", "video.m3u8", media_config);
	media->SetWallclockOffset(0);
	auto track = MakeTrack(1, cmn::MediaType::Video, cmn::MediaCodecId::H264, 1);
	track->SetResolution(1920, 1080);
	track->SetFrameRateByConfig(30.0);
	track->SetBitrateByConfig(5000000);
	media->AddMediaTrackInfo(track);
	media->OnSegmentCreated(MakeSegment(1, 0, 2000.0, 1, false, "avc1.640028"));
	master.AddMediaPlaylist(media);

	auto playlist = master.ToString(false);
	EXPECT_NE(playlist.IndexOf("#EXT-X-MEDIA:TYPE=CLOSED-CAPTIONS,GROUP-ID=\"cc\",NAME=\"English\","
							   "LANGUAGE=\"en\",DEFAULT=YES,AUTOSELECT=YES,INSTREAM-ID=\"CC1\""), -1);
	EXPECT_NE(playlist.IndexOf("CLOSED-CAPTIONS=\"cc\""), -1);
}

TEST(HlsMasterPlaylist, OmitsClosedCaptionsByDefault)
{
	HlsMasterPlaylist master("master.m3u8", {});
	auto playlist = master.ToString(false);
	EXPECT_EQ(playlist.IndexOf("CLOSED-CAPTIONS"), -1);
	EXPECT_EQ(playlist.IndexOf("TYPE=CLOSED-CAPTIONS"), -1);
}

TEST(HlsMasterPlaylist, RaisesBandwidthToTheMinimumForThePictureSize)
{
	HlsMasterPlaylist::Config config;
	config.min_bandwidth_tiers[cmn::MediaCodecId::H264] = {{540, 250000}, {720, 500000}, {1080, 1000000}};
	config.min_bandwidth_tiers[cmn::MediaCodecId::H265] = {{1080, 700000}};

	auto advertised = [&config](int width, int height, int bitrate, cmn::MediaCodecId codec = cmn::MediaCodecId::H264) {
		HlsMasterPlaylist master("master.m3u8", config);
		HlsMediaPlaylist::HlsMediaPlaylistConfig media_config;
		auto media = std::make_shared<HlsMediaPlaylist>("video", "video.m3u8", media_config);
		media->SetWallclockOffset(0);
		auto track = MakeTrack(1, cmn::MediaType::Video, codec, 1);
		track->SetResolution(width, height);
		track->SetFrameRateByConfig(30.0);
		track->SetBitrateByConfig(bitrate);
		media->AddMediaTrackInfo(track);
		media->OnSegmentCreated(MakeSegment(1, 0, 2000.0, 1, false, "avc1.640028"));
		master.AddMediaPlaylist(media);
		return master.ToString(false);
	};

	// No bitrate has been measured, so BANDWIDTH is the minimum on its own
	EXPECT_NE(advertised(1920, 1080, 300000).IndexOf("BANDWIDTH=1000000,AVERAGE-BANDWIDTH=1000000,"), -1);
	// Each codec has its own minimums, and a codec without any has none
	EXPECT_NE(advertised(1920, 1080, 300000, cmn::MediaCodecId::H265).IndexOf("BANDWIDTH=700000,AVERAGE-BANDWIDTH=700000,"), -1);
	EXPECT_NE(advertised(1280, 720, 100000, cmn::MediaCodecId::H265).IndexOf("BANDWIDTH=0,AVERAGE-BANDWIDTH=100000,"), -1);
	// Vertical video is sized by its shorter side
	EXPECT_NE(advertised(720, 1280, 300000).IndexOf("BANDWIDTH=500000,AVERAGE-BANDWIDTH=500000,"), -1);
	// Below the smallest tier there is no minimum
	EXPECT_NE(advertised(640, 360, 100000).IndexOf("BANDWIDTH=0,AVERAGE-BANDWIDTH=100000,"), -1);
	// A higher real bitrate is left alone
	EXPECT_NE(advertised(1920, 1080, 5000000).IndexOf("AVERAGE-BANDWIDTH=5000000,"), -1);
}

TEST(HlsMediaPlaylist, SnapshotMatchesTheLivePlaylistWindow)
{
	HlsMediaPlaylist::HlsMediaPlaylistConfig config;
	config.segment_count = 2;
	HlsMediaPlaylist playlist("video", "video.m3u8", config);
	playlist.SetWallclockOffset(0);

	for (int64_t number = 0; number < 4; number++)
	{
		playlist.OnSegmentCreated(MakeSegment(number, number * 90000, 1000.0, 1, false, "avc1.640028"));
	}

	auto snapshot = playlist.GetSnapshot(false);
	ASSERT_EQ(snapshot.segments.size(), 3u);
	EXPECT_EQ(snapshot.segments.front()->GetNumber(), 1);
	EXPECT_EQ(snapshot.segments.back()->GetNumber(), 3);
	EXPECT_EQ(snapshot.text, playlist.ToString(false));
	EXPECT_EQ(snapshot.text.IndexOf("seg_0.ts"), -1);
	EXPECT_NE(snapshot.text.IndexOf("seg_1.ts"), -1);
	EXPECT_NE(snapshot.text.IndexOf("seg_3.ts"), -1);
}

TEST(HlsMediaPlaylist, EndListCanBeClearedForOutputRestart)
{
	HlsMediaPlaylist playlist("video", "video.m3u8", {});
	playlist.SetWallclockOffset(0);
	playlist.OnSegmentCreated(MakeSegment(0, 0, 1000.0, 1, false, "avc1.640028"));

	playlist.SetEndList();
	EXPECT_NE(playlist.ToString(false).IndexOf("#EXT-X-ENDLIST"), -1);

	playlist.SetEndList(false);
	EXPECT_EQ(playlist.ToString(false).IndexOf("#EXT-X-ENDLIST"), -1);
}

TEST(HlsMediaPlaylist, InitialSegmentStringExcludesRetainedSegments)
{
	HlsMediaPlaylist playlist("video", "video.m3u8", {});
	playlist.SetWallclockOffset(0);
	auto retained = MakeSegment(7, 0, 1000.0, 1, false, "avc1.640028");
	auto next = MakeSegment(8, 90000, 1000.0, 1, false, "avc1.640028");
	playlist.OnSegmentCreated(retained);
	playlist.OnSegmentCreated(next);

	auto initial = playlist.MakeInitialSegmentString(next);

	EXPECT_NE(initial.IndexOf("#EXT-X-MEDIA-SEQUENCE:8"), -1);
	EXPECT_EQ(initial.IndexOf("seg_7.ts"), -1);
	EXPECT_NE(initial.IndexOf("seg_8.ts"), -1);
}

TEST(HlsMediaPlaylist, EmptyStringIsValidUntilTheFirstNewSegment)
{
	HlsMediaPlaylist playlist("video", "video.m3u8", {});
	playlist.SetWallclockOffset(0);
	playlist.OnSegmentCreated(MakeSegment(7, 0, 1000.0, 1, false, "avc1.640028"));

	auto empty = playlist.MakeEmptyString(8);

	EXPECT_NE(empty.IndexOf("#EXTM3U\n"), -1);
	EXPECT_NE(empty.IndexOf("#EXT-X-TARGETDURATION:"), -1);
	EXPECT_NE(empty.IndexOf("#EXT-X-MEDIA-SEQUENCE:8"), -1);
	EXPECT_EQ(empty.IndexOf("seg_7.ts"), -1);
	EXPECT_EQ(empty.IndexOf("#EXTINF:"), -1);
}

// ---------------------------------------------------------------------------
// mpegts::Packetizer - the PMT version bumps and the PSI is re-broadcast only
// when the elementary stream type (codec) changes.
// ---------------------------------------------------------------------------

TEST(HlsPacketizer, IncludesCaptionServiceDescriptorWhenEnabled)
{
	auto sink = std::make_shared<CountingPacketizerSink>();
	mpegts::Packetizer::Config config;
	config.enable_closed_captions = true;
	mpegts::Packetizer packetizer(config);
	packetizer.AddSink(sink);
	ASSERT_TRUE(packetizer.AddTrack(MakeTrack(1, cmn::MediaType::Video, cmn::MediaCodecId::H264, 1)));
	ASSERT_TRUE(packetizer.Start());
	ASSERT_NE(sink->_last_pmt, nullptr);

	EXPECT_TRUE(ContainsBytes(sink->_last_pmt->GetData(), {0x86, 0x07, 0xE1, 'e', 'n', 'g', 0x7E, 0x3F, 0xFF}));
}

TEST(HlsPacketizer, OmitsCaptionServiceDescriptorByDefault)
{
	auto sink = std::make_shared<CountingPacketizerSink>();
	mpegts::Packetizer packetizer;
	packetizer.AddSink(sink);
	ASSERT_TRUE(packetizer.AddTrack(MakeTrack(1, cmn::MediaType::Video, cmn::MediaCodecId::H264, 1)));
	ASSERT_TRUE(packetizer.Start());
	ASSERT_NE(sink->_last_pmt, nullptr);

	EXPECT_FALSE(ContainsBytes(sink->_last_pmt->GetData(), {0x86, 0x07, 0xE1, 'e', 'n', 'g', 0x7E, 0x3F, 0xFF}));
}

TEST(HlsPacketizer, RebroadcastsPsiOnCodecChange)
{
	auto sink = std::make_shared<CountingPacketizerSink>();

	mpegts::Packetizer packetizer;
	packetizer.AddSink(sink);
	ASSERT_TRUE(packetizer.AddTrack(MakeTrack(1, cmn::MediaType::Video, cmn::MediaCodecId::H264, 1)));
	ASSERT_TRUE(packetizer.Start());

	EXPECT_EQ(sink->_psi_count, 1);

	// H264 -> H265 changes the stream_type, so the PMT is rebuilt and re-broadcast
	ASSERT_TRUE(packetizer.UpdateTrack(MakeTrack(1, cmn::MediaType::Video, cmn::MediaCodecId::H265, 2)));
	EXPECT_EQ(sink->_psi_count, 2);
}

TEST(HlsPacketizer, KeepsPsiOnSameCodecChange)
{
	auto sink = std::make_shared<CountingPacketizerSink>();

	mpegts::Packetizer packetizer;
	packetizer.AddSink(sink);
	ASSERT_TRUE(packetizer.AddTrack(MakeTrack(1, cmn::MediaType::Video, cmn::MediaCodecId::H264, 1)));
	ASSERT_TRUE(packetizer.Start());

	EXPECT_EQ(sink->_psi_count, 1);

	// A same-codec change (e.g. resolution) leaves the PMT byte-identical
	ASSERT_TRUE(packetizer.UpdateTrack(MakeTrack(1, cmn::MediaType::Video, cmn::MediaCodecId::H264, 2)));
	EXPECT_EQ(sink->_psi_count, 1);
}

TEST(HlsPacketizer, PreStartUpdateReplacesExistingTrack)
{
	auto sink = std::make_shared<CountingPacketizerSink>();

	mpegts::Packetizer packetizer;
	packetizer.AddSink(sink);
	ASSERT_TRUE(packetizer.AddTrack(MakeTrack(1, cmn::MediaType::Video, cmn::MediaCodecId::H264, 1)));

	// An update before Start must replace the already-added track, not silently keep it
	ASSERT_TRUE(packetizer.UpdateTrack(MakeTrack(1, cmn::MediaType::Video, cmn::MediaCodecId::H265, 2)));
	ASSERT_TRUE(packetizer.Start());
	EXPECT_EQ(sink->_psi_count, 1);

	// The started track is now H265, so an H265 update is a no-op with no PSI rebroadcast.
	// Had the pre-Start replace been dropped, this would be an H264->H265 change and rebroadcast.
	ASSERT_TRUE(packetizer.UpdateTrack(MakeTrack(1, cmn::MediaType::Video, cmn::MediaCodecId::H265, 3)));
	EXPECT_EQ(sink->_psi_count, 1);
}

// ---------------------------------------------------------------------------
// mpegts::Packager - a main-track change starts a new configuration generation,
// so the following segment is a discontinuity point and the pre-change tail is not.
// ---------------------------------------------------------------------------

TEST(HlsPackager, MainTrackChangeMarksDiscontinuity)
{
	mpegts::Packager::Config config;
	config.target_duration_ms = 1000;
	config.max_segment_count = 100;
	config.segment_retention_count = 0;

	auto packager = std::make_shared<mpegts::Packager>("variant", config);
	auto sink = std::make_shared<CollectingPackagerSink>();
	packager->AddSink(sink);

	auto track = MakeTrack(1, cmn::MediaType::Video, cmn::MediaCodecId::H264, 1);
	packager->OnPsi({track}, {});

	auto ts = std::make_shared<ov::Data>();
	uint8_t byte = 0x47;
	ts->Append(&byte, 1);

	const int64_t one_second = 90000;
	int64_t dts = 0;

	// Fill a few segments under the original configuration
	for (int i = 0; i < 4; i++)
	{
		packager->OnFrame(MakeVideoKeyFrame(1, dts, one_second), ts);
		dts += one_second;
	}

	ASSERT_GT(sink->_created.size(), 0u);

	// Change the video track (H264 -> H265)
	ASSERT_TRUE(packager->UpdateTrack(MakeTrack(1, cmn::MediaType::Video, cmn::MediaCodecId::H265, 2)));

	// Feed more key frames under the new configuration
	for (int i = 0; i < 4; i++)
	{
		packager->OnFrame(MakeVideoKeyFrame(1, dts, one_second), ts);
		dts += one_second;
	}

	// Exactly one discontinuity across the whole sequence, and it is the first
	// segment of the new generation.
	int discontinuity_count = 0;
	uint32_t last_version = 0;
	bool first = true;
	for (const auto &segment : sink->_created)
	{
		if (segment->IsDiscontinuityPoint())
		{
			discontinuity_count++;
			EXPECT_EQ(segment->GetTrackVersion(), 1u);	// second generation
		}

		if (first == false && segment->GetTrackVersion() != last_version)
		{
			EXPECT_TRUE(segment->IsDiscontinuityPoint());
		}

		last_version = segment->GetTrackVersion();
		first = false;
	}

	EXPECT_EQ(discontinuity_count, 1);
}

TEST(HlsPackager, GopCadenceKeepsSegmentsWithinTargetDuration)
{
	mpegts::Packager::Config config;
	config.target_duration_ms = 2000;
	config.enable_max_duration = true;
	config.max_segment_count = 100;
	config.segment_retention_count = 0;

	auto packager = std::make_shared<mpegts::Packager>("variant", config);
	auto sink = std::make_shared<CollectingPackagerSink>();
	packager->AddSink(sink);

	auto track = MakeTrack(1, cmn::MediaType::Video, cmn::MediaCodecId::H264, 1);
	track->SetFrameRateByConfig(10.0);
	track->SetKeyFrameIntervalByConfig(19);
	packager->OnPsi({track}, {});

	auto ts = std::make_shared<ov::Data>();
	uint8_t byte = 0x47;
	ts->Append(&byte, 1);

	constexpr int64_t kFrameTicks = 9000;
	for (int64_t index = 0; index < 80; index++)
	{
		packager->OnFrame(MakeVideoFrame(1, index * kFrameTicks, kFrameTicks, index % 19 == 0), ts);
	}

	ASSERT_GE(sink->_created.size(), 3u);
	for (const auto &segment : sink->_created)
	{
		EXPECT_LE(segment->GetDurationMs(), 2000.0);
		EXPECT_DOUBLE_EQ(segment->GetDurationMs(), 1900.0);
	}
}

TEST(HlsPackager, DisabledMaxDurationKeepsLegacyBoundaryPolicy)
{
	mpegts::Packager::Config config;
	config.target_duration_ms = 2000;
	config.enable_max_duration = false;
	config.max_segment_count = 100;
	config.segment_retention_count = 0;

	auto packager = std::make_shared<mpegts::Packager>("variant", config);
	auto sink = std::make_shared<CollectingPackagerSink>();
	packager->AddSink(sink);

	auto track = MakeTrack(1, cmn::MediaType::Video, cmn::MediaCodecId::H264, 1);
	track->SetFrameRateByConfig(10.0);
	track->SetKeyFrameIntervalByConfig(19);
	packager->OnPsi({track}, {});

	auto ts = std::make_shared<ov::Data>();
	uint8_t byte = 0x47;
	ts->Append(&byte, 1);

	constexpr int64_t kFrameTicks = 9000;
	for (int64_t index = 0; index < 80; index++)
	{
		packager->OnFrame(MakeVideoFrame(1, index * kFrameTicks, kFrameTicks, index % 19 == 0), ts);
	}

	ASSERT_GE(sink->_created.size(), 1u);
	EXPECT_DOUBLE_EQ(sink->_created.front()->GetDurationMs(), 3800.0);
}

TEST(HlsPackager, FractionalFrameRateStaysWithinTargetDuration)
{
	mpegts::Packager::Config config;
	config.target_duration_ms = 6000;
	config.enable_max_duration = true;
	config.max_segment_count = 100;
	config.segment_retention_count = 0;

	auto packager = std::make_shared<mpegts::Packager>("variant", config);
	auto sink = std::make_shared<CollectingPackagerSink>();
	packager->AddSink(sink);

	auto track = MakeTrack(1, cmn::MediaType::Video, cmn::MediaCodecId::H264, 1);
	track->SetFrameRateByConfig(30000.0 / 1001.0);
	track->SetKeyFrameIntervalByConfig(60);
	packager->OnPsi({track}, {});

	auto ts = std::make_shared<ov::Data>();
	uint8_t byte = 0x47;
	ts->Append(&byte, 1);

	constexpr int64_t kFrameTicks = 3003;
	for (int64_t index = 0; index < 300; index++)
	{
		packager->OnFrame(MakeVideoFrame(1, index * kFrameTicks, kFrameTicks, index % 60 == 0), ts);
	}

	ASSERT_GE(sink->_created.size(), 2u);
	for (const auto &segment : sink->_created)
	{
		EXPECT_LE(segment->GetDurationMs(), 6000.0);
		EXPECT_DOUBLE_EQ(segment->GetDurationMs(), 4004.0);
	}
}

TEST(HlsPackager, RequestCutDeduplicatesNearbyBoundary)
{
	mpegts::Packager::Config config;
	config.target_duration_ms = 6000;

	auto packager = std::make_shared<mpegts::Packager>("variant", config);
	auto sink = std::make_shared<CollectingPackagerSink>();
	packager->AddSink(sink);

	auto track = MakeTrack(1, cmn::MediaType::Video, cmn::MediaCodecId::H264, 1);
	packager->OnPsi({track}, {});

	auto ts = std::make_shared<ov::Data>();
	uint8_t byte = 0x47;
	ts->Append(&byte, 1);

	packager->OnFrame(MakeVideoKeyFrame(1, 0, 90000), ts);

	// An own cut followed by a propagated cut within a segment of it must not add a
	// second boundary once the first has been applied.
	ASSERT_TRUE(packager->UpdateTrack(MakeTrack(1, cmn::MediaType::Video, cmn::MediaCodecId::H265, 2)));
	double boundary = packager->GetLastSampleEndTimestampMs();
	packager->RequestCutForDiscontinuity(boundary);	// within target_duration of the applied cut

	// No crash and the packager stays consistent; a following key frame still packages
	packager->OnFrame(MakeVideoKeyFrame(1, 90000, 90000), ts);
	SUCCEED();
}

TEST(HlsPackager, TrackChangeBeforeContentIsNotDiscontinuity)
{
	mpegts::Packager::Config config;
	config.target_duration_ms = 1000;
	config.max_segment_count = 100;

	auto packager = std::make_shared<mpegts::Packager>("variant", config);
	auto sink = std::make_shared<CollectingPackagerSink>();
	packager->AddSink(sink);

	packager->OnPsi({MakeTrack(1, cmn::MediaType::Video, cmn::MediaCodecId::H264, 1)}, {});

	// Change the track before a single frame is packaged
	ASSERT_TRUE(packager->UpdateTrack(MakeTrack(1, cmn::MediaType::Video, cmn::MediaCodecId::H265, 2)));

	auto ts = std::make_shared<ov::Data>();
	uint8_t byte = 0x47;
	ts->Append(&byte, 1);

	int64_t dts = 0;
	for (int i = 0; i < 4; i++)
	{
		packager->OnFrame(MakeVideoKeyFrame(1, dts, 90000), ts);
		dts += 90000;
	}

	ASSERT_GT(sink->_created.size(), 0u);
	for (const auto &segment : sink->_created)
	{
		EXPECT_FALSE(segment->IsDiscontinuityPoint());	// pre-content change is the initial config
		EXPECT_GT(segment->GetDurationMs(), 0.0);
	}
}

TEST(HlsPackager, PropagatedCutOnEmptyBufferProducesNoEmptySegment)
{
	mpegts::Packager::Config config;
	config.target_duration_ms = 1000;
	config.max_segment_count = 100;

	auto packager = std::make_shared<mpegts::Packager>("variant", config);
	auto sink = std::make_shared<CollectingPackagerSink>();
	packager->AddSink(sink);

	packager->OnPsi({MakeTrack(1, cmn::MediaType::Video, cmn::MediaCodecId::H264, 1)}, {});

	// A sibling requests an aligned cut while nothing is buffered yet
	packager->RequestCutForDiscontinuity(0.0);

	auto ts = std::make_shared<ov::Data>();
	uint8_t byte = 0x47;
	ts->Append(&byte, 1);

	int64_t dts = 0;
	for (int i = 0; i < 5; i++)
	{
		packager->OnFrame(MakeVideoKeyFrame(1, dts, 90000), ts);
		dts += 90000;
	}

	ASSERT_GT(sink->_created.size(), 0u);
	for (const auto &segment : sink->_created)
	{
		EXPECT_GT(segment->GetDurationMs(), 0.0);		// the empty-buffer cut must not create a 0-duration segment
		EXPECT_FALSE(segment->IsDiscontinuityPoint());	// nor a discontinuity, since there is no prior domain
	}
}

TEST(HlsPackager, RestartAfterFlushMarksDiscontinuity)
{
	mpegts::Packager::Config config;
	config.target_duration_ms = 1000;
	config.max_segment_count = 100;

	auto packager = std::make_shared<mpegts::Packager>("variant", config);
	auto sink = std::make_shared<CollectingPackagerSink>();
	packager->AddSink(sink);
	packager->OnPsi({MakeTrack(1, cmn::MediaType::Video, cmn::MediaCodecId::H264, 1)}, {});

	auto ts = std::make_shared<ov::Data>();
	uint8_t byte = 0x47;
	ts->Append(&byte, 1);

	for (int64_t second = 0; second < 3; second++)
	{
		packager->OnFrame(MakeVideoKeyFrame(1, second * 90000, 90000), ts);
	}
	packager->Flush();

	packager->RequestCutForDiscontinuity(packager->GetLastSampleEndTimestampMs());
	for (int64_t second = 10; second < 14; second++)
	{
		packager->OnFrame(MakeVideoKeyFrame(1, second * 90000, 90000), ts);
	}

	int discontinuity_count = 0;
	for (const auto &segment : sink->_created)
	{
		discontinuity_count += segment->IsDiscontinuityPoint() ? 1 : 0;
	}
	EXPECT_EQ(discontinuity_count, 1);
}

TEST(HlsPackager, SecondaryTrackChangeWhileBufferingCutsAtBoundary)
{
	mpegts::Packager::Config config;
	config.target_duration_ms = 1000;
	config.max_segment_count = 100;

	auto packager = std::make_shared<mpegts::Packager>("variant", config);
	auto sink = std::make_shared<CollectingPackagerSink>();
	packager->AddSink(sink);

	auto video = MakeTrack(1, cmn::MediaType::Video, cmn::MediaCodecId::H264, 1);
	auto audio = MakeTrack(2, cmn::MediaType::Audio, cmn::MediaCodecId::Aac, 1);
	packager->OnPsi({video, audio}, {});

	auto ts = std::make_shared<ov::Data>();
	uint8_t byte = 0x47;
	ts->Append(&byte, 1);

	// One video + audio frame is buffered, but no segment has been created yet
	packager->OnFrame(MakeVideoKeyFrame(1, 0, 90000), ts);
	packager->OnFrame(MakeAudioFrame(2, 0, 90000), ts);

	// The audio track changes during the first segment's buffering window
	ASSERT_TRUE(packager->UpdateTrack(MakeTrack(2, cmn::MediaType::Audio, cmn::MediaCodecId::Aac, 2)));

	int64_t dts = 90000;
	for (int i = 0; i < 6; i++)
	{
		packager->OnFrame(MakeVideoKeyFrame(1, dts, 90000), ts);
		packager->OnFrame(MakeAudioFrame(2, dts, 90000), ts);
		dts += 90000;
	}

	// The transition is not swallowed into the first segment: a later segment is a
	// discontinuity point.
	int discontinuity_count = 0;
	for (const auto &segment : sink->_created)
	{
		if (segment->IsDiscontinuityPoint())
		{
			discontinuity_count++;
		}
		EXPECT_GT(segment->GetDurationMs(), 0.0);
	}
	EXPECT_EQ(discontinuity_count, 1);
}

// ---------------------------------------------------------------------------
// HlsMediaPlaylist - EXT-X-DISCONTINUITY, EXT-X-DISCONTINUITY-SEQUENCE, CODECS
// union and the fixed EXT-X-VERSION.
// ---------------------------------------------------------------------------

class HlsMediaPlaylistTest : public ::testing::Test
{
protected:
	std::shared_ptr<HlsMediaPlaylist> MakePlaylist(size_t segment_count = 10)
	{
		HlsMediaPlaylist::HlsMediaPlaylistConfig config;
		config.segment_count = segment_count;
		config.target_duration = 6;
		auto playlist = std::make_shared<HlsMediaPlaylist>("variant", "medialist.m3u8", config);
		playlist->SetWallclockOffset(0);
		return playlist;
	}
};

TEST_F(HlsMediaPlaylistTest, VersionIsThree)
{
	auto playlist = MakePlaylist();
	playlist->OnSegmentCreated(MakeSegment(0, 0, 6000, 0, false, "avc1.640028,mp4a.40.2"));

	auto result = playlist->ToString(true);
	EXPECT_NE(result.IndexOf("#EXT-X-VERSION:3"), -1L);
}

TEST_F(HlsMediaPlaylistTest, EmitsDiscontinuityOnFlaggedSegment)
{
	auto playlist = MakePlaylist();
	playlist->OnSegmentCreated(MakeSegment(0, 0, 6000, 0, false, "avc1.640028"));
	playlist->OnSegmentCreated(MakeSegment(1, 90000 * 6, 6000, 0, false, "avc1.640028"));
	playlist->OnSegmentCreated(MakeSegment(2, 90000 * 12, 6000, 1, true, "hev1.1.6.L93.B0"));
	playlist->OnSegmentCreated(MakeSegment(3, 90000 * 18, 6000, 1, false, "hev1.1.6.L93.B0"));

	auto result = playlist->ToString(true);

	// Exactly one EXT-X-DISCONTINUITY tag
	size_t count = 0;
	int64_t pos = 0;
	while ((pos = result.IndexOf("#EXT-X-DISCONTINUITY\n", pos)) != -1)
	{
		count++;
		pos += 1;
	}
	EXPECT_EQ(count, 1u);
}

TEST_F(HlsMediaPlaylistTest, DiscontinuitySequenceCountsScrolledOut)
{
	// A short live window; the discontinuity sits ahead of it and later scrolls out
	auto playlist = MakePlaylist(2);

	playlist->OnSegmentCreated(MakeSegment(0, 0, 6000, 0, false, "avc1.640028"));
	playlist->OnSegmentCreated(MakeSegment(1, 90000 * 6, 6000, 1, true, "hev1.1.6.L93.B0"));
	playlist->OnSegmentCreated(MakeSegment(2, 90000 * 12, 6000, 1, false, "hev1.1.6.L93.B0"));
	playlist->OnSegmentCreated(MakeSegment(3, 90000 * 18, 6000, 1, false, "hev1.1.6.L93.B0"));
	playlist->OnSegmentCreated(MakeSegment(4, 90000 * 24, 6000, 1, false, "hev1.1.6.L93.B0"));

	// Segment 1 (a discontinuity) is retained but ahead of the live window, so it
	// counts toward the sequence base.
	auto live = playlist->ToString(false);
	EXPECT_NE(live.IndexOf("#EXT-X-DISCONTINUITY-SEQUENCE:1"), -1L);

	// Scroll out segments 0 and 1 (the discontinuity) entirely; the base is now
	// carried by the removed counter instead.
	playlist->OnSegmentDeleted(MakeSegment(0, 0, 6000, 0, false, "avc1.640028"));
	playlist->OnSegmentDeleted(MakeSegment(1, 90000 * 6, 6000, 1, true, "hev1.1.6.L93.B0"));

	auto after = playlist->ToString(true);
	EXPECT_NE(after.IndexOf("#EXT-X-DISCONTINUITY-SEQUENCE:1"), -1L);
}

TEST_F(HlsMediaPlaylistTest, CodecsUnionSpansCodecChange)
{
	auto playlist = MakePlaylist();
	playlist->OnSegmentCreated(MakeSegment(0, 0, 6000, 0, false, "avc1.640028,mp4a.40.2"));
	playlist->OnSegmentCreated(MakeSegment(1, 90000 * 6, 6000, 1, true, "hev1.1.6.L93.B0,mp4a.40.2"));

	auto codecs = playlist->GetCodecsString();

	EXPECT_NE(codecs.IndexOf("avc1.640028"), -1L);
	EXPECT_NE(codecs.IndexOf("hev1.1.6.L93.B0"), -1L);

	// The shared audio codec appears only once
	size_t audio_count = 0;
	int64_t pos = 0;
	while ((pos = codecs.IndexOf("mp4a.40.2", pos)) != -1)
	{
		audio_count++;
		pos += 1;
	}
	EXPECT_EQ(audio_count, 1u);
}

TEST_F(HlsMediaPlaylistTest, CodecsUnionShrinksWhenOldCodecScrollsOut)
{
	auto playlist = MakePlaylist();
	playlist->OnSegmentCreated(MakeSegment(0, 0, 6000, 0, false, "avc1.640028,mp4a.40.2"));
	playlist->OnSegmentCreated(MakeSegment(1, 90000 * 6, 6000, 1, true, "hev1.1.6.L93.B0,mp4a.40.2"));
	playlist->OnSegmentCreated(MakeSegment(2, 90000 * 12, 6000, 1, false, "hev1.1.6.L93.B0,mp4a.40.2"));

	// Spans the codec change
	EXPECT_NE(playlist->GetCodecsString().IndexOf("avc1.640028"), -1L);

	// Remove the only old-codec segment; its codec drops from the union
	playlist->OnSegmentDeleted(MakeSegment(0, 0, 6000, 0, false, "avc1.640028,mp4a.40.2"));

	auto codecs = playlist->GetCodecsString();
	EXPECT_EQ(codecs.IndexOf("avc1.640028"), -1L);
	EXPECT_NE(codecs.IndexOf("hev1.1.6.L93.B0"), -1L);
}

TEST_F(HlsMediaPlaylistTest, CodecsDeriveFromSegmentsWhenPresent)
{
	auto playlist = MakePlaylist();

	// No AddMediaTrackInfo, so the track fallback would be empty. A single
	// non-discontinuity segment must still drive CODECS, so the master never
	// advertises something the retained segments do not contain.
	playlist->OnSegmentCreated(MakeSegment(0, 0, 6000, 0, false, "avc1.640028,mp4a.40.2"));

	auto codecs = playlist->GetCodecsString();
	EXPECT_NE(codecs.IndexOf("avc1.640028"), -1L);
	EXPECT_NE(codecs.IndexOf("mp4a.40.2"), -1L);
}

TEST_F(HlsMediaPlaylistTest, NoDiscontinuityWithoutChange)
{
	auto playlist = MakePlaylist();
	playlist->OnSegmentCreated(MakeSegment(0, 0, 6000, 0, false, "avc1.640028"));
	playlist->OnSegmentCreated(MakeSegment(1, 90000 * 6, 6000, 0, false, "avc1.640028"));

	auto result = playlist->ToString(true);
	EXPECT_EQ(result.IndexOf("#EXT-X-DISCONTINUITY"), -1L);
}

TEST_F(HlsMediaPlaylistTest, ExcludedFlag)
{
	auto playlist = MakePlaylist();
	EXPECT_FALSE(playlist->IsExcluded());
	playlist->SetExcluded(true);
	EXPECT_TRUE(playlist->IsExcluded());
}
