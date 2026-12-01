// SPDX-License-Identifier: MPL-2.0
#include "catch_amalgamated.hpp"

#include "OGSimNet/SimNetServer.h"
#include "OGSimSession/SessionLocalPlayers.h"
#include "OGSimSession/SessionThreads.h"
#include "OGTickDriver/TickDriverThreadContext.h"

#include <array>
#include <bit>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace
{
using ogsession::LocalPlayerAdmissionConfig;
using ogsession::LocalPlayerSeats;
using ogsession::LocalPlayerSeatSet;
using ogsimnet::LocalPlayerOp;
using ogsimnet::LocalPlayerRefusal;
using Outcome = std::optional<LocalPlayerRefusal>;

constexpr SimConnectionId kAsker = 7u;
constexpr SimConnectionId kFirstOther = 100u;

std::string outcomeName(const Outcome& outcome)
{
	return outcome.has_value() ? ogsimnet::localPlayerRefusalName(*outcome) : "Admitted";
}

Outcome sectionSixOneOutcome(const LocalPlayerAdmissionConfig& config, LocalPlayerOp op, uint8_t index, bool seated, bool full)
{
	if (index >= config.maxPerConnection)
		return LocalPlayerRefusal::IndexOutOfRange;
	if (op == LocalPlayerOp::Leave && index == 0u && config.seatPrimaryOnAttach)
		return LocalPlayerRefusal::PrimaryStays;
	if (op == LocalPlayerOp::Join && seated)
		return LocalPlayerRefusal::AlreadySeated;
	if (op == LocalPlayerOp::Leave && !seated)
		return LocalPlayerRefusal::NotSeated;
	if (op == LocalPlayerOp::Join && full)
		return LocalPlayerRefusal::SessionFull;
	return std::nullopt;
}

LocalPlayerSeatSet setOf(std::initializer_list<uint8_t> indices)
{
	LocalPlayerSeatSet set;
	for (const uint8_t index : indices)
		set.bits = static_cast<uint8_t>(set.bits | (1u << index));
	return set;
}

void seatOrFail(LocalPlayerSeats& seats, SimConnectionId conn, uint8_t index)
{
	const Outcome outcome = seats.admit(LocalPlayerOp::Join, conn, index);
	INFO("setup Join conn=" << conn << " index=" << int(index) << " -> " << outcomeName(outcome));
	REQUIRE_FALSE(outcome.has_value());
}

void fillWithOthers(LocalPlayerSeats& seats)
{
	SimConnectionId conn = kFirstOther;
	while (seats.seatsFree() > 0u)
	{
		for (uint8_t index = 0u; index < seats.config().maxPerConnection && seats.seatsFree() > 0u; ++index)
			seatOrFail(seats, conn, index);
		++conn;
	}
}

struct SeatSnapshot
{
	LocalPlayerSeatSet              asker;
	std::vector<LocalPlayerSeatSet> others;
	uint8_t                         free  = 0u;
	uint8_t                         held  = 0u;
	uint8_t                         hosts = 0u;

	bool operator==(const SeatSnapshot&) const = default;
};

SeatSnapshot snapshotOf(const LocalPlayerSeats& seats)
{
	SeatSnapshot snapshot;
	snapshot.asker = seats.seatsOf(kAsker);
	for (SimConnectionId conn = kFirstOther; conn < kFirstOther + 9u; ++conn)
		snapshot.others.push_back(seats.seatsOf(conn));
	snapshot.free  = seats.seatsFree();
	snapshot.held  = seats.seatsHeld();
	snapshot.hosts = seats.hostCharacters();
	return snapshot;
}

enum class AskerSeats : uint8_t { None, OtherIndex, ThisIndex, ThisAndOther };

const char* askerSeatsName(AskerSeats state)
{
	switch (state)
	{
	case AskerSeats::None: return "None";
	case AskerSeats::OtherIndex: return "OtherIndex";
	case AskerSeats::ThisIndex: return "ThisIndex";
	case AskerSeats::ThisAndOther: return "ThisAndOther";
	}
	return "Unknown";
}
} // namespace

TEST_CASE("SessionLocalPlayers.TheAdmissionConfigBounds", "[Session][SessionLocalPlayers]")
{
	using ogsession::isValidAdmissionConfig;
	STATIC_REQUIRE(isValidAdmissionConfig(LocalPlayerAdmissionConfig{}));
	STATIC_REQUIRE(LocalPlayerAdmissionConfig{}.maxPerConnection == 1u);
	STATIC_REQUIRE(LocalPlayerAdmissionConfig{}.maxTotal == kMaxSimulatableSlots);
	STATIC_REQUIRE(LocalPlayerAdmissionConfig{}.seatPrimaryOnAttach);
	STATIC_REQUIRE(isValidAdmissionConfig({1u, 1u, true}));
	STATIC_REQUIRE(isValidAdmissionConfig({8u, 8u, false}));
	STATIC_REQUIRE_FALSE(isValidAdmissionConfig({0u, 8u, true}));
	STATIC_REQUIRE_FALSE(isValidAdmissionConfig({9u, 8u, true}));
	STATIC_REQUIRE_FALSE(isValidAdmissionConfig({1u, 0u, true}));
	STATIC_REQUIRE_FALSE(isValidAdmissionConfig({1u, 9u, true}));

	const LocalPlayerSeats seats(LocalPlayerAdmissionConfig{4u, 6u, false});
	CHECK(seats.config().maxPerConnection == 4u);
	CHECK(seats.config().maxTotal == 6u);
	CHECK_FALSE(seats.config().seatPrimaryOnAttach);
	CHECK(seats.seatsFree() == 6u);
	CHECK(seats.seatsHeld() == 0u);
	CHECK(seats.hostCharacters() == 0u);
}

