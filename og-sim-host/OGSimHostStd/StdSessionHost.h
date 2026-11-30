#pragma once
// SPDX-License-Identifier: MPL-2.0
// docs/StdSessionHost-rationale.md

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "glm/gtc/quaternion.hpp"
#include "glm/vec3.hpp"
#include "OGNet/Backend/BsdDatagramBackend.h"
#include "OGNet/NetConcepts.h"
#include "OGSimHost/HostPort.h"
#include "OGSimHost/SessionHostCore.h"
#include "OGSimHostStd/StdPlatform.h"
#include "OGSimHostStd/StdSessionLink.h"
#include "OGSimNet/SimNetIdle.h"
#include "OGSimNet/SimNetServer.h"
#include "OGSimulation/Network/LocalInputCache.h"
#include "OGSimulation/OGAssert.h"
#include "OGSimulation/SimulationTimeContext.h"
#include "OGSimulation/StaticGeometry.h"
#include "OGSimSession/SessionEngine.h"
#include "OGSimSession/SessionTypes.h"
#include "OGTickDriver/TickDriverConcepts.h"
#include "OGTickDriver/TickDriverPresenter.h"

namespace ogsimhoststd
{
template <typename InputT>
struct Diagnostics
{
	using InputProvider = std::function<InputT(const SimulationTimeStep&, const LocalInputCache<InputT>&)>;
	void stampAfterStep_Internal(double) {}
	void stampStepEnd_Internal() {}
	void stampCorrectionHanded_Internal(unsigned int, uint32_t, double) {}
	void noteWireSample_Internal(double) {}
	void stampHandedAndLeft_Internal(uint32_t, uint32_t) {}
};

struct EntityPolicy
{
	struct Handle
	{
	};

	struct Held
	{
	};

	static Held hold(const Handle&) { return {}; }
	static void release(Held&) {}
	static ogsession::EntityKey entityKeyOf(const Handle&, uint32_t simId) { return ogsession::EntityKey{ 0x1000u + simId }; }
	static uint64_t bodyKeyOf(ogsession::EntityKey key) { return key.value; }
	static std::string debugNameOf(const Handle&, uint32_t simId) { return "std" + std::to_string(simId); }
};

static_assert(ogsimhost::HostEntityPolicy<EntityPolicy>,
	"ogsimhoststd::EntityPolicy models og-sim-host's HostEntityPolicy: an empty handle (a Std character is its sim id), an "
	"empty held token, and the key 0x1000 + sim id that was headlessSession::Peer::keyOf (og-session-runtime task 32)");

struct Pose
{
	glm::vec3                position{ 0.f };
	std::optional<glm::quat> rotation;
	bool                     applied = false;
};

class PoseTable
{
public:
	std::optional<glm::vec3> applyRootPose(uint32_t simId, const glm::vec3& position, const std::optional<glm::quat>& rotation)
	{
		const std::lock_guard<std::mutex> lock(m_mutex);
		const auto entry = m_poses.find(simId);
		if (entry == m_poses.end())
			return std::nullopt;
		entry->second = Pose{ position, rotation, true };
		return position;
	}

	std::optional<glm::vec3> readAnchor(uint32_t simId) const
	{
		const std::lock_guard<std::mutex> lock(m_mutex);
		const auto entry = m_poses.find(simId);
		return entry != m_poses.end() ? std::optional<glm::vec3>(entry->second.position) : std::nullopt;
	}

	const char* name(uint32_t) const { return "std"; }

	void seed(uint32_t simId, const glm::vec3& position)
	{
		const std::lock_guard<std::mutex> lock(m_mutex);
		m_poses.insert_or_assign(simId, Pose{ position, std::nullopt, false });
	}

	void forget(uint32_t simId)
	{
		const std::lock_guard<std::mutex> lock(m_mutex);
		m_poses.erase(simId);
	}

	std::map<uint32_t, Pose> poses() const
	{
		const std::lock_guard<std::mutex> lock(m_mutex);
		return m_poses;
	}

private:
	mutable std::mutex       m_mutex;
	std::map<uint32_t, Pose> m_poses;
};

static_assert(TickDriverRenderSink<PoseTable>,
	"ogsimhoststd::PoseTable is og-tickdriver's render sink; it replaces headlessSession::NullRenderSink (og-brawler-bevy task 3)");

template <typename InputT>
class InputMailboxes
{
public:
	using InputProvider = std::function<InputT(const SimulationTimeStep&, const LocalInputCache<InputT>&)>;

