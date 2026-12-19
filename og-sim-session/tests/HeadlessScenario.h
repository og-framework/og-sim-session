#pragma once
// SPDX-License-Identifier: MPL-2.0
// ../OGSimSession/docs/HeadlessScenario-rationale.md

#include "catch_amalgamated.hpp"

#include "Jolt/JoltWorldTestRig.h"
#include "SessionTestKit.h"
#include "glm/gtc/matrix_transform.hpp"
#include "OGNet/Endpoint/EndpointConfig.h"
#include "OGSimHostStd/StdSessionHost.h"
#include "OGSimulation/PhysicsBodyState.h"
#include "OGSimulation/PhysicsDeclaration.h"
#include "OGSimulation/RenderSnapshot.h"
#include "OGSimulation/SimulationComposite.h"
#include "OGSimulation/SimulationFieldDescriptors.h"
#include "OGSimulation/SimulationStateVersion.h"
#include "OGSimulationJolt/JoltDeterminismFingerprint.h"
#include "OGSimulationJolt/JoltPhysicsBodyAdapter.h"
#include "OGSimulationJolt/JoltPhysicsBodyReaderAdapter.h"
#include "OGSimulationJolt/JoltPhysicsFactory.h"
#include "OGSimulationJolt/JoltSpatialQueryAdapter.h"
#include "OGSimulationJolt/JoltTickWorldHost.h"
#include "OGSimulationJolt/StdJoltEngineTraits.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace headlessSessionTest
{
struct HsInput
{
	std::int32_t value = 0;
};

struct HsRadialPart
{
	PhysicsBodyState bodyState;
};

struct HsCapsulePart
{
	PhysicsBodyState bodyState;
};

struct HsScriptPart
{
	std::int32_t  lastInput = 0;
	std::int32_t  inputSum = 0;
	std::uint32_t integrations = 0u;
};

struct IntegrateRecord
{
	std::uint32_t id = 0u;
	std::uint32_t tick = 0u;
	std::int32_t  input = 0;
};

class IntegrateLog
{
public:
	void add(const IntegrateRecord& record)
	{
		const std::lock_guard<std::mutex> lock(m_mutex);
		m_records.push_back(record);
	}

	std::vector<IntegrateRecord> records() const
	{
		const std::lock_guard<std::mutex> lock(m_mutex);
		return m_records;
	}

private:
	mutable std::mutex           m_mutex;
	std::vector<IntegrateRecord> m_records;
};

struct HsStaticData
{
	glm::vec3     radialOffset = glm::vec3(0.7f, 0.3f, -0.f);
	float         queryRadius  = 0.5f;
	IntegrateLog* log          = nullptr;
};
} // namespace headlessSessionTest

template <>
struct SerializableFields<headlessSessionTest::HsInput>
{
	static constexpr auto get() { return std::make_tuple(SIM_MEMBER(headlessSessionTest::HsInput, value)); }
};

template <>
struct SerializableFields<headlessSessionTest::HsRadialPart>
{
	static constexpr auto get() { return std::make_tuple(SIM_MEMBER(headlessSessionTest::HsRadialPart, bodyState)); }
};

template <>
struct SerializableFields<headlessSessionTest::HsCapsulePart>
{
	static constexpr auto get() { return std::make_tuple(SIM_MEMBER(headlessSessionTest::HsCapsulePart, bodyState)); }
};

template <>
struct SerializableFields<headlessSessionTest::HsScriptPart>
{
	static constexpr auto get()
	{
		return std::make_tuple(SIM_MEMBER(headlessSessionTest::HsScriptPart, lastInput),
			SIM_MEMBER(headlessSessionTest::HsScriptPart, inputSum), SIM_MEMBER(headlessSessionTest::HsScriptPart, integrations));
	}
};

namespace headlessSessionTest
{
struct HsRadialDeclaration
{
	using StateType = HsRadialPart;
	static constexpr const char* name = "hsRadial";

	static const PhysicalObjectDescriptor& descriptor()
	{
		static const PhysicalObjectDescriptor radial =
			joltTestRig::sphereTemplate(0.3f, joltTestRig::bit(joltTestRig::kBody), 0u, 0).descriptor;
		return radial;
	}

	static const HsStaticData& staticDataOf(const HsStaticData& staticData) { return staticData; }

	static std::vector<QueryVolumeDescriptor> queryVolumes(const HsStaticData& staticData)
	{
		return { QueryVolumeDescriptor{ SphereGeometry{ staticData.queryRadius },
			CollisionCategories{ joltTestRig::bit(joltTestRig::kCharacter) }, glm::mat4(1.f), joltTestRig::kQueryRouting } };
	}

	static glm::vec3 attachmentOffset(const HsStaticData& staticData) { return staticData.radialOffset; }
	static PhysicsBodyState& bodyStateOf(StateType& state) { return state.bodyState; }
	static const PhysicsBodyState& bodyStateOf(const StateType& state) { return state.bodyState; }

	PhysicsRuntimeBindings bindings;
};

struct HsCapsuleDeclaration
{
	using StateType = HsCapsulePart;
	static constexpr const char* name = "hsCapsule";

	static const PhysicalObjectDescriptor& descriptor()
	{
		static const PhysicalObjectDescriptor capsule = joltTestRig::capsuleTemplate(joltTestRig::bit(joltTestRig::kCharacter),
			joltTestRig::bit(joltTestRig::kWorld), 1).descriptor;
		return capsule;
	}

	static const HsStaticData& staticDataOf(const HsStaticData& staticData) { return staticData; }
	static std::vector<QueryVolumeDescriptor> queryVolumes(const HsStaticData&) { return {}; }
	static glm::vec3 attachmentOffset(const HsStaticData&) { return glm::vec3(0.f); }
	static PhysicsBodyState& bodyStateOf(StateType& state) { return state.bodyState; }
	static const PhysicsBodyState& bodyStateOf(const StateType& state) { return state.bodyState; }

	PhysicsRuntimeBindings bindings;
};

static_assert(PhysicsDeclaration<HsRadialDeclaration, HsStaticData> && PhysicsDeclaration<HsCapsuleDeclaration, HsStaticData>);

using HsComposite = SimulationComposite<HsRadialDeclaration, HsCapsuleDeclaration>;
using HsState     = SimulationComposite<HsRadialPart, HsCapsulePart, HsScriptPart>;
} // namespace headlessSessionTest

template <>
struct SimulationStateVersion<headlessSessionTest::HsState>
{
	static constexpr std::uint8_t value = 9u;
};

namespace headlessSessionTest
{
inline HsInput scriptedInput(std::uint32_t id, std::uint32_t tick)
{
	return HsInput{ 1 + static_cast<std::int32_t>((tick * 31u + id * 7u) % 17u) };
}

class HsAllState
{
public:
	const HsState& getState() const { return m_state; }
	HsState& editState() { return m_state; }

private:
	HsState m_state;
};

class HsSim
{
public:
	using StateType = HsState;
	using InputType = HsInput;

	std::uint32_t id = 0u;

	const HsAllState& getAllState() const { return m_all; }
	HsAllState& editAllState() { return m_all; }
	void updateVizState() { m_viz = m_all; }
	const HsAllState& getVizState() const { return m_viz; }
	const HsComposite& getPhysicsComposite() const { return m_composite; }
	HsComposite& editPhysicsComposite() { return m_composite; }

	void firstResimStep(JoltPhysicsBodyAdapter&, int32_t) {}

	void integrate(const SimulationTimeStep& step, const HsInput& input, JoltPhysicsBodyAdapter& physics, JoltSpatialQueryAdapter&,
		const HsStaticData& staticData)
	{
		if (staticData.log != nullptr)
			staticData.log->add(IntegrateRecord{ id, step.getTick(), input.value });
		HsScriptPart& script = m_all.editState().edit<HsScriptPart>();
		script.lastInput = input.value;
		script.inputSum += input.value;
		++script.integrations;
		physics.setBodyLinearVelocity(m_composite.get<HsCapsuleDeclaration>().bindings.ownBodyId,
			glm::vec3(0.01f * static_cast<float>(input.value % 5 - 2), 0.f, 0.f));
	}

private:
	HsAllState  m_all;
	HsAllState  m_viz;
	HsComposite m_composite;
};
} // namespace headlessSessionTest