TEST_CASE("SessionLocalPlayers.EveryOpSeatStateAndIndexAtTheTwoCaps", "[Session][SessionLocalPlayers]")
{
	const std::array<std::pair<uint8_t, uint8_t>, 2> caps = {{{4u, 8u}, {1u, 8u}}};
	const std::array<uint8_t, 11> indices = {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 255u};
	const std::array<AskerSeats, 4> askerStates = {AskerSeats::None, AskerSeats::OtherIndex, AskerSeats::ThisIndex, AskerSeats::ThisAndOther};

	for (const auto& [maxPerConnection, maxTotal] : caps)
	{
		std::map<std::string, int> seen;
		int rows = 0;
		for (const bool seatPrimaryOnAttach : {true, false})
			for (const LocalPlayerOp op : {LocalPlayerOp::Join, LocalPlayerOp::Leave})
				for (const uint8_t index : indices)
					for (const AskerSeats state : askerStates)
						for (const bool full : {false, true})
						{
							const LocalPlayerAdmissionConfig config{maxPerConnection, maxTotal, seatPrimaryOnAttach};
							const bool seated = state == AskerSeats::ThisIndex || state == AskerSeats::ThisAndOther;
							const bool other = state == AskerSeats::OtherIndex || state == AskerSeats::ThisAndOther;
							const uint8_t otherIndex = index == 0u ? 1u : 0u;
							if ((seated && index >= maxPerConnection) || (other && otherIndex >= maxPerConnection))
								continue;

							INFO("cap (" << int(maxPerConnection) << ", " << int(maxTotal) << ") primary=" << seatPrimaryOnAttach
								<< " op=" << ogsimnet::localPlayerOpName(op) << " index=" << int(index)
								<< " asker=" << askerSeatsName(state) << " full=" << full);
							LocalPlayerSeats seats(config);
							if (seated)
								seatOrFail(seats, kAsker, index);
							if (other)
								seatOrFail(seats, kAsker, otherIndex);
							if (full)
							{
								REQUIRE(seats.hostCharacterAdded());
								fillWithOthers(seats);
							}
							REQUIRE((seats.seatsFree() == 0u) == full);

							const SeatSnapshot before = snapshotOf(seats);
							const Outcome outcome = seats.admit(op, kAsker, index);
							const Outcome expected = sectionSixOneOutcome(config, op, index, seated, full);
							INFO("got " << outcomeName(outcome) << ", expected " << outcomeName(expected));
							CHECK(outcome == expected);

							SeatSnapshot after = snapshotOf(seats);
							if (op == LocalPlayerOp::Join && !outcome.has_value())
							{
								CHECK(unsigned(after.asker.bits) == (unsigned(before.asker.bits) | (1u << index)));
								CHECK(int(after.free) == int(before.free) - 1);
								CHECK(int(after.held) == int(before.held) + 1);
								after.asker = before.asker;
								after.free = before.free;
								after.held = before.held;
							}
							CHECK(after == before);

							++rows;
							++seen[std::string(ogsimnet::localPlayerOpName(op)) + ":" + outcomeName(outcome)];
						}

		INFO("cap (" << int(maxPerConnection) << ", " << int(maxTotal) << "), " << rows << " rows");
		int indexOutOfRange = 0;
		int primaryStays = 0;
		int alreadySeated = 0;
		int notSeated = 0;
		int sessionFull = 0;
		for (const auto& [key, count] : seen)
		{
			UNSCOPED_INFO(key << " x" << count);
			indexOutOfRange += key.ends_with(":IndexOutOfRange") ? count : 0;
			primaryStays += key.ends_with(":PrimaryStays") ? count : 0;
			alreadySeated += key.ends_with(":AlreadySeated") ? count : 0;
			notSeated += key.ends_with(":NotSeated") ? count : 0;
			sessionFull += key.ends_with(":SessionFull") ? count : 0;
		}
		CHECK(indexOutOfRange > 0);
		CHECK(primaryStays > 0);
		CHECK(alreadySeated > 0);
		CHECK(notSeated > 0);
		CHECK(sessionFull > 0);
		CHECK(seen.count("Join:Admitted") == 1u);
		CHECK(seen.count("Leave:Admitted") == 1u);
		CHECK(seen.count("Leave:SessionFull") == 0u);
		CHECK(seen.size() == 8u);
	}
}

