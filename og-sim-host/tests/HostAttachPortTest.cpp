// SPDX-License-Identifier: MPL-2.0
#if WITH_LOW_LEVEL_TESTS && __has_include("OGSimulationJolt/JoltTickWorldHost.h")
#include "catch_amalgamated.hpp"

#include "HeadlessScenario.h"
#include "OGSimHost/HostPort.h"
#include "OGSimHost/SessionHostCore.h"
#include "OGSimHostStd/StdPlatform.h"
#include "OGSimHostStd/StdSessionHost.h"
#include "OGSimHostStd/StdSessionLink.h"
#include "VirtualNetwork.h"

#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

namespace hostAttachPortTest
{
using namespace headlessSessionTest;

struct MockComponent
{
	int  holds = 0;
	int  everHeld = 0;
	bool alive = true;
};

struct MockStrongRef
{
	MockComponent* component = nullptr;
};

struct MockEntityPolicy
{
	using Handle = MockComponent*;
	using Held   = MockStrongRef;

	static inline int deadComponentReads = 0;

	static Held hold(const Handle& handle)
	{
		if (handle != nullptr)
		{
			++handle->holds;
			++handle->everHeld;
		}
		return Held{ handle };
	}

	static void release(Held& held)
	{
		if (held.component != nullptr)
			--held.component->holds;
		held.component = nullptr;
	}

	static ogsession::EntityKey entityKeyOf(const Handle& handle, std::uint32_t)
	{
		return ogsession::EntityKey{ handle != nullptr && handle->alive ? reinterpret_cast<std::uintptr_t>(handle) : 0u };
	}

	static std::uint64_t bodyKeyOf(ogsession::EntityKey key)
	{
		if (key.value != 0u && !reinterpret_cast<const MockComponent*>(key.value)->alive)
			++deadComponentReads;
		return key.value;
	}

	static std::string debugNameOf(const Handle&, std::uint32_t simId) { return "component" + std::to_string(simId); }
};

template <typename LinkT>
class MockNetDriver;

template <typename RuntimeT>
class DriverLanes : public ogsimhoststd::Lanes<HsComposition, RuntimeT>
{
public:
	DriverLanes(const DriverLanes&) = delete;
	DriverLanes& operator=(const DriverLanes&) = delete;

private:
	template <typename LinkT>
	friend class MockNetDriver;

	explicit DriverLanes(bool isServer) : ogsimhoststd::Lanes<HsComposition, RuntimeT>(isServer) {}
};

template <typename LinkT>
class MockNetDriver
{
public:
	template <typename BackendT>
	MockNetDriver(BackendT& backend, const ognet::EndpointConfig& config)
		: m_lanes(config.role == ognet::Role::Server)
		, m_endpoint(m_netThreads, backend, config)
	{
	}

	LinkT* simLanes() { return &m_lanes; }
	ogsimhoststd::Endpoint& endpoint() { return m_endpoint; }
	std::thread::id netIoThread() const { return m_netThreads.started(); }

	void open(std::optional<ognet::Address> server)
	{
		m_lanes.beforeStart(m_endpoint);
		OG_CHECK(m_endpoint.start(), "hostAttachPortTest::MockNetDriver::open: og-net's endpoint did not start");
		if (server.has_value())
			m_endpoint.startOwnThread();
		m_lanes.markStarted();
		if (server.has_value())
			m_endpoint.connect(*server);
	}

	void close()
	{
		m_lanes.beforeStop();
		m_endpoint.stop();
	}

private:
	ogsimhoststd::PeerThreads m_netThreads;
	LinkT                     m_lanes;
	ogsimhoststd::Endpoint    m_endpoint;
};

class MockAttachPort
{
public:
	using GameTraits   = HsGameTraits;
	using Engine       = ogsimhoststd::Engine;
	using ClockEngine  = ogsimhoststd::ClockEngine;
	using Runtime      = ogsimhost::HostRuntime<MockAttachPort>;
	using Link         = DriverLanes<Runtime>;
	using Diagnostics  = ogsimhoststd::Diagnostics<HsInput>;
	using Server       = ogsimnet::SimNetServer<HsComposition, typename Link::ServerHost, typename Link::Transport>;
	using Idle         = ogsimnet::SimNetIdle<ogsimhoststd::Endpoint>;
	using EntityPolicy = MockEntityPolicy;
	using RenderSink   = ogsimhoststd::PoseTable;
	using NetDriver    = MockNetDriver<Link>;

