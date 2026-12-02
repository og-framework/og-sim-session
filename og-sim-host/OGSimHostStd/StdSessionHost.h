#pragma once
// SPDX-License-Identifier: MPL-2.0
// docs/StdSessionHost-rationale.md · docs/StdSessionHost-guards.md

#include <algorithm>
#include <atomic>
#include <concepts>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include "glm/gtc/quaternion.hpp"
#include "glm/vec3.hpp"
#include "OGNet/Backend/BsdDatagramBackend.h"
#include "OGNet/Endpoint/EndpointConfig.h"
#include "OGNet/NetConcepts.h"
#include "OGSimHost/HostPort.h"
#include "OGSimHost/SessionHostCore.h"
#include "OGSimHostStd/StdPlatform.h"
#include "OGSimHostStd/StdSessionLink.h"
#include "OGSimNet/SimNetIdle.h"
#include "OGSimNet/SimNetServer.h"
#include "OGSimulation/Network/LocalInputCache.h"
#include "OGSimulation/Network/SimPayloadBuffers.h"
#include "OGSimulation/OGAssert.h"
#include "OGSimulation/SimulationTimeContext.h"
#include "OGSimulation/StaticGeometry.h"
#include "OGSimSession/SessionEngine.h"
#include "OGSimSession/SessionLocalPlayers.h"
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

using StdPoseLookup = std::function<std::optional<glm::vec3>(uint32_t simId)>;

template <typename GameT, typename SimulatableT, typename StaticDataT, typename SliceT>
concept StdGameInstanceHooks = requires(GameT& game, const GameT& constGame, SimulatableT& simulatable, StaticDataT& staticData,
	const SliceT& slice, uint32_t simId, bool isAuthority, bool compositionExists, uint32_t connection, uint8_t localIndex,
	const StdPoseLookup& poseOf)
{
	{ game.seatEntity(connection, localIndex, poseOf) } -> std::same_as<std::optional<std::pair<uint32_t, SimulatableT>>>;
	{ game.beforeWorldBuild(isAuthority, compositionExists, staticData) } -> std::same_as<void>;
	{ game.afterSessionConfigured(isAuthority) }                          -> std::same_as<void>;
	{ game.afterBodiesCreated(simulatable, simId, isAuthority) }          -> std::same_as<void>;
	{ game.afterRegistered(simId, isAuthority) }                          -> std::same_as<void>;
	{ game.onUnregistered(simId) }                                        -> std::same_as<void>;
	{ game.presentAuthoritySlice(simId, slice) }                          -> std::same_as<void>;
	{ constGame.spawnPositionOf(simId) }                                  -> std::same_as<std::optional<glm::vec3>>;
	requires std::same_as<std::remove_cvref_t<decltype(GameT::kParkSnap)>, float>;
};

template <typename GameT, typename SimulatableT>
concept StdGameClientStartHook = requires(GameT& game, SimulatableT& simulatable, uint32_t simId,
	const typename SimulatableT::StateType& state, uint32_t authorityTick)
{
	{ game.startFromAuthority(simulatable, simId, state, authorityTick) } -> std::same_as<void>;
};

namespace stdGameMemberNames
{
struct ClientStartNames
{
	int startFromAuthority;
};

template <typename GameT>
struct ClientStartProbe : GameT, ClientStartNames
{
};
} // namespace stdGameMemberNames

template <typename GameT>
concept StdGameHasNoClientStartMember = requires { &stdGameMemberNames::ClientStartProbe<GameT>::startFromAuthority; };

template <typename GameT, typename SimulatableT>
concept StdGameClientStartHookWellFormed = StdGameClientStartHook<GameT, SimulatableT> || StdGameHasNoClientStartMember<GameT>;