template <>
struct SimulatableOwnerTraits<headlessSessionTest::HsSim>
{
	using PredictionOwnerType = ogsimhoststd::Channel<headlessSessionTest::HsSim>;
	using AuthorityOwnerType  = ogsimhoststd::Channel<headlessSessionTest::HsSim>;
};

namespace headlessSessionTest
{
using HsEngineTraits = StdJoltEngineTraits<ogsimhoststd::Engine, &ogsimhoststd::logLine>;

struct HsComposition
{
	using Simulatables    = SimulatableList<HsSim>;
	using Storage         = apply_t<SimulationObjectStorage, Simulatables>;
	using Reconciliation  = apply_t<SimulationReconciliation, Simulatables>;
	using InputResolution = apply_t<SimulationInputResolution, Simulatables>;
	using NetSync         = apply_t<SimulationNetSync, Simulatables>;
	using RenderSnapshot  = RenderSnapshotT<kMaxSimulatableSlots * 2>;
	using Systems         = SystemList<>;
	using SystemsExec     = SimulationSystemsExecutor<Simulatables, HsStaticData>;
	using IntegrationExec = SimulationIntegrationExecutor<HsStaticData, JoltPhysicsBodyAdapter, JoltSpatialQueryAdapter, HsSim>;
	using Manager         = SimulationManager<IntegrationExec, NetSync, InputResolution, Reconciliation, SystemsExec, Storage,
		HsStaticData>;
};

inline HsSim prototypeOf(std::uint32_t simId)
{
	HsSim simulatable;
	simulatable.id = simId;
	return simulatable;
}

struct HsGame
{
	using AuthorityPresentationSlice = int;

	static constexpr float kParkSnap = std::numeric_limits<float>::infinity();

	void beforeWorldBuild(bool, bool, HsStaticData&) {}
	void afterSessionConfigured(bool) {}
	void afterBodiesCreated(HsSim&, std::uint32_t, bool) {}
	void afterRegistered(std::uint32_t, bool) {}
	void onUnregistered(std::uint32_t) {}
	void presentAuthoritySlice(std::uint32_t, const AuthorityPresentationSlice&) {}
	std::optional<glm::vec3> spawnPositionOf(std::uint32_t) const { return std::nullopt; }

	std::optional<std::pair<std::uint32_t, HsSim>> seatEntity(std::uint32_t, std::uint8_t, const ogsimhoststd::StdPoseLookup&)
	{
		const std::uint32_t simId = m_nextSimId++;
		return std::pair<std::uint32_t, HsSim>(simId, prototypeOf(simId));
	}

	static HsStaticData makeStaticData() { return HsStaticData{}; }

	static void emplaceSystems(std::optional<HsComposition::SystemsExec>& systems, JoltPhysicsBodyAdapter&, JoltSpatialQueryAdapter&)
	{
		systems.emplace();
	}

	static HsInput neutralInput() { return HsInput{}; }
	static void installGameLoggers(bool) {}
	static BodyId rootBodyId(const HsSim& simulatable) { return simulatable.getPhysicsComposite().get<HsCapsuleDeclaration>().bindings.ownBodyId; }
	static int authorityPresentationSlice_Step(const HsComposition::SystemsExec&, unsigned int) { return 0; }

	static std::string_view backendFingerprint()
	{
		static const std::string fingerprint = []
		{
			const std::optional<std::uint64_t> value = HsEngineTraits::computeDeterminismFingerprint(&HsEngineTraits::logEngineMessage);
			char hex[17] = "none";
			if (value.has_value())
				std::snprintf(hex, sizeof(hex), "%016" PRIx64, *value);
			return std::string(hex);
		}();
		return fingerprint;
	}

private:
	std::uint32_t m_nextSimId = 1u;
};

struct HsNetConfig
{
	static constexpr int tickFrequencyHz = 60;
};

struct HsGameTraits
{
	using Game         = HsGame;
	using Composition  = HsComposition;
	using EngineTraits = HsEngineTraits;
	using StaticData   = HsStaticData;
	using Simulatable  = HsSim;
	using PlayerInput  = HsInput;
	using NetConfig    = HsNetConfig;

	static JoltTickWorldHostConfig worldConfig(bool isAuthority, const StaticData&)
	{
		JoltTickWorldHostConfig config;
		config.isAuthority = isAuthority;
		config.runInline = false;
		config.gravity = glm::vec3(0.f);
		config.mappedCategories = joltTestRig::kAllMappedCategories;
		config.log = &HsEngineTraits::logEngineMessage;
		return config;
	}
};

template <typename RenderSinkT = ogsimhoststd::PoseTable>
using PeerWith = ogsimhoststd::StdSessionHost<HsGameTraits, RenderSinkT>;
using Peer     = PeerWith<>;
using Entity   = Peer::Entity;
using Runtime  = Peer::RuntimeType;

constexpr std::uint8_t  kServerHostIndex = 1u;
constexpr std::uint16_t kServerPort = 7777u;
constexpr std::uint32_t kScriptTicks = 600u;
constexpr std::uint32_t kLeaveTick = 240u;
constexpr std::uint32_t kRejoinTick = 300u;
constexpr std::uint32_t kMaxSimId = 8u;
constexpr double        kFrameSeconds = 0.01;
constexpr double        kTickSeconds = 1.0 / 60.0;
constexpr double        kGiveUpSeconds = 20.0;
constexpr double        kAuthorityWarmupSeconds = 2.0;
constexpr double        kWindowSpanSeconds = 2.5;
constexpr std::uint32_t kMaxInputDelayTicks = 32u;
constexpr std::uint32_t kRelayDelayFloorTicks = 6u;

inline const std::vector<std::string> kStartupTags = { "[SimHost.Mode]", "[SimNet.Host]", "[LatencyKnobs]", "[ClockSource.Config]",
	"[SimHost.Backend]", "[SimHost.Frame]" };

inline ognet::EndpointConfig endpointConfig(ognet::Role role, std::uint16_t serverBindPort = kServerPort)
{
	ognet::EndpointConfig config;
	config.role = role;
	if (role == ognet::Role::Server)
		config.bind.port = serverBindPort;
	config.buildIdentity.fill(0x5A);
	return config;
}

inline ogsession::sessionTestKit::MapConfigSource shippedNetcodeConfig()
{
	return ogsession::sessionTestKit::MapConfigSource({ { "RelayDelayFloorTicks", std::to_string(kRelayDelayFloorTicks) },
		{ "ResimTriggerPolicy", "OnDisagreement" }, { "RedundancyFrames", "3" }, { "RelayResendEntries", "2" },
		{ "ClockDilation", "On" }, { "ClockDilationSetpoint", "Common" } });
}

inline ogsession::LocalPlayerAdmissionConfig oneSeatPerConnection()
{
	ogsession::LocalPlayerAdmissionConfig config;
	config.maxPerConnection = 1u;
	return config;
}

inline StaticWorldDescription arena()
{
	StaticShapeDescriptor floor;
	floor.shape = StaticBox{ glm::vec3(15.f, 0.5f, 15.f) };
	floor.localToWorld = glm::translate(glm::mat4(1.f), glm::vec3(0.f, -0.5f, 0.f));
	floor.categories = CollisionCategories{ joltTestRig::bit(joltTestRig::kWorld) };
	floor.blockingCategories = CollisionCategories{ joltTestRig::kAllMappedCategories };
	floor.stableKey = 1u;
	StaticWorldDescription description;
	description.shapes.push_back(floor);
	return description;
}

inline Peer::InputProvider scriptedProvider(std::uint32_t simId)
{
	return [simId](const SimulationTimeStep& step, const LocalInputCache<HsInput>&) { return scriptedInput(simId, step.getTick()); };
}

inline std::string tagOf(std::string_view text)
{
	for (const std::string_view level : { std::string_view("[Warning]"), std::string_view("[Error]") })
	{
		if (text.rfind(level, 0) == 0)
			text.remove_prefix(level.size());
	}
	const std::size_t end = text.find(']');
	return text.rfind("[", 0) == 0 && end != std::string_view::npos ? std::string(text.substr(0, end + 1)) : std::string();
}

struct Line
{
	double      seconds = 0.0;
	std::string text;
};

class PeerLog
{
public:
	ogsimhoststd::PeerContext context{ [this](const char* line) { add(line); } };