TEST_CASE("SessionLocalPlayers.TheRefusalOrderIsIndexThenPrimaryThenSeatThenSession", "[Session][SessionLocalPlayers]")
{
	SECTION("IndexOutOfRange before NotSeated: a Leave of an index at or past the cap")
	{
		LocalPlayerSeats seats(LocalPlayerAdmissionConfig{4u, 8u, true});
		CHECK(outcomeName(seats.admit(LocalPlayerOp::Leave, kAsker, 4u)) == "IndexOutOfRange");
		CHECK(outcomeName(seats.admit(LocalPlayerOp::Leave, kAsker, 5u)) == "IndexOutOfRange");
	}
	SECTION("IndexOutOfRange before SessionFull: a Join past the cap in a full session")
	{
		LocalPlayerSeats seats(LocalPlayerAdmissionConfig{4u, 8u, true});
		fillWithOthers(seats);
		REQUIRE(seats.seatsFree() == 0u);
		CHECK(outcomeName(seats.admit(LocalPlayerOp::Join, kAsker, 4u)) == "IndexOutOfRange");
	}
	SECTION("PrimaryStays before NotSeated: a Leave of index 0 that holds no seat")
	{
		LocalPlayerSeats seats(LocalPlayerAdmissionConfig{4u, 8u, true});
		CHECK(outcomeName(seats.admit(LocalPlayerOp::Leave, kAsker, 0u)) == "PrimaryStays");
	}
	SECTION("PrimaryStays before the grant: a Leave of a seated index 0")
	{
		LocalPlayerSeats seats(LocalPlayerAdmissionConfig{4u, 8u, true});
		seatOrFail(seats, kAsker, 0u);
		CHECK(outcomeName(seats.admit(LocalPlayerOp::Leave, kAsker, 0u)) == "PrimaryStays");
		CHECK(seats.seatsOf(kAsker) == setOf({0u}));
	}
	SECTION("Without seatPrimaryOnAttach, index 0 is an ordinary seat")
	{
		LocalPlayerSeats seats(LocalPlayerAdmissionConfig{4u, 8u, false});
		CHECK(outcomeName(seats.admit(LocalPlayerOp::Leave, kAsker, 0u)) == "NotSeated");
		seatOrFail(seats, kAsker, 0u);
		CHECK(outcomeName(seats.admit(LocalPlayerOp::Leave, kAsker, 0u)) == "Admitted");
	}
	SECTION("AlreadySeated before SessionFull: a Join of a held index in a full session")
	{
		LocalPlayerSeats seats(LocalPlayerAdmissionConfig{4u, 8u, true});
		seatOrFail(seats, kAsker, 2u);
		fillWithOthers(seats);
		REQUIRE(seats.seatsFree() == 0u);
		CHECK(outcomeName(seats.admit(LocalPlayerOp::Join, kAsker, 2u)) == "AlreadySeated");
		CHECK(outcomeName(seats.admit(LocalPlayerOp::Join, kAsker, 3u)) == "SessionFull");
	}
	SECTION("SessionFull is for a Join only: a Leave of a held index in a full session is admitted")
	{
		LocalPlayerSeats seats(LocalPlayerAdmissionConfig{4u, 8u, true});
		seatOrFail(seats, kAsker, 1u);
		fillWithOthers(seats);
		REQUIRE(seats.seatsFree() == 0u);
		CHECK(outcomeName(seats.admit(LocalPlayerOp::Leave, kAsker, 1u)) == "Admitted");
		CHECK(seats.seatsOf(kAsker) == setOf({1u}));
		CHECK(seats.vacate(kAsker, 1u));
		CHECK(seats.seatsFree() == 1u);
	}
}

TEST_CASE("SessionLocalPlayers.HostCharactersTakeSessionSeats", "[Session][SessionLocalPlayers]")
{
	LocalPlayerSeats seats(LocalPlayerAdmissionConfig{4u, 8u, true});
	REQUIRE(seats.hostCharacterAdded());
	CHECK(seats.seatsFree() == 7u);
	for (const uint8_t index : {0u, 1u, 2u, 3u})
		seatOrFail(seats, 1u, index);
	for (const uint8_t index : {0u, 1u, 2u})
		seatOrFail(seats, 2u, index);
	CHECK(seats.seatsHeld() == 7u);
	CHECK(seats.seatsFree() == 0u);

	const Outcome ninthCharacter = seats.admit(LocalPlayerOp::Join, 2u, 3u);
	CHECK(outcomeName(ninthCharacter) == "SessionFull");
	CHECK(seats.seatsOf(2u) == setOf({0u, 1u, 2u}));
	CHECK(int(seats.seatsHeld()) + int(seats.hostCharacters()) == 8);
	CHECK_FALSE(seats.hostCharacterAdded());
	CHECK(seats.hostCharacters() == 1u);

	seats.hostCharacterRemoved();
	CHECK(seats.seatsFree() == 1u);
	CHECK(outcomeName(seats.admit(LocalPlayerOp::Join, 2u, 3u)) == "Admitted");
	CHECK(seats.seatsFree() == 0u);
	CHECK_FALSE(seats.hostCharacterAdded());
	CHECK(seats.hostCharacters() == 0u);
}

