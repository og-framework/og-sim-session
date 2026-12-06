#pragma once
// SPDX-License-Identifier: MPL-2.0
// docs/HostPort-rationale.md

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <type_traits>

#include "glm/gtc/quaternion.hpp"
#include "glm/vec3.hpp"
#include "OGSimNet/SimNetBindings.h"
#include "OGTickDriver/TickDriverConcepts.h"
#include "OGTickDriver/TickDriverPresenter.h"
#include "OGSimSession/SessionEngine.h"
#include "OGSimSession/SessionTypes.h"

namespace ogsimhost
{
enum class LinkOwnership : uint8_t
{
	Own,
	Attach,
};

enum class HostRegisterStatus : uint8_t
{
	Pending,
	Ready,
	Refused,
	Abandoned,
	NoSession,
};

constexpr double hostStepSeconds(double requestedStepSeconds, int32_t tickFrequencyHz)
{
	return requestedStepSeconds != 0.0 ? requestedStepSeconds
		: static_cast<double>(1.f / static_cast<float>(tickFrequencyHz));
}

template <typename P>
concept HostEntityPolicy = std::semiregular<typename P::Handle> && std::movable<typename P::Held>
	&& requires(const typename P::Handle& handle, typename P::Held& held, uint32_t simId, ogsession::EntityKey key)
{
	{ P::hold(handle) }               -> std::same_as<typename P::Held>;
	{ P::release(held) }              -> std::same_as<void>;
	{ P::entityKeyOf(handle, simId) } -> std::same_as<ogsession::EntityKey>;
	{ P::bodyKeyOf(key) }             -> std::same_as<uint64_t>;
	{ P::debugNameOf(handle, simId) } -> std::same_as<std::string>;
};

template <typename P, typename HandleT>
concept HostEntityHooks = requires(P& port, uint32_t simId, bool isAuthority, bool runnerKnewIt, const HandleT& handle)
{
	{ port.afterRegistered(simId, isAuthority, handle) } -> std::same_as<void>;
	{ port.onUnregistered(simId, runnerKnewIt) }         -> std::same_as<void>;
};

template <typename P>
concept HostFrameHooks = requires(P& port)
{
	{ port.beforePresent() }    -> std::same_as<void>;
	{ port.afterPostPhysics() } -> std::same_as<void>;
};

template <typename P>
concept HostPlatformPort = requires(P& port, const P& constPort, const char* line)
{
	typename P::GameTraits;
	typename P::Engine;
	typename P::ClockEngine;
	typename P::Link;
	typename P::Diagnostics;
	typename P::Server;
	typename P::Idle;
	typename P::EntityPolicy;
	typename P::RenderSink;
	requires ogsession::SessionEngine<typename P::Engine>;
	requires HostEntityPolicy<typename P::EntityPolicy>;
	requires TickDriverRenderSink<typename P::RenderSink>;
	requires std::same_as<std::remove_cvref_t<decltype(P::kLinkOwnership)>, LinkOwnership>;
	requires HostEntityHooks<P, typename P::EntityPolicy::Handle>;
	requires HostFrameHooks<P>;
	{ port.engine() }                         -> std::same_as<typename P::Engine&>;
	{ port.diagnostics() }                    -> std::same_as<typename P::Diagnostics&>;
	{ port.renderSink() }                     -> std::same_as<typename P::RenderSink&>;
	{ port.link() }                           -> std::same_as<typename P::Link*>;
	{ constPort.isAuthority() }               -> std::same_as<bool>;
	{ constPort.presentControls() }           -> std::same_as<PresentControls>;
	{ port.logHost(line) }                    -> std::same_as<void>;
	{ port.onConfigure() }                    -> std::same_as<void>;
	{ port.bindDiagnosticGates() }            -> std::same_as<void>;
	{ port.afterPredictionConfigured() }      -> std::same_as<void>;
	{ port.onSessionConfigured() }            -> std::same_as<void>;
	{ port.endFrames() }                      -> std::same_as<void>;
	{ port.sampleInput() }                    -> std::same_as<void>;
	{ port.afterVisualization() }             -> std::same_as<void>;
};

template <typename P, typename RuntimeT, typename BodyRequestT, typename SimulatableT, typename HandleT, typename HeldT>
concept HostBodyHooks = requires(P& port, RuntimeT& runtime, const BodyRequestT& bodyRequest, SimulatableT& simulatable,
	const ogsession::RegisterRequest& request, uint32_t simId, const HandleT& handle, const HeldT& held, bool isAuthority)
{
	{ port.makeBodyRequest(runtime, request) }                        -> std::same_as<BodyRequestT>;
	{ port.createBodies(runtime, bodyRequest, simId, simulatable) }   -> std::same_as<bool>;
	{ port.bodiesCreated(simId, simulatable, handle, isAuthority) }   -> std::same_as<void>;
	{ port.releaseBodies(runtime, simId, handle) }                    -> std::same_as<void>;
	{ port.releaseHeldBodies(runtime, simId, held) }                  -> std::same_as<void>;
};

template <typename P, typename DriverT, typename RuntimeT, typename BodyRequestT, typename SimulatableT, typename InputProviderT,
	typename SliceT>
concept HostPortHooks = HostBodyHooks<P, RuntimeT, BodyRequestT, SimulatableT, typename P::EntityPolicy::Handle,
		typename P::EntityPolicy::Held>
	&& requires(P& port, DriverT& driver, const ogsession::RegisterRequest& request, InputProviderT&& provider, uint32_t simId,
		const SliceT& slice)
{
	{ port.beginFrames(driver) }                                      -> std::same_as<void>;
	{ port.wrapInputProvider(request, std::move(provider)) }          -> std::same_as<InputProviderT>;
	{ port.presentAuthoritySlice(simId, slice) }                      -> std::same_as<void>;
};

template <typename C, typename EntityT, typename HandleT>
concept HostRegistration = requires(C& core, const EntityT& entity, uint32_t simId, bool engineSaysLocal, const HandleT& handle)
{
	{ core.tryRegisterNow(entity) }               -> std::same_as<HostRegisterStatus>;
	{ core.bindStepFor(simId, engineSaysLocal) }  -> std::same_as<std::optional<ogsimnet::BindStep>>;
	{ core.removeEntity(simId, handle) }          -> std::same_as<void>;
};

template <typename C, typename HandleT>
concept HostHandleLookup = requires(const C& core, uint32_t simId, void (*eachEntity)(uint32_t, const HandleT&))
{
	{ core.findHandle(simId) }            -> std::same_as<const HandleT*>;
	{ core.forEachRegistered(eachEntity) } -> std::same_as<void>;
};

template <typename T, typename HandleT, typename HeldT>
concept HostUnregisterHold = requires(T& table, const T& constTable, uint32_t simId, const HandleT& handle,
	void (*release)(uint32_t, const HeldT&))
{
	{ table.holdUntilUnregistered(simId, handle) }     -> std::same_as<void>;
	{ table.releaseOldestUnregistered(simId, release) } -> std::same_as<bool>;
	{ table.releaseAllUnregistered(release) }          -> std::same_as<void>;
	{ constTable.heldUntilUnregistered(simId) }        -> std::same_as<std::size_t>;
};

namespace hostPortSelfCheck
{
struct Handle
{
	uint32_t value = 0u;
};

struct Held
{
};

struct ConformingPolicy
{
	using Handle = hostPortSelfCheck::Handle;
	using Held   = hostPortSelfCheck::Held;
	static Held hold(const Handle&) { return {}; }
	static void release(Held&) {}
	static ogsession::EntityKey entityKeyOf(const Handle&, uint32_t) { return {}; }
	static uint64_t bodyKeyOf(ogsession::EntityKey) { return 0u; }
	static std::string debugNameOf(const Handle&, uint32_t) { return {}; }
};

struct HoldReturnsTheHandle : ConformingPolicy
{
	static Handle hold(const Handle& handle) { return handle; }
};

struct ReleaseTakesTheHandle : ConformingPolicy
{
	static void release(Handle&) {}
};

struct BodyKeyOfReturnsA32BitKey : ConformingPolicy
{
	static uint32_t bodyKeyOf(ogsession::EntityKey) { return 0u; }
};

struct EntityKeyOfWithoutTheSimId : ConformingPolicy
{
	static ogsession::EntityKey entityKeyOf(const Handle&) { return {}; }
};

struct UncopyableHandlePolicy : ConformingPolicy
{
	struct Handle
	{
		Handle() = default;
		Handle(const Handle&) = delete;
	};
	static Held hold(const Handle&) { return {}; }
	static ogsession::EntityKey entityKeyOf(const Handle&, uint32_t) { return {}; }
	static std::string debugNameOf(const Handle&, uint32_t) { return {}; }
};

static_assert(HostEntityPolicy<ConformingPolicy>,
	"HostEntityPolicy self-check: the reference shape (a copyable handle, a held token, hold, release, the entity and body "
	"keys and the debug name) must satisfy the concept");
static_assert(!HostEntityPolicy<HoldReturnsTheHandle>,
	"HostEntityPolicy self-check: hold(handle) returns the policy's Held token (Unreal's strong pointer), not the handle");
static_assert(!HostEntityPolicy<ReleaseTakesTheHandle>,
	"HostEntityPolicy self-check: release takes the Held token the table kept, not the handle");
static_assert(!HostEntityPolicy<BodyKeyOfReturnsA32BitKey>,
	"HostEntityPolicy self-check: bodyKeyOf returns the 64-bit body key the runtime's SessionRuntimeHost::bodyKeyOf returns "
	"(Unreal's is an address)");
static_assert(!HostEntityPolicy<EntityKeyOfWithoutTheSimId>,
	"HostEntityPolicy self-check: entityKeyOf takes the handle and the sim id; the Std key is made from the id, Unreal's from "
	"the handle");
static_assert(!HostEntityPolicy<UncopyableHandlePolicy>,
	"HostEntityPolicy self-check: the handle is copyable; the table keeps one per pending and per registered character");

struct NoDefaultHandlePolicy : ConformingPolicy
{
	struct Handle
	{
		explicit Handle(uint32_t) {}
	};
	static Held hold(const Handle&) { return {}; }
	static ogsession::EntityKey entityKeyOf(const Handle&, uint32_t) { return {}; }
	static std::string debugNameOf(const Handle&, uint32_t) { return {}; }
};

static_assert(!HostEntityPolicy<NoDefaultHandlePolicy>,
	"HostEntityPolicy self-check: the handle is default-constructible; a character the table no longer holds is unregistered "
	"with the key of an empty handle (Unreal's null component)");

struct Entity
{
	uint32_t simId = 0u;
};

struct Runtime
{
};

struct BodyRequest
{
};

struct Simulatable
{
};

struct ConformingEntityHooks
{
	void afterRegistered(uint32_t, bool, const Handle&) {}
	void onUnregistered(uint32_t, bool) {}
};

struct AfterRegisteredWithoutTheHandle
{
	void afterRegistered(uint32_t, bool) {}
	void onUnregistered(uint32_t, bool) {}
};

struct OnUnregisteredWithoutWhetherTheRunnerKnewIt
{
	void afterRegistered(uint32_t, bool, const Handle&) {}
	void onUnregistered(uint32_t) {}
};

static_assert(HostEntityHooks<ConformingEntityHooks, Handle>,
	"HostEntityHooks self-check: afterRegistered(simId, isAuthority, handle) and onUnregistered(simId, runnerKnewIt) satisfy "
	"the concept");
static_assert(!HostEntityHooks<AfterRegisteredWithoutTheHandle, Handle>,
	"HostEntityHooks self-check (A3a): afterRegistered takes the engine handle; Unreal registers the render target from the "
	"component's actor there. Was afterRegistered(simId, isAuthority)");
static_assert(!HostEntityHooks<OnUnregisteredWithoutWhetherTheRunnerKnewIt, Handle>,
	"HostEntityHooks self-check (A3b): onUnregistered takes whether the authority's runner knew the id; Unreal removes the "
	"render target only then. Was onUnregistered(simId)");

struct ConformingFrameHooks
{
	void beforePresent() {}
	void afterPostPhysics() {}
};

struct NoHookBeforeThePresent
{
	void afterPostPhysics() {}
};

struct NoHookAfterThePostPhysicsPass
{
	void beforePresent() {}
};

static_assert(HostFrameHooks<ConformingFrameHooks>,
	"HostFrameHooks self-check: beforePresent() and afterPostPhysics() satisfy the concept");
static_assert(!HostFrameHooks<NoHookBeforeThePresent>,
	"HostFrameHooks self-check (A7): beforePresent() runs before the present; Unreal sleeps its test hitch there");
static_assert(!HostFrameHooks<NoHookAfterThePostPhysicsPass>,
	"HostFrameHooks self-check (A7): afterPostPhysics() runs last on both roles; Unreal ticks its latency window there");

struct ConformingBodyHooks
{
	BodyRequest makeBodyRequest(Runtime&, const ogsession::RegisterRequest&) { return {}; }
	bool createBodies(Runtime&, const BodyRequest&, uint32_t, Simulatable&) { return true; }
	void bodiesCreated(uint32_t, Simulatable&, const Handle&, bool) {}
	void releaseBodies(Runtime&, uint32_t, const Handle&) {}
	void releaseHeldBodies(Runtime&, uint32_t, const Held&) {}
};

struct MakeBodyRequestWithoutTheRuntime : ConformingBodyHooks
{
	BodyRequest makeBodyRequest(const ogsession::RegisterRequest&) { return {}; }
};

struct BodiesCreatedWithoutTheHandle : ConformingBodyHooks
{
	void bodiesCreated(Simulatable&) {}
};

struct ReleaseBodiesWithoutTheHandle : ConformingBodyHooks
{
	void releaseBodies(Runtime&, uint32_t) {}
};

struct ReleaseHeldBodiesThroughTheHandle : ConformingBodyHooks
{
	void releaseHeldBodies(Runtime&, uint32_t, const Handle&) {}
};

static_assert(HostBodyHooks<ConformingBodyHooks, Runtime, BodyRequest, Simulatable, Handle, Held>,
	"HostBodyHooks self-check: makeBodyRequest, createBodies, bodiesCreated, releaseBodies and releaseHeldBodies satisfy the "
	"concept");
static_assert(!HostBodyHooks<MakeBodyRequestWithoutTheRuntime, Runtime, BodyRequest, Simulatable, Handle, Held>,
	"HostBodyHooks self-check (A4): makeBodyRequest(runtime, request) is the port's; Unreal builds the request through the "
	"game binding's slot request. Was the core's makeBodyRequest(request)");
static_assert(!HostBodyHooks<BodiesCreatedWithoutTheHandle, Runtime, BodyRequest, Simulatable, Handle, Held>,
	"HostBodyHooks self-check (A5): bodiesCreated(simId, simulatable, handle, isAuthority) is the port's; Unreal runs the "
	"fold check and the game's afterBodiesCreated there. Was the core's empty bodiesCreated(simulatable)");
static_assert(!HostBodyHooks<ReleaseBodiesWithoutTheHandle, Runtime, BodyRequest, Simulatable, Handle, Held>,
	"HostBodyHooks self-check (A3c): releaseBodies(runtime, simId, handle) takes the handle; Unreal skips the release when "
	"the component is gone. Was the core's forgetBodies and releaseBodySlot pair");
static_assert(!HostBodyHooks<ReleaseHeldBodiesThroughTheHandle, Runtime, BodyRequest, Simulatable, Handle, Held>,
	"HostBodyHooks self-check (A2, A3c): releaseHeldBodies(runtime, simId, held) takes the held token; Unreal's removed "
	"component is Garbage by the time Unregistered arrives, so its weak handle reads null, and Unreal releases through the "
	"strong token. Was releaseBodies(runtime, simId, handle) on the hold paths (og-brawler-bevy task 3b review, F1)");

struct ConformingRegistration
{
	HostRegisterStatus tryRegisterNow(const Entity&) { return HostRegisterStatus::Pending; }
	std::optional<ogsimnet::BindStep> bindStepFor(uint32_t, bool) { return std::nullopt; }
	void removeEntity(uint32_t, const Handle&) {}
};

struct RemoveEntityWithoutTheHandle : ConformingRegistration
{
	void removeEntity(uint32_t) {}
};

struct RegistersWithTheRuntimeStatus : ConformingRegistration
{
	ogsession::RegisterStatus tryRegisterNow(const Entity&) { return ogsession::RegisterStatus::Pending; }
};

struct BindStepWithoutNoLink : ConformingRegistration
{
	ogsimnet::BindStep bindStepFor(uint32_t, bool) { return ogsimnet::BindStep::Wait; }
};

static_assert(HostRegistration<ConformingRegistration, Entity, Handle>,
	"HostRegistration self-check: tryRegisterNow, bindStepFor and removeEntity satisfy the concept");
static_assert(!HostRegistration<RegistersWithTheRuntimeStatus, Entity, Handle>,
	"HostRegistration self-check (A1): tryRegisterNow answers HostRegisterStatus, which adds Abandoned and NoSession to the "
	"runtime's RegisterStatus; Unreal's component stops retrying on either");
static_assert(!HostRegistration<BindStepWithoutNoLink, Entity, Handle>,
	"HostRegistration self-check (A1): bindStepFor returns the runtime's optional step; no value means no link, which Unreal "
	"answers with Abandon");
static_assert(!HostRegistration<RemoveEntityWithoutTheHandle, Entity, Handle>,
	"HostRegistration self-check (A1, A2): removeEntity(simId, handle) takes the engine's handle; a character registered "
	"through tryRegisterNow has no table record before Ready, and its key, hold and release come from that handle, as "
	"Unreal's unregisterFromNewFramework takes the component. Was removeEntity(simId) (og-brawler-bevy task 3b review, F2)");

struct ConformingHandleLookup
{
	const Handle* findHandle(uint32_t) const { return nullptr; }
	void forEachRegistered(void (*)(uint32_t, const Handle&)) const {}
};

struct FindHandleByValue : ConformingHandleLookup
{
	Handle findHandle(uint32_t) const { return {}; }
};

struct ForEachRegisteredIdOnly
{
	const Handle* findHandle(uint32_t) const { return nullptr; }
	void forEachRegisteredId(void (*)(uint32_t)) const {}
};

static_assert(HostHandleLookup<ConformingHandleLookup, Handle>,
	"HostHandleLookup self-check: findHandle and forEachRegistered satisfy the concept");
static_assert(!HostHandleLookup<FindHandleByValue, Handle>,
	"HostHandleLookup self-check (A3e): findHandle returns a pointer, null for an id that is not registered");
static_assert(!HostHandleLookup<ForEachRegisteredIdOnly, Handle>,
	"HostHandleLookup self-check (A3e): forEachRegistered hands the game each registered id with its handle; the ids alone "
	"were the runtime's forEachRegisteredId");

struct ConformingUnregisterHold
{
	void holdUntilUnregistered(uint32_t, const Handle&) {}
	bool releaseOldestUnregistered(uint32_t, void (*)(uint32_t, const Held&)) { return false; }
	void releaseAllUnregistered(void (*)(uint32_t, const Held&)) {}
	std::size_t heldUntilUnregistered(uint32_t) const { return 0u; }
};

struct NoHoldUntilUnregistered
{
	bool releaseOldestUnregistered(uint32_t, void (*)(uint32_t, const Held&)) { return false; }
	void releaseAllUnregistered(void (*)(uint32_t, const Held&)) {}
	std::size_t heldUntilUnregistered(uint32_t) const { return 0u; }
};

struct NoReleaseOfTheOldestHold
{
	void holdUntilUnregistered(uint32_t, const Handle&) {}
	void releaseAllUnregistered(void (*)(uint32_t, const Held&)) {}
	std::size_t heldUntilUnregistered(uint32_t) const { return 0u; }
};

struct NoReleaseOfEveryHold
{
	void holdUntilUnregistered(uint32_t, const Handle&) {}
	bool releaseOldestUnregistered(uint32_t, void (*)(uint32_t, const Held&)) { return false; }
	std::size_t heldUntilUnregistered(uint32_t) const { return 0u; }
};

struct NoCountOfTheHolds
{
	void holdUntilUnregistered(uint32_t, const Handle&) {}
	bool releaseOldestUnregistered(uint32_t, void (*)(uint32_t, const Held&)) { return false; }
	void releaseAllUnregistered(void (*)(uint32_t, const Held&)) {}
};

struct ReleasesTheHoldThroughTheHandle
{
	void holdUntilUnregistered(uint32_t, const Handle&) {}
	bool releaseOldestUnregistered(uint32_t, void (*)(uint32_t, const Handle&)) { return false; }
	void releaseAllUnregistered(void (*)(uint32_t, const Handle&)) {}
	std::size_t heldUntilUnregistered(uint32_t) const { return 0u; }
};

static_assert(HostUnregisterHold<ConformingUnregisterHold, Handle, Held>,
	"HostUnregisterHold self-check: the hold until a client's own removal is applied satisfies the concept");
static_assert(!HostUnregisterHold<NoHoldUntilUnregistered, Handle, Held>,
	"HostUnregisterHold self-check (A2): holdUntilUnregistered(simId, handle) keeps a client's removed character until the "
	"prediction lifecycle reports it Unregistered; Unreal keeps the component strongly until then");
static_assert(!HostUnregisterHold<NoReleaseOfTheOldestHold, Handle, Held>,
	"HostUnregisterHold self-check (A2): releaseOldestUnregistered(simId, release) ends the oldest hold of the id when its "
	"Unregistered outcome arrives, the release A2 exists for");
static_assert(!HostUnregisterHold<NoReleaseOfEveryHold, Handle, Held>,
	"HostUnregisterHold self-check (A2): releaseAllUnregistered(release) ends every hold at a client's teardown");
static_assert(!HostUnregisterHold<NoCountOfTheHolds, Handle, Held>,
	"HostUnregisterHold self-check (A2): heldUntilUnregistered(simId) counts an id's holds");
static_assert(!HostUnregisterHold<ReleasesTheHoldThroughTheHandle, Handle, Held>,
	"HostUnregisterHold self-check (A2): a hold is released with its held token, not the handle; Unreal's weak handle of a "
	"removed component reads null by then (og-brawler-bevy task 3b review, F1)");

constexpr double kUnrealShippedStepSeconds = 0.016666999086737633;

static_assert(hostStepSeconds(0.0, 60) == static_cast<double>(1.f / 60.f),
	"hostStepSeconds self-check (A6): a requested step of 0 derives one tick of the tick rate as a float division, the "
	"headless host's step. Was SessionHostCore::start's derivation");
static_assert(hostStepSeconds(kUnrealShippedStepSeconds, 60) == kUnrealShippedStepSeconds,
	"hostStepSeconds self-check (A6): a requested step is handed on unchanged; Unreal's is the physics settings' "
	"AsyncFixedTimeStepSize as a float");
static_assert(hostStepSeconds(kUnrealShippedStepSeconds, 60) != hostStepSeconds(0.0, 60),
	"hostStepSeconds self-check (A6): Unreal's shipped step differs from the derived one, so deriving it would change "
	"Unreal's step schedule");
} // namespace hostPortSelfCheck
} // namespace ogsimhost
