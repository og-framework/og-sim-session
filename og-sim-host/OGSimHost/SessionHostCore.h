#pragma once
// SPDX-License-Identifier: MPL-2.0
// docs/SessionHostCore-rationale.md

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include "OGSimulation/OGAssert.h"
#include "OGSimulation/StaticGeometry.h"
#include "OGSimHost/HostEntityTable.h"
#include "OGSimHost/HostPort.h"
#include "OGSimNet/SimNetBindings.h"
#include "OGSimSession/SessionEngine.h"
#include "OGSimSession/SessionLifecycle.h"
#include "OGSimSession/SessionRuntime.h"
#include "OGSimSession/SessionTypes.h"

namespace ogsimhost
{
template <typename PortT>
class SessionHostCore;

template <typename PortT>
struct HostRuntimeTraits : PortT::GameTraits
{
	using Host        = SessionHostCore<PortT>;
	using Engine      = typename PortT::Engine;
	using ClockEngine = typename PortT::ClockEngine;
	using Link        = typename PortT::Link;
	using Diagnostics = typename PortT::Diagnostics;
	using Server      = typename PortT::Server;
	using Idle        = typename PortT::Idle;
};

template <typename PortT>
using HostRuntime = ogsession::SessionRuntime<HostRuntimeTraits<PortT>>;

struct HostStart
{
	int32_t         requestedMaxCatchUpSteps  = 0;
	double          authorityIdleSlackSeconds = 0.0;
	bool            highResolutionWait        = false;
	std::thread::id netIoThread{};
	double          stepSeconds               = 0.0;

	std::optional<ogsession::LocalPlayerAdmissionConfig> localPlayers;
};

struct HostWorld
{
	StaticWorldDescription  statics;
	std::vector<uint8_t>    physicsOnlyShapes;
	std::array<uint8_t, 32> identity{};
};

template <typename PortT>
class SessionHostCore
{
public:
	using GameTraits    = typename PortT::GameTraits;
	using RuntimeType   = HostRuntime<PortT>;
	using Driver        = typename RuntimeType::Driver;
	using Simulatable   = typename GameTraits::Simulatable;
	using InputProvider = typename PortT::Diagnostics::InputProvider;
	using EntityPolicy  = typename PortT::EntityPolicy;
	using Handle        = typename EntityPolicy::Handle;
	using Held          = typename EntityPolicy::Held;
	using BodyRequest   = typename RuntimeType::BodyRequest;

	struct Entity
	{
		uint32_t        simId = 0u;
		SimConnectionId owner = kInvalidSimConnection;
		bool            local = false;
		Simulatable     prototype;
		InputProvider   provider;
		uint8_t         localIndex = 0u;
		Handle          handle{};
	};

	explicit SessionHostCore(PortT& port) : m_port(port) { static_assert(contractsHold()); }

	~SessionHostCore()
	{
		if constexpr (PortT::kLinkOwnership == LinkOwnership::Attach)
			m_runtime.detachLink();
	}

	SessionHostCore(const SessionHostCore&) = delete;
	SessionHostCore& operator=(const SessionHostCore&) = delete;

	RuntimeType&       runtime() { return m_runtime; }
	const RuntimeType& runtime() const { return m_runtime; }
	PortT&             port() { return m_port; }
	const HostWorld&   world() const { return m_world; }
	bool               isAuthority() const { return m_port.isAuthority(); }
	bool               registered(uint32_t simId) const { return m_table.registered(simId); }
	bool               known(uint32_t simId) const { return m_table.known(simId); }
	bool               holdsForRunner(uint32_t simId) const { return m_table.holds(simId); }
	std::size_t        heldUntilUnregistered(uint32_t simId) const { return m_table.heldUntilUnregistered(simId); }
	uint32_t           refusals() const { return m_table.refusals(); }
	const Handle*      findHandle(uint32_t simId) const { return m_table.findHandle(simId); }
	void               addEntity(Entity entity) { m_table.queue(std::move(entity)); }
	bool               stopSession() { return m_runtime.stop(); }