TEST_CASE("SessionLocalPlayers.SeatsPlusHostCharactersNeverExceedMaxTotal", "[Session][SessionLocalPlayers]")
{
	const std::array<LocalPlayerAdmissionConfig, 5> configs = {{
		{4u, 8u, true}, {1u, 8u, true}, {4u, 8u, false}, {8u, 8u, false}, {3u, 5u, true},
	}};
	for (const LocalPlayerAdmissionConfig& config : configs)
	{
		INFO("config (" << int(config.maxPerConnection) << ", " << int(config.maxTotal) << ", " << config.seatPrimaryOnAttach << ")");
		LocalPlayerSeats seats(config);
		std::map<SimConnectionId, uint8_t> model;
		int hosts = 0;
		uint32_t state = 0x52u;
		const auto next = [&state](uint32_t bound) {
			state = state * 1664525u + 1013904223u;
			return (state >> 8) % bound;
		};
		const auto modelHeld = [&model]() {
			int held = 0;
			for (const auto& [conn, bits] : model)
				held += std::popcount(bits);
			return held;
		};
		int sessionFulls = 0;
		int hostRefusals = 0;
		int leavesGranted = 0;
		int detachedSeats = 0;
		int peakTotal = 0;

		for (int step = 0; step < 20000; ++step)
		{
			const SimConnectionId conn = 1u + next(6u);
			const uint8_t index = static_cast<uint8_t>(next(9u));
			const uint32_t pick = next(100u);
			const bool seated = index <= ogsimnet::kRosterMaxLocalIndex && ((model[conn] >> index) & 1u) != 0u;
			const bool full = modelHeld() + hosts >= config.maxTotal;
			INFO("step " << step << " pick " << pick << " conn " << conn << " index " << int(index));
			if (pick < 60u)
			{
				const LocalPlayerOp op = pick < 40u ? LocalPlayerOp::Join : LocalPlayerOp::Leave;
				const Outcome outcome = seats.admit(op, conn, index);
				REQUIRE(outcome == sectionSixOneOutcome(config, op, index, seated, full));
				sessionFulls += outcome == Outcome(LocalPlayerRefusal::SessionFull) ? 1 : 0;
				if (!outcome.has_value() && op == LocalPlayerOp::Join)
					model[conn] = static_cast<uint8_t>(model[conn] | (1u << index));
				if (!outcome.has_value() && op == LocalPlayerOp::Leave)
				{
					REQUIRE(seats.vacate(conn, index));
					model[conn] = static_cast<uint8_t>(model[conn] & ~(1u << index));
					++leavesGranted;
				}
			}
			else if (pick < 70u)
			{
				REQUIRE(seats.vacate(conn, index) == seated);
				if (seated)
					model[conn] = static_cast<uint8_t>(model[conn] & ~(1u << index));
			}
			else if (pick < 78u)
			{
				const LocalPlayerSeatSet held = seats.detach(conn);
				REQUIRE(held.bits == model[conn]);
				detachedSeats += held.count();
				model[conn] = 0u;
			}
			else if (pick < 90u)
			{
				const bool added = seats.hostCharacterAdded();
				REQUIRE(added == !full);
				hosts += added ? 1 : 0;
				hostRefusals += added ? 0 : 1;
			}
			else if (hosts > 0)
			{
				seats.hostCharacterRemoved();
				--hosts;
			}

			const int total = int(seats.seatsHeld()) + int(seats.hostCharacters());
			REQUIRE(total <= config.maxTotal);
			REQUIRE(int(seats.seatsFree()) == config.maxTotal - total);
			REQUIRE(int(seats.seatsHeld()) == modelHeld());
			REQUIRE(int(seats.hostCharacters()) == hosts);
			for (SimConnectionId c = 1u; c <= 6u; ++c)
				REQUIRE(seats.seatsOf(c).bits == model[c]);
			peakTotal = total > peakTotal ? total : peakTotal;
		}
		CHECK(sessionFulls > 0);
		CHECK(hostRefusals > 0);
		const bool aLeaveCanBeGranted = config.maxPerConnection > 1u || !config.seatPrimaryOnAttach;
		CHECK((leavesGranted > 0) == aLeaveCanBeGranted);
		CHECK(detachedSeats > 0);
		CHECK(peakTotal == config.maxTotal);
	}
}

TEST_CASE("SessionLocalPlayers.DetachReturnsExactlyThatConnectionsSeats", "[Session][SessionLocalPlayers]")
{
	LocalPlayerSeats seats(LocalPlayerAdmissionConfig{4u, 8u, true});
	for (const uint8_t index : {0u, 2u})
		seatOrFail(seats, 11u, index);
	for (const uint8_t index : {0u, 1u, 3u})
		seatOrFail(seats, 12u, index);
	seatOrFail(seats, 13u, 0u);
	REQUIRE(seats.hostCharacterAdded());
	CHECK(seats.seatsFree() == 1u);

	CHECK(seats.detach(12u) == setOf({0u, 1u, 3u}));
	CHECK(seats.seatsOf(12u).empty());
	CHECK(seats.seatsOf(11u) == setOf({0u, 2u}));
	CHECK(seats.seatsOf(13u) == setOf({0u}));
	CHECK(seats.seatsHeld() == 3u);
	CHECK(seats.hostCharacters() == 1u);
	CHECK(seats.seatsFree() == 4u);

	CHECK(seats.detach(12u).empty());
	CHECK(seats.detach(99u).empty());
	CHECK(seats.seatsFree() == 4u);

	CHECK(seats.detach(13u) == setOf({0u}));
	CHECK(seats.detach(11u) == setOf({0u, 2u}));
	CHECK(seats.seatsHeld() == 0u);
	CHECK(seats.seatsFree() == 7u);

	seatOrFail(seats, 12u, 1u);
	CHECK(seats.seatsOf(12u) == setOf({1u}));
}

