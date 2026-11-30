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

TEST_CASE("HeadlessSession.StartFrameFromASecondThreadTripsTheThreadCheck", "[.][HeadlessSessionDeath]")
{
	PeerLog log;
	const ogsimhoststd::PeerScope scope(log.context);
	ognet::test::VirtualNetwork network(ognet::test::NetworkMode::Steady);
	Peer client(network.addHost(10u), endpointConfig(ognet::Role::Client));
	client.open(ognet::test::virtualHostAddress(kServerHostIndex, kServerPort));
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
	client.open(ognet::test::virtualHostAddress(kServerHostIndex, kServerPort));
	REQUIRE(frameUntil(client, [&] { return client.netIoThread() != std::thread::id{}; }));
	client.startSession(shippedNetcodeConfig(), arena());
	const Runtime::TickHost tickHost{ &client.runtime() };
	CHECK_FALSE(tickHost.threads().isAllowed(ogsession::SessionOp::ServiceNet));
	std::thread stray([&] { tickHost.threads().checkOp(ogsession::SessionOp::ServiceNet); });
	stray.join();
	FAIL("a prediction ServiceNet op on a thread that is not og-net's I/O thread did NOT fire the exact row's check");
}
#endif
