#pragma once
// SPDX-License-Identifier: MPL-2.0
// docs/SessionThreads-rationale.md

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <thread>

#include "OGSimulation/OGAssert.h"
#include "OGTickDriver/TickDriverThreadContext.h"
#include "OGSimSession/SessionTypes.h"

namespace ogsession
{
enum class SessionThread : uint8_t
{
	Frame,
	Step,
	NetIo,
};

enum class SessionOp : uint8_t
{
	SampleInput,
	RateDoor,
	TryRegister,
	RequestUnregister,
	PollOutcomes,
	AcquireDisplay,
	Present,
	DrainInbox,
	ApplyLifecycleRequests,
	Capture,
	Step,
	Send,
	Publish,
	ServiceNet,
	LinkFrameService,
	DrainStopped,
	FrameProbe,
	LatencyWrap,
	LatencyCapture,
	LatencyClientReceived,
	LatencyClientWireSample,
	LatencyServerWireSample,
	LatencyHanded,
	LatencyServerReceived,
	LatencyCorrectionHanded,
	LatencyAfterStep,
	LatencyStepEnd,
	LatencyForget,
	LatencyPostTickFlush,
	LatencyWindow,
	ExchangePlayerEvents,
	PollPlayerEvents,
	Count,
};

inline constexpr std::size_t kSessionOpCount = static_cast<std::size_t>(SessionOp::Count);

struct SessionOpThread
{
	SessionOp                    op;
	std::optional<SessionThread> thread;
};

using SessionThreadTable = std::array<SessionOpThread, kSessionOpCount>;

inline constexpr SessionThreadTable kPredictionThreads{ {
	{ SessionOp::SampleInput,            SessionThread::Frame },
	{ SessionOp::RateDoor,               SessionThread::Frame },
	{ SessionOp::TryRegister,            SessionThread::Frame },
	{ SessionOp::RequestUnregister,      SessionThread::Frame },
	{ SessionOp::PollOutcomes,           SessionThread::Frame },
	{ SessionOp::AcquireDisplay,         SessionThread::Frame },
	{ SessionOp::Present,                SessionThread::Frame },
	{ SessionOp::DrainInbox,             SessionThread::Step },
	{ SessionOp::ApplyLifecycleRequests, SessionThread::Step },
	{ SessionOp::Capture,                SessionThread::Step },
	{ SessionOp::Step,                   SessionThread::Step },
	{ SessionOp::Send,                   SessionThread::Step },
	{ SessionOp::Publish,                SessionThread::Step },
	{ SessionOp::ServiceNet,             SessionThread::NetIo },
	{ SessionOp::LinkFrameService,       SessionThread::Frame },
	{ SessionOp::DrainStopped,           SessionThread::Frame },
	{ SessionOp::FrameProbe,             SessionThread::Frame },
	{ SessionOp::LatencyWrap,             SessionThread::Frame },
	{ SessionOp::LatencyCapture,          SessionThread::Step },
	{ SessionOp::LatencyClientReceived,   SessionThread::Step },
	{ SessionOp::LatencyClientWireSample, SessionThread::Step },
	{ SessionOp::LatencyServerWireSample, std::nullopt },
	{ SessionOp::LatencyHanded,           SessionThread::Step },
	{ SessionOp::LatencyServerReceived,   std::nullopt },
	{ SessionOp::LatencyCorrectionHanded, std::nullopt },
	{ SessionOp::LatencyAfterStep,        SessionThread::Step },
	{ SessionOp::LatencyStepEnd,          SessionThread::Step },
	{ SessionOp::LatencyForget,           SessionThread::Frame },
	{ SessionOp::LatencyPostTickFlush,    SessionThread::Frame },
	{ SessionOp::LatencyWindow,           SessionThread::Frame },
	{ SessionOp::ExchangePlayerEvents,    std::nullopt },
	{ SessionOp::PollPlayerEvents,        std::nullopt },
} };

inline constexpr SessionThreadTable kAuthorityThreads{ {
	{ SessionOp::SampleInput,            std::nullopt },
	{ SessionOp::RateDoor,               SessionThread::Step },
	{ SessionOp::TryRegister,            SessionThread::Frame },
	{ SessionOp::RequestUnregister,      SessionThread::Frame },
	{ SessionOp::PollOutcomes,           SessionThread::Frame },
	{ SessionOp::AcquireDisplay,         SessionThread::Frame },
	{ SessionOp::Present,                SessionThread::Frame },
	{ SessionOp::DrainInbox,             SessionThread::Step },
	{ SessionOp::ApplyLifecycleRequests, SessionThread::Step },
	{ SessionOp::Capture,                SessionThread::Step },
	{ SessionOp::Step,                   SessionThread::Step },
	{ SessionOp::Send,                   SessionThread::Step },
	{ SessionOp::Publish,                SessionThread::Step },
	{ SessionOp::ServiceNet,             SessionThread::NetIo },
	{ SessionOp::LinkFrameService,       SessionThread::Frame },
	{ SessionOp::DrainStopped,           std::nullopt },
	{ SessionOp::FrameProbe,             SessionThread::Step },
	{ SessionOp::LatencyWrap,             std::nullopt },
	{ SessionOp::LatencyCapture,          std::nullopt },
	{ SessionOp::LatencyClientReceived,   std::nullopt },
	{ SessionOp::LatencyClientWireSample, std::nullopt },
	{ SessionOp::LatencyServerWireSample, SessionThread::Step },
	{ SessionOp::LatencyHanded,           SessionThread::Step },
	{ SessionOp::LatencyServerReceived,   SessionThread::Step },
	{ SessionOp::LatencyCorrectionHanded, SessionThread::Step },
	{ SessionOp::LatencyAfterStep,        SessionThread::Step },
	{ SessionOp::LatencyStepEnd,          SessionThread::Step },
	{ SessionOp::LatencyForget,           SessionThread::Frame },
	{ SessionOp::LatencyPostTickFlush,    SessionThread::Frame },
	{ SessionOp::LatencyWindow,           SessionThread::Frame },
	{ SessionOp::ExchangePlayerEvents,    SessionThread::Step },
	{ SessionOp::PollPlayerEvents,        SessionThread::Frame },
} };

namespace sessionThreadTable
{
consteval bool isIndexedByOp(const SessionThreadTable& table)
{
	for (std::size_t index = 0u; index < table.size(); ++index)
	{
		if (static_cast<std::size_t>(table[index].op) != index)
			return false;
	}
	return true;
}

consteval bool stepWorkIsOffTheFrame(const SessionThreadTable& table)
{
	for (std::size_t index = static_cast<std::size_t>(SessionOp::DrainInbox);
		 index <= static_cast<std::size_t>(SessionOp::ServiceNet); ++index)
	{
		if (table[index].thread == SessionThread::Frame)
			return false;
	}
	return true;
}

consteval bool latencyDoorsKeepTheirSide(const SessionThreadTable& table)
{
	for (std::size_t index = static_cast<std::size_t>(SessionOp::LatencyCapture);
		 index <= static_cast<std::size_t>(SessionOp::LatencyStepEnd); ++index)
	{
		if (table[index].thread == SessionThread::Frame)
			return false;
	}
	for (const SessionOp op : { SessionOp::LatencyWrap, SessionOp::LatencyForget, SessionOp::LatencyPostTickFlush,
			 SessionOp::LatencyWindow })
	{
		const std::optional<SessionThread> thread = table[static_cast<std::size_t>(op)].thread;
		if (thread.has_value() && *thread != SessionThread::Frame)
			return false;
	}
	return true;
}
} // namespace sessionThreadTable

static_assert(sessionThreadTable::isIndexedByOp(kPredictionThreads) && sessionThreadTable::isIndexedByOp(kAuthorityThreads),
	"kPredictionThreads, kAuthorityThreads: one row per SessionOp, in the enum's order, so a row's position is its op");
static_assert(sessionThreadTable::stepWorkIsOffTheFrame(kPredictionThreads)
		&& sessionThreadTable::stepWorkIsOffTheFrame(kAuthorityThreads),
	"kPredictionThreads, kAuthorityThreads: draining the inbox, applying the lifecycle requests, capture, the step, the send, "
	"the publish and the og-net service never run on the frame thread, on either role");
static_assert(!kAuthorityThreads[static_cast<std::size_t>(SessionOp::SampleInput)].thread.has_value(),
	"kAuthorityThreads: the authority samples no input; its characters' inputs arrive over the network");
static_assert(kPredictionThreads[static_cast<std::size_t>(SessionOp::DrainStopped)].thread == SessionThread::Frame
		&& !kAuthorityThreads[static_cast<std::size_t>(SessionOp::DrainStopped)].thread.has_value(),
	"kPredictionThreads, kAuthorityThreads: the stopped drain is a client's, once, on the frame thread at its teardown, after "
	"its steps have stopped; an authority has no such drain (og-session-runtime task 24)");
static_assert(kPredictionThreads[static_cast<std::size_t>(SessionOp::FrameProbe)].thread == SessionThread::Frame
		&& kAuthorityThreads[static_cast<std::size_t>(SessionOp::FrameProbe)].thread == SessionThread::Step,
	"kPredictionThreads, kAuthorityThreads: the frame probe runs where the pump does, after it: a client's frame thread "
	"(startFrame), an authority's runner (each loop wake); it is not the step's work (og-session-runtime task 26)");
static_assert(sessionThreadTable::latencyDoorsKeepTheirSide(kPredictionThreads)
		&& sessionThreadTable::latencyDoorsKeepTheirSide(kAuthorityThreads),
	"kPredictionThreads, kAuthorityThreads: the latency diagnostics' step doors (the capture stamp, a client's receipt and "
	"wire sample, the server host's wire sample, the hand-over, the server's receipt and correction hand-over, the step's start "
	"and end) never run on the frame thread, and its frame doors (the wrap, the forget, the post-tick flush, the window) never "
	"run off it (og-session-runtime task 37; the server host's wire sample left the frame doors in task 39, when the authority's "
	"round trip moved to the runner)");

static_assert(!kPredictionThreads[static_cast<std::size_t>(SessionOp::ExchangePlayerEvents)].thread.has_value()
		&& !kPredictionThreads[static_cast<std::size_t>(SessionOp::PollPlayerEvents)].thread.has_value()
		&& kAuthorityThreads[static_cast<std::size_t>(SessionOp::ExchangePlayerEvents)].thread == SessionThread::Step
		&& kAuthorityThreads[static_cast<std::size_t>(SessionOp::PollPlayerEvents)].thread == SessionThread::Frame,
	"kPredictionThreads, kAuthorityThreads: the local-player desk is an authority's alone (a client has no row for it); its "
	"exchange with og-sim-net's server runs on the runner after the server's drain, where the server's events and refusals "
	"live, and its poll, which calls the host, runs on the frame thread (og-brawler-bevy task 51)");

class SessionThreadChecks
{
public:
	SessionThreadChecks(SessionRole role, const TickDriverThreadContext* context, std::thread::id frameThread)
		: m_role(role)
		, m_context(context)
		, m_frameThread(frameThread)
	{
	}