namespace stdGameSelfCheck
{
struct Simulatable
{
};

struct StaticData
{
};

struct Slice
{
};

struct ConformingGame
{
	static constexpr float kParkSnap = 500.f;
	void beforeWorldBuild(bool, bool, StaticData&) {}
	void afterSessionConfigured(bool) {}
	void afterBodiesCreated(Simulatable&, uint32_t, bool) {}
	void afterRegistered(uint32_t, bool) {}
	void onUnregistered(uint32_t) {}
	void presentAuthoritySlice(uint32_t, const Slice&) {}
	std::optional<glm::vec3> spawnPositionOf(uint32_t) const { return std::nullopt; }
	std::optional<std::pair<uint32_t, Simulatable>> seatEntity(uint32_t, uint8_t, const StdPoseLookup&) { return std::nullopt; }
};

struct NoBeforeWorldBuild
{
	static constexpr float kParkSnap = 500.f;
	void afterSessionConfigured(bool) {}
	void afterBodiesCreated(Simulatable&, uint32_t, bool) {}
	void afterRegistered(uint32_t, bool) {}
	void onUnregistered(uint32_t) {}
	void presentAuthoritySlice(uint32_t, const Slice&) {}
	std::optional<glm::vec3> spawnPositionOf(uint32_t) const { return std::nullopt; }
	std::optional<std::pair<uint32_t, Simulatable>> seatEntity(uint32_t, uint8_t, const StdPoseLookup&) { return std::nullopt; }
};

struct NoAfterSessionConfigured
{
	static constexpr float kParkSnap = 500.f;
	void beforeWorldBuild(bool, bool, StaticData&) {}
	void afterBodiesCreated(Simulatable&, uint32_t, bool) {}
	void afterRegistered(uint32_t, bool) {}
	void onUnregistered(uint32_t) {}
	void presentAuthoritySlice(uint32_t, const Slice&) {}
	std::optional<glm::vec3> spawnPositionOf(uint32_t) const { return std::nullopt; }
	std::optional<std::pair<uint32_t, Simulatable>> seatEntity(uint32_t, uint8_t, const StdPoseLookup&) { return std::nullopt; }
};

struct NoAfterBodiesCreated
{
	static constexpr float kParkSnap = 500.f;
	void beforeWorldBuild(bool, bool, StaticData&) {}
	void afterSessionConfigured(bool) {}
	void afterRegistered(uint32_t, bool) {}
	void onUnregistered(uint32_t) {}
	void presentAuthoritySlice(uint32_t, const Slice&) {}
	std::optional<glm::vec3> spawnPositionOf(uint32_t) const { return std::nullopt; }
	std::optional<std::pair<uint32_t, Simulatable>> seatEntity(uint32_t, uint8_t, const StdPoseLookup&) { return std::nullopt; }
};

struct NoAfterRegistered
{
	static constexpr float kParkSnap = 500.f;
	void beforeWorldBuild(bool, bool, StaticData&) {}
	void afterSessionConfigured(bool) {}
	void afterBodiesCreated(Simulatable&, uint32_t, bool) {}
	void onUnregistered(uint32_t) {}
	void presentAuthoritySlice(uint32_t, const Slice&) {}
	std::optional<glm::vec3> spawnPositionOf(uint32_t) const { return std::nullopt; }
	std::optional<std::pair<uint32_t, Simulatable>> seatEntity(uint32_t, uint8_t, const StdPoseLookup&) { return std::nullopt; }
};

struct NoOnUnregistered
{
	static constexpr float kParkSnap = 500.f;
	void beforeWorldBuild(bool, bool, StaticData&) {}
	void afterSessionConfigured(bool) {}
	void afterBodiesCreated(Simulatable&, uint32_t, bool) {}
	void afterRegistered(uint32_t, bool) {}
	void presentAuthoritySlice(uint32_t, const Slice&) {}
	std::optional<glm::vec3> spawnPositionOf(uint32_t) const { return std::nullopt; }
	std::optional<std::pair<uint32_t, Simulatable>> seatEntity(uint32_t, uint8_t, const StdPoseLookup&) { return std::nullopt; }
};

struct NoPresentAuthoritySlice
{
	static constexpr float kParkSnap = 500.f;
	void beforeWorldBuild(bool, bool, StaticData&) {}
	void afterSessionConfigured(bool) {}
	void afterBodiesCreated(Simulatable&, uint32_t, bool) {}
	void afterRegistered(uint32_t, bool) {}
	void onUnregistered(uint32_t) {}
	std::optional<glm::vec3> spawnPositionOf(uint32_t) const { return std::nullopt; }
	std::optional<std::pair<uint32_t, Simulatable>> seatEntity(uint32_t, uint8_t, const StdPoseLookup&) { return std::nullopt; }
};

struct NoSpawnPositionOf
{
	static constexpr float kParkSnap = 500.f;
	void beforeWorldBuild(bool, bool, StaticData&) {}
	void afterSessionConfigured(bool) {}
	void afterBodiesCreated(Simulatable&, uint32_t, bool) {}
	void afterRegistered(uint32_t, bool) {}
	void onUnregistered(uint32_t) {}
	void presentAuthoritySlice(uint32_t, const Slice&) {}
	std::optional<std::pair<uint32_t, Simulatable>> seatEntity(uint32_t, uint8_t, const StdPoseLookup&) { return std::nullopt; }
};

struct NoParkSnap
{
	void beforeWorldBuild(bool, bool, StaticData&) {}
	void afterSessionConfigured(bool) {}
	void afterBodiesCreated(Simulatable&, uint32_t, bool) {}
	void afterRegistered(uint32_t, bool) {}
	void onUnregistered(uint32_t) {}
	void presentAuthoritySlice(uint32_t, const Slice&) {}
	std::optional<glm::vec3> spawnPositionOf(uint32_t) const { return std::nullopt; }
	std::optional<std::pair<uint32_t, Simulatable>> seatEntity(uint32_t, uint8_t, const StdPoseLookup&) { return std::nullopt; }
};

struct NoSeatEntity
{
	static constexpr float kParkSnap = 500.f;
	void beforeWorldBuild(bool, bool, StaticData&) {}
	void afterSessionConfigured(bool) {}
	void afterBodiesCreated(Simulatable&, uint32_t, bool) {}
	void afterRegistered(uint32_t, bool) {}
	void onUnregistered(uint32_t) {}
	void presentAuthoritySlice(uint32_t, const Slice&) {}
	std::optional<glm::vec3> spawnPositionOf(uint32_t) const { return std::nullopt; }
};

struct SeatEntityWithTheSimIdOnly : ConformingGame
{
	std::optional<uint32_t> seatEntity(uint32_t, uint8_t, const StdPoseLookup&) { return std::nullopt; }
};

struct OnUnregisteredWithTheRunnersAnswer : ConformingGame
{
	void onUnregistered(uint32_t, bool) {}
};

struct BeforeWorldBuildWithTheStaticDataFirst : ConformingGame
{
	void beforeWorldBuild(StaticData&, bool, bool) {}
};

struct StartSimulatable
{
	using StateType = int;
};

struct ClientStartGame : ConformingGame
{
	void startFromAuthority(StartSimulatable&, uint32_t, const int&, uint32_t) {}
};

struct ClientStartWithAMutableState : ConformingGame
{
	void startFromAuthority(StartSimulatable&, uint32_t, int&, uint32_t) {}
};

struct ClientStartThatReturnsBool : ConformingGame
{
	bool startFromAuthority(StartSimulatable&, uint32_t, const int&, uint32_t) { return true; }
};

class ClientStartPrivate : public ConformingGame
{
	void startFromAuthority(StartSimulatable&, uint32_t, const int&, uint32_t) {}
};

static_assert(StdGameInstanceHooks<ConformingGame, Simulatable, StaticData, Slice>,
	"StdGameInstanceHooks self-check: a game with Unreal's six instance hooks in Unreal's parameter order, without the engine "
	"types, its spawnPositionOf and a float kParkSnap satisfies the concept");
static_assert(!StdGameInstanceHooks<NoBeforeWorldBuild, Simulatable, StaticData, Slice>,
	"StdGameInstanceHooks self-check: beforeWorldBuild(isAuthority, compositionExists, staticData) is required; StdSessionHost's "
	"startSession calls it before the core starts, as UESimulationSession::beginPlay calls the game's before the runtime starts");
static_assert(!StdGameInstanceHooks<NoAfterSessionConfigured, Simulatable, StaticData, Slice>,
	"StdGameInstanceHooks self-check: afterSessionConfigured(isAuthority) is required; the port's onSessionConfigured calls it, "
	"as UESimulationSession::onSessionConfigured calls the game's");
static_assert(!StdGameInstanceHooks<NoAfterBodiesCreated, Simulatable, StaticData, Slice>,
	"StdGameInstanceHooks self-check: afterBodiesCreated(simulatable, simId, isAuthority) is required; the port's bodiesCreated "
	"calls it after the fold check, as UESimulationSession::bodiesCreatedFor calls the game's");
static_assert(!StdGameInstanceHooks<NoAfterRegistered, Simulatable, StaticData, Slice>,
	"StdGameInstanceHooks self-check: afterRegistered(simId, isAuthority) is required; the port's afterRegistered calls it before "
	"the pose seed, as UESimulationSession calls the game's before the render target");
static_assert(!StdGameInstanceHooks<NoOnUnregistered, Simulatable, StaticData, Slice>,
	"StdGameInstanceHooks self-check: onUnregistered(simId) is required; the port's onUnregistered calls it before the pose "
	"forget, as UESimulationSession calls the game's before the render target");
static_assert(!StdGameInstanceHooks<NoPresentAuthoritySlice, Simulatable, StaticData, Slice>,
	"StdGameInstanceHooks self-check: presentAuthoritySlice(simId, slice) is required; the port's presentAuthoritySlice calls it, "
	"as UESimulationSession's present calls the game's");
static_assert(!StdGameInstanceHooks<NoSpawnPositionOf, Simulatable, StaticData, Slice>,
	"StdGameInstanceHooks self-check: spawnPositionOf(simId) const is required; the port's afterRegistered seeds the pose table "
	"at it (og-brawler-bevy task 4c, part P; Unreal reads the capsule instead)");
static_assert(!StdGameInstanceHooks<NoParkSnap, Simulatable, StaticData, Slice>,
	"StdGameInstanceHooks self-check: a float kParkSnap is required; the port's presentControls carries it, as Unreal's present "
	"carries TraitsT::EngineBinding::kParkSnap");
static_assert(!StdGameInstanceHooks<NoSeatEntity, Simulatable, StaticData, Slice>,
	"StdGameInstanceHooks self-check: seatEntity(connection, localIndex, poseOf) is required; the host's seatGranted asks the "
	"game for the sim id and the prototype of each seat the desk grants (og-brawler-bevy task 51b), so the host assigns no id");
static_assert(!StdGameInstanceHooks<SeatEntityWithTheSimIdOnly, Simulatable, StaticData, Slice>,
	"StdGameInstanceHooks self-check: seatEntity returns the sim id AND the prototype (std::optional<std::pair<uint32_t, "
	"Simulatable>>), empty when the game cannot seat one (the desk then answers SpawnFailed); the host has no prototype of its own");
static_assert(!StdGameInstanceHooks<OnUnregisteredWithTheRunnersAnswer, Simulatable, StaticData, Slice>,
	"StdGameInstanceHooks self-check: the game's onUnregistered takes the sim id only, as Unreal's game hook does; the port's "
	"onUnregistered(simId, runnerKnewIt) keeps the runner's answer to itself");
static_assert(!StdGameInstanceHooks<BeforeWorldBuildWithTheStaticDataFirst, Simulatable, StaticData, Slice>,
	"StdGameInstanceHooks self-check: beforeWorldBuild takes Unreal's order (isAuthority, compositionExists, staticData), the "
	"engine parameters dropped; the std-game design's revision 0 put the static data first");
static_assert(StdGameClientStartHook<ClientStartGame, StartSimulatable>
		&& StdGameClientStartHookWellFormed<ClientStartGame, StartSimulatable> && !StdGameHasNoClientStartMember<ClientStartGame>,
	"StdGameClientStartHook self-check: a game with startFromAuthority(simulatable, simId, const StateType&, authorityTick) has "
	"the hook, and the name probe sees it (og-brawler-bevy task 76b)");
static_assert(!StdGameClientStartHook<ConformingGame, StartSimulatable> && StdGameClientStartHookWellFormed<ConformingGame, StartSimulatable>,
	"StdGameClientStartHook: the hook is optional and not one of StdGameInstanceHooks; a game without a startFromAuthority member "
	"is well formed, and StdSessionHost::startClientsAtAuthority does not compile for it");
static_assert(!StdGameClientStartHookWellFormed<ClientStartWithAMutableState, StartSimulatable>
		&& !StdGameClientStartHookWellFormed<ClientStartThatReturnsBool, StartSimulatable>
		&& !StdGameClientStartHookWellFormed<ClientStartPrivate, StartSimulatable>,
	"StdGameClientStartHookWellFormed: a game member named startFromAuthority that the port cannot call as "
	"startFromAuthority(simulatable, simId, const StateType&, authorityTick) -> void (a mutable state, another return type, or "
	"private) is refused, because the port would silently never call it and a client would start where the prototype put it");
} // namespace stdGameSelfCheck