	void post(uint32_t simId, const InputT& input)
	{
		const std::shared_ptr<Slot> slot = slotOf(simId);
		const std::lock_guard<std::mutex> lock(slot->mutex);
		slot->latest = input;
	}

	InputProvider providerFor(uint32_t simId, InputT neutral)
	{
		return [slot = slotOf(simId), neutral](const SimulationTimeStep&, const LocalInputCache<InputT>&)
		{
			const std::lock_guard<std::mutex> lock(slot->mutex);
			return slot->latest.value_or(neutral);
		};
	}

private:
	struct Slot
	{
		std::mutex            mutex;
		std::optional<InputT> latest;
	};

	std::shared_ptr<Slot> slotOf(uint32_t simId)
	{
		const std::lock_guard<std::mutex> lock(m_mutex);
		std::shared_ptr<Slot>& slot = m_slots[simId];
		if (!slot)
			slot = std::make_shared<Slot>();
		return slot;
	}

	std::mutex                                m_mutex;
	std::map<uint32_t, std::shared_ptr<Slot>> m_slots;
};

template <typename GameTraitsT, typename RenderSinkT = PoseTable>
class StdPort
{
public:
	using GameTraits   = GameTraitsT;
	using Engine       = ogsimhoststd::Engine;
	using ClockEngine  = ogsimhoststd::ClockEngine;
	using Runtime      = ogsimhost::HostRuntime<StdPort>;
	using Link         = Lanes<typename GameTraitsT::Composition, Runtime>;
	using Diagnostics  = ogsimhoststd::Diagnostics<typename GameTraitsT::PlayerInput>;
	using Server       = ogsimnet::SimNetServer<typename GameTraitsT::Composition, typename Link::ServerHost, typename Link::Transport>;
	using Idle         = ogsimnet::SimNetIdle<Endpoint>;
	using EntityPolicy = ogsimhoststd::EntityPolicy;
	using RenderSink   = RenderSinkT;

	static constexpr ogsimhost::LinkOwnership kLinkOwnership = ogsimhost::LinkOwnership::Own;

	template <ognet::DatagramBackend BackendT>
	StdPort(BackendT& backend, const ognet::EndpointConfig& config)
		: m_lanes(config.role == ognet::Role::Server)
		, m_endpoint(m_netThreads, backend, config)
	{
		static_assert(__builtin_offsetof(StdPort, m_lanes) < __builtin_offsetof(StdPort, m_endpoint),
			"StdPort members destruct in REVERSE declaration order. og-net's endpoint calls the link's transport until it is "
			"destroyed, so the endpoint goes before the lanes: keep m_lanes < m_endpoint. The runtime, which holds the link, is "
			"the core's and StdSessionHost keeps it after the port. Was headlessSession::Peer's m_lanes < m_endpoint < "
			"m_runtime (SimNetLink's 'an engine destroys the link only after og-net's endpoint')");
	}

	StdPort(const StdPort&) = delete;
	StdPort& operator=(const StdPort&) = delete;

	Engine&      engine() { return m_engine; }
	Diagnostics& diagnostics() { return m_diagnostics; }
	RenderSink&  renderSink() { return m_renderSink; }
	const RenderSink& renderSink() const { return m_renderSink; }
	Link*        link() { return &m_lanes; }
	Link&        lanes() { return m_lanes; }
	Endpoint&    endpoint() { return m_endpoint; }
	bool         isAuthority() const { return m_endpoint.config().role == ognet::Role::Server; }
	std::thread::id netIoThread() const { return m_netThreads.started(); }
	PresentControls presentControls() const { return PresentControls{}; }
	InputMailboxes<typename GameTraitsT::PlayerInput>& mailboxes() { return m_mailboxes; }

	void logHost(const char* line) { logLine(line); }
	void onConfigure() {}
	void bindDiagnosticGates() {}
	void afterPredictionConfigured() {}
	void onSessionConfigured() {}
	void sampleInput() {}
	void afterVisualization() {}
	void endFrames() { m_driver = nullptr; }
	void beforePresent() {}
	void afterPostPhysics() {}
	void afterRegistered(uint32_t simId, bool, const EntityPolicy::Handle&) { m_renderSink.seed(simId, glm::vec3(0.f)); }
	void onUnregistered(uint32_t simId, bool) { m_renderSink.forget(simId); }

	template <typename DriverT>
	void beginFrames(DriverT& driver)
	{
		m_driver = &driver;
	}