TEST_CASE("SessionLocalPlayers.VacateFreesOnlyThatSeat", "[Session][SessionLocalPlayers]")
{
	LocalPlayerSeats seats(LocalPlayerAdmissionConfig{4u, 8u, true});
	for (const uint8_t index : {0u, 1u, 2u})
		seatOrFail(seats, 21u, index);
	seatOrFail(seats, 22u, 1u);

	CHECK(seats.vacate(21u, 1u));
	CHECK(seats.seatsOf(21u) == setOf({0u, 2u}));
	CHECK(seats.seatsOf(22u) == setOf({1u}));
	CHECK(seats.seatsHeld() == 3u);

	CHECK_FALSE(seats.vacate(21u, 1u));
	CHECK_FALSE(seats.vacate(21u, 3u));
	CHECK_FALSE(seats.vacate(21u, 200u));
	CHECK_FALSE(seats.vacate(23u, 0u));
	CHECK(seats.seatsHeld() == 3u);

	CHECK(seats.vacate(21u, 0u));
	CHECK(seats.vacate(21u, 2u));
	CHECK(seats.seatsOf(21u).empty());
	CHECK(seats.seatsOf(22u) == setOf({1u}));
	CHECK(seats.seatsFree() == 7u);
}

namespace
{
using ogsession::SessionAuthorityPlayers;
using ogsession::SessionOp;
using ogsession::SessionRole;
using ogsession::SessionThreadChecks;
using EventKind = ogsimnet::LocalPlayerEvent::Kind;

const LocalPlayerAdmissionConfig kCoop{ 4u, 8u, true };

ogsimnet::LocalPlayerEvent attached(SimConnectionId conn) { return { EventKind::Attached, conn, ogsimnet::kRosterNotLocal }; }
ogsimnet::LocalPlayerEvent detached(SimConnectionId conn) { return { EventKind::Detached, conn, ogsimnet::kRosterNotLocal }; }
ogsimnet::LocalPlayerEvent join(SimConnectionId conn, uint8_t index) { return { EventKind::JoinRequested, conn, index }; }
ogsimnet::LocalPlayerEvent leave(SimConnectionId conn, uint8_t index) { return { EventKind::LeaveRequested, conn, index }; }

std::string refusalLine(SimConnectionId conn, LocalPlayerOp op, uint8_t index, LocalPlayerRefusal reason)
{
	return ogsimnet::formatLocalPlayerLine(conn, op, index, ogsimnet::localPlayerRefusalName(reason)).data();
}

struct FakeServer
{
	std::vector<ogsimnet::LocalPlayerEvent> pending;
	std::vector<std::string>                lines;
	uint32_t                                takes = 0u;

	template <typename Fn>
	void takeLocalPlayerEvents(Fn&& fn)
	{
		++takes;
		const std::vector<ogsimnet::LocalPlayerEvent> taken = std::exchange(pending, {});
		for (const ogsimnet::LocalPlayerEvent& event : taken)
			fn(event);
	}

	void sendLocalPlayerRefusal(SimConnectionId conn, LocalPlayerOp op, uint8_t localIndex, LocalPlayerRefusal reason)
	{
		lines.push_back(refusalLine(conn, op, localIndex, reason));
	}
};

struct FakeHost
{
	std::vector<std::string>                          calls;
	std::vector<std::pair<SimConnectionId, uint8_t>> failingSpawns;
	std::function<void()>                             onGrant;

	bool seatGranted(SimConnectionId conn, uint8_t localIndex)
	{
		if (onGrant)
			std::exchange(onGrant, nullptr)();
		calls.push_back("granted " + std::to_string(conn) + "/" + std::to_string(localIndex));
		for (const auto& failing : failingSpawns)
			if (failing.first == conn && failing.second == localIndex)
				return false;
		return true;
	}

	void seatVacated(SimConnectionId conn, uint8_t localIndex)
	{
		calls.push_back("vacated " + std::to_string(conn) + "/" + std::to_string(localIndex));
	}

	void refuseConnection(SimConnectionId conn) { calls.push_back("refuseConnection " + std::to_string(conn)); }
};

static_assert(ogsession::SessionSeatHost<FakeHost> && ogsession::SessionPlayerServer<FakeServer>,
	"SessionLocalPlayersTest: the test's host and server model the desk's two concepts");

class RunnerThread
{
public:
	explicit RunnerThread(TickDriverThreadContext& context)
		: m_thread([this, &context] { serve(context); })
	{
	}

	~RunnerThread()
	{
		{
			const std::lock_guard<std::mutex> lock(m_mutex);
			m_stop = true;
		}
		m_wake.notify_all();
		m_thread.join();
	}

	RunnerThread(const RunnerThread&) = delete;
	RunnerThread& operator=(const RunnerThread&) = delete;

	void run(std::function<void()> job)
	{
		std::unique_lock<std::mutex> lock(m_mutex);
		m_done = false;
		m_job = std::move(job);
		m_wake.notify_all();
		m_wake.wait(lock, [this] { return m_done; });
	}

private:
	void serve(TickDriverThreadContext& context)
	{
		context.configure<true>(tickDriverThread::kAuthorityRoleBit, StepThreading::FreeRunning);
		std::unique_lock<std::mutex> lock(m_mutex);
		for (;;)
		{
			m_wake.wait(lock, [this] { return m_job != nullptr || m_stop; });
			if (m_job == nullptr)
				return;
			std::function<void()> job = std::exchange(m_job, nullptr);
			lock.unlock();
			job();
			lock.lock();
			m_done = true;
			m_wake.notify_all();
		}
	}

	std::mutex              m_mutex;
	std::condition_variable m_wake;
	std::function<void()>   m_job;
	bool                    m_done = false;
	bool                    m_stop = false;
	std::thread             m_thread;
};

struct DeskRig
{
	explicit DeskRig(const LocalPlayerAdmissionConfig& config)
		: desk(checks, config)
	{
	}

