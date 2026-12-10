#include <catch2/catch_test_macros.hpp>

#include "ttd3d_bridge_protocol.h"

TEST_CASE("Native multiplayer callbacks are fenced to the current join attempt", "[native][multiplayer][lifecycle]")
{
	const uint32_t previous_attempt = 41;
	const uint32_t reconnect_attempt = previous_attempt + 1;

	SECTION("a late callback from the disconnected attempt is ignored after reconnect")
	{
		REQUIRE_FALSE(Ttd3dBridge::IsCurrentMultiplayerAttempt(previous_attempt, reconnect_attempt));
	}

	SECTION("callbacks for the active reconnect are accepted")
	{
		REQUIRE(Ttd3dBridge::IsCurrentMultiplayerAttempt(reconnect_attempt, reconnect_attempt));
	}

	SECTION("native UI joins without a bridge attempt do not own bridge callbacks")
	{
		REQUIRE_FALSE(Ttd3dBridge::IsCurrentMultiplayerAttempt(0, reconnect_attempt));
		REQUIRE_FALSE(Ttd3dBridge::IsCurrentMultiplayerAttempt(0, 0));
	}
}
