#pragma once
// SPDX-License-Identifier: MPL-2.0
// docs/SessionLocalPlayers-rationale.md

#include <array>
#include <atomic>
#include <bit>
#include <climits>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <vector>

#include "OGSimNet/SimNetLocalPlayers.h"
#include "OGSimNet/SimNetRoster.h"
#include "OGSimulation/BodySlotOccupancy.h"
#include "OGSimulation/Network/SimTransport.h"
#include "OGSimulation/OGAssert.h"
#include "OGSimSession/SessionThreads.h"
#include "OGSimSession/SessionTypes.h"

namespace ogsession
{
constexpr bool isValidAdmissionConfig(const LocalPlayerAdmissionConfig& config)
{
	return config.maxPerConnection >= 1u && config.maxPerConnection <= ogsimnet::kRosterMaxLocalIndex + 1u
		&& config.maxTotal >= 1u && config.maxTotal <= kMaxSimulatableSlots;
}

static_assert(kMaxSimulatableSlots <= UINT8_MAX && isValidAdmissionConfig(LocalPlayerAdmissionConfig{}),
	"LocalPlayerAdmissionConfig: the defaults (one player per connection, every simulatable slot) are a valid config, and "
	"kMaxSimulatableSlots fits maxTotal's uint8_t");

struct LocalPlayerSeatSet
{
	uint8_t bits = 0u;

	constexpr bool contains(uint8_t localIndex) const
	{
		return localIndex <= ogsimnet::kRosterMaxLocalIndex && ((bits >> localIndex) & 1u) != 0u;
	}
	constexpr int  count() const { return std::popcount(bits); }
	constexpr bool empty() const { return bits == 0u; }

	constexpr bool operator==(const LocalPlayerSeatSet&) const = default;
};

static_assert(ogsimnet::kRosterMaxLocalIndex < sizeof(LocalPlayerSeatSet::bits) * CHAR_BIT,
	"LocalPlayerSeatSet: one bit per roster local index 0..kRosterMaxLocalIndex fits its bits");

class LocalPlayerSeats
{
public:
	explicit LocalPlayerSeats(const LocalPlayerAdmissionConfig& config)
		: m_config(config)
	{
		OG_CHECK(isValidAdmissionConfig(config),
			"LocalPlayerSeats: the config needs 1 <= maxPerConnection <= kRosterMaxLocalIndex + 1 and 1 <= maxTotal <= kMaxSimulatableSlots");
	}

	const LocalPlayerAdmissionConfig& config() const { return m_config; }

	std::optional<ogsimnet::LocalPlayerRefusal> admit(ogsimnet::LocalPlayerOp op, SimConnectionId conn, uint8_t localIndex)
	{
		using ogsimnet::LocalPlayerOp;
		using ogsimnet::LocalPlayerRefusal;
		if (localIndex >= m_config.maxPerConnection || localIndex > ogsimnet::kRosterMaxLocalIndex)
			return LocalPlayerRefusal::IndexOutOfRange;
		if (op == LocalPlayerOp::Leave && localIndex == 0u && m_config.seatPrimaryOnAttach)
			return LocalPlayerRefusal::PrimaryStays;
		const bool seated = seatsOf(conn).contains(localIndex);
		if (op == LocalPlayerOp::Join && seated)
			return LocalPlayerRefusal::AlreadySeated;
		if (op == LocalPlayerOp::Leave && !seated)
			return LocalPlayerRefusal::NotSeated;
		if (op == LocalPlayerOp::Leave)
			return std::nullopt;
		if (seatsFree() == 0u)
			return LocalPlayerRefusal::SessionFull;
		Holder* holder = holderOf(conn);
		if (holder == nullptr)
			holder = freeHolder();
		OG_CHECK(holder != nullptr, "LocalPlayerSeats::admit: no free holder although a session seat is free");
		if (holder == nullptr)
			return LocalPlayerRefusal::SessionFull;
		holder->conn = conn;
		holder->seats.bits = static_cast<uint8_t>(holder->seats.bits | (1u << localIndex));
		++m_seatsHeld;
		return std::nullopt;
	}