	static constexpr ogsimhost::LinkOwnership kLinkOwnership = ogsimhost::LinkOwnership::Attach;

	MockAttachPort(NetDriver* netDriver, bool isAuthority) : m_netDriver(netDriver), m_isAuthority(isAuthority) {}

	Engine&         engine() { return m_engine; }
	Diagnostics&    diagnostics() { return m_diagnostics; }
	RenderSink&     renderSink() { return m_renderSink; }
	Link*           link() { return m_netDriver != nullptr ? m_netDriver->simLanes() : nullptr; }
	bool            isAuthority() const { return m_isAuthority; }
	PresentControls presentControls() const { return PresentControls{}; }

	void logHost(const char* line) { ogsimhoststd::logLine(line); }
	void onConfigure() { ++configured; }
	void bindDiagnosticGates() {}
	void afterPredictionConfigured() {}
	void onSessionConfigured() {}
	void sampleInput() {}
	void afterVisualization() {}
	void endFrames() { m_frameDriver = nullptr; }
	void beforePresent() { ++beforePresentCalls; }
	void afterPostPhysics() { ++afterPostPhysicsCalls; }
	void afterRegistered(std::uint32_t, bool, const EntityPolicy::Handle&) { ++registeredCalls; }

	void onUnregistered(std::uint32_t, bool runnerKnewIt)
	{
		++unregisteredCalls;
		runnerKnewItCalls += runnerKnewIt ? 1 : 0;
	}

	template <typename DriverT>
	void beginFrames(DriverT& driver)
	{
		++beginFramesCalls;
		m_frameDriver = &driver;
	}

	template <typename RuntimeT>
	typename RuntimeT::BodyRequest makeBodyRequest(RuntimeT& runtime, const ogsession::RegisterRequest& request)
	{
		const std::uint64_t key = EntityPolicy::bodyKeyOf(request.entityKey);
		return { key, request.debugName, isAuthority(), runtime.physicsSlotFor(key, request.simId), &runtime.editStaticData() };
	}

	template <typename RuntimeT, typename BodyRequestT, typename SimulatableT>
	bool createBodies(RuntimeT& runtime, const BodyRequestT& request, std::uint32_t simId, SimulatableT& simulatable)
	{
		++bodyCreations;
		return runtime.acquireAndBind(request, [](std::uint32_t) {}, simId, simulatable);
	}

	template <typename SimulatableT>
	void bodiesCreated(std::uint32_t, SimulatableT&, const EntityPolicy::Handle&, bool)
	{
		++bodiesCreatedCalls;
	}

	template <typename RuntimeT>
	void releaseBodies(RuntimeT& runtime, std::uint32_t simId, const EntityPolicy::Handle& handle)
	{
		++bodyReleases;
		const std::uint64_t bodyKey = EntityPolicy::bodyKeyOf(EntityPolicy::entityKeyOf(handle, simId));
		releasedBodyKeys.push_back(bodyKey);
		runtime.forgetBodies(simId, bodyKey, /*releaseSlot=*/false);
		runtime.releaseBodySlot(simId, bodyKey);
	}

	template <typename RuntimeT>
	void releaseHeldBodies(RuntimeT& runtime, std::uint32_t simId, const EntityPolicy::Held& held)
	{
		++heldBodyReleases;
		const std::uint64_t bodyKey = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(held.component));
		releasedBodyKeys.push_back(bodyKey);
		runtime.forgetBodies(simId, bodyKey, /*releaseSlot=*/false);
		runtime.releaseBodySlot(simId, bodyKey);
	}

	template <typename InputProviderT>
	InputProviderT wrapInputProvider(const ogsession::RegisterRequest&, InputProviderT&& provider)
	{
		return std::move(provider);
	}