	static const SessionThreadTable& tableFor(SessionRole role)
	{
		return role == SessionRole::Authority ? kAuthorityThreads : kPredictionThreads;
	}

	std::optional<SessionThread> threadOf(SessionOp op) const
	{
		const std::size_t index = static_cast<std::size_t>(op);
		if (index >= kSessionOpCount)
			return std::nullopt;
		return tableFor(m_role)[index].thread;
	}

	bool isOn(SessionThread thread) const
	{
		const bool onFrame = std::this_thread::get_id() == m_frameThread;
		if (thread == SessionThread::Frame)
			return onFrame;
		if (thread == SessionThread::NetIo && m_role == SessionRole::Prediction && m_netIoThread != std::thread::id{})
			return std::this_thread::get_id() == m_netIoThread;
		if (m_context == nullptr || m_context->roleBit() != roleBit())
			return false;
		if (m_role == SessionRole::Authority)
			return m_context->isOwnerThreadForRole();
		const bool inStep = m_context->isStepRunningOnThisThread();
		return thread == SessionThread::Step ? inStep : (!onFrame && !inStep);
	}

	bool isAllowed(SessionOp op) const
	{
		const std::optional<SessionThread> thread = threadOf(op);
		return thread.has_value() && isOn(*thread);
	}

	void checkOp(SessionOp op) const
	{
		OG_CHECK(isAllowed(op),
			"SessionThreadChecks::checkOp: this operation ran on a thread its role's row of the session thread table does not "
			"name (kPredictionThreads, kAuthorityThreads)");
	}