	bool vacate(SimConnectionId conn, uint8_t localIndex)
	{
		Holder* holder = holderOf(conn);
		if (holder == nullptr || !holder->seats.contains(localIndex))
			return false;
		holder->seats.bits = static_cast<uint8_t>(holder->seats.bits & ~(1u << localIndex));
		if (holder->seats.empty())
			holder->conn = kInvalidSimConnection;
		--m_seatsHeld;
		return true;
	}

	LocalPlayerSeatSet detach(SimConnectionId conn)
	{
		Holder* holder = holderOf(conn);
		if (holder == nullptr)
			return {};
		const LocalPlayerSeatSet held = holder->seats;
		m_seatsHeld = static_cast<uint8_t>(m_seatsHeld - held.count());
		*holder = Holder{};
		return held;
	}

	[[nodiscard]] bool hostCharacterAdded()
	{
		if (seatsFree() == 0u)
			return false;
		++m_hostCharacters;
		return true;
	}

	void hostCharacterRemoved()
	{
		OG_CHECK(m_hostCharacters > 0u, "LocalPlayerSeats::hostCharacterRemoved: no host character is counted");
		if (m_hostCharacters > 0u)
			--m_hostCharacters;
	}

	LocalPlayerSeatSet seatsOf(SimConnectionId conn) const
	{
		for (const Holder& holder : m_holders)
			if (!holder.seats.empty() && holder.conn == conn)
				return holder.seats;
		return {};
	}

	uint8_t seatsHeld() const { return m_seatsHeld; }
	uint8_t hostCharacters() const { return m_hostCharacters; }

	uint8_t seatsFree() const
	{
		const int remaining = static_cast<int>(m_config.maxTotal) - m_seatsHeld - m_hostCharacters;
		return static_cast<uint8_t>(remaining > 0 ? remaining : 0);
	}

private:
	struct Holder
	{
		SimConnectionId    conn = kInvalidSimConnection;
		LocalPlayerSeatSet seats;
	};

	Holder* holderOf(SimConnectionId conn)
	{
		for (Holder& holder : m_holders)
			if (!holder.seats.empty() && holder.conn == conn)
				return &holder;
		return nullptr;
	}

	Holder* freeHolder()
	{
		for (Holder& holder : m_holders)
			if (holder.seats.empty())
				return &holder;
		return nullptr;
	}