class StdAdmission
{
public:
	ognet::EndpointConfig installedIn(ognet::EndpointConfig config)
	{
		OG_CHECK(config.admit.fn == nullptr,
			"ogsimhoststd::StdAdmission: the Std host installs og-net's admit hook itself; with a hook set og-net skips its own "
			"build identity compare, so a second hook would have to repeat it");
		m_identity = config.buildIdentity;
		if (config.role == ognet::Role::Server)
			config.admit = ognet::handshake::AdmitFn{ &StdAdmission::admit, this };
		return config;
	}

	void attachDesk(const ogsession::SessionAuthorityPlayers* desk) { m_desk.store(desk, std::memory_order_release); }

	ognet::handshake::AdmitDecision decide(const ognet::crypto::Bytes32& helloIdentity) const
	{
		// ⛔G-01  docs/StdSessionHost-guards.md
		if (helloIdentity != m_identity)
			return ognet::handshake::AdmitDecision{ false, ognet::handshake::RejectReason::BuildMismatch };
		const ogsession::SessionAuthorityPlayers* const desk = m_desk.load(std::memory_order_acquire);
		if (desk != nullptr && desk->seatsFree() == 0u)
			return ognet::handshake::AdmitDecision{ false, ognet::handshake::RejectReason::ServerFull };
		return ognet::handshake::AdmitDecision{};
	}

private:
	static ognet::handshake::AdmitDecision admit(void* ctx, const ognet::crypto::Bytes32& helloIdentity, const ognet::Address&)
	{
		return static_cast<const StdAdmission*>(ctx)->decide(helloIdentity);
	}