	template <typename SliceT>
	void presentAuthoritySlice(std::uint32_t, const SliceT&)
	{
	}

	auto* frameDriver() { return static_cast<typename Runtime::Driver*>(m_frameDriver); }

	int configured = 0;
	int registeredCalls = 0;
	int unregisteredCalls = 0;
	int runnerKnewItCalls = 0;
	int bodyCreations = 0;
	int bodiesCreatedCalls = 0;
	int bodyReleases = 0;
	int heldBodyReleases = 0;
	std::vector<std::uint64_t> releasedBodyKeys;
	int beginFramesCalls = 0;
	int beforePresentCalls = 0;
	int afterPostPhysicsCalls = 0;

private:
	NetDriver*  m_netDriver = nullptr;
	bool        m_isAuthority = false;
	Engine      m_engine;
	Diagnostics m_diagnostics;
	RenderSink  m_renderSink;
	void*       m_frameDriver = nullptr;
};

using Core = ogsimhost::SessionHostCore<MockAttachPort>;

static_assert(ogsimhost::HostPlatformPort<MockAttachPort>,
	"an Unreal-shaped attach port (a link the net driver owns, a component-pointer handle with a strong-reference hold) models "
	"og-sim-host's HostPlatformPort (og-brawler-bevy task 3, layout review M-1)");
static_assert(MockAttachPort::kLinkOwnership == ogsimhost::LinkOwnership::Attach);
static_assert(!std::is_constructible_v<MockAttachPort::Link, bool> && !std::is_default_constructible_v<MockAttachPort::Link>,
	"the attach port's link is the net driver's: nothing but MockNetDriver can construct one, so a core that builds its own link "
	"does not compile against this port");

template <typename DoneF>
bool frameAttachUntil(MockAttachPort& port, MockAttachPort::NetDriver& netDriver, Core& core, DoneF&& done)
{
	double last = ogsimhoststd::monotonicSeconds();
	const double giveUp = last + kGiveUpSeconds;
	while (!done())
	{
		if (ogsimhoststd::monotonicSeconds() > giveUp)
			return false;
		std::this_thread::sleep_for(std::chrono::duration<double>(kFrameSeconds));
		const double now = ogsimhoststd::monotonicSeconds();
		port.engine().advanceFrame();
		netDriver.simLanes()->afterDispatch();
		core.pumpRegistrations();
		if (auto* const driver = port.frameDriver())
		{
			driver->startFrame(now - last);
			driver->endFrame(nullptr, 0);
		}
		netDriver.simLanes()->flushFrame();
		last = now;
	}
	return true;
}