	template <typename FunctionT>
	void forEachRegistered(FunctionT&& function) const
	{
		m_table.forEachRegistered(std::forward<FunctionT>(function));
	}

	ogsession::SessionStart sessionStartFor(const HostStart& hostStart, HostWorld& world) const
	{
		ogsession::SessionStart start;
		start.role = isAuthority() ? ogsession::SessionRole::Authority : ogsession::SessionRole::Prediction;
		start.stepSeconds = hostStepSeconds(hostStart.stepSeconds, GameTraits::NetConfig::tickFrequencyHz);
		start.requestedMaxCatchUpSteps = hostStart.requestedMaxCatchUpSteps;
		start.authorityIdleSlackSeconds = hostStart.authorityIdleSlackSeconds;
		start.highResolutionWait = hostStart.highResolutionWait;
		if (world.physicsOnlyShapes.empty())
			world.physicsOnlyShapes.assign(world.statics.shapes.size(), 0u);
		OG_CHECK(world.physicsOnlyShapes.size() == world.statics.shapes.size(),
			"ogsimhost::SessionHostCore::start: HostWorld::physicsOnlyShapes has one flag per static shape, or none (all 0)");
		start.physicsOnlyShapes = world.physicsOnlyShapes;
		start.staticWorld = world.statics;
		start.netIoThread = hostStart.netIoThread;
		start.localPlayers = hostStart.localPlayers;
		return start;
	}

	template <ogsession::ConfigSource ConfigT>
	void start(const HostStart& hostStart, const ConfigT& config, HostWorld world)
	{
		typename PortT::Link* const link = m_port.link();
		OG_CHECK(PortT::kLinkOwnership == LinkOwnership::Attach || link != nullptr,
			"ogsimhost::SessionHostCore::start: a port that owns its link has built it before the session starts");
		ogsession::SessionStart start = sessionStartFor(hostStart, world);
		m_world = std::move(world);
		m_runtime.start(std::move(start), config, link);
	}

	std::optional<ogsimnet::BindStep> bindStepFor(uint32_t simId, bool engineSaysLocal)
	{
		return m_runtime.bindStep(simId, engineSaysLocal);
	}

	HostRegisterStatus tryRegisterNow(const Entity& entity)
	{
		if (!m_runtime.getManager().has_value())
			return HostRegisterStatus::NoSession;
		RegisterHooks hooks{ this, &entity };
		ogsession::RegisterStatus status = ogsession::RegisterStatus::Pending;
		if (auto* const authority = m_runtime.authorityLifecycle())
		{
			collectOutcomes();
			status = authority->tryRegister(requestFor(entity), Simulatable(entity.prototype), hooks);
		}
		else if (isAuthority())
		{
			return HostRegisterStatus::Pending;
		}
		else
		{
			const std::optional<ogsimnet::BindStep> step = bindStepFor(entity.simId, entity.local);
			if (!step.has_value() || *step == ogsimnet::BindStep::RoleMismatch)
				return HostRegisterStatus::Abandoned;
			if (*step != ogsimnet::BindStep::Ready)
				return HostRegisterStatus::Pending;
			status = m_runtime.tryRegisterPrediction(requestFor(entity), Simulatable(entity.prototype), InputProvider(entity.provider),
				hooks);
		}
		if (status == ogsession::RegisterStatus::Pending)
			return HostRegisterStatus::Pending;
		if (status == ogsession::RegisterStatus::Refused)
		{
			m_table.countRefusal();
			return HostRegisterStatus::Refused;
		}
		onRegistered(entity);
		return HostRegisterStatus::Ready;
	}

	void pumpRegistrations()
	{
		pumpRegistrations([](const Entity&) {});
	}