	ognet::crypto::Bytes32                                  m_identity{};
	std::atomic<const ogsession::SessionAuthorityPlayers*> m_desk{ nullptr };
};

template <typename GameTraitsT, typename RenderSinkT = PoseTable>
class StdPort
{
public:
	using GameTraits   = GameTraitsT;
	using Game         = typename GameTraitsT::Game;
	using Engine       = ogsimhoststd::Engine;
	using ClockEngine  = ogsimhoststd::ClockEngine;
	using Runtime      = ogsimhost::HostRuntime<StdPort>;
	using Link         = Lanes<typename GameTraitsT::Composition, Runtime>;
	using Diagnostics  = ogsimhoststd::Diagnostics<typename GameTraitsT::PlayerInput>;
	using Server       = ogsimnet::SimNetServer<typename GameTraitsT::Composition, typename Link::ServerHost, typename Link::Transport>;
	using Idle         = ogsimnet::SimNetIdle<Endpoint>;
	using EntityPolicy = ogsimhoststd::EntityPolicy;
	using RenderSink   = RenderSinkT;
	using StateType    = typename GameTraitsT::Simulatable::StateType;

	struct ApprovedStart
	{
		StateType state;
		uint32_t  authorityTick = 0u;
		double    waitedSeconds = 0.0;
	};

	static constexpr ogsimhost::LinkOwnership kLinkOwnership = ogsimhost::LinkOwnership::Own;