	void exchange() { runner.run([this] { desk.exchange(server); }); }
	void poll() { desk.poll(host); }

	void deliver(std::initializer_list<ogsimnet::LocalPlayerEvent> events)
	{
		server.pending.insert(server.pending.end(), events.begin(), events.end());
		exchange();
	}

	std::vector<std::string> takeCalls() { return std::exchange(host.calls, {}); }
	std::vector<std::string> takeLines() { return std::exchange(server.lines, {}); }

	TickDriverThreadContext context;
	RunnerThread            runner{ context };
	SessionThreadChecks     checks{ SessionRole::Authority, &context, std::this_thread::get_id() };
	SessionAuthorityPlayers desk;
	FakeServer              server;
	FakeHost                host;
};

using Lines = std::vector<std::string>;
} // namespace

TEST_CASE("SessionLocalPlayers.TheDeskTurnsTheEventsIntoTheHostsCallsInStreamOrder", "[Session][SessionLocalPlayers]")
{
	SECTION("one take: each event's calls, in the stream's order, and nothing before the poll")
	{
		DeskRig rig(kCoop);
		rig.deliver({ attached(1u), attached(2u), join(1u, 1u), join(2u, 1u), leave(1u, 1u), join(2u, 2u), detached(2u) });
		CHECK(rig.takeCalls().empty());
		rig.poll();
		const Lines expected = { "granted 1/0", "granted 2/0", "granted 1/1", "granted 2/1", "vacated 1/1", "granted 2/2",
			"vacated 2/0", "vacated 2/1", "vacated 2/2" };
		CHECK(rig.takeCalls() == expected);
		CHECK(rig.desk.seats().seatsOf(1u) == setOf({ 0u }));
		CHECK(rig.desk.seats().seatsOf(2u).empty());
		CHECK(rig.desk.seatsFree() == 7u);
		rig.exchange();
		CHECK(rig.takeLines().empty());
	}

	SECTION("two takes before one poll: the second take's events follow the first's")
	{
		DeskRig rig(kCoop);
		rig.deliver({ attached(1u), join(1u, 1u) });
		rig.deliver({ leave(1u, 1u), join(1u, 1u), detached(1u) });
		CHECK(rig.server.takes == 2u);
		rig.poll();
		const Lines expected = { "granted 1/0", "granted 1/1", "vacated 1/1", "granted 1/1", "vacated 1/0", "vacated 1/1" };
		CHECK(rig.takeCalls() == expected);
		CHECK(rig.desk.seatsFree() == 8u);
	}

	SECTION("without seatPrimaryOnAttach an attach seats nobody, and index 0 is joined and left like any other")
	{
		DeskRig rig(LocalPlayerAdmissionConfig{ 2u, 8u, false });
		rig.deliver({ attached(3u), join(3u, 0u), leave(3u, 0u) });
		rig.poll();
		const Lines expected = { "granted 3/0", "vacated 3/0" };
		CHECK(rig.takeCalls() == expected);
		rig.exchange();
		CHECK(rig.takeLines().empty());
	}
}

TEST_CASE("SessionLocalPlayers.TheDeskSendsEachRefusalOnceAtTheNextExchange", "[Session][SessionLocalPlayers]")
{
	DeskRig rig(kCoop);
	rig.deliver({ attached(1u), join(1u, 4u), leave(1u, 0u), join(1u, 0u), leave(1u, 2u) });
	rig.poll();
	const Lines granted = { "granted 1/0" };
	CHECK(rig.takeCalls() == granted);
	CHECK(rig.takeLines().empty());

	rig.exchange();
	const Lines refusals = {
		refusalLine(1u, LocalPlayerOp::Join, 4u, LocalPlayerRefusal::IndexOutOfRange),
		refusalLine(1u, LocalPlayerOp::Leave, 0u, LocalPlayerRefusal::PrimaryStays),
		refusalLine(1u, LocalPlayerOp::Join, 0u, LocalPlayerRefusal::AlreadySeated),
		refusalLine(1u, LocalPlayerOp::Leave, 2u, LocalPlayerRefusal::NotSeated),
	};
	CHECK(rig.takeLines() == refusals);
	CHECK(refusals.front() == "[SimNet.LocalPlayer] role=server conn=1 op=Join index=4 result=IndexOutOfRange");

	rig.exchange();
	CHECK(rig.takeLines().empty());

	rig.deliver({ attached(2u), join(2u, 1u), join(2u, 2u), join(2u, 3u), join(1u, 1u), join(1u, 2u), join(1u, 3u) });
	rig.poll();
	CHECK(rig.desk.seatsFree() == 0u);
	rig.takeCalls();
	rig.deliver({ attached(5u), join(2u, 1u) });
	rig.poll();
	const Lines backstop = { "refuseConnection 5" };
	CHECK(rig.takeCalls() == backstop);
	rig.deliver({ join(1u, 1u) });
	rig.poll();
	rig.exchange();
	const Lines full = {
		refusalLine(2u, LocalPlayerOp::Join, 1u, LocalPlayerRefusal::AlreadySeated),
		refusalLine(1u, LocalPlayerOp::Join, 1u, LocalPlayerRefusal::AlreadySeated),
	};
	CHECK(rig.takeLines() == full);
	rig.deliver({ leave(1u, 3u), attached(6u), join(6u, 1u), join(2u, 3u) });
	rig.poll();
	rig.exchange();
	const Lines afterLeave = {
		refusalLine(6u, LocalPlayerOp::Join, 1u, LocalPlayerRefusal::SessionFull),
		refusalLine(2u, LocalPlayerOp::Join, 3u, LocalPlayerRefusal::AlreadySeated),
	};
	CHECK(rig.takeLines() == afterLeave);
	const Lines afterLeaveCalls = { "vacated 1/3", "granted 6/0" };
	CHECK(rig.takeCalls() == afterLeaveCalls);
}