	template <typename RefusedF>
	void pumpRegistrations(RefusedF&& onRefused)
	{
		auto& pending = m_table.pending();
		std::vector<Entity> refused;
		for (auto it = pending.begin(); m_runtime.getManager().has_value() && it != pending.end();)
		{
			const HostRegisterStatus status = tryRegisterNow(it->second);
			if (status == HostRegisterStatus::Refused)
				refused.push_back(std::move(it->second));
			if (status == HostRegisterStatus::Ready || status == HostRegisterStatus::Refused)
				it = pending.erase(it);
			else
				++it;
		}
		for (const Entity& entity : refused)
			onRefused(entity);
	}

	void removeEntity(uint32_t simId, const Handle& handle)
	{
		const ogsession::EntityKey key = EntityPolicy::entityKeyOf(handle, simId);
		m_table.dropPending(simId);
		if (!m_runtime.getManager().has_value() || m_table.eraseGone(simId))
			return;
		if (isAuthority())
		{
			requestRunnerUnregister(simId, key);
			return;
		}
		auto* const lifecycle = m_runtime.lifecycle();
		OG_CHECK(lifecycle != nullptr,
			"ogsimhost::SessionHostCore::removeEntity: a client with a session has its prediction lifecycle, which its own "
			"removal asks to unregister the character");
		const ogsession::UnregisterRelease release = lifecycle->requestUnregister(simId, key);
		m_runtime.forgetPendingRegistration(simId);
		if (release == ogsession::UnregisterRelease::AfterApplied)
			m_table.holdUntilUnregistered(simId, handle);
		unregisterHostOnly(simId, handle, release == ogsession::UnregisterRelease::Now);
	}

	void onConfigure() { m_port.onConfigure(); }
	void bindDiagnosticGates() { m_port.bindDiagnosticGates(); }
	void afterPredictionConfigured() { m_port.afterPredictionConfigured(); }
	void onSessionConfigured() { m_port.onSessionConfigured(); }
	void sampleInput() { m_port.sampleInput(); }
	void endFrames() { m_port.endFrames(); }
	void logHost(const char* line) { m_port.logHost(line); }
	void forgetComponents() { m_table.forget(); }
	uint64_t bodyKeyOf(ogsession::EntityKey key) const { return EntityPolicy::bodyKeyOf(key); }

	InputProvider wrapInputProvider(const ogsession::RegisterRequest& request, InputProvider&& provider)
	{
		return m_port.wrapInputProvider(request, std::move(provider));
	}

	template <typename FunctionT>
	void forEachRegisteredId(FunctionT&& function) const
	{
		m_table.forEachRegisteredId(std::forward<FunctionT>(function));
	}

	void beginFrames(Driver& driver)
	{
		const typename PortT::Link* const link = m_port.link();
		OG_CHECK(isAuthority() || (link != nullptr && link->clientSessionBound()),
			"ogsimhost::SessionHostCore::beginFrames: a client's link is attached before its first frame dispatches a step: the "
			"roster seed and the bound flag reach the steps by that order alone (SimNetLink-rationale section 5; was "
			"headlessSession::Peer::beginFrames' check, og-session-runtime task 32)");
		m_port.beginFrames(driver);
	}

	void onPostPhysics()
	{
		m_port.beforePresent();
		m_runtime.present(m_port.presentControls(), m_port.renderSink());
		collectOutcomes();
		if (isAuthority())
		{
			m_runtime.presentAuthority([this](unsigned int simId, const typename RuntimeType::AuthorityPresentationSlice& slice)
			{
				m_port.presentAuthoritySlice(static_cast<uint32_t>(simId), slice);
			});
			m_port.afterPostPhysics();
			return;
		}
		m_runtime.refreshDisplayView();
		m_port.afterVisualization();
		m_port.afterPostPhysics();
	}

	BodyRequest makeBodyRequest(const ogsession::RegisterRequest& request) { return m_port.makeBodyRequest(m_runtime, request); }

