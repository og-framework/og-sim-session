// SPDX-License-Identifier: MPL-2.0
#if WITH_LOW_LEVEL_TESTS && __has_include("OGSimulationJolt/JoltTickWorldHost.h")
#include "catch_amalgamated.hpp"

#include "HeadlessScenario.h"
#include "OGNet/Backend/BsdDatagramBackend.h"
#include "OGSimHostStd/StdSessionHost.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace stdSessionHostTest
{
using namespace headlessSessionTest;

ognet::Address loopback(std::uint16_t port)
{
	const std::optional<ognet::Address> address = ognet::BsdDatagramBackend::resolve("127.0.0.1", port);
	OG_CHECK(address.has_value(), "stdSessionHostTest::loopback: 127.0.0.1 resolves");
	return *address;
}

struct UdpNet
{
	std::mutex                                                      mutex;
	std::map<std::uint8_t, std::unique_ptr<ognet::BsdDatagramBackend>> backends;
	std::atomic<std::uint16_t>                                      serverPort{ 0u };

	ognet::BsdDatagramBackend& backendFor(std::uint8_t hostIndex, ognet::Role role)
	{
		const std::lock_guard<std::mutex> lock(mutex);
		std::unique_ptr<ognet::BsdDatagramBackend>& backend = backends[hostIndex];
		OG_CHECK(backend == nullptr, "stdSessionHostTest::UdpNet: one backend per host index");
		backend = std::make_unique<ognet::BsdDatagramBackend>(ogsimhoststd::udpBackendOptions(role, loopback(0u)));
		return *backend;
	}

	std::uint16_t serverBindPort() const { return 0u; }

	void serverOpened(std::uint8_t hostIndex)
	{
		const std::lock_guard<std::mutex> lock(mutex);
		const std::optional<ognet::Address> local = backends.at(hostIndex)->localAddress();
		OG_CHECK(local.has_value() && local->port != 0u, "stdSessionHostTest::UdpNet: the server's socket is bound to a port");
		serverPort.store(local->port);
	}

	ognet::Address serverAddress() const
	{
		OG_CHECK(serverPort.load() != 0u, "stdSessionHostTest::UdpNet: a client connects after the server opened");
		return loopback(serverPort.load());
	}
};

class NoAnchorPoseTable : public ogsimhoststd::PoseTable
{
public:
	std::optional<glm::vec3> readAnchor(std::uint32_t) const { return std::nullopt; }
};

static_assert(TickDriverRenderSink<NoAnchorPoseTable>, "the negative control is still a render sink");

struct PoseCount
{
	std::uint32_t registered = 0u;
	std::uint32_t applied = 0u;
	std::uint32_t registeredWithoutPose = 0u;
};

template <typename PeerT>
PoseCount countPoses(PeerT& peer)
{
	PoseCount count;
	const std::map<std::uint32_t, ogsimhoststd::Pose> poses = peer.renderSink().poses();
	for (std::uint32_t simId = 1u; simId <= kMaxSimId; ++simId)
	{
		if (!peer.registered(simId))
			continue;
		++count.registered;
		const auto pose = poses.find(simId);
		const bool applied = pose != poses.end() && pose->second.applied;
		count.applied += applied ? 1u : 0u;
		count.registeredWithoutPose += applied ? 0u : 1u;
	}
	return count;
}

struct PoseRun
{
	PoseCount     server;
	PoseCount     client1;
	PoseCount     client2;
	std::uint32_t client1Frames = 0u;
	std::uint32_t client2Frames = 0u;
	bool          allRegistered = false;
	bool          serverFramed = false;
	std::uint32_t serverRefusals = 0u;
	bool          serverKnows1 = false;
	bool          serverKnows2 = false;
	std::size_t   serverLines = 0u;
};

constexpr std::uint32_t kPoseFrames = 30u;

template <typename RenderSinkT>
PoseRun runPoseSession()
{
	using PeerT = PeerWith<RenderSinkT>;
	UdpNet net;
	PeerLog serverLog, client1Log, client2Log;
	std::atomic<bool> serverUp{ false };
	std::atomic<bool> stop{ false };
	std::atomic<bool> countServer{ false };
	std::atomic<bool> serverCounted{ false };
	std::atomic<int> clientsDone{ 0 };
	PoseRun run;

	std::thread server([&]
	{
		const ogsimhoststd::PeerScope scope(serverLog.context);
		PeerT peer(net.backendFor(kServerHostIndex, ognet::Role::Server), endpointConfig(ognet::Role::Server, net.serverBindPort()));
		peer.open(std::nullopt);
		net.serverOpened(kServerHostIndex);
		peer.startSession(shippedNetcodeConfig(), arena());
		serverUp.store(true);
		run.serverFramed = frameUntil(peer, [&]
		{
			peer.admitConnections(&prototypeOf, [](const ogsimhoststd::ConnectionChange&) {});
			if (countServer.load() && !serverCounted.load())
			{
				run.server = countPoses(peer);
				run.serverRefusals = peer.refusals();
				run.serverKnows1 = peer.known(1u);
				run.serverKnows2 = peer.known(2u);
				serverCounted.store(true);
			}
			return stop.load();
		});
		peer.close();
		peer.stopSession();
	});

	const auto client = [&](std::uint8_t hostIndex, PeerLog& log, PoseCount& out, std::uint32_t& frames)
	{
		const ogsimhoststd::PeerScope scope(log.context);
		PeerT peer(net.backendFor(hostIndex, ognet::Role::Client), endpointConfig(ognet::Role::Client));
		peer.open(net.serverAddress());
		std::optional<std::uint32_t> ownId;
		const bool joined = frameUntil(peer, [&]
		{
			for (const ogsimnet::RosterEntry& entry : peer.lanes().client()->roster().entries())
			{
				if (entry.isLocal())
					ownId = entry.simId;
			}
			return ownId.has_value() && peer.lanes().client()->heldClockSample().has_value();
		});
		if (joined)
		{
			peer.startSession(shippedNetcodeConfig(), arena());
			peer.addEntity(typename PeerT::Entity{ *ownId, kInvalidSimConnection, true, prototypeOf(*ownId), scriptedProvider(*ownId) });
			frameUntil(peer, [&]
			{
				for (std::uint32_t simId = 1u; simId <= kMaxSimId; ++simId)
				{
					if (simId != *ownId && !peer.known(simId) && peer.runtime().bindStep(simId, false) == ogsimnet::BindStep::Ready)
						peer.addEntity(typename PeerT::Entity{ simId, kInvalidSimConnection, false, prototypeOf(simId), {} });
				}
				return peer.registered(1u) && peer.registered(2u);
			});
			for (frames = 1u; frames <= kPoseFrames; ++frames)
			{
				std::this_thread::sleep_for(std::chrono::duration<double>(kFrameSeconds));
				peer.frame(kFrameSeconds);
				out = countPoses(peer);
				if (out.registeredWithoutPose == 0u)
					break;
			}
		}
		++clientsDone;
		frameUntil(peer, [&] { return stop.load(); });
		peer.close();
		peer.stopSession();
	};

	REQUIRE(waitFor(serverUp));
	std::this_thread::sleep_for(std::chrono::duration<double>(kAuthorityWarmupSeconds));
	std::thread client1([&] { client(10u, client1Log, run.client1, run.client1Frames); });
	std::thread client2([&] { client(11u, client2Log, run.client2, run.client2Frames); });
	while (clientsDone.load() < 2)
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	std::this_thread::sleep_for(std::chrono::duration<double>(0.2));
	countServer.store(true);
	const double giveUp = ogsimhoststd::monotonicSeconds() + kGiveUpSeconds;
	while (!serverCounted.load() && ogsimhoststd::monotonicSeconds() < giveUp)
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	stop.store(true);
	client1.join();
	client2.join();
	server.join();
	run.allRegistered = run.client1.registered == 2u && run.client2.registered == 2u && run.server.registered == 2u;
	run.serverLines = serverLog.size();
	if (const char* const path = std::getenv("OG_SIM_HOST_TEST_LOG"))
	{
		if (std::FILE* const file = std::fopen(path, "w"))
		{
			for (const Line& line : serverLog.lines())
				std::fprintf(file, "%.6f %s\n", line.seconds, line.text.c_str());
			std::fclose(file);
		}
	}
	return run;
}
} // namespace stdSessionHostTest