template <typename BodyF>
void runAttachClient(BodyF&& body)
{
	ognet::test::VirtualNetwork network(ognet::test::NetworkMode::Steady);
	PeerLog serverLog;
	PeerLog clientLog;
	std::atomic<bool> serverUp{ false };
	std::atomic<bool> stop{ false };
	std::thread server([&]
	{
		const ogsimhoststd::PeerScope scope(serverLog.context);
		Peer peer(network.addHost(kServerHostIndex), endpointConfig(ognet::Role::Server));
		if (!peer.open(std::nullopt))
			return;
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
	{
		const ogsimhoststd::PeerScope scope(clientLog.context);
		MockAttachPort::NetDriver netDriver(network.addHost(10u), endpointConfig(ognet::Role::Client));
		MockComponent component;
		{
			MockAttachPort port(&netDriver, /*isAuthority=*/false);
			Core core(port);
			netDriver.open(ognet::test::virtualHostAddress(kServerHostIndex, kServerPort));
			std::optional<std::uint32_t> ownId;
			const bool joined = frameAttachUntil(port, netDriver, core, [&]
			{
				for (const ogsimnet::RosterEntry& entry : netDriver.simLanes()->client()->roster().entries())
				{
					if (entry.isLocal())
						ownId = entry.simId;
				}
				return ownId.has_value() && netDriver.simLanes()->client()->heldClockSample().has_value();
			});
			REQUIRE(joined);
			ogsimhost::HostStart start;
			start.requestedMaxCatchUpSteps = 60;
			start.netIoThread = netDriver.netIoThread();
			ogsimhost::HostWorld world;
			world.statics = arena();
			core.start(start, shippedNetcodeConfig(), std::move(world));
			body(port, netDriver, core, *ownId, component);
			netDriver.close();
			CHECK(core.stopSession());
		}
		CHECK(component.holds == 0);
	}
	stop.store(true);
	server.join();
}
} // namespace hostAttachPortTest

template class ogsimhost::SessionHostCore<hostAttachPortTest::MockAttachPort>;

using namespace hostAttachPortTest;

TEST_CASE("HostAttachPort.TheCoreRegistersACharacterOnALinkItDoesNotOwn", "[Session][HostAttachPort]")
{
	PeerLog log;
	const ogsimhoststd::PeerScope scope(log.context);
	ognet::test::VirtualNetwork network(ognet::test::NetworkMode::Steady);
	MockAttachPort::NetDriver netDriver(network.addHost(kServerHostIndex), endpointConfig(ognet::Role::Server));
	MockComponent component;
	{
		MockAttachPort port(&netDriver, /*isAuthority=*/true);
		Core core(port);
		netDriver.open(std::nullopt);
		ogsimhost::HostWorld world;
		world.statics = arena();
		core.start(ogsimhost::HostStart{ 60, 0.0005, false, {} }, shippedNetcodeConfig(), std::move(world));
		CHECK(port.configured == 1);
		CHECK(core.world().statics.shapes.size() == 1u);
		CHECK(core.world().physicsOnlyShapes == std::vector<std::uint8_t>{ 0u });

		core.addEntity(Core::Entity{ 1u, kInvalidSimConnection, false, prototypeOf(1u), {}, 0u, &component });
		double last = ogsimhoststd::monotonicSeconds();
		const double giveUp = last + kGiveUpSeconds;
		bool heldWhileRegistering = false;
		while ((!core.registered(1u) || core.holdsForRunner(1u)) && ogsimhoststd::monotonicSeconds() < giveUp)
		{
			std::this_thread::sleep_for(std::chrono::duration<double>(kFrameSeconds));
			const double now = ogsimhoststd::monotonicSeconds();
			port.engine().advanceFrame();
			netDriver.simLanes()->afterDispatch();
			core.pumpRegistrations();
			heldWhileRegistering = heldWhileRegistering || component.holds == 1;
			if (auto* const driver = port.frameDriver())
			{
				driver->startFrame(now - last);
				driver->endFrame(nullptr, 0);
			}
			netDriver.simLanes()->flushFrame();
			last = now;
		}
		CHECK(core.registered(1u));
		CHECK(port.bodyCreations == 0);
		CHECK(port.registeredCalls == 1);
		CHECK(component.everHeld == 1);
		CHECK(heldWhileRegistering);
		CHECK(component.holds == 0);

		netDriver.close();
		CHECK(core.stopSession());
		CHECK(port.unregisteredCalls == 1);
	}
	CHECK(component.holds == 0);
}

TEST_CASE("HostAttachPort.AClientRegistersFromTheRosterOnALinkItDoesNotOwnAndTearsDownOnLinkStop", "[Session][HostAttachPort]")
{
	ognet::test::VirtualNetwork network(ognet::test::NetworkMode::Steady);
	PeerLog serverLog;
	PeerLog clientLog;
	std::atomic<bool> serverUp{ false };
	std::atomic<bool> stop{ false };
	std::thread server([&]
	{
		const ogsimhoststd::PeerScope scope(serverLog.context);
		Peer peer(network.addHost(kServerHostIndex), endpointConfig(ognet::Role::Server));
		if (!peer.open(std::nullopt))
			return;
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

	const ogsimhoststd::PeerScope scope(clientLog.context);
	MockAttachPort::NetDriver netDriver(network.addHost(10u), endpointConfig(ognet::Role::Client));
	MockComponent component;
	{
		MockAttachPort port(&netDriver, /*isAuthority=*/false);
		Core core(port);
		netDriver.open(ognet::test::virtualHostAddress(kServerHostIndex, kServerPort));
		std::optional<std::uint32_t> ownId;
		const bool joined = frameAttachUntil(port, netDriver, core, [&]
		{
			for (const ogsimnet::RosterEntry& entry : netDriver.simLanes()->client()->roster().entries())
			{
				if (entry.isLocal())
					ownId = entry.simId;
			}
			return ownId.has_value() && netDriver.simLanes()->client()->heldClockSample().has_value();
		});
		REQUIRE(joined);
		REQUIRE(netDriver.netIoThread() != std::thread::id{});
		CHECK(*ownId == 1u);

		ogsimhost::HostStart start;
		start.requestedMaxCatchUpSteps = 60;
		start.netIoThread = netDriver.netIoThread();
		ogsimhost::HostWorld world;
		world.statics = arena();
		core.start(start, shippedNetcodeConfig(), std::move(world));
		core.addEntity(Core::Entity{ *ownId, kInvalidSimConnection, true, prototypeOf(*ownId), scriptedProvider(*ownId), 0u, &component });
		CHECK(frameAttachUntil(port, netDriver, core, [&] { return core.registered(*ownId); }));
		CHECK(port.beginFramesCalls == 1);
		CHECK(port.bodyCreations == 1);
		CHECK(port.bodiesCreatedCalls == 1);
		CHECK(port.registeredCalls == 1);
		CHECK(port.beforePresentCalls > 0);
		CHECK(port.afterPostPhysicsCalls == port.beforePresentCalls);
		REQUIRE(core.findHandle(*ownId) != nullptr);
		CHECK(*core.findHandle(*ownId) == &component);
		CHECK(core.findHandle(*ownId + 1u) == nullptr);

		netDriver.close();
		CHECK(!core.registered(*ownId));
		CHECK(port.unregisteredCalls == 1);
		CHECK(port.runnerKnewItCalls == 0);
		CHECK(port.bodyReleases == 1);
		CHECK(component.holds == 0);
		CHECK(core.stopSession());
	}
	stop.store(true);
	server.join();
	CHECK(component.holds == 0);
}

TEST_CASE("HostAttachPort.AGoneComponentIsUnregisteredWithTheEmptyKey", "[Session][HostAttachPort]")
{
	PeerLog log;
	const ogsimhoststd::PeerScope scope(log.context);
	ognet::test::VirtualNetwork network(ognet::test::NetworkMode::Steady);
	MockAttachPort::NetDriver netDriver(network.addHost(kServerHostIndex), endpointConfig(ognet::Role::Server));
	MockComponent component;
	MockEntityPolicy::deadComponentReads = 0;
	{
		MockAttachPort port(&netDriver, /*isAuthority=*/true);
		Core core(port);
		netDriver.open(std::nullopt);
		ogsimhost::HostWorld world;
		world.statics = arena();
		core.start(ogsimhost::HostStart{ 60, 0.0005, false, {} }, shippedNetcodeConfig(), std::move(world));
		core.addEntity(Core::Entity{ 1u, kInvalidSimConnection, false, prototypeOf(1u), {}, 0u, &component });
		REQUIRE(frameAttachUntil(port, netDriver, core, [&] { return core.registered(1u) && !core.holdsForRunner(1u); }));

		component.alive = false;
		netDriver.close();
		CHECK(MockEntityPolicy::deadComponentReads == 0);
		CHECK(!core.registered(1u));
		CHECK(port.unregisteredCalls == 1);
		CHECK(port.runnerKnewItCalls == 1);
		CHECK(core.stopSession());
	}
	CHECK(component.holds == 0);
}

TEST_CASE("HostAttachPort.ACoreWithoutASessionAnswersNoSession", "[Session][HostAttachPort]")
{
	PeerLog log;
	const ogsimhoststd::PeerScope scope(log.context);
	MockAttachPort port(nullptr, /*isAuthority=*/false);
	Core core(port);
	MockComponent component;
	const Core::Entity entity{ 1u, kInvalidSimConnection, true, prototypeOf(1u), scriptedProvider(1u), 0u, &component };
	CHECK(core.tryRegisterNow(entity) == ogsimhost::HostRegisterStatus::NoSession);
	CHECK(!core.bindStepFor(1u, true).has_value());
	CHECK(!core.registered(1u));
	CHECK(port.registeredCalls == 0);
}

TEST_CASE("HostAttachPort.TheSessionStartCarriesTheRequestedStepOrOneTick", "[Session][HostAttachPort]")
{
	PeerLog log;
	const ogsimhoststd::PeerScope scope(log.context);
	MockAttachPort port(nullptr, /*isAuthority=*/true);
	Core core(port);
	ogsimhost::HostWorld world;
	world.statics = arena();
	ogsimhost::HostStart requested;
	requested.stepSeconds = 0.016666999086737633;
	CHECK(core.sessionStartFor(requested, world).stepSeconds == 0.016666999086737633);
	CHECK(core.sessionStartFor(ogsimhost::HostStart{}, world).stepSeconds == static_cast<double>(1.f / 60.f));
	CHECK(static_cast<double>(1.f / 60.f) == 0.01666666753590107);
}

TEST_CASE("HostAttachPort.AHeldCharacterIsReleasedThroughItsTokenAfterItsComponentIsGone", "[Session][HostAttachPort]")
{
	MockEntityPolicy::deadComponentReads = 0;
	runAttachClient([](MockAttachPort& port, MockAttachPort::NetDriver& netDriver, Core& core, std::uint32_t ownId,
		MockComponent& component)
	{
		core.addEntity(Core::Entity{ ownId, kInvalidSimConnection, true, prototypeOf(ownId), scriptedProvider(ownId), 0u, &component });
		REQUIRE(frameAttachUntil(port, netDriver, core, [&] { return core.registered(ownId); }));
		const std::uint64_t liveKey = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(&component));

		core.removeEntity(ownId, &component);
		CHECK(!core.registered(ownId));
		CHECK(core.heldUntilUnregistered(ownId) == 1u);
		CHECK(component.holds == 1);
		CHECK(port.bodyReleases == 0);
		component.alive = false;

		CHECK(frameAttachUntil(port, netDriver, core, [&] { return core.heldUntilUnregistered(ownId) == 0u; }));
		CHECK(port.heldBodyReleases == 1);
		CHECK(port.bodyReleases == 0);
		CHECK(port.releasedBodyKeys == std::vector<std::uint64_t>{ liveKey });
		CHECK(component.holds == 0);
		CHECK(MockEntityPolicy::deadComponentReads == 0);
	});
}

TEST_CASE("HostAttachPort.ACharacterRemovedBeforeReadyHasItsBodiesReleasedOnceUnderItsLiveKey", "[Session][HostAttachPort]")
{
	runAttachClient([](MockAttachPort& port, MockAttachPort::NetDriver& netDriver, Core& core, std::uint32_t ownId,
		MockComponent& component)
	{
		const Core::Entity entity{ ownId, kInvalidSimConnection, true, prototypeOf(ownId), scriptedProvider(ownId), 0u, &component };
		ogsimhost::HostRegisterStatus status = ogsimhost::HostRegisterStatus::NoSession;
		REQUIRE(frameAttachUntil(port, netDriver, core, [&]
		{
			status = core.tryRegisterNow(entity);
			return port.bodyCreations == 1;
		}));
		CHECK(status == ogsimhost::HostRegisterStatus::Pending);
		CHECK(!core.registered(ownId));
		CHECK(!core.known(ownId));
		const std::uint64_t liveKey = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(&component));

		core.removeEntity(ownId, &component);
		CHECK(core.heldUntilUnregistered(ownId) == 0u);
		CHECK(port.bodyReleases == 1);
		CHECK(port.releasedBodyKeys == std::vector<std::uint64_t>{ liveKey });

		int frames = 0;
		frameAttachUntil(port, netDriver, core, [&] { return ++frames > 30; });
		CHECK(port.bodyReleases == 1);
		CHECK(port.heldBodyReleases == 0);
		CHECK(port.registeredCalls == 0);
		CHECK(port.releasedBodyKeys == std::vector<std::uint64_t>{ liveKey });
	});
}
#endif