	void add(std::string text)
	{
		const std::lock_guard<std::mutex> lock(m_mutex);
		m_lines.push_back(Line{ ogsimhoststd::monotonicSeconds(), std::move(text) });
	}

	std::vector<Line> lines() const
	{
		const std::lock_guard<std::mutex> lock(m_mutex);
		return m_lines;
	}

	std::size_t size() const
	{
		const std::lock_guard<std::mutex> lock(m_mutex);
		return m_lines.size();
	}

private:
	mutable std::mutex m_mutex;
	std::vector<Line>  m_lines;
};

struct PeerResult
{
	std::uint32_t ownId = 0u;
	bool          registered = false;
	std::uint32_t refusals = 0u;
	std::size_t   startupBegin = 0u;
	std::size_t   startupEnd = 0u;
	bool          netIoThreadSet = false;
};

struct Scenario
{
	std::atomic<bool>   serverUp{ false };
	std::atomic<bool>   serverStop{ false };
	std::atomic<double> scriptStartSeconds{ 0.0 };
	std::atomic<bool>   ownRegistered[kMaxSimId + 1u]{};

	std::uint32_t tick() const
	{
		const double start = scriptStartSeconds.load();
		return start > 0.0 ? static_cast<std::uint32_t>((ogsimhoststd::monotonicSeconds() - start) / kTickSeconds) : 0u;
	}
};

template <typename PeerT, typename DoneF>
bool frameUntil(PeerT& peer, DoneF&& done)
{
	const double giveUp = ogsimhoststd::monotonicSeconds() + kGiveUpSeconds;
	double last = ogsimhoststd::monotonicSeconds();
	while (!done())
	{
		if (ogsimhoststd::monotonicSeconds() > giveUp)
			return false;
		std::this_thread::sleep_for(std::chrono::duration<double>(kFrameSeconds));
		const double now = ogsimhoststd::monotonicSeconds();
		peer.frame(now - last);
		last = now;
	}
	return true;
}

template <typename NetT>
void runServer(NetT& net, Scenario& scenario, PeerLog& log, IntegrateLog& authorityLog, PeerResult& result)
{
	const ogsimhoststd::PeerScope scope(log.context);
	Peer server(net.backendFor(kServerHostIndex, ognet::Role::Server), endpointConfig(ognet::Role::Server, net.serverBindPort()));
	server.runtime().editStaticData().log = &authorityLog;
	if (!server.open(std::nullopt))
		return;
	net.serverOpened(kServerHostIndex);
	result.startupBegin = log.size();
	server.startSession(shippedNetcodeConfig(), arena(), oneSeatPerConnection());
	result.startupEnd = log.size();
	scenario.serverUp.store(true);

	frameUntil(server, [&] { return scenario.serverStop.load(); });
	result.refusals = server.refusals();
	server.close();
	server.stopSession();
}

template <typename NetT>
void runClient(NetT& net, Scenario& scenario, std::uint8_t hostIndex, std::optional<std::uint32_t> leaveTick, PeerLog& log,
	PeerResult& result)
{
	const ogsimhoststd::PeerScope scope(log.context);
	Peer client(net.backendFor(hostIndex, ognet::Role::Client), endpointConfig(ognet::Role::Client));
	if (!client.open(net.serverAddress()))
		return;
	const auto ownEntry = [&]() -> const ogsimnet::RosterEntry*
	{
		for (const ogsimnet::RosterEntry& entry : client.lanes().client()->roster().entries())
		{
			if (entry.isLocal())
				return &entry;
		}
		return nullptr;
	};
	if (!frameUntil(client, [&] { return ownEntry() != nullptr && client.lanes().client()->heldClockSample().has_value(); }))
		return;
	result.ownId = ownEntry()->simId;
	result.netIoThreadSet = client.netIoThread() != std::thread::id{};
	result.startupBegin = log.size();
	client.startSession(shippedNetcodeConfig(), arena());
	result.startupEnd = log.size();
	client.addEntity(Entity{ result.ownId, kInvalidSimConnection, true, prototypeOf(result.ownId), scriptedProvider(result.ownId) });

	std::map<std::uint32_t, bool> wasRegistered;
	frameUntil(client, [&]
	{
		for (std::uint32_t simId = 1u; simId <= kMaxSimId; ++simId)
		{
			if (simId != result.ownId && !client.known(simId) && client.runtime().bindStep(simId, false) == ogsimnet::BindStep::Ready)
				client.addEntity(Entity{ simId, kInvalidSimConnection, false, prototypeOf(simId), {} });
			if (client.registered(simId) != wasRegistered[simId])
				log.add("[Test.Event] " + std::string(client.registered(simId) ? "registered" : "unregistered") + " id=" + std::to_string(simId));
			wasRegistered[simId] = client.registered(simId);
		}
		result.registered = result.registered || client.registered(result.ownId);
		scenario.ownRegistered[result.ownId].store(client.registered(result.ownId));
		const std::uint32_t tick = scenario.tick();
		return leaveTick.has_value() ? tick >= *leaveTick : tick >= kScriptTicks;
	});
	result.refusals = client.refusals();
	client.close();
	client.stopSession();
}

inline bool waitFor(const std::atomic<bool>& flag)
{
	const double giveUp = ogsimhoststd::monotonicSeconds() + kGiveUpSeconds;
	while (!flag.load())
	{
		if (ogsimhoststd::monotonicSeconds() > giveUp)
			return false;
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	return true;
}

inline std::vector<std::string> startupTags(const PeerLog& log, const PeerResult& result)
{
	const std::vector<Line> lines = log.lines();
	std::vector<std::string> tags;
	for (std::size_t index = result.startupBegin; index < result.startupEnd && index < lines.size(); ++index)
	{
		const std::string tag = tagOf(lines[index].text);
		if (std::find(kStartupTags.begin(), kStartupTags.end(), tag) != kStartupTags.end())
			tags.push_back(tag);
	}
	return tags;
}

inline std::size_t countContaining(const PeerLog& log, std::string_view needle)
{
	std::size_t count = 0u;
	for (const Line& line : log.lines())
		count += line.text.find(needle) != std::string::npos ? 1u : 0u;
	return count;
}

struct SteadyResims
{
	std::uint32_t windows = 0u;
	std::uint32_t requested = 0u;
};

inline SteadyResims steadyStateResims(const PeerLog& log)
{
	const std::vector<Line> lines = log.lines();
	std::vector<double> events;
	for (const Line& line : lines)
	{
		if (line.text.rfind("[Test.Event]", 0) == 0)
			events.push_back(line.seconds);
	}
	SteadyResims result;
	bool joinWindowSeen = false;
	for (const Line& line : lines)
	{
		if (line.text.find("[ResimProbe.Gate]") == std::string::npos)
			continue;
		const bool nearAnEvent = std::any_of(events.begin(), events.end(),
			[&](double seconds) { return seconds <= line.seconds && seconds > line.seconds - kWindowSpanSeconds; });
		const bool steady = joinWindowSeen && !nearAnEvent;
		joinWindowSeen = true;
		unsigned requested = 0u;
		const std::size_t at = line.text.find("requested=");
		if (!steady || at == std::string::npos || std::sscanf(line.text.c_str() + at, "requested=%u", &requested) != 1)
			continue;
		++result.windows;
		result.requested += requested;
	}
	return result;
}

inline std::uint32_t localDivergencesAfterJoin(const PeerLog& log, std::uint32_t ownId)
{
	const std::string own = "[DivergenceProbe.Correction] id=" + std::to_string(ownId) + " ";
	std::uint32_t divergences = 0u;
	bool joinWindowClosed = false;
	for (const Line& line : log.lines())
	{
		joinWindowClosed = joinWindowClosed || line.text.find("[ResimProbe.Gate]") != std::string::npos;
		divergences += joinWindowClosed && line.text.find(own) != std::string::npos
				&& line.text.find("class=LocallyPredicted correct=0") != std::string::npos ? 1u : 0u;
	}
	return divergences;
}

struct AppliedInputs
{
	std::uint32_t matched = 0u;
	std::uint32_t delayTicks = 0u;
};

template <typename InputF>
AppliedInputs inputsApplied(const IntegrateLog& authorityLog, std::uint32_t simId, InputF&& inputOf)
{
	const std::vector<IntegrateRecord> records = authorityLog.records();
	AppliedInputs best;
	for (std::uint32_t delay = 0u; delay < kMaxInputDelayTicks; ++delay)
	{
		std::uint32_t matched = 0u;
		for (const IntegrateRecord& record : records)
			matched += record.id == simId && record.tick >= delay && record.input == inputOf(simId, record.tick - delay).value ? 1u : 0u;
		if (matched > best.matched)
			best = AppliedInputs{ matched, delay };
	}
	return best;
}

inline AppliedInputs scriptedInputsApplied(const IntegrateLog& authorityLog, std::uint32_t simId)
{
	return inputsApplied(authorityLog, simId, &scriptedInput);
}

inline HsInput coopInput(std::uint32_t id, std::uint32_t tick)
{
	return HsInput{ 1 + static_cast<std::int32_t>((tick * (id % 16u + 1u) + id) % 17u) };
}

inline Peer::InputProvider coopProvider(std::uint32_t simId)
{
	return [simId](const SimulationTimeStep& step, const LocalInputCache<HsInput>&) { return coopInput(simId, step.getTick()); };
}
template <typename NetT>
void runHeadlessScenario(NetT& net)
{
	const double startSeconds = ogsimhoststd::monotonicSeconds();
	const std::string fingerprint(HsGame::backendFingerprint());
	Scenario scenario;
	IntegrateLog authorityLog;
	PeerLog serverLog, client1Log, client2aLog, client2bLog;
	PeerResult serverResult, client1Result, client2aResult, client2bResult;

	std::thread server([&] { runServer(net, scenario, serverLog, authorityLog, serverResult); });
	CHECK(waitFor(scenario.serverUp));
	std::this_thread::sleep_for(std::chrono::duration<double>(kAuthorityWarmupSeconds));
	std::thread client1([&] { runClient(net, scenario, 10u, std::nullopt, client1Log, client1Result); });
	CHECK(waitFor(scenario.ownRegistered[1]));
	std::thread client2a([&] { runClient(net, scenario, 11u, kLeaveTick, client2aLog, client2aResult); });
	CHECK(waitFor(scenario.ownRegistered[2]));
	scenario.scriptStartSeconds.store(ogsimhoststd::monotonicSeconds());
	client2a.join();
	while (scenario.tick() < kRejoinTick)
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	std::thread client2b([&] { runClient(net, scenario, 12u, std::nullopt, client2bLog, client2bResult); });
	client2b.join();
	client1.join();
	scenario.serverStop.store(true);
	server.join();
	const double wallSeconds = ogsimhoststd::monotonicSeconds() - startSeconds;
	WARN("[HeadlessSession] wall=" << wallSeconds << " s fingerprint=" << fingerprint);
	CHECK(client1Result.ownId == 1u);
	CHECK(client2aResult.ownId == 2u);
	CHECK(client2bResult.ownId == 3u);
	CHECK(client1Result.registered);
	CHECK(client2aResult.registered);
	CHECK(client2bResult.registered);
	CHECK(serverResult.refusals + client1Result.refusals + client2aResult.refusals + client2bResult.refusals == 0u);
	CHECK(client1Result.netIoThreadSet);

	CHECK(startupTags(serverLog, serverResult) == kStartupTags);
	CHECK(startupTags(client1Log, client1Result) == kStartupTags);
	CHECK(startupTags(client2aLog, client2aResult) == kStartupTags);
	CHECK(startupTags(client2bLog, client2bResult) == kStartupTags);
	CHECK(countContaining(serverLog, "[SimHost.Backend] backend=jolt fingerprint=" + fingerprint) == 1u);

	const SteadyResims client1Resims = steadyStateResims(client1Log);
	const SteadyResims client2bResims = steadyStateResims(client2bLog);
	INFO("client1 steady windows=" << client1Resims.windows << " requested=" << client1Resims.requested << "; client2b steady "
		<< "windows=" << client2bResims.windows << " requested=" << client2bResims.requested);
	CHECK(client1Resims.windows >= 2u);
	CHECK(client1Resims.requested == 0u);
	CHECK(client2bResims.windows >= 1u);
	CHECK(client2bResims.requested == 0u);
	CHECK(localDivergencesAfterJoin(client1Log, 1u) == 0u);
	CHECK(localDivergencesAfterJoin(client2aLog, 2u) == 0u);
	CHECK(localDivergencesAfterJoin(client2bLog, 3u) == 0u);

	CHECK(countContaining(client2bLog, "PCTM CPC: hard resync") == 1u);
	CHECK(countContaining(client2bLog, "cause=firstRtt") == 0u);

	const AppliedInputs applied1 = scriptedInputsApplied(authorityLog, 1u);
	const AppliedInputs applied2 = scriptedInputsApplied(authorityLog, 2u);
	const AppliedInputs applied3 = scriptedInputsApplied(authorityLog, 3u);
	INFO("the authority applied the scripted inputs: " << applied1.matched << ", " << applied2.matched << " and " << applied3.matched
		<< " ticks, " << applied1.delayTicks << ", " << applied2.delayTicks << " and " << applied3.delayTicks << " ticks after capture");
	CHECK(applied1.matched >= kScriptTicks * 9u / 10u);
	CHECK(applied2.matched >= kLeaveTick * 9u / 10u);
	CHECK(applied3.matched >= (kScriptTicks - kRejoinTick) * 8u / 10u);
	CHECK(applied1.delayTicks == kRelayDelayFloorTicks);
	CHECK(applied2.delayTicks == kRelayDelayFloorTicks);
	CHECK(applied3.delayTicks == kRelayDelayFloorTicks);
}

constexpr std::uint8_t  kCoopMaxPerConnection = 4u;
constexpr std::uint8_t  kCoopMaxTotal = 8u;
constexpr std::uint32_t kCoopJoin2Tick = 60u;
constexpr std::uint32_t kCoopJoin1Tick = 120u;
constexpr std::uint32_t kCoopDisconnect2Tick = 240u;
constexpr std::uint32_t kCoopLeave1Tick = 360u;
constexpr double        kCoopSettleSeconds = 1.5;
constexpr double        kCoopClient5Seconds = 5.0;
constexpr double        kCoopGiveUpSeconds = 120.0;
constexpr std::uint32_t kCoopMinIntegrations = 60u;
constexpr std::uint32_t kCoopDelaySlackTicks = 4u;

template <typename PeerT, typename DoneF>
bool frameWithin(PeerT& peer, double giveUpSeconds, DoneF&& done)
{
	const double giveUp = ogsimhoststd::monotonicSeconds() + giveUpSeconds;
	double last = ogsimhoststd::monotonicSeconds();
	while (!done())
	{
		if (ogsimhoststd::monotonicSeconds() > giveUp)
			return false;
		std::this_thread::sleep_for(std::chrono::duration<double>(kFrameSeconds));
		const double now = ogsimhoststd::monotonicSeconds();
		peer.frame(now - last);
		last = now;
	}
	return true;
}

inline ogsession::LocalPlayerAdmissionConfig coopSeats()
{
	ogsession::LocalPlayerAdmissionConfig config;
	config.maxPerConnection = kCoopMaxPerConnection;
	config.maxTotal = kCoopMaxTotal;
	return config;
}

struct CoopCommand
{
	enum class Kind : std::uint8_t
	{
		Join,
		Leave,
		LeaveThenJoin,
		Disconnect,
	};

	Kind                      kind = Kind::Join;
	std::vector<std::uint8_t> indices;
};

struct RosterChange
{
	bool          added = false;
	std::uint32_t simId = 0u;
	std::uint8_t  localIndex = ogsimnet::kRosterNotLocal;
	std::uint32_t frame = 0u;
	std::uint32_t tick = 0u;
};

struct Seat
{
	SimConnectionId connection = kInvalidSimConnection;
	std::uint8_t    localIndex = 0u;

	bool operator==(const Seat&) const = default;
};

class CoopClient
{
public:
	void post(CoopCommand command)
	{
		const std::lock_guard<std::mutex> lock(m_mutex);
		m_commands.push_back(std::move(command));
	}

	std::vector<CoopCommand> takeCommands()
	{
		const std::lock_guard<std::mutex> lock(m_mutex);
		return std::exchange(m_commands, {});
	}

	void record(const std::map<std::uint32_t, std::uint8_t>& roster, const std::vector<std::uint32_t>& registeredLocals,
		const std::vector<ogsimnet::LocalPlayerRefused>& refusals, std::uint32_t frame, std::uint32_t tick)
	{
		const std::lock_guard<std::mutex> lock(m_mutex);
		for (const auto& [simId, localIndex] : m_roster)
		{
			if (roster.count(simId) == 0u)
				m_changes.push_back(RosterChange{ false, simId, localIndex, frame, tick });
		}
		for (const auto& [simId, localIndex] : roster)
		{
			const auto before = m_roster.find(simId);
			if (before == m_roster.end() || before->second != localIndex)
				m_changes.push_back(RosterChange{ true, simId, localIndex, frame, tick });
		}
		m_roster = roster;
		for (const std::uint32_t simId : registeredLocals)
			m_registeredLocals.insert(simId);
		m_liveLocals = 0u;
		for (const auto& [simId, localIndex] : roster)
			m_liveLocals += localIndex != ogsimnet::kRosterNotLocal && std::find(registeredLocals.begin(), registeredLocals.end(), simId)
					!= registeredLocals.end() ? 1u : 0u;
		m_refusals.insert(m_refusals.end(), refusals.begin(), refusals.end());
	}

	std::uint32_t liveLocals() const
	{
		const std::lock_guard<std::mutex> lock(m_mutex);
		return m_liveLocals;
	}

	std::vector<RosterChange> changes() const
	{
		const std::lock_guard<std::mutex> lock(m_mutex);
		return m_changes;
	}

	std::map<std::uint32_t, std::uint8_t> roster() const
	{
		const std::lock_guard<std::mutex> lock(m_mutex);
		return m_roster;
	}

	std::set<std::uint32_t> registeredLocals() const
	{
		const std::lock_guard<std::mutex> lock(m_mutex);
		return m_registeredLocals;
	}

	std::vector<ogsimnet::LocalPlayerRefused> refusals() const
	{
		const std::lock_guard<std::mutex> lock(m_mutex);
		return m_refusals;
	}

	PeerLog           log;
	std::atomic<bool> joined{ false };
	std::atomic<bool> done{ false };
	std::uint32_t     primaryId = 0u;
	std::uint32_t     clientRefusals = 0u;

private:
	mutable std::mutex                        m_mutex;
	std::vector<CoopCommand>                  m_commands;
	std::map<std::uint32_t, std::uint8_t>     m_roster;
	std::vector<RosterChange>                 m_changes;
	std::set<std::uint32_t>                   m_registeredLocals;
	std::uint32_t                             m_liveLocals = 0u;
	std::vector<ogsimnet::LocalPlayerRefused> m_refusals;
};

struct CoopServer
{
	PeerLog                                 log;
	std::atomic<bool>                       up{ false };
	std::atomic<bool>                       stop{ false };
	std::atomic<std::uint32_t>              seatsHeld{ 0u };
	std::mutex                              mutex;
	std::map<std::uint32_t, Seat>           seatOf;
	std::set<std::uint32_t>                 registeredEver;
	std::set<std::uint32_t>                 registeredNow;
	std::uint32_t                           refusals = 0u;
};

template <typename NetT>
void runCoopServer(NetT& net, Scenario& scenario, CoopServer& state, IntegrateLog& authorityLog)
{
	const ogsimhoststd::PeerScope scope(state.log.context);
	Peer server(net.backendFor(kServerHostIndex, ognet::Role::Server), endpointConfig(ognet::Role::Server, net.serverBindPort()));
	server.runtime().editStaticData().log = &authorityLog;
	if (!server.open(std::nullopt))
		return;
	net.serverOpened(kServerHostIndex);
	server.startSession(shippedNetcodeConfig(), arena(), coopSeats());
	state.up.store(true);
	frameWithin(server, kCoopGiveUpSeconds, [&]
	{
		std::uint32_t held = 0u;
		{
			const std::lock_guard<std::mutex> lock(state.mutex);
			server.forEachSeat([&](SimConnectionId connection, std::uint8_t localIndex, std::uint32_t simId)
			{
				state.seatOf[simId] = Seat{ connection, localIndex };
				++held;
				if (server.registered(simId))
					state.registeredEver.insert(simId);
			});
			state.registeredNow.clear();
			for (const auto& [simId, seat] : state.seatOf)
			{
				if (server.registered(simId))
					state.registeredNow.insert(simId);
			}
		}
		state.seatsHeld.store(held);
		return state.stop.load() || scenario.serverStop.load();
	});
	state.refusals = server.refusals();
	server.close();
	server.stopSession();
}

template <typename NetT>
void runCoopClient(NetT& net, Scenario& scenario, std::uint8_t hostIndex, CoopClient& state)
{
	const ogsimhoststd::PeerScope scope(state.log.context);
	Peer client(net.backendFor(hostIndex, ognet::Role::Client), endpointConfig(ognet::Role::Client));
	if (!client.open(net.serverAddress()))
	{
		state.done.store(true);
		return;
	}
	std::optional<std::uint32_t> primary;
	const bool joined = frameUntil(client, [&]
	{
		for (const ogsimnet::RosterEntry& entry : client.lanes().client()->roster().entries())
		{
			if (entry.isLocal() && entry.localIndex == 0u)
				primary = entry.simId;
		}
		return primary.has_value() && client.lanes().client()->heldClockSample().has_value();
	});
	if (joined)
	{
		state.primaryId = *primary;
		client.startSession(shippedNetcodeConfig(), arena());
		std::uint32_t frame = 0u;
		bool disconnect = false;
		frameWithin(client, kCoopGiveUpSeconds, [&]
		{
			++frame;
			for (const CoopCommand& command : state.takeCommands())
			{
				disconnect = disconnect || command.kind == CoopCommand::Kind::Disconnect;
				for (const std::uint8_t index : command.indices)
				{
					if (command.kind == CoopCommand::Kind::Join)
						client.lanes().sendLocalPlayerRequest(ogsimnet::LocalPlayerOp::Join, index);
					else if (command.kind == CoopCommand::Kind::Leave)
						client.lanes().sendLocalPlayerRequest(ogsimnet::LocalPlayerOp::Leave, index);
					else if (command.kind == CoopCommand::Kind::LeaveThenJoin)
					{
						client.lanes().sendLocalPlayerRequest(ogsimnet::LocalPlayerOp::Leave, index);
						client.lanes().sendLocalPlayerRequest(ogsimnet::LocalPlayerOp::Join, index);
					}
				}
			}
			client.adoptRoster(&prototypeOf, &coopProvider);
			std::map<std::uint32_t, std::uint8_t> roster;
			std::vector<std::uint32_t> registeredLocals;
			client.forEachRosterEntry([&](const ogsimnet::RosterEntry& entry)
			{
				roster[entry.simId] = entry.localIndex;
				if (entry.isLocal() && client.registered(entry.simId))
					registeredLocals.push_back(entry.simId);
			});
			std::vector<ogsimnet::LocalPlayerRefused> refusals;
			client.lanes().takeLocalPlayerRefusals([&](const ogsimnet::LocalPlayerRefused& refused) { refusals.push_back(refused); });
			state.record(roster, registeredLocals, refusals, frame, scenario.tick());
			state.joined.store(state.joined.load() || client.registered(state.primaryId));
			return disconnect || scenario.serverStop.load();
		});
	}
	state.clientRefusals = client.refusals();
	client.close();
	client.stopSession();
	state.done.store(true);
}

template <typename NetT>
void runRefusedClient(NetT& net, std::uint8_t hostIndex, CoopClient& state)
{
	const ogsimhoststd::PeerScope scope(state.log.context);
	Peer client(net.backendFor(hostIndex, ognet::Role::Client), endpointConfig(ognet::Role::Client));
	if (client.open(net.serverAddress()))
	{
		const double giveUp = ogsimhoststd::monotonicSeconds() + kCoopClient5Seconds;
		frameUntil(client, [&] { return countContaining(state.log, "[OGNet.Conn] down") > 0u || ogsimhoststd::monotonicSeconds() > giveUp; });
		client.close();
	}
	state.done.store(true);
}

template <typename PredicateF>
bool waitUntil(PredicateF&& predicate)
{
	const double giveUp = ogsimhoststd::monotonicSeconds() + kGiveUpSeconds;
	while (!predicate())
	{
		if (ogsimhoststd::monotonicSeconds() > giveUp)
			return false;
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	return true;
}

inline void waitForTick(const Scenario& scenario, std::uint32_t tick)
{
	while (scenario.tick() < tick)
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
}

inline void settle(double seconds)
{
	std::this_thread::sleep_for(std::chrono::duration<double>(seconds));
}

inline std::uint32_t countChanges(const std::vector<RosterChange>& changes, bool added, std::uint32_t fromFrame)
{
	std::uint32_t count = 0u;
	for (const RosterChange& change : changes)
		count += change.added == added && change.frame >= fromFrame ? 1u : 0u;
	return count;
}

inline std::string rosterViewMismatches(const CoopClient& client, const std::map<std::uint32_t, Seat>& seatOf)
{
	const auto own = seatOf.find(client.primaryId);
	if (own == seatOf.end())
		return "no seat for the primary " + std::to_string(client.primaryId);
	std::string mismatches;
	for (const RosterChange& change : client.changes())
	{
		if (!change.added)
			continue;
		const auto seat = seatOf.find(change.simId);
		const std::uint8_t expected = seat == seatOf.end() ? 0xFEu
			: seat->second.connection == own->second.connection ? seat->second.localIndex : ogsimnet::kRosterNotLocal;
		if (change.localIndex != expected)
			mismatches += " id=" + std::to_string(change.simId) + ":" + std::to_string(change.localIndex) + "!=" + std::to_string(expected);
	}
	return mismatches;
}

inline std::string seatsText(const std::map<std::uint32_t, Seat>& seatOf)
{
	std::string text;
	for (const auto& [simId, seat] : seatOf)
		text += " " + std::to_string(simId) + "@" + std::to_string(seat.connection) + "/" + std::to_string(seat.localIndex);
	return text;
}

inline std::string linesWith(const PeerLog& log, std::string_view needle)
{
	std::string text;
	for (const Line& line : log.lines())
	{
		if (line.text.find(needle) != std::string::npos)
			text += (text.empty() ? "" : " | ") + line.text;
	}
	return text;
}

struct JoinThenDisconnect
{
	bool          joined = false;
	std::size_t   joinsQueued = 0u;
	std::size_t   seatsAfter = 1u;
	std::uint32_t registeredAfter = 1u;
	std::string   seatLines;
};

template <typename NetT>
JoinThenDisconnect runJoinThenDisconnect(NetT& net)
{
	JoinThenDisconnect result;
	Scenario scenario;
	IntegrateLog authorityLog;
	CoopServer server;
	CoopClient client;
	std::atomic<bool> leave{ false };
	std::atomic<bool> left{ false };
	std::thread serverThread([&] { runCoopServer(net, scenario, server, authorityLog); });
	if (!waitFor(server.up))
	{
		scenario.serverStop.store(true);
		serverThread.join();
		return result;
	}
	settle(kAuthorityWarmupSeconds);
	std::thread clientThread([&]
	{
		const ogsimhoststd::PeerScope scope(client.log.context);
		Peer peer(net.backendFor(10u, ognet::Role::Client), endpointConfig(ognet::Role::Client));
		if (peer.open(net.serverAddress()))
		{
			std::optional<std::uint32_t> primary;
			const bool joined = frameUntil(peer, [&]
			{
				for (const ogsimnet::RosterEntry& entry : peer.lanes().client()->roster().entries())
				{
					if (entry.isLocal() && entry.localIndex == 0u)
						primary = entry.simId;
				}
				return primary.has_value() && peer.lanes().client()->heldClockSample().has_value();
			});
			if (joined)
			{
				peer.startSession(shippedNetcodeConfig(), arena());
				frameUntil(peer, [&]
				{
					peer.adoptRoster(&prototypeOf, &scriptedProvider);
					client.joined.store(client.joined.load() || peer.registered(*primary));
					return leave.load();
				});
				peer.lanes().sendLocalPlayerRequest(ogsimnet::LocalPlayerOp::Join, 1u);
				peer.frame(kFrameSeconds);
			}
			peer.close();
			peer.stopSession();
		}
		left.store(true);
	});
	result.joined = waitUntil([&] { return client.joined.load(); });
	leave.store(true);
	clientThread.join();
	settle(kCoopSettleSeconds);
	result.seatsAfter = server.seatsHeld.load();
	scenario.serverStop.store(true);
	serverThread.join();
	result.joinsQueued = countContaining(server.log, "op=Join index=1 result=Queued");
	result.registeredAfter = 0u;
	{
		const std::lock_guard<std::mutex> lock(server.mutex);
		result.registeredAfter = static_cast<std::uint32_t>(server.registeredNow.size());
	}
	result.seatLines = linesWith(server.log, "[SimHost.Seat]");
	return result;
}

template <typename NetT>
void runLocalPlayersScenario(NetT& net)
{
	Scenario scenario;
	IntegrateLog authorityLog;
	CoopServer server;
	CoopClient client1, client2, client3, client4, client5;

	std::thread serverThread([&] { runCoopServer(net, scenario, server, authorityLog); });
	if (!waitFor(server.up))
	{
		scenario.serverStop.store(true);
		serverThread.join();
		FAIL("the co-op scenario's authority did not start");
	}
	settle(kAuthorityWarmupSeconds);
	std::thread client1Thread([&] { runCoopClient(net, scenario, 10u, client1); });
	const bool joined1 = waitUntil([&] { return client1.joined.load(); });
	std::thread client2Thread([&] { runCoopClient(net, scenario, 11u, client2); });
	const bool joined2 = waitUntil([&] { return client2.joined.load(); });
	scenario.scriptStartSeconds.store(ogsimhoststd::monotonicSeconds());

	waitForTick(scenario, kCoopJoin2Tick);
	client2.post(CoopCommand{ CoopCommand::Kind::Join, { 1u, 2u, 3u } });
	waitForTick(scenario, kCoopJoin1Tick);
	client1.post(CoopCommand{ CoopCommand::Kind::Join, { 1u } });
	const bool client2Four = waitUntil([&] { return client2.liveLocals() == 4u; });
	waitForTick(scenario, kCoopDisconnect2Tick);
	const std::map<std::uint32_t, std::uint8_t> client1BeforeTheDisconnect = client1.roster();
	const std::uint32_t disconnectFrame = client1.changes().empty() ? 0u : client1.changes().back().frame;
	client2.post(CoopCommand{ CoopCommand::Kind::Disconnect, {} });
	client2Thread.join();
	waitForTick(scenario, kCoopLeave1Tick);
	const std::map<std::uint32_t, std::uint8_t> client1AfterTheDisconnect = client1.roster();
	client1.post(CoopCommand{ CoopCommand::Kind::Leave, { 1u } });
	const bool client1Alone = waitUntil([&] { return client1.liveLocals() == 1u && client1.roster().size() == 1u; });

	std::thread client3Thread([&] { runCoopClient(net, scenario, 12u, client3); });
	const bool joined3 = waitUntil([&] { return client3.joined.load(); });
	client3.post(CoopCommand{ CoopCommand::Kind::Join, { 1u, 2u, 3u } });
	const bool client3Four = waitUntil([&] { return client3.liveLocals() == 4u; });
	client1.post(CoopCommand{ CoopCommand::Kind::Join, { 1u, 2u } });
	const bool client1Three = waitUntil([&] { return client1.liveLocals() == 3u; });
	std::thread client4Thread([&] { runCoopClient(net, scenario, 13u, client4); });
	const bool joined4 = waitUntil([&] { return client4.joined.load(); });
	const std::uint32_t seatsAtFull = server.seatsHeld.load();

	const std::size_t refusalsBeforeFull = client1.refusals().size();
	const std::size_t grantsBeforeFull = countContaining(server.log, "[SimHost.Seat] granted");
	client1.post(CoopCommand{ CoopCommand::Kind::Join, { 3u } });
	const bool sessionFullAnswered = waitUntil([&] { return client1.refusals().size() > refusalsBeforeFull; });
	settle(kCoopSettleSeconds);
	const std::vector<ogsimnet::LocalPlayerRefused> fullRefusals = client1.refusals();
	const std::size_t grantsAfterFull = countContaining(server.log, "[SimHost.Seat] granted");
	const std::uint32_t client1LocalsAfterFull = client1.liveLocals();

	std::thread client5Thread([&] { runRefusedClient(net, 14u, client5); });
	client5Thread.join();
	const std::size_t grantsAfterClient5 = countContaining(server.log, "[SimHost.Seat] granted");

	const std::map<std::uint32_t, std::uint8_t> client1BeforeTheSwap = client1.roster();
	std::uint32_t oldIndex2 = 0u;
	for (const auto& [simId, localIndex] : client1BeforeTheSwap)
		oldIndex2 = localIndex == 2u ? simId : oldIndex2;
	const std::uint32_t swapFrame = client1.changes().empty() ? 0u : client1.changes().back().frame + 1u;
	client1.post(CoopCommand{ CoopCommand::Kind::LeaveThenJoin, { 2u } });
	std::uint32_t newIndex2 = 0u;
	const bool swapped = waitUntil([&]
	{
		for (const auto& [simId, localIndex] : client1.roster())
			newIndex2 = localIndex == 2u && simId != oldIndex2 ? simId : newIndex2;
		return newIndex2 != 0u && client1.registeredLocals().count(newIndex2) != 0u;
	});
	settle(kCoopSettleSeconds);
	const std::vector<RosterChange> client1Changes = client1.changes();

	scenario.serverStop.store(true);
	client1Thread.join();
	client3Thread.join();
	client4Thread.join();
	serverThread.join();

	std::map<std::uint32_t, Seat> seatOf;
	std::set<std::uint32_t> registeredEver;
	{
		const std::lock_guard<std::mutex> lock(server.mutex);
		seatOf = server.seatOf;
		registeredEver = server.registeredEver;
	}
	const auto connectionOf = [&seatOf](std::uint32_t simId)
	{
		const auto seat = seatOf.find(simId);
		return seat != seatOf.end() ? seat->second.connection : kInvalidSimConnection;
	};
	INFO("seats (id@conn/index):" << seatsText(seatOf) << "; primaries " << client1.primaryId << ", " << client2.primaryId << ", "
		<< client3.primaryId << ", " << client4.primaryId);
	INFO("phases: joined " << joined1 << joined2 << joined3 << joined4 << ", client 2 four " << client2Four << ", client 1 alone "
		<< client1Alone << ", client 3 four " << client3Four << ", client 1 three " << client1Three << ", seats at full "
		<< seatsAtFull << ", SessionFull answered " << sessionFullAnswered << ", swapped " << swapped << " (" << oldIndex2 << " -> "
		<< newIndex2 << ")");
	REQUIRE(joined1);
	REQUIRE(joined2);
	CHECK(joined3);
	CHECK(joined4);
	CHECK(client2Four);
	CHECK(client1Alone);
	CHECK(client3Four);
	CHECK(client1Three);

	CHECK(seatOf.size() == 14u);
	for (const auto& [simId, seat] : seatOf)
	{
		INFO("id " << simId);
		CHECK(registeredEver.count(simId) == 1u);
	}
	for (const CoopClient* const client : { &client1, &client2, &client3, &client4 })
	{
		INFO("client with primary " << client->primaryId);
		CHECK(rosterViewMismatches(*client, seatOf).empty());
		std::uint32_t ownSeats = 0u;
		for (const auto& [simId, seat] : seatOf)
		{
			if (seat.connection != connectionOf(client->primaryId))
				continue;
			++ownSeats;
			CHECK(client->registeredLocals().count(simId) == 1u);
		}
		CHECK(ownSeats >= 1u);
	}

	for (const auto& [simId, seat] : seatOf)
	{
		const AppliedInputs applied = inputsApplied(authorityLog, simId, &coopInput);
		std::uint32_t integrations = 0u;
		for (const IntegrateRecord& record : authorityLog.records())
			integrations += record.id == simId ? 1u : 0u;
		WARN("[HeadlessSession.Coop] id=" << simId << " conn=" << seat.connection << " index=" << static_cast<unsigned>(seat.localIndex)
			<< " integrations=" << integrations << " matched=" << applied.matched << " delay=" << applied.delayTicks);
		CHECK(integrations >= kCoopMinIntegrations);
		CHECK(applied.matched >= integrations * 8u / 10u);
		CHECK(applied.delayTicks >= kRelayDelayFloorTicks);
		CHECK(applied.delayTicks <= kRelayDelayFloorTicks + kCoopDelaySlackTicks);
	}

	std::set<std::uint32_t> client2Ids;
	for (const auto& [simId, seat] : seatOf)
		client2Ids.insert(seat.connection == connectionOf(client2.primaryId) ? simId : 0u);
	client2Ids.erase(0u);
	CHECK(client2Ids.size() == 4u);
	std::uint32_t removedOnClient1 = 0u;
	for (const RosterChange& change : client1Changes)
		removedOnClient1 += !change.added && change.frame > disconnectFrame && client2Ids.count(change.simId) != 0u ? 1u : 0u;
	CHECK(removedOnClient1 == 4u);
	for (const std::uint32_t simId : client2Ids)
	{
		CHECK(client1BeforeTheDisconnect.count(simId) == 1u);
		CHECK(client1AfterTheDisconnect.count(simId) == 0u);
	}

	INFO("the server's seat refusals: [" << linesWith(server.log, "[SimHost.Seat] refused") << "]; its og-net connections: ["
		<< linesWith(server.log, "[OGNet.Conn] up") << "]; client 5: [" << linesWith(client5.log, "[OGNet.Conn]") << "]");
	CHECK(seatsAtFull == kCoopMaxTotal);
	REQUIRE(fullRefusals.size() == refusalsBeforeFull + 1u);
	CHECK(fullRefusals.back() == ogsimnet::LocalPlayerRefused{ ogsimnet::LocalPlayerOp::Join, 3u, ogsimnet::LocalPlayerRefusal::SessionFull });
	CHECK(grantsAfterFull == grantsBeforeFull);
	CHECK(client1LocalsAfterFull == 3u);
	CHECK(countContaining(client5.log, "reason=Rejected reject=ServerFull") == 1u);
	CHECK(grantsAfterClient5 == grantsAfterFull);
	CHECK(countContaining(server.log, "[SimHost.Seat] refused conn=") == 0u);

	INFO("the server's roster refusals: [" << linesWith(server.log, "[Roster.Refused]") << "]");
	CHECK(swapped);
	CHECK(newIndex2 != oldIndex2);
	CHECK(countChanges(client1Changes, false, swapFrame) == 1u);
	CHECK(countChanges(client1Changes, true, swapFrame) == 1u);
	CHECK(countContaining(server.log, "[Roster.Refused]") == 0u);
	CHECK(server.refusals + client1.clientRefusals + client3.clientRefusals + client4.clientRefusals == 0u);
}

template <typename NetT>
void runAnotherIdentityScenario(NetT& net)
{
	Scenario scenario;
	IntegrateLog authorityLog;
	CoopServer server;
	CoopClient same, other;
	std::thread serverThread([&] { runCoopServer(net, scenario, server, authorityLog); });
	if (!waitFor(server.up))
	{
		scenario.serverStop.store(true);
		serverThread.join();
		FAIL("the identity scenario's authority did not start");
	}
	settle(kAuthorityWarmupSeconds);
	std::thread otherThread([&]
	{
		const ogsimhoststd::PeerScope scope(other.log.context);
		ognet::EndpointConfig config = endpointConfig(ognet::Role::Client);
		config.buildIdentity.fill(0x5B);
		Peer client(net.backendFor(11u, ognet::Role::Client), config);
		if (client.open(net.serverAddress()))
		{
			const double giveUp = ogsimhoststd::monotonicSeconds() + kCoopClient5Seconds;
			frameUntil(client, [&] { return countContaining(other.log, "[OGNet.Conn] down") > 0u || ogsimhoststd::monotonicSeconds() > giveUp; });
			client.close();
		}
		other.done.store(true);
	});
	otherThread.join();
	std::thread sameThread([&] { runCoopClient(net, scenario, 10u, same); });
	const bool joined = waitUntil([&] { return same.joined.load(); });
	scenario.serverStop.store(true);
	sameThread.join();
	serverThread.join();
	INFO("the other identity's log: " << other.log.size() << " lines; the same identity joined " << joined);
	CHECK(countContaining(other.log, "reason=Rejected reject=BuildMismatch") == 1u);
	CHECK(joined);
	CHECK(countContaining(server.log, "[SimHost.Seat] granted") == 1u);
	CHECK(countContaining(server.log, "[SimHost.Seat] refused conn=") == 0u);
}

constexpr std::uint32_t kChurnCycles = 10u;

struct CapacityChurn
{
	bool          filled = false;
	std::uint32_t joined = 0u;
	std::uint32_t framesWaited = 0u;
	std::size_t   waitLines = 0u;
	std::size_t   joinerSlotLines = 0u;
};

template <typename NetT>
CapacityChurn runCapacityChurn(NetT& net)
{
	CapacityChurn result;
	PeerLog log;
	const ogsimhoststd::PeerScope scope(log.context);
	Peer server(net.backendFor(kServerHostIndex, ognet::Role::Server), endpointConfig(ognet::Role::Server, net.serverBindPort()));
	if (!server.open(std::nullopt))
		return result;
	net.serverOpened(kServerHostIndex);
	server.startSession(shippedNetcodeConfig(), arena());
	for (std::uint32_t simId = 1u; simId <= kMaxSimulatableSlots; ++simId)
		server.addEntity(Entity{ simId, kInvalidSimConnection, false, prototypeOf(simId), {}, static_cast<std::uint8_t>(simId - 1u) });
	result.filled = frameUntil(server, [&]
	{
		for (std::uint32_t simId = 1u; simId <= kMaxSimulatableSlots; ++simId)
		{
			if (!server.registered(simId))
				return false;
		}
		return true;
	});
	for (std::uint32_t cycle = 0u; result.filled && cycle < kChurnCycles; ++cycle)
	{
		const std::uint32_t leaver = kMaxSimulatableSlots + cycle;
		const std::uint32_t joiner = leaver + 1u;
		server.removeEntity(leaver);
		server.addEntity(Entity{ joiner, kInvalidSimConnection, false, prototypeOf(joiner), {}, static_cast<std::uint8_t>(kMaxSimulatableSlots - 1u) });
		server.frame(0.0);
		const bool joined = frameUntil(server, [&]
		{
			++result.framesWaited;
			return server.registered(joiner);
		});
		result.joined += joined ? 1u : 0u;
		result.joinerSlotLines += countContaining(log, "[SimHost.Slot] assigned role=Authority owner=std" + std::to_string(joiner) + " ");
	}
	result.waitLines = countContaining(log, "[SimHost.Slot] wait=Full owner=std");
	server.close();
	server.stopSession();
	return result;
}

struct ForgottenWaiter
{
	bool          filled = false;
	bool          firstWait = false;
	bool          forgotten = false;
	bool          refilled = false;
	std::size_t   waitLinesBefore = 0u;
	std::size_t   waitLinesAfter = 0u;
	std::uint32_t framesForTheSecondWait = 0u;
};

template <typename NetT>
ForgottenWaiter runForgottenWaiter(NetT& net)
{
	ForgottenWaiter result;
	PeerLog log;
	const ogsimhoststd::PeerScope scope(log.context);
	Peer server(net.backendFor(kServerHostIndex, ognet::Role::Server), endpointConfig(ognet::Role::Server, net.serverBindPort()));
	if (!server.open(std::nullopt))
		return result;
	net.serverOpened(kServerHostIndex);
	server.startSession(shippedNetcodeConfig(), arena());
	for (std::uint32_t simId = 1u; simId <= kMaxSimulatableSlots; ++simId)
		server.addEntity(Entity{ simId, kInvalidSimConnection, false, prototypeOf(simId), {}, static_cast<std::uint8_t>(simId - 1u) });
	result.filled = frameUntil(server, [&]
	{
		for (std::uint32_t simId = 1u; simId <= kMaxSimulatableSlots; ++simId)
		{
			if (!server.registered(simId))
				return false;
		}
		return true;
	});
	constexpr std::uint32_t kWaiter = kMaxSimulatableSlots + 1u;
	constexpr std::uint32_t kRefill = kMaxSimulatableSlots + 2u;
	const std::string waitLine = "[SimHost.Slot] wait=Full owner=std" + std::to_string(kWaiter) + " ";
	const Entity waiter{ kWaiter, kInvalidSimConnection, false, prototypeOf(kWaiter), {}, 0u };
	if (result.filled)
	{
		server.core().tryRegisterNow(waiter);
		result.firstWait = frameUntil(server, [&] { return countContaining(log, waitLine) == 1u; });
		for (std::uint32_t frame = 0u; frame < 5u; ++frame)
			server.frame(kFrameSeconds);
		result.forgotten = !server.core().holdsForRunner(kWaiter);
		server.removeEntity(kWaiter);
		server.removeEntity(kMaxSimulatableSlots);
		server.addEntity(Entity{ kRefill, kInvalidSimConnection, false, prototypeOf(kRefill), {}, static_cast<std::uint8_t>(kMaxSimulatableSlots - 1u) });
		result.refilled = frameUntil(server, [&] { return server.registered(kRefill); });
		result.waitLinesBefore = countContaining(log, waitLine);
		server.core().tryRegisterNow(waiter);
		frameWithin(server, 1.0, [&]
		{
			++result.framesForTheSecondWait;
			return countContaining(log, waitLine) == 2u;
		});
		result.waitLinesAfter = countContaining(log, waitLine);
		server.removeEntity(kWaiter);
	}
	server.close();
	server.stopSession();
	return result;
}
} // namespace headlessSessionTest
