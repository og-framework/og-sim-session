// SPDX-License-Identifier: MPL-2.0
#include "catch_amalgamated.hpp"

#include "OGNet/Endpoint/EndpointConfig.h"
#include "OGNet/NetTypes.h"
#include "OGSimNet/SimNetBindings.h"
#include "OGSimNet/SimNetHost.h"
#include "OGSimNet/SimNetLink.h"
#include "OGSimNet/SimNetRoster.h"
#include "OGSimulation/Network/SimPayloadBuffers.h"
#include "OGSimulation/PCTimeManagement/NetworkTimeEstimator.h"
#include "OGSimulation/SimulationComposite.h"
#include "OGSimulation/SimulationFieldDescriptors.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <vector>

namespace simNetFirstStateHoldTest
{
struct HoldPosition
{
	std::int32_t x = 0;
};
} // namespace simNetFirstStateHoldTest

template <>
struct SerializableFields<simNetFirstStateHoldTest::HoldPosition>
{
	static constexpr auto get() { return std::make_tuple(SIM_MEMBER(simNetFirstStateHoldTest::HoldPosition, x)); }
};

namespace simNetFirstStateHoldTest
{
using HoldState = SimulationComposite<HoldPosition>;
using ogsimnet::BindStep;
using ogsimnet::BindVerdict;
using ogsimnet::LockedSimNetBindings;
using ogsimnet::RosterAuthority;
using ogsimnet::RosterEntry;
using ogsimnet::RosterMirror;
using ogsimnet::RosterRecord;
using ogsimnet::SimNetBindings;
using ogsimnet::kRosterNotLocal;

constexpr std::uint8_t kListed = 5u;
constexpr std::uint8_t kUnlisted = 6u;
constexpr std::uint8_t kLocal = 7u;
constexpr std::uint8_t kNoCopy = 8u;
constexpr SimConnectionId kMe = 11u;
constexpr SimConnectionId kOther = 22u;

constexpr std::optional<std::uint32_t> kNone{};

inline std::uint64_t g_locks = 0u;

struct CountingLock
{
	void lock() { ++g_locks; }
	void unlock() {}
};

CorrectionStateBuffer correctionAt(std::uint32_t tick)
{
	HoldState state;
	state.edit<HoldPosition>().x = static_cast<std::int32_t>(tick) * 10;
	CorrectionStateBuffer buffer;
	buffer.write(state, tick, tick - 1u);
	return buffer;
}

template <class LockT>
std::optional<std::uint32_t> heldTick(const LockedSimNetBindings<LockT>& bindings, std::uint8_t simId)
{
	const std::optional<CorrectionStateBuffer> held = bindings.heldFirstState(simId);
	if (!held)
		return std::nullopt;
	HoldState state;
	const std::uint32_t tick = held->readInto(state);
	CHECK(state.get<HoldPosition>().x == static_cast<std::int32_t>(tick) * 10);
	return tick;
}

template <class LockT>
bool sameVerdicts(const LockedSimNetBindings<LockT>& locked, const SimNetBindings& pure)
{
	for (unsigned simId = 0u; simId < SimNetBindings::kSimIdCount; ++simId)
	{
		const std::uint8_t id = static_cast<std::uint8_t>(simId);
		if (!(locked.verdict(id, false) == pure.verdict(id, false)) || !(locked.verdict(id, true) == pure.verdict(id, true))
			|| locked.isRegistered(id) != pure.isRegistered(id))
			return false;
	}
	return true;
}

struct StubServices
{
	double nowSeconds() { return 0.0; }
	void logRouted(const char*) {}
	void logHost(const char*) {}
	double serverRttSeconds() { return 0.0; }
	void onWireMismatch(std::uint8_t, std::uint8_t) {}
};

struct StubEndpoint
{
	void send(ognet::ConnectionId, ognet::Lane, std::span<const std::byte>) {}
	void broadcastExcept(ognet::ConnectionId, ognet::Lane, std::span<const std::byte>) {}
	void setLaneHandler(ognet::Lane, ognet::LaneHandler) {}
	void setConnectionHandler(ognet::ConnectionHandler) {}
	void disconnect(ognet::ConnectionId) {}
	const ognet::EndpointConfig& config() const { return m_config; }
	void noteDelivered(ognet::Lane, double, double) {}

