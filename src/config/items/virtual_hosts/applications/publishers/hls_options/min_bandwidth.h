//==============================================================================
//
//  OvenMediaEngine
//
//  Copyright (c) 2026 AirenSoft. All rights reserved.
//
//==============================================================================
#pragma once

namespace cfg
{
	namespace vhost
	{
		namespace app
		{
			namespace pub
			{
				struct MinBandwidthTier : public Item
				{
				protected:
					ov::String _codec;
					int _height	 = 0;
					int _bitrate = 0;

				public:
					CFG_DECLARE_CONST_REF_GETTER_OF(GetCodec, _codec)
					CFG_DECLARE_CONST_REF_GETTER_OF(GetHeight, _height)
					CFG_DECLARE_CONST_REF_GETTER_OF(GetBitrate, _bitrate)

				protected:
					void MakeList() override
					{
						Register("Codec", &_codec);
						Register("Height", &_height);
						Register("Bitrate", &_bitrate);
					}
				};

				// Floors for the BANDWIDTH values advertised in the HLS multivariant playlist
				struct MinBandwidth : public Item
				{
				protected:
					std::vector<MinBandwidthTier> _tiers;

				public:
					CFG_DECLARE_CONST_REF_GETTER_OF(GetTiers, _tiers)

				protected:
					void MakeList() override
					{
						Register<Optional>("Tier", &_tiers);
					}
				};
			}  // namespace pub
		}  // namespace app
	}  // namespace vhost
}  // namespace cfg