	LocalPlayerAdmissionConfig                   m_config;
	std::array<Holder, kMaxSimulatableSlots>     m_holders{};
	uint8_t                                      m_seatsHeld      = 0u;
	uint8_t                                      m_hostCharacters = 0u;
};

template <typename H>
concept SessionSeatHost = requires(H& host, SimConnectionId conn, uint8_t localIndex)
{
	{ host.seatGranted(conn, localIndex) } -> std::same_as<bool>;
	{ host.seatVacated(conn, localIndex) } -> std::same_as<void>;
	{ host.refuseConnection(conn) }        -> std::same_as<void>;
};

namespace sessionLocalPlayersSelfCheck
{
struct EventSink
{
	void operator()(const ogsimnet::LocalPlayerEvent&) const;
};
} // namespace sessionLocalPlayersSelfCheck

template <typename S>
concept SessionPlayerServer = requires(S& server, sessionLocalPlayersSelfCheck::EventSink sink, SimConnectionId conn,
	ogsimnet::LocalPlayerOp op, uint8_t localIndex, ogsimnet::LocalPlayerRefusal reason)
{
	server.takeLocalPlayerEvents(sink);
	{ server.sendLocalPlayerRefusal(conn, op, localIndex, reason) } -> std::same_as<void>;
};

namespace sessionLocalPlayersSelfCheck
{
struct ConformingHost
{
	bool seatGranted(SimConnectionId, uint8_t);
	void seatVacated(SimConnectionId, uint8_t);
	void refuseConnection(SimConnectionId);
};

struct HostWithoutSeatGranted
{
	void seatVacated(SimConnectionId, uint8_t);
	void refuseConnection(SimConnectionId);
};

struct HostSeatGrantedReturnsInt
{
	int  seatGranted(SimConnectionId, uint8_t);
	void seatVacated(SimConnectionId, uint8_t);
	void refuseConnection(SimConnectionId);
};

struct HostWithoutSeatVacated
{
	bool seatGranted(SimConnectionId, uint8_t);
	void refuseConnection(SimConnectionId);
};

struct HostSeatVacatedReturnsBool
{
	bool seatGranted(SimConnectionId, uint8_t);
	bool seatVacated(SimConnectionId, uint8_t);
	void refuseConnection(SimConnectionId);
};

struct HostWithoutRefuseConnection
{
	bool seatGranted(SimConnectionId, uint8_t);
	void seatVacated(SimConnectionId, uint8_t);
};

struct HostRefuseConnectionReturnsBool
{
	bool seatGranted(SimConnectionId, uint8_t);
	void seatVacated(SimConnectionId, uint8_t);
	bool refuseConnection(SimConnectionId);
};

struct ConformingServer
{
	template <typename Fn>
	void takeLocalPlayerEvents(Fn&&);
	void sendLocalPlayerRefusal(SimConnectionId, ogsimnet::LocalPlayerOp, uint8_t, ogsimnet::LocalPlayerRefusal);
};

struct ServerWithoutTake
{
	void sendLocalPlayerRefusal(SimConnectionId, ogsimnet::LocalPlayerOp, uint8_t, ogsimnet::LocalPlayerRefusal);
};

struct ServerWithoutRefusal
{
	template <typename Fn>
	void takeLocalPlayerEvents(Fn&&);
};

struct ServerRefusalReturnsBool
{
	template <typename Fn>
	void takeLocalPlayerEvents(Fn&&);
	bool sendLocalPlayerRefusal(SimConnectionId, ogsimnet::LocalPlayerOp, uint8_t, ogsimnet::LocalPlayerRefusal);
};

static_assert(SessionSeatHost<ConformingHost>,
	"SessionSeatHost self-check: the reference shape (seatGranted -> bool, seatVacated, refuseConnection) must satisfy the "
	"concept");
static_assert(!SessionSeatHost<HostWithoutSeatGranted>,
	"SessionSeatHost self-check: seatGranted(conn, localIndex) is required; the desk asks the host to create the character of "
	"each seat it grants");
static_assert(!SessionSeatHost<HostSeatGrantedReturnsInt>,
	"SessionSeatHost self-check: seatGranted returns bool, false when the host cannot create the character (the desk then frees "
	"the seat and sends SpawnFailed); an int converts to bool silently, so it is refused");
static_assert(!SessionSeatHost<HostWithoutSeatVacated>,
	"SessionSeatHost self-check: seatVacated(conn, localIndex) is required; the desk tells the host to remove the character of "
	"each seat a Leave or a disconnect frees");
static_assert(!SessionSeatHost<HostSeatVacatedReturnsBool>,
	"SessionSeatHost self-check: seatVacated returns void; a freed seat is free whatever the host does with its character");
static_assert(!SessionSeatHost<HostWithoutRefuseConnection>,
	"SessionSeatHost self-check: refuseConnection(conn) is required; it is the desk's backstop when a connection attaches to a "
	"session that filled after og-net's handshake let it in");
static_assert(!SessionSeatHost<HostRefuseConnectionReturnsBool>,
	"SessionSeatHost self-check: refuseConnection returns void");
static_assert(SessionPlayerServer<ConformingServer>,
	"SessionPlayerServer self-check: the reference shape (og-sim-net's SimNetServer's two local-player calls) must satisfy the "
	"concept");
static_assert(!SessionPlayerServer<ServerWithoutTake>,
	"SessionPlayerServer self-check: takeLocalPlayerEvents(fn) is required; it hands the desk the drain's ordered events");
static_assert(!SessionPlayerServer<ServerWithoutRefusal>,
	"SessionPlayerServer self-check: sendLocalPlayerRefusal(conn, op, localIndex, reason) is required; it sends the refusals the "
	"frame thread queued");
static_assert(!SessionPlayerServer<ServerRefusalReturnsBool>,
	"SessionPlayerServer self-check: sendLocalPlayerRefusal returns void");
} // namespace sessionLocalPlayersSelfCheck

class SessionAuthorityPlayers
{
public:
	struct Refusal
	{
		SimConnectionId               conn       = kInvalidSimConnection;
		ogsimnet::LocalPlayerOp       op         = ogsimnet::LocalPlayerOp::Join;
		uint8_t                       localIndex = 0u;
		ogsimnet::LocalPlayerRefusal  reason     = ogsimnet::LocalPlayerRefusal::SpawnFailed;
	};