	ognet::EndpointConfig m_config;
};

struct StubSession
{
	void onTimingInfo(std::uint32_t, double) {}
	void onRelayFloor(std::uint8_t) {}
	void onConnectionTier(std::uint8_t, std::uint8_t) {}
	void onClockSample(const SimClockRttSample&) {}
	void onLifecycleUnregistering(std::uint8_t) {}
	void stampClientReceived(ogsimnet::SimNetStream, std::uint8_t, std::uint32_t, double) {}
};

using StubClientHost = ogsimnet::SimNetLinkClientHost<StubServices, std::mutex, StubEndpoint>;
} // namespace simNetFirstStateHoldTest

using namespace simNetFirstStateHoldTest;

TEST_CASE("SimNetFirstStateHold.ACopyIsHeldOnlyWhileTheIdIsListedAndUnregistered", "[NetTransport][SimNetFirstStateHold]")
{
	LockedSimNetBindings<std::mutex> bindings;
	bindings.enableFirstStateHold();
	REQUIRE(bindings.firstStateHoldEnabled());

	bindings.onRosterAdded(RosterEntry{kListed, 0u, kRosterNotLocal});
	CHECK(heldTick(bindings, kListed) == kNone);
	bindings.holdFirstState(kListed, correctionAt(10u));
	CHECK(heldTick(bindings, kListed) == std::optional<std::uint32_t>(10u));
	bindings.holdFirstState(kListed, correctionAt(18u));
	CHECK(heldTick(bindings, kListed) == std::optional<std::uint32_t>(18u));

	REQUIRE(bindings.markRegisteredIfReady(kListed, false).step == BindStep::Ready);
	CHECK(heldTick(bindings, kListed) == kNone);
	bindings.holdFirstState(kListed, correctionAt(26u));
	CHECK(heldTick(bindings, kListed) == kNone);

	CHECK(bindings.markUnregistered(kListed));
	CHECK(heldTick(bindings, kListed) == kNone);
	bindings.holdFirstState(kListed, correctionAt(34u));
	CHECK(heldTick(bindings, kListed) == std::optional<std::uint32_t>(34u));

	CHECK_FALSE(bindings.onRosterRemoved(kListed));
	CHECK(heldTick(bindings, kListed) == kNone);
	bindings.onRosterAdded(RosterEntry{kListed, 0u, kRosterNotLocal});
	CHECK(heldTick(bindings, kListed) == kNone);

	bindings.holdFirstState(kListed, correctionAt(60u));
	CHECK(heldTick(bindings, kListed) == std::optional<std::uint32_t>(60u));
	REQUIRE(bindings.markRegisteredIfReady(kListed, false).step == BindStep::Ready);
	CHECK(bindings.markUnregistered(kListed));
	CHECK(heldTick(bindings, kListed) == kNone);
	bindings.holdFirstState(kListed, correctionAt(70u));
	CHECK(heldTick(bindings, kListed) == std::optional<std::uint32_t>(70u));

	bindings.holdFirstState(kUnlisted, correctionAt(40u));
	CHECK(heldTick(bindings, kUnlisted) == kNone);
	bindings.onRosterAdded(RosterEntry{kUnlisted, 1u, kRosterNotLocal});
	CHECK(heldTick(bindings, kUnlisted) == kNone);
}