	void teardownComponents()
	{
		auto* const lifecycle = m_runtime.lifecycle();
		if (isAuthority() || lifecycle == nullptr || !lifecycle->teardown([this](const auto& outcome) { onOutcome(outcome); }))
			return;
		m_table.releaseAllUnregistered([this](uint32_t simId, const Held& held) { m_port.releaseHeldBodies(m_runtime, simId, held); });
		for (const uint32_t simId : m_table.registeredIds())
		{
			unregisterHostOnly(simId, m_table.handleOf(simId), /*releaseBodiesNow=*/true);
			m_table.markGone(simId);
		}
		m_runtime.forgetQueuedRegistrations();
	}

	void onLinkStopping(bool isServer)
	{
		if (!isServer)
		{
			teardownComponents();
			OG_CHECK(m_table.registeredIds().empty(),
				"ogsimhost::SessionHostCore::onLinkStopping: a client's teardown unregisters every character it registered, so "
				"nothing is left for the link's stop to unregister. Was UESimulationSession::onLinkStopping's checkf "
				"(og-simulation-ue; og-session-runtime task 14)");
		}
		for (const uint32_t simId : m_table.registeredIds())
		{
			requestRunnerUnregister(simId, m_table.keyOf(simId));
			m_table.markGone(simId);
		}
	}

private:
	struct RegisterHooks
	{
		SessionHostCore* core;
		const Entity*    entity;

		void bodiesRequested() { core->m_table.hold(entity->simId, entity->handle); }
		void bodiesCreated(Simulatable& simulatable)
		{
			core->m_port.bodiesCreated(entity->simId, simulatable, entity->handle, core->isAuthority());
		}
		void collectOutcomes() { core->collectOutcomes(); }
		bool createBodies(Simulatable& simulatable)
		{
			return core->m_port.createBodies(core->m_runtime, core->makeBodyRequest(requestFor(*entity)), entity->simId, simulatable);
		}
	};

	static ogsession::RegisterRequest requestFor(const Entity& entity)
	{
		ogsession::RegisterRequest request;
		request.simId = entity.simId;
		request.entityKey = EntityPolicy::entityKeyOf(entity.handle, entity.simId);
		request.debugName = EntityPolicy::debugNameOf(entity.handle, entity.simId);
		request.ownerConnection = entity.owner;
		request.localIndex = entity.localIndex;
		request.engineSaysLocal = entity.local;
		return request;
	}

	void onRegistered(const Entity& entity)
	{
		if (!m_table.markRegistered(entity.simId, entity.handle))
			return;
		if (!isAuthority())
			m_runtime.bodiesRegistered(entity.simId, bodyKeyOf(EntityPolicy::entityKeyOf(entity.handle, entity.simId)));
		m_port.afterRegistered(entity.simId, isAuthority(), entity.handle);
	}

	void collectOutcomes()
	{
		if (auto* const lifecycle = m_runtime.lifecycle())
		{
			lifecycle->pollOutcomes([this](const ogsession::LifecycleOutcome& outcome) { onOutcome(outcome); });
			return;
		}
		if (auto* const authority = m_runtime.authorityLifecycle())
		{
			authority->pollOutcomes([this](const ogsession::LifecycleOutcome& outcome)
			{
				if (const auto* const bound = std::get_if<ogsession::lifecycleOutcome::BodiesBound>(&outcome))
					m_table.release(bound->simId);
				else if (const auto* const pending = std::get_if<ogsession::lifecycleOutcome::BodiesPending>(&outcome))
					m_table.release(pending->simId);
			});
		}
	}

