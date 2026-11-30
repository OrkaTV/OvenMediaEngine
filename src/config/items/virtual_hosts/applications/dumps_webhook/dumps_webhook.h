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
			namespace dpwh
			{
				struct DumpsWebhook : public Item
				{
				protected:
					bool _enabled = false;
					ov::String _control_server_url;
					ov::String _secret_key;
					int _timeout = 3000;

				public:
					CFG_DECLARE_CONST_REF_GETTER_OF(IsEnabled, _enabled)
					CFG_DECLARE_CONST_REF_GETTER_OF(GetControlServerUrl, _control_server_url)
					CFG_DECLARE_CONST_REF_GETTER_OF(GetSecretKey, _secret_key)
					CFG_DECLARE_CONST_REF_GETTER_OF(GetTimeout, _timeout)

				protected:
					void MakeList() override
					{
						Register("Enable", &_enabled);
						Register("ControlServerUrl", &_control_server_url);
						Register("SecretKey", &_secret_key);
						Register<Optional>("Timeout", &_timeout);
					}
				};
			}  // namespace dpwh
		}  // namespace app
	}  // namespace vhost
}  // namespace cfg