using namespace stdSessionHostTest;

TEST_CASE("StdSessionHost.OneAuthorityAndTwoClientsRunTheScriptedSessionOverUdp", "[Session][StdSessionHost]")
{
	UdpNet net;
	runHeadlessScenario(net);
}

TEST_CASE("StdSessionHost.PosesExistForEveryBrawlerAfterTheFirstPresentedFrame", "[Session][StdSessionHost]")
{
	const PoseRun run = runPoseSession<ogsimhoststd::PoseTable>();
	INFO("registered/applied: server " << run.server.registered << "/" << run.server.applied << ", client 1 " << run.client1.registered
		<< "/" << run.client1.applied << ", client 2 " << run.client2.registered << "/" << run.client2.applied << "; frames after "
		<< "registration until every pose: client 1 " << run.client1Frames << ", client 2 " << run.client2Frames);
	WARN("[StdSessionHost.Poses] frames after registration until every pose: client 1 " << run.client1Frames << ", client 2 "
		<< run.client2Frames);
	REQUIRE(run.allRegistered);
	CHECK(run.client1.registeredWithoutPose == 0u);
	CHECK(run.client2.registeredWithoutPose == 0u);
	CHECK(run.server.registeredWithoutPose == 0u);
}

TEST_CASE("StdSessionHost.WithoutAHeldAnchorThePresenterAppliesNoPose", "[Session][StdSessionHost]")
{
	const PoseRun run = runPoseSession<NoAnchorPoseTable>();
	INFO("registered/applied: server " << run.server.registered << "/" << run.server.applied << ", client 1 " << run.client1.registered
		<< "/" << run.client1.applied << ", client 2 " << run.client2.registered << "/" << run.client2.applied << "; server framed "
		<< run.serverFramed << ", refusals " << run.serverRefusals << ", knows 1 " << run.serverKnows1 << ", knows 2 "
		<< run.serverKnows2 << ", log lines " << run.serverLines);
	REQUIRE(run.allRegistered);
	CHECK(run.client1.applied == 0u);
	CHECK(run.client2.applied == 0u);
	CHECK(run.server.applied == 0u);
}