TEST_CASE("SimNetFirstStateHold.WithTheHoldOffNothingIsHeldNoLockIsTakenAndNoVerdictChanges", "[NetTransport][SimNetFirstStateHold]")
{
	for (const bool hold : {false, true})
	{
		INFO("hold " << (hold ? "on" : "off"));
		LockedSimNetBindings<CountingLock> locked;
		SimNetBindings pure;
		if (hold)
			locked.enableFirstStateHold();
		REQUIRE(locked.firstStateHoldEnabled() == hold);

		std::uint64_t holdLocks = 0u;
		std::size_t heldSeen = 0u;
		const auto correction = [&](std::uint8_t simId, std::uint32_t tick) {
			const std::uint64_t before = g_locks;
			locked.holdFirstState(simId, correctionAt(tick));
			holdLocks += g_locks - before;
			if (locked.heldFirstState(simId).has_value())
				++heldSeen;
		};
		const auto markIfReady = [&](std::uint8_t simId, bool engineSaysLocal) {
			const BindVerdict expected = pure.verdict(simId, engineSaysLocal);
			if (expected.step == BindStep::Ready)
				pure.markRegistered(simId);
			CHECK((locked.markRegisteredIfReady(simId, engineSaysLocal) == expected));
		};

		std::vector<std::function<void()>> script{
			[&] {
				locked.onRosterAdded(RosterEntry{kListed, 0u, kRosterNotLocal});
				pure.onRosterAdded(RosterEntry{kListed, 0u, kRosterNotLocal});
				locked.onRosterAdded(RosterEntry{kLocal, 1u, 0u});
				pure.onRosterAdded(RosterEntry{kLocal, 1u, 0u});
			},
			[&] {
				locked.onRosterAdded(RosterEntry{kNoCopy, 2u, kRosterNotLocal});
				pure.onRosterAdded(RosterEntry{kNoCopy, 2u, kRosterNotLocal});
			},
			[&] { markIfReady(kNoCopy, false); },
			[&] { correction(kListed, 10u); },
			[&] { correction(kLocal, 11u); },
			[&] { correction(kUnlisted, 12u); },
			[&] { markIfReady(kListed, false); },
			[&] { correction(kListed, 20u); },
			[&] { markIfReady(kLocal, false); },
			[&] { correction(kLocal, 21u); },
			[&] { CHECK(locked.markUnregistered(kListed) == pure.markUnregistered(kListed)); },
			[&] { correction(kListed, 30u); },
			[&] { markIfReady(kLocal, true); },
			[&] { CHECK(locked.onRosterRemoved(kLocal) == pure.onRosterRemoved(kLocal)); },
			[&] { correction(kLocal, 40u); },
			[&] { CHECK(locked.onRosterRemoved(kListed) == pure.onRosterRemoved(kListed)); },
			[&] { correction(kListed, 50u); },
		};

		CHECK(sameVerdicts(locked, pure));
		for (std::size_t step = 0u; step < script.size(); ++step)
		{
			INFO("step " << step);
			script[step]();
			CHECK(sameVerdicts(locked, pure));
		}

		if (hold)
		{
			CHECK(holdLocks == 8u);
			CHECK(heldSeen == 4u);
		}
		else
		{
			CHECK(holdLocks == 0u);
			CHECK(heldSeen == 0u);
		}
	}
}

TEST_CASE("SimNetFirstStateHold.AnAttachClearsEveryHeldCopy", "[NetTransport][SimNetFirstStateHold]")
{
	RosterAuthority authority;
	authority.add(RosterRecord{kListed, 0u, kOther, 0u});
	RosterMirror mirror;
	REQUIRE(mirror.apply(authority.snapshotFor(kMe).view()).applied());

	StubServices services;
	StubEndpoint endpoint;
	LockedSimNetBindings<std::mutex> bindings;
	bindings.enableFirstStateHold();
	StubClientHost host(services, endpoint, bindings);
	StubSession session;

	host.attach(ogsimnet::SimNetLinkSessionRef(session));
	bindings.seedFrom(mirror);
	REQUIRE(bindings.verdict(kListed, false).step == BindStep::Ready);
	host.onCorrectionStored(kListed, correctionAt(10u));
	CHECK(heldTick(bindings, kListed) == std::optional<std::uint32_t>(10u));

	host.detach();
	host.onCorrectionStored(kListed, correctionAt(14u));
	CHECK(heldTick(bindings, kListed) == std::optional<std::uint32_t>(10u));

	host.attach(ogsimnet::SimNetLinkSessionRef(session));
	bindings.seedFrom(mirror);
	REQUIRE(bindings.verdict(kListed, false).step == BindStep::Ready);
	CHECK(heldTick(bindings, kListed) == kNone);

	host.onCorrectionStored(kListed, correctionAt(18u));
	CHECK(heldTick(bindings, kListed) == std::optional<std::uint32_t>(18u));
}

TEST_CASE("SimNetFirstStateHold.Death.EnablingTheHoldOnASeededTableFiresTheCheck", "[.][OGSimDeath]")
{
	LockedSimNetBindings<std::mutex> bindings;
	bindings.onRosterAdded(RosterEntry{kListed, 0u, kRosterNotLocal});
	bindings.enableFirstStateHold();
	FAIL("LockedSimNetBindings::enableFirstStateHold on a table with a roster entry did NOT fire its OG_CHECK");
}