	SessionAuthorityPlayers(const SessionThreadChecks& threads, const LocalPlayerAdmissionConfig& config)
		: m_threads(threads)
		, m_seats(config)
		, m_seatsFree(m_seats.seatsFree())
	{
		OG_CHECK(threads.role() == SessionRole::Authority,
			"SessionAuthorityPlayers: the local-player desk is an authority's; a client has no row for its two operations in "
			"kPredictionThreads");
	}

	SessionAuthorityPlayers(const SessionAuthorityPlayers&) = delete;
	SessionAuthorityPlayers& operator=(const SessionAuthorityPlayers&) = delete;

	const LocalPlayerAdmissionConfig& config() const { return m_seats.config(); }
	const LocalPlayerSeats& seats() const { return m_seats; }

	uint8_t seatsFree() const { return m_seatsFree.load(std::memory_order_relaxed); }

	template <SessionPlayerServer ServerT>
	void exchange(ServerT& server)
	{
		m_threads.checkOp(SessionOp::ExchangePlayerEvents);
		{
			const std::lock_guard<std::mutex> lock(m_mutex);
			server.takeLocalPlayerEvents([this](const ogsimnet::LocalPlayerEvent& event)
			{
				m_inbound.push_back(event);
				if (event.kind == ogsimnet::LocalPlayerEvent::Kind::Detached)
					std::erase_if(m_outbound, [&event](const Refusal& refusal) { return refusal.conn == event.conn; });
			});
			m_sending.swap(m_outbound);
		}
		for (const Refusal& refusal : m_sending)
			server.sendLocalPlayerRefusal(refusal.conn, refusal.op, refusal.localIndex, refusal.reason);
		m_sending.clear();
	}

	template <SessionSeatHost HostT>
	void poll(HostT& host)
	{
		m_threads.checkOp(SessionOp::PollPlayerEvents);
		{
			const std::lock_guard<std::mutex> lock(m_mutex);
			m_polling.swap(m_inbound);
		}
		for (std::size_t index = 0u; index < m_polling.size(); ++index)
			handle(host, index);
		m_polling.clear();
		const std::lock_guard<std::mutex> lock(m_mutex);
		for (const Refusal& refusal : m_queued)
			if (!detachedIn(m_inbound, 0u, refusal.conn))
				m_outbound.push_back(refusal);
		m_queued.clear();
	}

	void spawnFailed(SimConnectionId conn, uint8_t localIndex)
	{
		m_threads.checkOp(SessionOp::PollPlayerEvents);
		if (!m_seats.vacate(conn, localIndex))
			return;
		publishSeatsFree();
		const std::lock_guard<std::mutex> lock(m_mutex);
		if (!detachedIn(m_inbound, 0u, conn))
			m_outbound.push_back(Refusal{ conn, ogsimnet::LocalPlayerOp::Join, localIndex, ogsimnet::LocalPlayerRefusal::SpawnFailed });
	}

	[[nodiscard]] bool hostCharacterAdded()
	{
		m_threads.checkOp(SessionOp::PollPlayerEvents);
		const bool added = m_seats.hostCharacterAdded();
		publishSeatsFree();
		return added;
	}

	void hostCharacterRemoved()
	{
		m_threads.checkOp(SessionOp::PollPlayerEvents);
		m_seats.hostCharacterRemoved();
		publishSeatsFree();
	}

private:
	using EventKind = ogsimnet::LocalPlayerEvent::Kind;