TEST_CASE("SessionLocalPlayers.AJoinThenADisconnectInOneDrainGivesNoRefusalLine", "[Session][SessionLocalPlayers]")
{
	SECTION("a refused Join, then the connection's Detached, in one take: no refusal line")
	{
		DeskRig rig(kCoop);
		rig.deliver({ attached(9u), join(9u, 5u), join(9u, 0u), detached(9u) });
		rig.poll();
		const Lines calls = { "granted 9/0", "vacated 9/0" };
		CHECK(rig.takeCalls() == calls);
		rig.exchange();
		CHECK(rig.takeLines().empty());
	}

	SECTION("the same requests with no Detached: both refusal lines (the control)")
	{
		DeskRig rig(kCoop);
		rig.deliver({ attached(9u), join(9u, 5u), join(9u, 0u) });
		rig.poll();
		rig.exchange();
		const Lines lines = { refusalLine(9u, LocalPlayerOp::Join, 5u, LocalPlayerRefusal::IndexOutOfRange),
			refusalLine(9u, LocalPlayerOp::Join, 0u, LocalPlayerRefusal::AlreadySeated) };
		CHECK(rig.takeLines() == lines);
	}

	SECTION("a refusal queued by one poll, then the Detached in the next take: the exchange drops it")
	{
		DeskRig rig(kCoop);
		rig.deliver({ attached(9u), attached(4u), join(9u, 5u), join(4u, 5u) });
		rig.poll();
		rig.server.pending = { detached(9u) };
		rig.exchange();
		const Lines lines = { refusalLine(4u, LocalPlayerOp::Join, 5u, LocalPlayerRefusal::IndexOutOfRange) };
		CHECK(rig.takeLines() == lines);
	}

	SECTION("a refusal decided in a poll, then the Detached taken by an exchange while that poll runs: no refusal line")
	{
		DeskRig rig(kCoop);
		rig.host.onGrant = [&rig]
		{
			rig.server.pending = { detached(9u) };
			rig.exchange();
		};
		rig.deliver({ join(9u, 5u), join(4u, 5u), attached(4u) });
		rig.poll();
		CHECK(rig.server.takes == 2u);
		rig.exchange();
		const Lines lines = { refusalLine(4u, LocalPlayerOp::Join, 5u, LocalPlayerRefusal::IndexOutOfRange) };
		CHECK(rig.takeLines() == lines);
	}

	SECTION("a refusal for an earlier life of a connection is dropped; one after its Detached is sent")
	{
		DeskRig rig(kCoop);
		rig.deliver({ attached(9u), join(9u, 5u), detached(9u), attached(9u), join(9u, 6u) });
		rig.poll();
		rig.exchange();
		const Lines lines = { refusalLine(9u, LocalPlayerOp::Join, 6u, LocalPlayerRefusal::IndexOutOfRange) };
		CHECK(rig.takeLines() == lines);
	}

	SECTION("a full session: an Attached then its Detached in one take does not refuse the connection")
	{
		DeskRig rig(LocalPlayerAdmissionConfig{ 1u, 1u, true });
		rig.deliver({ attached(1u), attached(2u), detached(2u), attached(3u) });
		rig.poll();
		const Lines calls = { "granted 1/0", "refuseConnection 3" };
		CHECK(rig.takeCalls() == calls);
	}

	SECTION("a late spawn failure after the connection's Detached was taken: no refusal line, and no vacate of that seat")
	{
		DeskRig rig(kCoop);
		rig.deliver({ attached(9u), join(9u, 1u) });
		rig.poll();
		rig.takeCalls();
		rig.deliver({ detached(9u) });
		rig.desk.spawnFailed(9u, 1u);
		rig.poll();
		const Lines calls = { "vacated 9/0" };
		CHECK(rig.takeCalls() == calls);
		rig.exchange();
		CHECK(rig.takeLines().empty());
	}
}

