#include <catch2/catch_test_macros.hpp>

#include <deque>
#include <vector>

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


TEST_CASE("Coordinator listing ownership preserves bridge and native UI requests", "[native][multiplayer][browser]")
{
	std::deque<uint32_t> pending;
	pending.push_back(53); // TTD3D Internet search.
	pending.push_back(0);  // A native OpenTTD UI refresh must not replace it.

	REQUIRE(Ttd3dBridge::CurrentMultiplayerServerListingGeneration(pending) == 53);
	REQUIRE(Ttd3dBridge::ConsumeMultiplayerServerListingGeneration(pending) == 53);
	REQUIRE(Ttd3dBridge::CurrentMultiplayerServerListingGeneration(pending) == 0);
	REQUIRE(Ttd3dBridge::ConsumeMultiplayerServerListingGeneration(pending) == 0);
	REQUIRE(pending.empty());
}

TEST_CASE("Ordinary coordinator failures do not complete a TTD3D search", "[native][multiplayer][browser]")
{
	std::deque<uint32_t> pending;
	pending.push_back(0);  // Native UI listing owned by the failed connector.
	pending.push_back(53); // A TTD3D search queued behind it.

	const uint32_t connector_generation = 0; // Captured by the ordinary OpenTTD connector.
	REQUIRE_FALSE(Ttd3dBridge::IsTTD3DListingConnectorFailure(connector_generation, 53));
	REQUIRE(Ttd3dBridge::ConsumeFailedNativeMultiplayerServerListing(pending));
	REQUIRE(Ttd3dBridge::CurrentMultiplayerServerListingGeneration(pending) == 53);
	REQUIRE(Ttd3dBridge::PendingMultiplayerServerListingRetryCount(pending) == 1);
	REQUIRE(Ttd3dBridge::IsTTD3DListingConnectorFailure(53, Ttd3dBridge::CurrentMultiplayerServerListingGeneration(pending)));
}

TEST_CASE("Established coordinator disconnect before listing terminator drains listings after host transition", "[native][multiplayer][browser]")
{
	std::deque<uint32_t> pending{53, 0, 54};
	std::vector<uint32_t> failed_generations;
	// A search can be queued before TTD3D switches into host mode. A packet batch can add rows
	// without consuming ownership; if the coordinator disconnects before the terminator, neither
	// the bridge search nor queued native refresh may remain in the FIFO while the host reconnects.
	REQUIRE(Ttd3dBridge::CurrentMultiplayerServerListingGeneration(pending) == 53);
	REQUIRE(Ttd3dBridge::PendingMultiplayerServerListingRetryCount(pending) == 3);

	Ttd3dBridge::FailMultiplayerServerListings(pending, [&failed_generations](uint32_t generation) {
		failed_generations.push_back(generation);
	});
	REQUIRE(failed_generations == std::vector<uint32_t>{53, 54});
	REQUIRE(pending.empty());
	REQUIRE(Ttd3dBridge::ShouldReconnectGameCoordinator(true));
	REQUIRE_FALSE(Ttd3dBridge::ShouldReconnectGameCoordinator(false));
}

TEST_CASE("Coordinator disconnect drains an active bridge listing without blocking host reconnect", "[native][multiplayer][browser]")
{
	std::deque<uint32_t> pending{77};
	std::vector<uint32_t> failed_generations;
	Ttd3dBridge::FailMultiplayerServerListings(pending, [&failed_generations](uint32_t generation) {
		failed_generations.push_back(generation);
	});

	REQUIRE(failed_generations == std::vector<uint32_t>{77});
	REQUIRE(pending.empty());
	REQUIRE(Ttd3dBridge::ShouldReconnectGameCoordinator(true));
}

TEST_CASE("A failed coordinator connector retries listings queued after an older search was drained", "[native][multiplayer][browser]")
{
	std::deque<uint32_t> pending{53};
	std::vector<uint32_t> failed_generations;
	uint32_t active_attempt = Ttd3dBridge::NextCoordinatorConnectorAttempt(0);
	bool connecting = true;

	/* A private-host transition drains generation 53 while its connector remains in flight. */
	Ttd3dBridge::FailMultiplayerServerListings(pending, [&failed_generations](uint32_t generation) {
		failed_generations.push_back(generation);
	});
	pending.push_back(54);

	/* Generation 53's current connector fails. Do not notify 53 a second time; clear it and retry 54. */
	REQUIRE(Ttd3dBridge::IsCurrentCoordinatorConnectorAttempt(active_attempt, active_attempt));
	REQUIRE_FALSE(Ttd3dBridge::IsTTD3DListingConnectorFailure(53, Ttd3dBridge::CurrentMultiplayerServerListingGeneration(pending)));
	connecting = false;
	if (!pending.empty()) {
		active_attempt = Ttd3dBridge::NextCoordinatorConnectorAttempt(active_attempt);
		connecting = true;
	}

	REQUIRE(failed_generations == std::vector<uint32_t>{53});
	REQUIRE(pending == std::deque<uint32_t>{54});
	REQUIRE(connecting);
	REQUIRE(active_attempt == 2);
}

TEST_CASE("Stale coordinator connector callbacks cannot disturb a newer attempt", "[native][multiplayer][browser]")
{
	const uint32_t old_attempt = Ttd3dBridge::NextCoordinatorConnectorAttempt(0);
	const uint32_t current_attempt = Ttd3dBridge::NextCoordinatorConnectorAttempt(old_attempt);
	std::deque<uint32_t> pending{54};
	bool connecting = true;

	if (Ttd3dBridge::IsCurrentCoordinatorConnectorAttempt(current_attempt, old_attempt)) {
		connecting = false;
		pending.clear();
	}

	REQUIRE_FALSE(Ttd3dBridge::IsCurrentCoordinatorConnectorAttempt(current_attempt, old_attempt));
	REQUIRE(connecting);
	REQUIRE(pending == std::deque<uint32_t>{54});
}