	template <ognet::DatagramBackend BackendT, typename... GameArgsT>
	StdPort(BackendT& backend, const ognet::EndpointConfig& config, GameArgsT&&... gameArgs)
		: m_game(std::forward<GameArgsT>(gameArgs)...)
		, m_lanes(config.role == ognet::Role::Server)
		, m_endpoint(m_netThreads, backend, m_admission.installedIn(config))
	{
		static_assert(__builtin_offsetof(StdPort, m_game) < __builtin_offsetof(StdPort, m_lanes)
				&& __builtin_offsetof(StdPort, m_lanes) < __builtin_offsetof(StdPort, m_endpoint)
				&& __builtin_offsetof(StdPort, m_admission) < __builtin_offsetof(StdPort, m_endpoint),
			"StdPort members destruct in REVERSE declaration order. og-net's endpoint calls the link's transport until it is "
			"destroyed, so the endpoint goes before the lanes: keep m_lanes < m_endpoint. The game goes last, after both: the "
			"core and the link's stop call its hooks until they are destroyed, so keep m_game < m_lanes (og-brawler-bevy task "
			"4c). The runtime, which holds the link, is the core's and StdSessionHost keeps it after the port. Was "
			"headlessSession::Peer's m_lanes < m_endpoint < m_runtime (SimNetLink's 'an engine destroys the link only after "
			"og-net's endpoint'). og-net's admit hook points at m_admission, so it is built before the endpoint and outlives it: "
			"keep m_admission < m_endpoint (og-brawler-bevy task 51b)");
		static_assert(StdGameInstanceHooks<Game, typename GameTraitsT::Simulatable, typename GameTraitsT::StaticData,
				typename Game::AuthorityPresentationSlice>,
			"StdPort calls GameTraitsT::Game's instance hooks where Unreal's session adapter calls its game's: the game needs "
			"beforeWorldBuild, afterSessionConfigured, afterBodiesCreated, afterRegistered, onUnregistered, presentAuthoritySlice "
			"and spawnPositionOf with Unreal's parameters in Unreal's order, and a float kParkSnap (og-brawler-bevy task 4c); and "
			"seatEntity, the seat's sim id and prototype (task 51b)");
		static_assert(StdGameClientStartHookWellFormed<Game, typename GameTraitsT::Simulatable>,
			"StdPort calls GameTraitsT::Game's optional startFromAuthority(simulatable, simId, const StateType&, authorityTick) -> "
			"void on a client with the client start on (og-brawler-bevy task 76b): a member of that name with another shape would "
			"never be called, and StdSessionHost::startClientsAtAuthority would not compile for the game");
	}

	StdPort(const StdPort&) = delete;
	StdPort& operator=(const StdPort&) = delete;

	Game&        game() { return m_game; }
	const Game&  game() const { return m_game; }
	Engine&      engine() { return m_engine; }
	Diagnostics& diagnostics() { return m_diagnostics; }
	RenderSink&  renderSink() { return m_renderSink; }
	const RenderSink& renderSink() const { return m_renderSink; }
	Link*        link() { return &m_lanes; }
	Link&        lanes() { return m_lanes; }
	Endpoint&    endpoint() { return m_endpoint; }
	StdAdmission& admission() { return m_admission; }
	bool         isAuthority() const { return m_endpoint.config().role == ognet::Role::Server; }
	std::thread::id netIoThread() const { return m_netThreads.started(); }
	InputMailboxes<typename GameTraitsT::PlayerInput>& mailboxes() { return m_mailboxes; }

	PresentControls presentControls() const
	{
		PresentControls controls;
		controls.parkSnap = Game::kParkSnap;
		return controls;
	}

	void logHost(const char* line) { logLine(line); }
	void onConfigure() {}
	void bindDiagnosticGates() {}
	void afterPredictionConfigured() {}
	void onSessionConfigured() { m_game.afterSessionConfigured(isAuthority()); }
	void sampleInput() {}
	void afterVisualization() {}
	void endFrames() { m_driver = nullptr; }
	void beforePresent() {}
	void afterPostPhysics() {}

	void afterRegistered(uint32_t simId, bool isAuthority, const EntityPolicy::Handle&)
	{
		m_game.afterRegistered(simId, isAuthority);
		m_renderSink.seed(simId, m_game.spawnPositionOf(simId).value_or(glm::vec3(0.f)));
	}

	void onUnregistered(uint32_t simId, bool)
	{
		m_game.onUnregistered(simId);
		m_renderSink.forget(simId);
		forgetClientStart(simId);
	}

	void enableClientStarts() { m_clientStartsAtAuthority = true; }
	bool clientStartsAtAuthority() const { return m_clientStartsAtAuthority; }
	void approveClientStart(uint32_t simId, ApprovedStart start) { m_approvedStarts.insert_or_assign(simId, std::move(start)); }
	void forgetClientStart(uint32_t simId) { m_approvedStarts.erase(simId); }