	static bool detachedIn(const std::vector<ogsimnet::LocalPlayerEvent>& events, std::size_t from, SimConnectionId conn)
	{
		for (std::size_t index = from; index < events.size(); ++index)
			if (events[index].kind == EventKind::Detached && events[index].conn == conn)
				return true;
		return false;
	}

	void publishSeatsFree() { m_seatsFree.store(m_seats.seatsFree(), std::memory_order_relaxed); }

	void queueRefusal(std::size_t eventIndex, const Refusal& refusal)
	{
		if (!detachedIn(m_polling, eventIndex + 1u, refusal.conn))
			m_queued.push_back(refusal);
	}

	template <typename HostT>
	void grant(HostT& host, std::size_t eventIndex, SimConnectionId conn, uint8_t localIndex)
	{
		publishSeatsFree();
		if (host.seatGranted(conn, localIndex))
			return;
		m_seats.vacate(conn, localIndex);
		publishSeatsFree();
		queueRefusal(eventIndex, Refusal{ conn, ogsimnet::LocalPlayerOp::Join, localIndex, ogsimnet::LocalPlayerRefusal::SpawnFailed });
	}

	template <typename HostT>
	void handle(HostT& host, std::size_t eventIndex)
	{
		using ogsimnet::LocalPlayerOp;
		const ogsimnet::LocalPlayerEvent event = m_polling[eventIndex];
		switch (event.kind)
		{
		case EventKind::Attached:
			if (!m_seats.config().seatPrimaryOnAttach)
				return;
			if (m_seats.admit(LocalPlayerOp::Join, event.conn, 0u).has_value())
			{
				if (!detachedIn(m_polling, eventIndex + 1u, event.conn))
					host.refuseConnection(event.conn);
				return;
			}
			grant(host, eventIndex, event.conn, 0u);
			return;
		case EventKind::JoinRequested:
			if (const std::optional<ogsimnet::LocalPlayerRefusal> refusal = m_seats.admit(LocalPlayerOp::Join, event.conn, event.localIndex))
			{
				queueRefusal(eventIndex, Refusal{ event.conn, LocalPlayerOp::Join, event.localIndex, *refusal });
				return;
			}
			grant(host, eventIndex, event.conn, event.localIndex);
			return;
		case EventKind::LeaveRequested:
			if (const std::optional<ogsimnet::LocalPlayerRefusal> refusal = m_seats.admit(LocalPlayerOp::Leave, event.conn, event.localIndex))
			{
				queueRefusal(eventIndex, Refusal{ event.conn, LocalPlayerOp::Leave, event.localIndex, *refusal });
				return;
			}
			m_seats.vacate(event.conn, event.localIndex);
			publishSeatsFree();
			host.seatVacated(event.conn, event.localIndex);
			return;
		case EventKind::Detached:
		{
			const LocalPlayerSeatSet held = m_seats.detach(event.conn);
			publishSeatsFree();
			for (uint8_t localIndex = 0u; localIndex <= ogsimnet::kRosterMaxLocalIndex; ++localIndex)
				if (held.contains(localIndex))
					host.seatVacated(event.conn, localIndex);
			return;
		}
		}
	}

	SessionThreadChecks m_threads;

	LocalPlayerSeats                       m_seats;
	std::vector<ogsimnet::LocalPlayerEvent> m_polling;
	std::vector<Refusal>                   m_queued;

	std::vector<Refusal> m_sending;

	std::mutex                              m_mutex;
	std::vector<ogsimnet::LocalPlayerEvent> m_inbound;
	std::vector<Refusal>                    m_outbound;

	std::atomic<uint8_t> m_seatsFree;
};

static_assert(std::atomic<uint8_t>::is_always_lock_free,
	"SessionAuthorityPlayers::seatsFree: og-net's admit hook reads the free seats on its servicing thread while the frame "
	"thread writes them, and a lock-free atomic keeps that read off the desk's mutex");
} // namespace ogsession