	template <typename RuntimeT>
	typename RuntimeT::BodyRequest makeBodyRequest(RuntimeT& runtime, const ogsession::RegisterRequest& request)
	{
		const uint64_t key = EntityPolicy::bodyKeyOf(request.entityKey);
		return { key, request.debugName, isAuthority(), runtime.physicsSlotFor(key, request.simId), &runtime.editStaticData() };
	}

	template <typename RuntimeT, typename BodyRequestT, typename SimulatableT>
	bool createBodies(RuntimeT& runtime, const BodyRequestT& request, uint32_t simId, SimulatableT& simulatable)
	{
		return runtime.acquireAndBind(request, [](uint32_t) {}, simId, simulatable);
	}

	template <typename SimulatableT>
	void bodiesCreated(uint32_t, SimulatableT&, const EntityPolicy::Handle&, bool)
	{
	}

	template <typename RuntimeT>
	void releaseBodies(RuntimeT& runtime, uint32_t simId, const EntityPolicy::Handle& handle)
	{
		const uint64_t bodyKey = EntityPolicy::bodyKeyOf(EntityPolicy::entityKeyOf(handle, simId));
		runtime.forgetBodies(simId, bodyKey, /*releaseSlot=*/false);
		runtime.releaseBodySlot(simId, bodyKey);
	}

	template <typename RuntimeT>
	void releaseHeldBodies(RuntimeT& runtime, uint32_t simId, const EntityPolicy::Held&)
	{
		releaseBodies(runtime, simId, EntityPolicy::Handle{});
	}

	template <typename InputProviderT>
	InputProviderT wrapInputProvider(const ogsession::RegisterRequest&, InputProviderT&& provider)
	{
		return std::move(provider);
	}

	template <typename SliceT>
	void presentAuthoritySlice(uint32_t, const SliceT&)
	{
	}

	auto* driver() { return static_cast<typename Runtime::Driver*>(m_driver); }

private:
	PeerThreads                                       m_netThreads;
	Link                                              m_lanes;
	Endpoint                                          m_endpoint;
	Engine                                            m_engine;
	Diagnostics                                       m_diagnostics;
	RenderSink                                        m_renderSink;
	InputMailboxes<typename GameTraitsT::PlayerInput> m_mailboxes;
	void*                                             m_driver = nullptr;
};

struct ConnectionChange
{
	enum class Kind : uint8_t
	{
		Joined,
		Left,
	};

	Kind               kind = Kind::Joined;
	uint32_t           simId = 0u;
	ognet::ConnectionId connection = ognet::kInvalidConnection;
};

template <typename GameTraitsT, typename RenderSinkT = PoseTable>
class StdSessionHost
{
public:
	using Port          = StdPort<GameTraitsT, RenderSinkT>;
	using Core          = ogsimhost::SessionHostCore<Port>;
	using RuntimeType   = typename Core::RuntimeType;
	using Entity        = typename Core::Entity;
	using InputProvider = typename Core::InputProvider;
	using Simulatable   = typename GameTraitsT::Simulatable;
	using PlayerInput   = typename GameTraitsT::PlayerInput;

	template <ognet::DatagramBackend BackendT>
	StdSessionHost(BackendT& backend, const ognet::EndpointConfig& config) : m_port(backend, config)
	{
		static_assert(__builtin_offsetof(StdSessionHost, m_port) < __builtin_offsetof(StdSessionHost, m_core),
			"StdSessionHost members destruct in REVERSE declaration order. The core holds the runtime, which holds the port's "
			"link, and og-net's endpoint (the port's) calls that link until it is destroyed: the core goes first. Keep m_port < "
			"m_core. Was headlessSession::Peer's m_lanes < m_endpoint < m_runtime");
	}

	StdSessionHost(const StdSessionHost&) = delete;
	StdSessionHost& operator=(const StdSessionHost&) = delete;

	Core&               core() { return m_core; }
	RuntimeType&        runtime() { return m_core.runtime(); }
	Endpoint&           endpoint() { return m_port.endpoint(); }
	typename Port::Link& lanes() { return m_port.lanes(); }
	auto*               driver() { return m_port.driver(); }
	bool                isAuthority() const { return m_port.isAuthority(); }
	std::thread::id     netIoThread() const { return m_port.netIoThread(); }
	bool                registered(uint32_t simId) const { return m_core.registered(simId); }
	bool                known(uint32_t simId) const { return m_core.known(simId); }
	uint32_t            refusals() const { return m_core.refusals(); }
	void                addEntity(Entity entity) { m_core.addEntity(std::move(entity)); }
	void                removeEntity(uint32_t simId) { m_core.removeEntity(simId, typename Core::Handle{}); }
	bool                stopSession() { return m_core.stopSession(); }
	const RenderSinkT&  renderSink() const { return m_port.renderSink(); }

