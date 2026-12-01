// SPDX-License-Identifier: MPL-2.0
#if WITH_LOW_LEVEL_TESTS && __has_include("OGSimulationJolt/JoltTickWorldHost.h")
#include "catch_amalgamated.hpp"

#include "HeadlessScenario.h"
#include "VirtualNetwork.h"

#include <cstdint>
#include <thread>

namespace headlessSessionTest
{
struct VirtualNet
{
	ognet::test::VirtualNetwork network{ ognet::test::NetworkMode::Steady };

	ognet::test::VirtualBackend& backendFor(std::uint8_t hostIndex, ognet::Role) { return network.addHost(hostIndex); }
	std::uint16_t serverBindPort() const { return kServerPort; }
	void serverOpened(std::uint8_t) {}
	ognet::Address serverAddress() const { return ognet::test::virtualHostAddress(kServerHostIndex, kServerPort); }
};
} // namespace headlessSessionTest

using namespace headlessSessionTest;

TEST_CASE("HeadlessSession.OneAuthorityAndTwoClientsRunTheScriptedSessionEngineFree", "[Session][HeadlessSession]")
{
	VirtualNet net;
	runHeadlessScenario(net);
}

TEST_CASE("HeadlessSession.LocalPlayersJoinAndLeaveEngineFree", "[Session][HeadlessSession]")
{
	VirtualNet net;
	runLocalPlayersScenario(net);
}

TEST_CASE("HeadlessSession.TheSeatDesksAdmitHookStillRefusesAnotherBuildIdentity", "[Session][HeadlessSession]")
{
	VirtualNet net;
	runAnotherIdentityScenario(net);
}

TEST_CASE("HeadlessSession.AJoinThenADisconnectInOneDrainLeavesNoCharacterForTheDeadConnection", "[Session][HeadlessSession]")
{
	VirtualNet net;
	const JoinThenDisconnect result = runJoinThenDisconnect(net);
	INFO("the server's seat lines: [" << result.seatLines << "]");
	REQUIRE(result.joined);
	CHECK(result.joinsQueued == 1u);
	CHECK(result.seatsAfter == 0u);
	CHECK(result.registeredAfter == 0u);
}

TEST_CASE("HeadlessSession.ACharacterAddedAtCapacityBeforeTheRemovedOnesReleaseWaitsForItsSlot", "[Session][HeadlessSession]")
{
	VirtualNet net;
	const CapacityChurn churn = runCapacityChurn(net);
	WARN("[HeadlessSession.Churn] " << kChurnCycles << " cycles: joined " << churn.joined << ", frames " << churn.framesWaited
		<< ", wait lines " << churn.waitLines << ", joiner slot lines " << churn.joinerSlotLines);
	REQUIRE(churn.filled);
	CHECK(churn.joined == kChurnCycles);
	CHECK(churn.joinerSlotLines == kChurnCycles);
	CHECK(churn.waitLines >= 1u);
	CHECK(churn.waitLines <= kChurnCycles);
}

TEST_CASE("HeadlessSession.AWaiterForgottenAtAFullTableLogsAgainWhenItWaitsAfterARelease", "[Session][HeadlessSession]")
{
	VirtualNet net;
	const ForgottenWaiter result = runForgottenWaiter(net);
	INFO("wait lines before the second wait " << result.waitLinesBefore << ", after " << result.waitLinesAfter << " (frames "
		<< result.framesForTheSecondWait << ")");
	REQUIRE(result.filled);
	REQUIRE(result.firstWait);
	CHECK(result.forgotten);
	CHECK(result.refilled);
	CHECK(result.waitLinesBefore == 1u);
	CHECK(result.waitLinesAfter == 2u);
}

TEST_CASE("HeadlessSession.StartFrameFromASecondThreadTripsTheThreadCheck", "[.][HeadlessSessionDeath]")
{
	PeerLog log;
	const ogsimhoststd::PeerScope scope(log.context);
	ognet::test::VirtualNetwork network(ognet::test::NetworkMode::Steady);
	Peer client(network.addHost(10u), endpointConfig(ognet::Role::Client));
	REQUIRE(client.open(ognet::test::virtualHostAddress(kServerHostIndex, kServerPort)));
	REQUIRE(frameUntil(client, [&] { return client.netIoThread() != std::thread::id{}; }));
	client.startSession(shippedNetcodeConfig(), arena());
	REQUIRE(client.driver() != nullptr);
	client.frame(kFrameSeconds);
	std::thread second([&] { client.driver()->startFrame(kFrameSeconds); });
	second.join();
	FAIL("startFrame on a second thread did NOT fire the session's thread check - the check is vacuous in this target");
}

TEST_CASE("HeadlessSession.AServiceNetOpOffOgNetsIoThreadTripsTheExactRow", "[.][HeadlessSessionDeath]")
{
	PeerLog log;
	const ogsimhoststd::PeerScope scope(log.context);
	ognet::test::VirtualNetwork network(ognet::test::NetworkMode::Steady);
	Peer client(network.addHost(10u), endpointConfig(ognet::Role::Client));
	REQUIRE(client.open(ognet::test::virtualHostAddress(kServerHostIndex, kServerPort)));
	REQUIRE(frameUntil(client, [&] { return client.netIoThread() != std::thread::id{}; }));
	client.startSession(shippedNetcodeConfig(), arena());
	const Runtime::TickHost tickHost{ &client.runtime() };
	CHECK_FALSE(tickHost.threads().isAllowed(ogsession::SessionOp::ServiceNet));
	std::thread stray([&] { tickHost.threads().checkOp(ogsession::SessionOp::ServiceNet); });
	stray.join();
	FAIL("a prediction ServiceNet op on a thread that is not og-net's I/O thread did NOT fire the exact row's check");
}
#endif
