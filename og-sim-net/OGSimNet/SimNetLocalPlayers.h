#pragma once
// SPDX-License-Identifier: MPL-2.0
// docs/SimNetLocalPlayers-rationale.md

#include "OGSimNet/SimNetRoster.h"
#include "OGSimulation/Network/SimEnvelope.h"
#include "OGSimulation/Network/SimInbox.h"
#include "OGSimulation/Network/SimTransport.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace ogsimnet
{
inline constexpr uint8_t kLocalPlayerWireVersion = 1u;
inline constexpr size_t kLocalPlayerRequestBytes = 3u;
inline constexpr size_t kLocalPlayerRefusalBytes = 4u;
inline constexpr uint8_t kLocalPlayerMaxIndex = 7u;

enum class LocalPlayerOp : uint8_t { Join = 1, Leave = 2 };

enum class LocalPlayerRefusal : uint8_t
{
	NotSupported = 1,
	IndexOutOfRange = 2,
	AlreadySeated = 3,
	NotSeated = 4,
	SessionFull = 5,
	PrimaryStays = 6,
	SpawnFailed = 8
};

enum class LocalPlayerDecodeRefusal : uint8_t { None, Version, Op, LocalIndex, Reason, Truncated, Overlong };

static_assert(static_cast<uint8_t>(LocalPlayerOp::Join) == 1u && static_cast<uint8_t>(LocalPlayerOp::Leave) == 2u
		&& static_cast<uint8_t>(LocalPlayerRefusal::NotSupported) == 1u
		&& static_cast<uint8_t>(LocalPlayerRefusal::IndexOutOfRange) == 2u
		&& static_cast<uint8_t>(LocalPlayerRefusal::AlreadySeated) == 3u
		&& static_cast<uint8_t>(LocalPlayerRefusal::NotSeated) == 4u
		&& static_cast<uint8_t>(LocalPlayerRefusal::SessionFull) == 5u
		&& static_cast<uint8_t>(LocalPlayerRefusal::PrimaryStays) == 6u
		&& static_cast<uint8_t>(LocalPlayerRefusal::SpawnFailed) == 8u,
	"LocalPlayerOp, LocalPlayerRefusal: the values are the op and reason bytes on the wire (op 1 and 2; reasons 1 to 6 and 8, "
	"7 assigned to none); a reorder or an insertion re-labels every message a peer of another build sends. Was "
	"SimNetLocalPlayers-rationale.md §3");
static_assert(kLocalPlayerWireVersion == simEnvelope::localPlayer::kWireVersion
		&& kLocalPlayerRequestBytes == simEnvelope::localPlayer::kRequestBodyBytes
		&& kLocalPlayerRefusalBytes == simEnvelope::localPlayer::kRefusalBodyBytes,
	"SimNetLocalPlayers: the request and refusal layouts equal the framing simEnvelope::localPlayer restates (the version and "
	"both body lengths), so the envelope's length check and this decoder agree on every message. Was SimNetLocalPlayers-rationale.md §2");
static_assert(kLocalPlayerMaxIndex == kRosterMaxLocalIndex,
	"SimNetLocalPlayers: a request's localIndex is a roster localIndex (a granted Join is the roster Add of that index), so its "
	"bound is kRosterMaxLocalIndex. Was SimNetLocalPlayers-rationale.md §2");
static_assert(simEnvelope::isLegal(SimMessageKind::LocalPlayerRequest, SimLane::Control, SimDirection::ClientToServer)
		&& simEnvelope::isLegal(SimMessageKind::LocalPlayerRefusal, SimLane::Control, SimDirection::ServerToClient)
		&& simEnvelope::hasBodyLayout(SimMessageKind::LocalPlayerRequest)
		&& simEnvelope::hasBodyLayout(SimMessageKind::LocalPlayerRefusal),
	"SimNetLocalPlayers: a request goes up and a refusal comes down the Control lane, the one route the envelope gives each kind, "
	"and the envelope decodes both. Was SimNetLocalPlayers-rationale.md §1");
static_assert(simEnvelope::kHeaderBytes + kLocalPlayerRequestBytes == 5u && simEnvelope::kHeaderBytes + kLocalPlayerRefusalBytes == 6u
		&& simEnvelope::kHeaderBytes + kLocalPlayerRefusalBytes <= kMaxSimMessageBytes,
	"SimNetLocalPlayers: a request is 5 B and a refusal 6 B in their envelopes, and both fit one SimInbox record. Was "
	"SimNetLocalPlayers-rationale.md §2's sizes");

constexpr const char* localPlayerOpName(LocalPlayerOp op)
{
	switch (op)
	{
	case LocalPlayerOp::Join: return "Join";
	case LocalPlayerOp::Leave: return "Leave";
	}
	return "Unknown";
}

constexpr const char* localPlayerRefusalName(LocalPlayerRefusal refusal)
{
	switch (refusal)
	{
	case LocalPlayerRefusal::NotSupported: return "NotSupported";
	case LocalPlayerRefusal::IndexOutOfRange: return "IndexOutOfRange";
	case LocalPlayerRefusal::AlreadySeated: return "AlreadySeated";
	case LocalPlayerRefusal::NotSeated: return "NotSeated";
	case LocalPlayerRefusal::SessionFull: return "SessionFull";
	case LocalPlayerRefusal::PrimaryStays: return "PrimaryStays";
	case LocalPlayerRefusal::SpawnFailed: return "SpawnFailed";
	}
	return "Unknown";
}

constexpr const char* localPlayerDecodeRefusalName(LocalPlayerDecodeRefusal refusal)
{
	switch (refusal)
	{
	case LocalPlayerDecodeRefusal::None: return "None";
	case LocalPlayerDecodeRefusal::Version: return "Version";
	case LocalPlayerDecodeRefusal::Op: return "Op";
	case LocalPlayerDecodeRefusal::LocalIndex: return "LocalIndex";
	case LocalPlayerDecodeRefusal::Reason: return "Reason";
	case LocalPlayerDecodeRefusal::Truncated: return "Truncated";
	case LocalPlayerDecodeRefusal::Overlong: return "Overlong";
	}
	return "Unknown";
}

struct LocalPlayerMessage
{
	std::array<std::byte, kLocalPlayerRefusalBytes> bytes{};
	uint8_t size = 0u;

	constexpr bool empty() const { return size == 0u; }
	constexpr std::span<const std::byte> view() const { return std::span<const std::byte>(bytes.data(), size); }
};

struct DecodedLocalPlayerRequest
{
	LocalPlayerDecodeRefusal refusal = LocalPlayerDecodeRefusal::None;
	LocalPlayerOp op = LocalPlayerOp::Join;
	uint8_t localIndex = 0u;
};

struct DecodedLocalPlayerRefusal
{
	LocalPlayerDecodeRefusal refusal = LocalPlayerDecodeRefusal::None;
	LocalPlayerOp op = LocalPlayerOp::Join;
	uint8_t localIndex = 0u;
	LocalPlayerRefusal reason = LocalPlayerRefusal::NotSupported;
};

struct LocalPlayerEvent
{
	enum class Kind : uint8_t { Attached, Detached, JoinRequested, LeaveRequested };

	Kind kind = Kind::Attached;
	SimConnectionId conn = kInvalidSimConnection;
	uint8_t localIndex = kRosterNotLocal;

	constexpr bool operator==(const LocalPlayerEvent&) const = default;
};

constexpr const char* localPlayerEventKindName(LocalPlayerEvent::Kind kind)
{
	switch (kind)
	{
	case LocalPlayerEvent::Kind::Attached: return "Attached";
	case LocalPlayerEvent::Kind::Detached: return "Detached";
	case LocalPlayerEvent::Kind::JoinRequested: return "JoinRequested";
	case LocalPlayerEvent::Kind::LeaveRequested: return "LeaveRequested";
	}
	return "Unknown";
}

constexpr LocalPlayerEvent::Kind localPlayerRequestEventKind(LocalPlayerOp op)
{
	return op == LocalPlayerOp::Join ? LocalPlayerEvent::Kind::JoinRequested : LocalPlayerEvent::Kind::LeaveRequested;
}

struct LocalPlayerRefused
{
	LocalPlayerOp op = LocalPlayerOp::Join;
	uint8_t localIndex = 0u;
	LocalPlayerRefusal reason = LocalPlayerRefusal::NotSupported;

	constexpr bool operator==(const LocalPlayerRefused&) const = default;
};

static_assert(localPlayerRequestEventKind(LocalPlayerOp::Join) == LocalPlayerEvent::Kind::JoinRequested
		&& localPlayerRequestEventKind(LocalPlayerOp::Leave) == LocalPlayerEvent::Kind::LeaveRequested,
	"localPlayerRequestEventKind: a Join request becomes JoinRequested and a Leave request LeaveRequested, the event the "
	"server's ordered stream carries for it");

namespace localPlayerCodec
{
	namespace detail
	{
		constexpr uint8_t u8At(std::span<const std::byte> bytes, size_t offset)
		{
			return std::to_integer<uint8_t>(bytes[offset]);
		}

		constexpr void put(LocalPlayerMessage& message, uint8_t value)
		{
			message.bytes[message.size] = static_cast<std::byte>(value);
			++message.size;
		}

		constexpr bool isOp(uint8_t value)
		{
			switch (static_cast<LocalPlayerOp>(value))
			{
			case LocalPlayerOp::Join:
			case LocalPlayerOp::Leave:
				return true;
			}
			return false;
		}

		constexpr bool isReason(uint8_t value)
		{
			switch (static_cast<LocalPlayerRefusal>(value))
			{
			case LocalPlayerRefusal::NotSupported:
			case LocalPlayerRefusal::IndexOutOfRange:
			case LocalPlayerRefusal::AlreadySeated:
			case LocalPlayerRefusal::NotSeated:
			case LocalPlayerRefusal::SessionFull:
			case LocalPlayerRefusal::PrimaryStays:
			case LocalPlayerRefusal::SpawnFailed:
				return true;
			}
			return false;
		}

		constexpr int countOf(bool (*valid)(uint8_t))
		{
			int count = 0;
			for (int value = 0; value <= 0xFF; ++value)
				count += valid(static_cast<uint8_t>(value)) ? 1 : 0;
			return count;
		}

		constexpr LocalPlayerDecodeRefusal checkCommon(std::span<const std::byte> bytes, size_t expected)
		{
			if (bytes.empty())
				return LocalPlayerDecodeRefusal::Truncated;
			if (u8At(bytes, 0u) != kLocalPlayerWireVersion)
				return LocalPlayerDecodeRefusal::Version;
			if (bytes.size() < expected)
				return LocalPlayerDecodeRefusal::Truncated;
			if (bytes.size() > expected)
				return LocalPlayerDecodeRefusal::Overlong;
			if (!isOp(u8At(bytes, 1u)))
				return LocalPlayerDecodeRefusal::Op;
			if (u8At(bytes, 2u) > kLocalPlayerMaxIndex)
				return LocalPlayerDecodeRefusal::LocalIndex;
			return LocalPlayerDecodeRefusal::None;
		}
	} // namespace detail

	static_assert(detail::countOf(detail::isOp) == 2 && detail::countOf(detail::isReason) == 7 && !detail::isReason(0u)
			&& !detail::isReason(7u) && !detail::isOp(0u),
		"localPlayerCodec: two ops and seven refusal reasons are valid bytes, and 0 and the unassigned reason 7 are not, so the "
		"decoder refuses every other byte by name. Was SimNetLocalPlayers-rationale.md §3");

	constexpr LocalPlayerMessage encodeRequest(LocalPlayerOp op, uint8_t localIndex)
	{
		LocalPlayerMessage message;
		if (!detail::isOp(static_cast<uint8_t>(op)) || localIndex > kLocalPlayerMaxIndex)
			return message;
		detail::put(message, kLocalPlayerWireVersion);
		detail::put(message, static_cast<uint8_t>(op));
		detail::put(message, localIndex);
		return message;
	}

	constexpr LocalPlayerMessage encodeRefusal(LocalPlayerOp op, uint8_t localIndex, LocalPlayerRefusal reason)
	{
		LocalPlayerMessage message;
		if (!detail::isOp(static_cast<uint8_t>(op)) || localIndex > kLocalPlayerMaxIndex
			|| !detail::isReason(static_cast<uint8_t>(reason)))
			return message;
		detail::put(message, kLocalPlayerWireVersion);
		detail::put(message, static_cast<uint8_t>(op));
		detail::put(message, localIndex);
		detail::put(message, static_cast<uint8_t>(reason));
		return message;
	}

	constexpr DecodedLocalPlayerRequest decodeRequest(std::span<const std::byte> bytes)
	{
		DecodedLocalPlayerRequest decoded;
		decoded.refusal = detail::checkCommon(bytes, kLocalPlayerRequestBytes);
		if (decoded.refusal != LocalPlayerDecodeRefusal::None)
			return decoded;
		decoded.op = static_cast<LocalPlayerOp>(detail::u8At(bytes, 1u));
		decoded.localIndex = detail::u8At(bytes, 2u);
		return decoded;
	}

	constexpr DecodedLocalPlayerRefusal decodeRefusal(std::span<const std::byte> bytes)
	{
		DecodedLocalPlayerRefusal decoded;
		decoded.refusal = detail::checkCommon(bytes, kLocalPlayerRefusalBytes);
		if (decoded.refusal == LocalPlayerDecodeRefusal::None && !detail::isReason(detail::u8At(bytes, 3u)))
			decoded.refusal = LocalPlayerDecodeRefusal::Reason;
		if (decoded.refusal != LocalPlayerDecodeRefusal::None)
			return decoded;
		decoded.op = static_cast<LocalPlayerOp>(detail::u8At(bytes, 1u));
		decoded.localIndex = detail::u8At(bytes, 2u);
		decoded.reason = static_cast<LocalPlayerRefusal>(detail::u8At(bytes, 3u));
		return decoded;
	}
} // namespace localPlayerCodec
} // namespace ogsimnet