	void postInput(uint32_t simId, const PlayerInput& input) { m_port.mailboxes().post(simId, input); }
	InputProvider mailboxProvider(uint32_t simId) { return m_port.mailboxes().providerFor(simId, GameTraitsT::Game::neutralInput()); }

	void open(std::optional<ognet::Address> server)
	{
		m_port.lanes().beforeStart(m_port.endpoint());
		OG_CHECK(m_port.endpoint().start(), "ogsimhoststd::StdSessionHost::open: og-net's endpoint did not start");
		if (server.has_value())
			m_port.endpoint().startOwnThread();
		m_port.lanes().markStarted();
		if (server.has_value())
			m_port.endpoint().connect(*server);
	}

	template <ogsession::ConfigSource ConfigT>
	void startSession(const ConfigT& config, StaticWorldDescription staticWorld)
	{
		ogsimhost::HostStart start;
		start.requestedMaxCatchUpSteps = 60;
		start.authorityIdleSlackSeconds = isAuthority() ? 0.0005 : 0.0;
		start.highResolutionWait = isAuthority() && m_port.endpoint().hasHighResolutionWait();
		start.netIoThread = isAuthority() ? std::thread::id{} : netIoThread();
		OG_CHECK(isAuthority() || start.netIoThread != std::thread::id{},
			"ogsimhoststd::StdSessionHost::startSession: a client's og-net I/O thread runs before its session starts, so the "
			"session's thread table holds its id (review_SR5_31 lead item 2; was headlessSession::Peer::startSession's check)");
		ogsimhost::HostWorld world;
		world.statics = std::move(staticWorld);
		world.identity = m_port.endpoint().config().buildIdentity;
		m_core.start(start, config, std::move(world));
	}

	void frame(double frameDeltaSeconds)
	{
		m_port.engine().advanceFrame();
		m_port.lanes().afterDispatch();
		m_core.pumpRegistrations();
		if (auto* const driver = m_port.driver())
		{
			driver->startFrame(frameDeltaSeconds);
			driver->endFrame(nullptr, 0);
		}
		m_port.lanes().flushFrame();
	}

	void close()
	{
		m_port.lanes().beforeStop();
		m_port.endpoint().stop();
	}

	template <typename PrototypeF, typename ChangeF>
	void admitConnections(PrototypeF&& prototypeOf, ChangeF&& onChange)
	{
		OG_CHECK(isAuthority(), "ogsimhoststd::StdSessionHost::admitConnections: the authority admits connections; a client's "
			"characters come from the roster");
		for (const ognet::ConnectionEvent& event : m_port.endpoint().takeConnectionEvents())
		{
			if (event.kind == ognet::ConnectionEventKind::Connected)
			{
				const uint32_t simId = m_nextSimId++;
				m_simIdOfConnection[event.id] = simId;
				addEntity(Entity{ simId, event.id, false, prototypeOf(simId), {} });
				onChange(ConnectionChange{ ConnectionChange::Kind::Joined, simId, event.id });
			}
			else if (event.kind == ognet::ConnectionEventKind::Disconnected && m_simIdOfConnection.count(event.id) != 0u)
			{
				const uint32_t simId = m_simIdOfConnection[event.id];
				onChange(ConnectionChange{ ConnectionChange::Kind::Left, simId, event.id });
				removeEntity(simId);
			}
		}
	}

private:
	Port                                    m_port;
	Core                                    m_core{ m_port };
	std::map<ognet::ConnectionId, uint32_t> m_simIdOfConnection;
	uint32_t                                m_nextSimId = 1u;
};

inline void logBackendLine(void*, ognet::LogLevel, const char* line)
{
	logLine(line);
}

inline ognet::BsdBackendOptions udpBackendOptions(ognet::Role role, const ognet::Address& bindAddress)
{
	ognet::BsdBackendOptions options;
	options.role = role;
	options.bindAddress = bindAddress;
	options.log = ognet::BackendLogFn{ &logBackendLine, nullptr };
	return options;
}
} // namespace ogsimhoststd