TEST_CASE("SessionLocalPlayers.ASpawnThatFailsFreesTheSeatAndSendsSpawnFailed", "[Session][SessionLocalPlayers]")
{
	SECTION("seatGranted answers false: the seat is free again and SpawnFailed goes out; the host is not told to vacate it")
	{
		DeskRig rig(kCoop);
		rig.host.failingSpawns = { { 1u, 1u } };
		rig.deliver({ attached(1u), join(1u, 1u) });
		rig.poll();
		const Lines calls = { "granted 1/0", "granted 1/1" };
		CHECK(rig.takeCalls() == calls);
		CHECK(rig.desk.seats().seatsOf(1u) == setOf({ 0u }));
		CHECK(rig.desk.seatsFree() == 7u);
		rig.exchange();
		const Lines lines = { refusalLine(1u, LocalPlayerOp::Join, 1u, LocalPlayerRefusal::SpawnFailed) };
		CHECK(rig.takeLines() == lines);

		rig.host.failingSpawns.clear();
		rig.deliver({ join(1u, 1u) });
		rig.poll();
		const Lines again = { "granted 1/1" };
		CHECK(rig.takeCalls() == again);
		CHECK(rig.desk.seatsFree() == 6u);
	}

	SECTION("the primary's spawn fails: SpawnFailed for index 0, and the connection is not refused")
	{
		DeskRig rig(kCoop);
		rig.host.failingSpawns = { { 1u, 0u } };
		rig.deliver({ attached(1u) });
		rig.poll();
		const Lines calls = { "granted 1/0" };
		CHECK(rig.takeCalls() == calls);
		rig.exchange();
		const Lines lines = { refusalLine(1u, LocalPlayerOp::Join, 0u, LocalPlayerRefusal::SpawnFailed) };
		CHECK(rig.takeLines() == lines);
		CHECK(rig.desk.seatsFree() == 8u);
	}

	SECTION("spawnFailed after a granted seat frees it and sends SpawnFailed; spawnFailed of a seat not held does nothing")
	{
		DeskRig rig(kCoop);
		rig.deliver({ attached(1u), join(1u, 2u) });
		rig.poll();
		rig.takeCalls();
		CHECK(rig.desk.seatsFree() == 6u);
		rig.desk.spawnFailed(1u, 2u);
		CHECK(rig.desk.seats().seatsOf(1u) == setOf({ 0u }));
		CHECK(rig.desk.seatsFree() == 7u);
		rig.desk.spawnFailed(1u, 2u);
		rig.desk.spawnFailed(1u, 3u);
		rig.desk.spawnFailed(8u, 0u);
		CHECK(rig.desk.seatsFree() == 7u);
		rig.exchange();
		const Lines lines = { refusalLine(1u, LocalPlayerOp::Join, 2u, LocalPlayerRefusal::SpawnFailed) };
		CHECK(rig.takeLines() == lines);
		CHECK(rig.takeCalls().empty());
	}
}

TEST_CASE("SessionLocalPlayers.SeatsFreeFollowsEverySeatChangeAndReadsOnAnyThread", "[Session][SessionLocalPlayers]")
{
	DeskRig rig(LocalPlayerAdmissionConfig{ 2u, 4u, true });
	const auto onTheRunner = [&rig]
	{
		uint8_t free = 0xFFu;
		rig.runner.run([&] { free = rig.desk.seatsFree(); });
		return free;
	};
	CHECK(rig.desk.seatsFree() == 4u);
	CHECK(onTheRunner() == 4u);

	rig.deliver({ attached(1u), join(1u, 1u) });
	CHECK(rig.desk.seatsFree() == 4u);
	rig.poll();
	CHECK(rig.desk.seatsFree() == 2u);
	CHECK(onTheRunner() == 2u);

	CHECK(rig.desk.hostCharacterAdded());
	CHECK(rig.desk.seatsFree() == 1u);
	CHECK(rig.desk.hostCharacterAdded());
	CHECK(rig.desk.seatsFree() == 0u);
	CHECK(onTheRunner() == 0u);
	CHECK_FALSE(rig.desk.hostCharacterAdded());
	CHECK(rig.desk.seats().hostCharacters() == 2u);
	CHECK(rig.desk.seatsFree() == 0u);

	rig.deliver({ attached(2u) });
	rig.poll();
	const Lines backstop = { "granted 1/0", "granted 1/1", "refuseConnection 2" };
	CHECK(rig.takeCalls() == backstop);

	rig.desk.hostCharacterRemoved();
	CHECK(rig.desk.seatsFree() == 1u);
	rig.deliver({ leave(1u, 1u) });
	rig.poll();
	CHECK(rig.desk.seatsFree() == 2u);
	rig.deliver({ detached(1u) });
	rig.poll();
	CHECK(rig.desk.seatsFree() == 3u);
	CHECK(onTheRunner() == 3u);
}

TEST_CASE("SessionLocalPlayers.ExchangePlayerEventsFromTheFrameThreadTripsTheCheck", "[.][SessionLocalPlayersDeath]")
{
	DeskRig rig(kCoop);
	REQUIRE_FALSE(rig.checks.isAllowed(SessionOp::ExchangePlayerEvents));
	rig.desk.exchange(rig.server);
	FAIL("SessionAuthorityPlayers::exchange on the authority's frame thread did NOT fire the ExchangePlayerEvents check - og-sim-net's "
		 "takeLocalPlayerEvents and sendLocalPlayerRefusal are runner-only, and this check is what enforces it");
}

TEST_CASE("SessionLocalPlayers.PollPlayerEventsFromTheRunnerTripsTheCheck", "[.][SessionLocalPlayersDeath]")
{
	std::thread::id frameThread;
	std::thread([&frameThread] { frameThread = std::this_thread::get_id(); }).join();
	TickDriverThreadContext context;
	context.configure<true>(tickDriverThread::kAuthorityRoleBit, StepThreading::FreeRunning);
	const SessionThreadChecks checks(SessionRole::Authority, &context, frameThread);
	REQUIRE(checks.isAllowed(SessionOp::ExchangePlayerEvents));
	REQUIRE_FALSE(checks.isAllowed(SessionOp::PollPlayerEvents));
	SessionAuthorityPlayers desk(checks, kCoop);
	FakeHost host;
	desk.poll(host);
	FAIL("SessionAuthorityPlayers::poll on the authority's runner did NOT fire the PollPlayerEvents check - the poll calls the "
		 "host, which runs on the frame thread");
}