TEST_CASE("StdSessionHost.ALocalCharacterReadsTheLatestInputPostedForIt", "[Session][StdSessionHost]")
{
	constexpr std::int32_t kPosted = 1234;
	UdpNet net;
	IntegrateLog authorityLog;
	PeerLog serverLog, clientLog;
	std::atomic<bool> serverUp{ false };
	std::atomic<bool> stop{ false };
	std::atomic<bool> posted{ false };
	std::optional<std::uint32_t> ownId;
	double postedAt = 0.0;

	std::thread server([&]
	{
		const ogsimhoststd::PeerScope scope(serverLog.context);
		Peer peer(net.backendFor(kServerHostIndex, ognet::Role::Server), endpointConfig(ognet::Role::Server, net.serverBindPort()));
		peer.runtime().editStaticData().log = &authorityLog;
		peer.open(std::nullopt);
		net.serverOpened(kServerHostIndex);
		peer.startSession(shippedNetcodeConfig(), arena());
		serverUp.store(true);
		frameUntil(peer, [&]
		{
			peer.admitConnections(&prototypeOf, [](const ogsimhoststd::ConnectionChange&) {});
			return stop.load();
		});
		peer.close();
		peer.stopSession();
	});
	REQUIRE(waitFor(serverUp));
	std::this_thread::sleep_for(std::chrono::duration<double>(kAuthorityWarmupSeconds));
	std::thread client([&]
	{
		const ogsimhoststd::PeerScope scope(clientLog.context);
		Peer peer(net.backendFor(10u, ognet::Role::Client), endpointConfig(ognet::Role::Client));
		peer.open(net.serverAddress());
		const bool joined = frameUntil(peer, [&]
		{
			for (const ogsimnet::RosterEntry& entry : peer.lanes().client()->roster().entries())
			{
				if (entry.isLocal())
					ownId = entry.simId;
			}
			return ownId.has_value() && peer.lanes().client()->heldClockSample().has_value();
		});
		if (joined)
		{
			peer.startSession(shippedNetcodeConfig(), arena());
			peer.addEntity(Entity{ *ownId, kInvalidSimConnection, true, prototypeOf(*ownId), peer.mailboxProvider(*ownId) });
			frameUntil(peer, [&]
			{
				if (peer.registered(*ownId))
				{
					peer.postInput(*ownId, HsInput{ kPosted });
					if (!posted.exchange(true))
						postedAt = ogsimhoststd::monotonicSeconds();
				}
				return posted.load() && ogsimhoststd::monotonicSeconds() > postedAt + 2.0;
			});
		}
		stop.store(true);
		peer.close();
		peer.stopSession();
	});
	client.join();
	server.join();
	REQUIRE(ownId.has_value());
	REQUIRE(posted.load());
	std::uint32_t neutral = 0u;
	std::uint32_t mailbox = 0u;
	std::uint32_t other = 0u;
	for (const IntegrateRecord& record : authorityLog.records())
	{
		if (record.id != *ownId)
			continue;
		neutral += record.input == HsGame::neutralInput().value ? 1u : 0u;
		mailbox += record.input == kPosted ? 1u : 0u;
		other += record.input != HsGame::neutralInput().value && record.input != kPosted ? 1u : 0u;
	}
	INFO("the authority integrated the client's character with the neutral input " << neutral << " times, the posted input "
		<< mailbox << " times and another input " << other << " times");
	CHECK(mailbox >= 60u);
	CHECK(other == 0u);
}