	template <typename F>
	void sweepClientStarts(F&& isKnown)
	{
		std::erase_if(m_approvedStarts, [&isKnown](const auto& approval) { return !isKnown(approval.first); });
	}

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
	void bodiesCreated(uint32_t simId, SimulatableT& simulatable, const EntityPolicy::Handle&, bool isAuthority)
	{
		simulatable.getPhysicsComposite().forEach([](const auto& declaration)
		{
			OG_CHECK(declaration.bindings.ownBodyId.value != 0u && declaration.bindings.parentBodyId.value != 0u,
				"ogsimhoststd::StdPort::bodiesCreated: the fold gave every physics declaration its own and its parent body id "
				"before the game sees the bodies. Was UESimulationSession::bodiesCreatedFor's DO_CHECK fold check");
		});
		m_game.afterBodiesCreated(simulatable, simId, isAuthority);
		if constexpr (StdGameClientStartHook<Game, SimulatableT>)
		{
			if (!isAuthority && m_clientStartsAtAuthority)
			{
				const auto approval = m_approvedStarts.find(simId);
				// ⛔G-02  docs/StdSessionHost-guards.md
				OG_CHECK(approval != m_approvedStarts.end(),
					"ogsimhoststd::StdPort::bodiesCreated: with the client start on, a client entity is added only by the gated "
					"adoptRoster, which approves its start. Was an addEntity on a client (og-brawler-bevy's direct add of its own "
					"brawler, before task 76d)");
				// ⛔G-03  docs/StdSessionHost-guards.md
				m_game.startFromAuthority(simulatable, simId, std::as_const(approval->second.state), approval->second.authorityTick);
				char line[160];
				std::snprintf(line, sizeof(line), "[SimHost.ClientStart] simId=%u authorityTick=%u waitedSeconds=%.3f", simId,
					approval->second.authorityTick, approval->second.waitedSeconds);
				logLine(line);
				m_approvedStarts.erase(approval);
			}
		}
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
	void presentAuthoritySlice(uint32_t simId, const SliceT& slice)
	{
		m_game.presentAuthoritySlice(simId, slice);
	}

	auto* driver() { return static_cast<typename Runtime::Driver*>(m_driver); }

private:
	Game                                              m_game;
	PeerThreads                                       m_netThreads;
	Link                                              m_lanes;
	StdAdmission                                      m_admission;
	Endpoint                                          m_endpoint;
	Engine                                            m_engine;
	Diagnostics                                       m_diagnostics;
	RenderSink                                        m_renderSink;
	InputMailboxes<typename GameTraitsT::PlayerInput> m_mailboxes;
	void*                                             m_driver = nullptr;
	std::map<uint32_t, ApprovedStart>                 m_approvedStarts;
	bool                                              m_clientStartsAtAuthority = false;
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

inline constexpr double kClientStartWaitWarnSeconds = 2.0;

template <typename GameTraitsT, typename RenderSinkT = PoseTable>
class StdSessionHost
{
public:
	using Port          = StdPort<GameTraitsT, RenderSinkT>;
	using Game          = typename Port::Game;
	using Core          = ogsimhost::SessionHostCore<Port>;
	using RuntimeType   = typename Core::RuntimeType;
	using Entity        = typename Core::Entity;
	using InputProvider = typename Core::InputProvider;
	using Simulatable   = typename GameTraitsT::Simulatable;
	using PlayerInput   = typename GameTraitsT::PlayerInput;
	using StateType     = typename Simulatable::StateType;

	template <ognet::DatagramBackend BackendT, typename... GameArgsT>
	StdSessionHost(BackendT& backend, const ognet::EndpointConfig& config, GameArgsT&&... gameArgs)
		: m_port(backend, config, std::forward<GameArgsT>(gameArgs)...)
	{
		static_assert(__builtin_offsetof(StdSessionHost, m_port) < __builtin_offsetof(StdSessionHost, m_core),
			"StdSessionHost members destruct in REVERSE declaration order. The core holds the runtime, which holds the port's "
			"link, and og-net's endpoint (the port's) calls that link until it is destroyed: the core goes first. Keep m_port < "
			"m_core. Was headlessSession::Peer's m_lanes < m_endpoint < m_runtime");
		static_assert(ogsession::SessionSeatHost<SeatHost>,
			"StdSessionHost's seat host models og-sim-session's SessionSeatHost: the desk's poll calls its seatGranted, seatVacated "
			"and refuseConnection on the authority's frame thread (og-brawler-bevy task 51b)");
	}

	~StdSessionHost() { m_port.admission().attachDesk(nullptr); }

	StdSessionHost(const StdSessionHost&) = delete;
	StdSessionHost& operator=(const StdSessionHost&) = delete;

	Core&               core() { return m_core; }
	Game&               game() { return m_port.game(); }
	const Game&         game() const { return m_port.game(); }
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
	const RenderSinkT&  renderSink() const { return m_port.renderSink(); }

	bool stopSession()
	{
		m_port.admission().attachDesk(nullptr);
		return m_core.stopSession();
	}

	void startClientsAtAuthority()
		requires StdGameClientStartHook<Game, Simulatable>
	{
		OG_CHECK(!isAuthority() && m_port.driver() == nullptr,
			"ogsimhoststd::StdSessionHost::startClientsAtAuthority: a client, before startSession: the held copies begin at the "
			"attach that startSession makes");
		m_port.lanes().editBindings().enableFirstStateHold();
		m_port.enableClientStarts();
	}

	void postInput(uint32_t simId, const PlayerInput& input) { m_port.mailboxes().post(simId, input); }
	InputProvider mailboxProvider(uint32_t simId) { return m_port.mailboxes().providerFor(simId, GameTraitsT::Game::neutralInput()); }

	[[nodiscard]] bool open(std::optional<ognet::Address> server)
	{
		m_port.lanes().beforeStart(m_port.endpoint());
		if (!m_port.endpoint().start())
		{
			logLine("[Error][SimHost.Open] og-net's endpoint did not start; the host stays closed");
			return false;
		}
		if (server.has_value())
			m_port.endpoint().startOwnThread();
		m_port.lanes().markStarted();
		if (server.has_value())
			m_port.endpoint().connect(*server);
		return true;
	}

	template <ogsession::ConfigSource ConfigT>
	void startSession(const ConfigT& config, StaticWorldDescription staticWorld,
		std::optional<ogsession::LocalPlayerAdmissionConfig> localPlayers = std::nullopt)
	{
		ogsimhost::HostStart start;
		start.requestedMaxCatchUpSteps = 60;
		start.authorityIdleSlackSeconds = isAuthority() ? 0.0005 : 0.0;
		start.highResolutionWait = isAuthority() && m_port.endpoint().hasHighResolutionWait();
		start.netIoThread = isAuthority() ? std::thread::id{} : netIoThread();
		start.localPlayers = isAuthority() ? localPlayers : std::nullopt;
		OG_CHECK(isAuthority() || start.netIoThread != std::thread::id{},
			"ogsimhoststd::StdSessionHost::startSession: a client's og-net I/O thread runs before its session starts, so the "
			"session's thread table holds its id (review_SR5_31 lead item 2; was headlessSession::Peer::startSession's check)");
		ogsimhost::HostWorld world;
		world.statics = std::move(staticWorld);
		world.identity = m_port.endpoint().config().buildIdentity;
		m_port.game().beforeWorldBuild(isAuthority(), m_core.runtime().configured(), m_core.runtime().editStaticData());
		m_core.start(start, config, std::move(world));
		m_port.admission().attachDesk(m_core.runtime().authorityPlayers());
	}

	void frame(double frameDeltaSeconds)
	{
		m_port.engine().advanceFrame();
		m_port.lanes().afterDispatch();
		if (ogsession::SessionAuthorityPlayers* const desk = m_core.runtime().authorityPlayers())
		{
			SeatHost seats{ this };
			desk->poll(seats);
		}
		m_core.pumpRegistrations([this](const Entity& entity) { onRegistrationRefused(entity); });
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

	template <typename ChangeF>
	void admitConnections(ChangeF&& onChange)
	{
		OG_CHECK(isAuthority(), "ogsimhoststd::StdSessionHost::admitConnections: the authority admits connections; a client's "
			"characters come from the roster");
		OG_CHECK(m_core.runtime().authorityPlayers() == nullptr,
			"ogsimhoststd::StdSessionHost::admitConnections: this session seats its players through og-sim-session's desk, which "
			"frame() polls; reading og-net's connection events as well would seat each connection twice and miss the order of a "
			"join and a disconnect in one drain");
		for (const ognet::ConnectionEvent& event : m_port.endpoint().takeConnectionEvents())
		{
			if (event.kind == ognet::ConnectionEventKind::Connected)
			{
				SeatHost seats{ this };
				if (seats.seatGranted(event.id, 0u))
					onChange(ConnectionChange{ ConnectionChange::Kind::Joined, *seatSimId(event.id, 0u), event.id });
			}
			else if (event.kind == ognet::ConnectionEventKind::Disconnected)
			{
				if (const std::optional<uint32_t> simId = seatSimId(event.id, 0u))
				{
					onChange(ConnectionChange{ ConnectionChange::Kind::Left, *simId, event.id });
					SeatHost{ this }.seatVacated(event.id, 0u);
				}
			}
		}
	}

	std::optional<uint32_t> seatSimId(SimConnectionId connection, uint8_t localIndex) const
	{
		const auto seat = m_seats.find(SeatKey{ connection, localIndex });
		return seat != m_seats.end() ? std::optional<uint32_t>(seat->second) : std::nullopt;
	}

	template <typename FunctionT>
	void forEachSeat(FunctionT&& function) const
	{
		for (const auto& [seat, simId] : m_seats)
			function(seat.first, seat.second, simId);
	}

	template <typename FunctionT>
	void forEachRosterEntry(FunctionT&& function)
	{
		OG_CHECK(!isAuthority(), "ogsimhoststd::StdSessionHost::forEachRosterEntry: a client lists the roster its link holds; the "
			"authority's characters are its seats");
		m_port.lanes().bindings().forEachEntry(std::forward<FunctionT>(function));
	}

	template <typename PrototypeF, typename ProviderF>
	void adoptRoster(PrototypeF&& prototypeOf, ProviderF&& localProvider)
	{
		adoptRoster(std::forward<PrototypeF>(prototypeOf), std::forward<ProviderF>(localProvider),
			[](uint32_t, const StateType&, uint32_t) { return true; });
	}

	template <typename PrototypeF, typename ProviderF, typename GateF>
	void adoptRoster(PrototypeF&& prototypeOf, ProviderF&& localProvider, GateF&& startGate)
	{
		if (!m_port.clientStartsAtAuthority())
		{
			forEachRosterEntry([&](const ogsimnet::RosterEntry& entry)
			{
				const uint32_t simId = entry.simId;
				if (known(simId) || runtime().bindStep(simId, entry.isLocal()) != ogsimnet::BindStep::Ready)
					return;
				adoptEntry(entry, prototypeOf, localProvider);
			});
			return;
		}
		const double now = monotonicSeconds();
		std::vector<uint32_t> listed;
		forEachRosterEntry([&](const ogsimnet::RosterEntry& entry)
		{
			const uint32_t simId = entry.simId;
			listed.push_back(simId);
			if (known(simId) || runtime().bindStep(simId, entry.isLocal()) != ogsimnet::BindStep::Ready)
				return;
			StartWait& wait = m_startWaits.try_emplace(simId, StartWait{ now, now }).first->second;
			const auto held = m_port.lanes().bindings().heldFirstState(static_cast<uint8_t>(simId));
			if (held.has_value())
			{
				StateType state{};
				const uint32_t tick = held->readInto(state);
				if (startGate(simId, std::as_const(state), tick))
				{
					m_port.approveClientStart(simId, typename Port::ApprovedStart{ std::move(state), tick, now - wait.since });
					m_startWaits.erase(simId);
					adoptEntry(entry, prototypeOf, localProvider);
					return;
				}
			}
			if (now - wait.lastWarned >= kClientStartWaitWarnSeconds)
			{
				char line[160];
				std::snprintf(line, sizeof(line), "[Warning][SimHost.ClientStart] simId=%u waits to start: seconds=%.1f held=%d", simId,
					now - wait.since, held.has_value() ? 1 : 0);
				logLine(line);
				wait.lastWarned = now;
			}
		});
		std::erase_if(m_startWaits, [&listed](const auto& wait) { return std::find(listed.begin(), listed.end(), wait.first) == listed.end(); });
		m_port.sweepClientStarts([this](uint32_t id) { return known(id); });
	}

private:
	using SeatKey = std::pair<SimConnectionId, uint8_t>;

	struct StartWait
	{
		double since = 0.0;
		double lastWarned = 0.0;
	};

	template <typename PrototypeF, typename ProviderF>
	void adoptEntry(const ogsimnet::RosterEntry& entry, PrototypeF& prototypeOf, ProviderF& localProvider)
	{
		const uint32_t simId = entry.simId;
		addEntity(Entity{ simId, kInvalidSimConnection, entry.isLocal(), prototypeOf(simId),
			entry.isLocal() ? InputProvider(localProvider(simId)) : InputProvider{}, entry.isLocal() ? entry.localIndex : uint8_t{ 0u } });
	}

	struct SeatHost
	{
		StdSessionHost* host;

		bool seatGranted(SimConnectionId connection, uint8_t localIndex)
		{
			const StdPoseLookup poseOf = [host = host](uint32_t simId) { return host->m_port.renderSink().readAnchor(simId); };
			std::optional<std::pair<uint32_t, Simulatable>> seat = host->m_port.game().seatEntity(connection, localIndex, poseOf);
			char line[160];
			if (!seat.has_value())
			{
				std::snprintf(line, sizeof(line), "[Warning][SimHost.Seat] conn=%u index=%u: the game seats no character", connection,
					static_cast<unsigned>(localIndex));
				logLine(line);
				return false;
			}
			host->m_seats[SeatKey{ connection, localIndex }] = seat->first;
			std::snprintf(line, sizeof(line), "[SimHost.Seat] granted conn=%u index=%u id=%u", connection,
				static_cast<unsigned>(localIndex), seat->first);
			logLine(line);
			host->addEntity(Entity{ seat->first, connection, false, std::move(seat->second), {}, localIndex });
			return true;
		}

		void seatVacated(SimConnectionId connection, uint8_t localIndex)
		{
			const auto seat = host->m_seats.find(SeatKey{ connection, localIndex });
			if (seat == host->m_seats.end())
				return;
			const uint32_t simId = seat->second;
			host->m_seats.erase(seat);
			char line[160];
			std::snprintf(line, sizeof(line), "[SimHost.Seat] vacated conn=%u index=%u id=%u", connection,
				static_cast<unsigned>(localIndex), simId);
			logLine(line);
			host->removeEntity(simId);
		}

		void refuseConnection(SimConnectionId connection)
		{
			char line[160];
			std::snprintf(line, sizeof(line), "[Warning][SimHost.Seat] refused conn=%u: the session is full; disconnecting", connection);
			logLine(line);
			host->m_port.endpoint().disconnect(connection);
		}
	};

	void onRegistrationRefused(const Entity& entity)
	{
		const auto seat = m_seats.find(SeatKey{ entity.owner, entity.localIndex });
		if (seat == m_seats.end() || seat->second != entity.simId)
			return;
		m_seats.erase(seat);
		char line[160];
		std::snprintf(line, sizeof(line), "[Warning][SimHost.Seat] spawnFailed conn=%u index=%u id=%u: the registration was refused",
			entity.owner, static_cast<unsigned>(entity.localIndex), entity.simId);
		logLine(line);
		m_port.onUnregistered(entity.simId, /*runnerKnewIt=*/false);
		if (ogsession::SessionAuthorityPlayers* const desk = m_core.runtime().authorityPlayers())
			desk->spawnFailed(entity.owner, entity.localIndex);
	}

	Port                             m_port;
	Core                             m_core{ m_port };
	std::map<SeatKey, uint32_t>      m_seats;
	std::map<uint32_t, StartWait>    m_startWaits;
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
