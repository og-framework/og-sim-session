// SPDX-License-Identifier: MPL-2.0
#if WITH_LOW_LEVEL_TESTS && __has_include("OGSimulationJolt/JoltTickWorldHost.h")
#include "catch_amalgamated.hpp"

#include "HeadlessScenario.h"
#include "OGNet/Backend/BsdDatagramBackend.h"
#include "OGSimHostStd/StdSessionHost.h"

#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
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
		if (!peer.open(std::nullopt))
			return;
		net.serverOpened(kServerHostIndex);
		peer.startSession(shippedNetcodeConfig(), arena());
		serverUp.store(true);
		run.serverFramed = frameUntil(peer, [&]
		{
			peer.admitConnections([](const ogsimhoststd::ConnectionChange&) {});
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
		if (!peer.open(net.serverAddress()))
			return;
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

struct HookCall
{
	std::string     text;
	std::uint32_t   simId = 0u;
	std::thread::id thread;
	bool            inStartSession = false;
};

class CallLog
{
public:
	std::atomic<bool> inStartSession{ false };

	void add(std::string text, std::uint32_t simId)
	{
		const std::lock_guard<std::mutex> lock(m_mutex);
		m_calls.push_back(HookCall{ std::move(text), simId, std::this_thread::get_id(), inStartSession.load() });
	}

	std::vector<HookCall> calls() const
	{
		const std::lock_guard<std::mutex> lock(m_mutex);
		return m_calls;
	}

private:
	mutable std::mutex    m_mutex;
	std::vector<HookCall> m_calls;
};

inline std::string flag(bool value)
{
	return value ? "1" : "0";
}

class RecordingGame : public HsGame
{
public:
	explicit RecordingGame(CallLog* log) : m_log(log) {}

	void beforeWorldBuild(bool isAuthority, bool compositionExists, HsStaticData&)
	{
		m_log->add("beforeWorldBuild(" + flag(isAuthority) + ", " + flag(compositionExists) + ")", 0u);
	}

	void afterSessionConfigured(bool isAuthority) { m_log->add("afterSessionConfigured(" + flag(isAuthority) + ")", 0u); }

	void afterBodiesCreated(HsSim&, std::uint32_t simId, bool isAuthority)
	{
		m_log->add("afterBodiesCreated(" + std::to_string(simId) + ", " + flag(isAuthority) + ")", simId);
	}

	void afterRegistered(std::uint32_t simId, bool isAuthority)
	{
		m_log->add("afterRegistered(" + std::to_string(simId) + ", " + flag(isAuthority) + ")", simId);
	}

	void onUnregistered(std::uint32_t simId) { m_log->add("onUnregistered(" + std::to_string(simId) + ")", simId); }

	void presentAuthoritySlice(std::uint32_t simId, const AuthorityPresentationSlice&)
	{
		m_log->add("presentAuthoritySlice(" + std::to_string(simId) + ")", simId);
	}

private:
	CallLog* m_log = nullptr;
};

struct RecordingTraits : HsGameTraits
{
	using Game = RecordingGame;
};

using RecordingPeer = ogsimhoststd::StdSessionHost<RecordingTraits>;

constexpr std::uint32_t kRecordedClientFrames = 60u;
const std::string       kPresentAuthoritySlice = "presentAuthoritySlice(";

struct RecordedPeer
{
	std::vector<HookCall> calls;
	std::thread::id       frameThread;
};

inline std::string sequenceOf(const RecordedPeer& peer)
{
	std::string sequence;
	for (const HookCall& call : peer.calls)
	{
		if (call.text.rfind(kPresentAuthoritySlice, 0) == 0)
			continue;
		sequence += (sequence.empty() ? "" : ", ") + call.text;
	}
	return sequence;
}

struct SliceCount
{
	std::uint32_t calls = 0u;
	std::uint32_t forId1 = 0u;
};

inline SliceCount slicesOf(const RecordedPeer& peer)
{
	SliceCount count;
	for (const HookCall& call : peer.calls)
	{
		if (call.text.rfind(kPresentAuthoritySlice, 0) != 0)
			continue;
		++count.calls;
		count.forId1 += call.simId == 1u ? 1u : 0u;
	}
	return count;
}

inline std::uint32_t callsOffTheFrameThread(const RecordedPeer& peer)
{
	std::uint32_t off = 0u;
	for (const HookCall& call : peer.calls)
		off += call.thread != peer.frameThread ? 1u : 0u;
	return off;
}

inline std::string hooksOffTheFrameThread(const RecordedPeer& peer)
{
	std::string hooks;
	for (const HookCall& call : peer.calls)
	{
		if (call.thread != peer.frameThread)
			hooks += (hooks.empty() ? "" : ", ") + call.text + (call.inStartSession ? " in startSession" : "");
	}
	return hooks;
}

constexpr std::uint32_t floatBits(float value)
{
	return std::bit_cast<std::uint32_t>(value);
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
		if (!peer.open(std::nullopt))
			return;
		net.serverOpened(kServerHostIndex);
		peer.startSession(shippedNetcodeConfig(), arena());
		serverUp.store(true);
		frameUntil(peer, [&]
		{
			peer.admitConnections([](const ogsimhoststd::ConnectionChange&) {});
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
		if (!peer.open(net.serverAddress()))
			return;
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
		if (!peer.open(std::nullopt))
			return;
		net.serverOpened(kServerHostIndex);
		peer.startSession(shippedNetcodeConfig(), arena());
		serverUp.store(true);
		frameUntil(peer, [&]
		{
			peer.admitConnections([](const ogsimhoststd::ConnectionChange&) {});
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
		if (!peer.open(net.serverAddress()))
			return;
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

TEST_CASE("StdSessionHost.ThePortCallsItsGamesHooksInUnrealsOrderOnEachPeersFrameThread", "[Session][StdSessionHost]")
{
	UdpNet net;
	PeerLog serverLog, clientLog;
	CallLog serverCalls, clientCalls;
	RecordedPeer server, client;
	std::atomic<bool> serverUp{ false };
	std::optional<std::uint32_t> ownId;
	bool serverSawTheJoin = false;
	bool serverSawTheLeave = false;
	bool clientRegistered = false;

	std::thread serverThread([&]
	{
		server.frameThread = std::this_thread::get_id();
		const ogsimhoststd::PeerScope scope(serverLog.context);
		RecordingPeer peer(net.backendFor(kServerHostIndex, ognet::Role::Server), endpointConfig(ognet::Role::Server,
			net.serverBindPort()), &serverCalls);
		if (!peer.open(std::nullopt))
			return;
		net.serverOpened(kServerHostIndex);
		serverCalls.inStartSession.store(true);
		peer.startSession(shippedNetcodeConfig(), arena());
		serverCalls.inStartSession.store(false);
		serverUp.store(true);
		const auto admit = [&] { peer.admitConnections([](const ogsimhoststd::ConnectionChange&) {}); };
		serverSawTheJoin = frameUntil(peer, [&] { admit(); return peer.known(1u); });
		serverSawTheLeave = serverSawTheJoin && frameUntil(peer, [&] { admit(); return !peer.known(1u); });
		peer.close();
		peer.stopSession();
	});
	REQUIRE(waitFor(serverUp));
	std::this_thread::sleep_for(std::chrono::duration<double>(kAuthorityWarmupSeconds));
	std::thread clientThread([&]
	{
		client.frameThread = std::this_thread::get_id();
		const ogsimhoststd::PeerScope scope(clientLog.context);
		RecordingPeer peer(net.backendFor(10u, ognet::Role::Client), endpointConfig(ognet::Role::Client), &clientCalls);
		if (!peer.open(net.serverAddress()))
			return;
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
			clientCalls.inStartSession.store(true);
			peer.startSession(shippedNetcodeConfig(), arena());
			clientCalls.inStartSession.store(false);
			peer.addEntity(RecordingPeer::Entity{ *ownId, kInvalidSimConnection, true, prototypeOf(*ownId), scriptedProvider(*ownId) });
			clientRegistered = frameUntil(peer, [&] { return peer.registered(*ownId); });
			for (std::uint32_t frames = 0u; clientRegistered && frames < kRecordedClientFrames; ++frames)
			{
				std::this_thread::sleep_for(std::chrono::duration<double>(kFrameSeconds));
				peer.frame(kFrameSeconds);
			}
		}
		peer.close();
		peer.stopSession();
	});
	clientThread.join();
	serverThread.join();
	server.calls = serverCalls.calls();
	client.calls = clientCalls.calls();

	const SliceCount serverSlices = slicesOf(server);
	const SliceCount clientSlices = slicesOf(client);
	INFO("authority: " << sequenceOf(server) << "; " << serverSlices.calls << " presentAuthoritySlice calls, " << serverSlices.forId1
		<< " for id 1; off its frame thread: [" << hooksOffTheFrameThread(server) << "]");
	INFO("client: " << sequenceOf(client) << "; " << clientSlices.calls << " presentAuthoritySlice calls; off its frame thread: ["
		<< hooksOffTheFrameThread(client) << "]");
	REQUIRE(ownId.has_value());
	CHECK(*ownId == 1u);
	CHECK(clientRegistered);
	CHECK(serverSawTheJoin);
	CHECK(serverSawTheLeave);
	CHECK(sequenceOf(server) == "beforeWorldBuild(1, 0), afterSessionConfigured(1), afterBodiesCreated(1, 1), afterRegistered(1, 1), "
		"onUnregistered(1)");
	CHECK(sequenceOf(client) == "beforeWorldBuild(0, 0), afterSessionConfigured(0), afterBodiesCreated(1, 0), afterRegistered(1, 0), "
		"onUnregistered(1)");
	CHECK(serverSlices.calls >= 1u);
	CHECK(serverSlices.forId1 == serverSlices.calls);
	CHECK(clientSlices.calls == 0u);
	CHECK(hooksOffTheFrameThread(server) == "afterSessionConfigured(1) in startSession");
	CHECK(callsOffTheFrameThread(server) == 1u);
	CHECK(callsOffTheFrameThread(client) == 0u);
}

TEST_CASE("StdSessionHost.ThePresentControlsAreTheDefaultsWithTheGamesParkSnap", "[Session][StdSessionHost]")
{
	UdpNet net;
	PeerLog log;
	const ogsimhoststd::PeerScope scope(log.context);
	Peer peer(net.backendFor(kServerHostIndex, ognet::Role::Server), endpointConfig(ognet::Role::Server, net.serverBindPort()));
	const PresentControls controls = peer.core().port().presentControls();
	const PresentControls defaults{};
	CHECK(floatBits(controls.delaySteps) == floatBits(defaults.delaySteps));
	CHECK(controls.newestOnly == defaults.newestOnly);
	CHECK(floatBits(controls.correctionSeconds) == floatBits(defaults.correctionSeconds));
	CHECK(floatBits(controls.maxCorrection) == floatBits(defaults.maxCorrection));
	CHECK(floatBits(controls.desyncSeconds) == floatBits(defaults.desyncSeconds));
	CHECK(controls.traceFrames == defaults.traceFrames);
	CHECK(floatBits(controls.parkSnap) == floatBits(defaults.parkSnap));
	CHECK(std::isinf(controls.parkSnap));
	CHECK(controls.parkSnap > 0.f);
	STATIC_REQUIRE(floatBits(HsGame::kParkSnap) == floatBits(std::numeric_limits<float>::infinity()));
}

TEST_CASE("StdSessionHost.OpenOnAPortInUseReturnsFalseWithoutAnAbort", "[Session][StdSessionHost]")
{
	UdpNet net;
	PeerLog log;
	const ogsimhoststd::PeerScope scope(log.context);
	Peer first(net.backendFor(kServerHostIndex, ognet::Role::Server), endpointConfig(ognet::Role::Server, net.serverBindPort()));
	REQUIRE(first.open(std::nullopt));
	net.serverOpened(kServerHostIndex);
	const std::uint16_t taken = net.serverPort.load();
	{
		Peer second(net.backendFor(2u, ognet::Role::Server), endpointConfig(ognet::Role::Server, taken));
		CHECK_FALSE(second.open(std::nullopt));
	}
	INFO("port " << taken << "; the host's log has " << log.size() << " lines");
	CHECK(countContaining(log, "[Error][SimHost.Open] og-net's endpoint did not start") == 1u);
	first.close();
}

TEST_CASE("StdSessionHost.StartFrameFromASecondThreadTripsTheThreadCheckOverUdp", "[.][StdSessionHostDeath]")
{
	PeerLog log;
	const ogsimhoststd::PeerScope scope(log.context);
	UdpNet net;
	Peer client(net.backendFor(10u, ognet::Role::Client), endpointConfig(ognet::Role::Client));
	REQUIRE(client.open(loopback(9u)));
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
	REQUIRE(client.open(loopback(9u)));
	REQUIRE(frameUntil(client, [&] { return client.netIoThread() != std::thread::id{}; }));
	client.startSession(shippedNetcodeConfig(), arena());
	const Runtime::TickHost tickHost{ &client.runtime() };
	CHECK_FALSE(tickHost.threads().isAllowed(ogsession::SessionOp::ServiceNet));
	std::thread stray([&] { tickHost.threads().checkOp(ogsession::SessionOp::ServiceNet); });
	stray.join();
	FAIL("a prediction ServiceNet op on a thread that is not og-net's I/O thread did NOT fire the exact row's check");
}
#endif