	SessionRole role() const { return m_role; }

	void setNetIoThread(std::thread::id netIoThread) { m_netIoThread = netIoThread; }

private:
	uint8_t roleBit() const
	{
		return m_role == SessionRole::Authority ? tickDriverThread::kAuthorityRoleBit : tickDriverThread::kClientRoleBit;
	}

	SessionRole                    m_role;
	const TickDriverThreadContext* m_context;
	std::thread::id                m_frameThread;
	std::thread::id                m_netIoThread{};
};

class StoppedDrainScope
{
public:
	StoppedDrainScope(std::atomic<bool>& inStoppedDrain, const SessionThreadChecks& threads)
		: m_inStoppedDrain(inStoppedDrain)
		, m_threads(threads)
	{
		m_threads.checkOp(SessionOp::DrainStopped);
		m_inStoppedDrain.store(true, std::memory_order_relaxed);
	}

	~StoppedDrainScope()
	{
		m_threads.checkOp(SessionOp::DrainStopped);
		m_inStoppedDrain.store(false, std::memory_order_relaxed);
	}

	StoppedDrainScope(const StoppedDrainScope&) = delete;
	StoppedDrainScope& operator=(const StoppedDrainScope&) = delete;

private:
	std::atomic<bool>&         m_inStoppedDrain;
	const SessionThreadChecks& m_threads;
};
} // namespace ogsession