	void onOutcome(const ogsession::LifecycleOutcome& outcome)
	{
		if (const auto* const unregistered = std::get_if<ogsession::lifecycleOutcome::Unregistered>(&outcome))
		{
			m_table.releaseOldestUnregistered(unregistered->simId, [this](uint32_t simId, const Held& held)
			{
				m_port.releaseHeldBodies(m_runtime, simId, held);
			});
			return;
		}
		const auto* const removed = std::get_if<ogsession::lifecycleOutcome::RosterRemoved>(&outcome);
		if (removed == nullptr || !registered(removed->simId))
			return;
		unregisterHostOnly(removed->simId, m_table.handleOf(removed->simId), /*releaseBodiesNow=*/true);
		m_table.markGone(removed->simId);
	}

	void unregisterHostOnly(uint32_t simId, const Handle& handle, bool releaseBodiesNow)
	{
		m_table.eraseRegistered(simId);
		m_runtime.markUnregistered(simId);
		m_port.onUnregistered(simId, /*runnerKnewIt=*/false);
		if (releaseBodiesNow)
			m_port.releaseBodies(m_runtime, simId, handle);
	}

	void requestRunnerUnregister(uint32_t simId, ogsession::EntityKey key)
	{
		auto* const authority = m_runtime.authorityLifecycle();
		const bool runnerKnewIt = authority != nullptr && authority->requestUnregister(simId, key);
		m_table.eraseRegistered(simId);
		m_port.onUnregistered(simId, runnerKnewIt);
	}

	static constexpr bool contractsHold()
	{
		static_assert(HostPlatformPort<PortT>,
			"ogsimhost::SessionHostCore<PortT>: PortT models HostPlatformPort (HostPort.h): og-sim-session's SessionEngine, "
			"the entity policy, the render sink, the link pointer and its ownership, the entity and frame hooks, and the "
			"runtime-host hooks the core forwards");
		static_assert(HostPortHooks<PortT, Driver, RuntimeType, BodyRequest, Simulatable, InputProvider,
				typename RuntimeType::AuthorityPresentationSlice>,
			"ogsimhost::SessionHostCore<PortT>: PortT's template hooks take the runtime's own types: beginFrames(driver), "
			"makeBodyRequest(runtime, request), createBodies(runtime, bodyRequest, simId, simulatable), bodiesCreated(simId, "
			"simulatable, handle, isAuthority), releaseBodies(runtime, simId, handle), releaseHeldBodies(runtime, simId, held), "
			"wrapInputProvider(request, provider) and "
			"presentAuthoritySlice(simId, slice)");
		static_assert(ogsession::SessionRuntimeHost<SessionHostCore, Driver, InputProvider, typename GameTraits::StaticData>,
			"ogsimhost::SessionHostCore models og-sim-session's SessionRuntimeHost: it is the runtime's Host. Was "
			"headlessSession::Peer's role (og-session-runtime task 32)");
		static_assert(HostRegistration<SessionHostCore, Entity, Handle>,
			"ogsimhost::SessionHostCore models HostRegistration (HostPort.h): one registration attempt per call with "
			"tryRegisterNow, the bind step with bindStepFor, and removeEntity(simId, handle) on both roles (og-brawler-bevy task "
			"3b, A1 and A2)");
		static_assert(HostHandleLookup<SessionHostCore, Handle>,
			"ogsimhost::SessionHostCore models HostHandleLookup (HostPort.h): the game finds a registered character's handle by "
			"its id (og-brawler-bevy task 3b, A3e)");
		static_assert(HostUnregisterHold<HostEntityTable<Entity, EntityPolicy>, Handle, Held>,
			"ogsimhost::HostEntityTable models HostUnregisterHold (HostPort.h): it holds a client's removed character until the "
			"prediction lifecycle reports it Unregistered (og-brawler-bevy task 3b, A2)");
		return true;
	}

	PortT&                               m_port;
	RuntimeType                          m_runtime{ *this, m_port.diagnostics(), m_port.engine() };
	HostEntityTable<Entity, EntityPolicy> m_table;
	HostWorld                            m_world;
};
} // namespace ogsimhost