TEST_CASE("StdSessionHost.AClientRemovesItsOwnCharacterAndReleasesItsHoldOnceUnregistered", "[Session][StdSessionHost]")
{
	UdpNet net;
	PeerLog serverLog, clientLog;
	std::atomic<bool> serverUp{ false };
	std::atomic<bool> stop{ false };
	std::optional<std::uint32_t> ownId;
	bool registeredBeforeRemoval = false;
	bool registeredAfterRemoval = true;
	std::size_t heldAfterRemoval = 0u;
	bool released = false;
	std::size_t heldAtClose = 1u;

	std::thread server([&]
	{
		const ogsimhoststd::PeerScope scope(serverLog.context);
		Peer peer(net.backendFor(kServerHostIndex, ognet::Role::Server), endpointConfig(ognet::Role::Server, net.serverBindPort()));
		peer.open(std::nullopt);
		net.serverOpened(kServerHostIndex);
		peer.startSession(shippedNetcodeConfig(), arena());
		serverUp.store(true);
		frameUntil(peer, [&]
		{
			peer.admitConnections(&prototypeOf, [](const ogsimhoststd::ConnectionChange&) {});
			return stop.load();
		});
		peer.close();
		peer.stopSession();
	});
	REQUIRE(waitFor(serverUp));
	std::this_thread::sleep_for(std::chrono::duration<double>(kAuthorityWarmupSeconds));
	std::thread client([&]
	{
		const ogsimhoststd::PeerScope scope(clientLog.context);
		Peer peer(net.backendFor(10u, ognet::Role::Client), endpointConfig(ognet::Role::Client));
		peer.open(net.serverAddress());
		const bool joined = frameUntil(peer, [&]
		{
			for (const ogsimnet::RosterEntry& entry : peer.lanes().client()->roster().entries())
			{
				if (entry.isLocal())
					ownId = entry.simId;
			}
			return ownId.has_value() && peer.lanes().client()->heldClockSample().has_value();
		});
		if (joined)
		{
			peer.startSession(shippedNetcodeConfig(), arena());
			peer.addEntity(Entity{ *ownId, kInvalidSimConnection, true, prototypeOf(*ownId), scriptedProvider(*ownId) });
			registeredBeforeRemoval = frameUntil(peer, [&] { return peer.registered(*ownId); });
			if (registeredBeforeRemoval)
			{
				peer.removeEntity(*ownId);
				registeredAfterRemoval = peer.registered(*ownId);
				heldAfterRemoval = peer.core().heldUntilUnregistered(*ownId);
				released = frameUntil(peer, [&] { return peer.core().heldUntilUnregistered(*ownId) == 0u; });
			}
			heldAtClose = peer.core().heldUntilUnregistered(*ownId);
		}
		stop.store(true);
		peer.close();
		peer.stopSession();
	});
	client.join();
	server.join();
	REQUIRE(ownId.has_value());
	REQUIRE(registeredBeforeRemoval);
	CHECK(!registeredAfterRemoval);
	CHECK(heldAfterRemoval == 1u);
	CHECK(released);
	CHECK(heldAtClose == 0u);
}

TEST_CASE("StdSessionHost.StartFrameFromASecondThreadTripsTheThreadCheckOverUdp", "[.][StdSessionHostDeath]")
{
	PeerLog log;
	const ogsimhoststd::PeerScope scope(log.context);
	UdpNet net;
	Peer client(net.backendFor(10u, ognet::Role::Client), endpointConfig(ognet::Role::Client));
	client.open(loopback(9u));
	REQUIRE(frameUntil(client, [&] { return client.netIoThread() != std::thread::id{}; }));
	client.startSession(shippedNetcodeConfig(), arena());
	REQUIRE(client.driver() != nullptr);
	client.frame(kFrameSeconds);
	std::thread second([&] { client.driver()->startFrame(kFrameSeconds); });
	second.join();
	FAIL("startFrame on a second thread did NOT fire the session's thread check - the check is vacuous in this target");
}

TEST_CASE("StdSessionHost.AServiceNetOpOffOgNetsIoThreadTripsTheExactRowOverUdp", "[.][StdSessionHostDeath]")
{
	PeerLog log;
	const ogsimhoststd::PeerScope scope(log.context);
	UdpNet net;
	Peer client(net.backendFor(10u, ognet::Role::Client), endpointConfig(ognet::Role::Client));
	client.open(loopback(9u));
	REQUIRE(frameUntil(client, [&] { return client.netIoThread() != std::thread::id{}; }));
	client.startSession(shippedNetcodeConfig(), arena());
	const Runtime::TickHost tickHost{ &client.runtime() };
	CHECK_FALSE(tickHost.threads().isAllowed(ogsession::SessionOp::ServiceNet));
	std::thread stray([&] { tickHost.threads().checkOp(ogsession::SessionOp::ServiceNet); });
	stray.join();
	FAIL("a prediction ServiceNet op on a thread that is not og-net's I/O thread did NOT fire the exact row's check");
}
#endif
