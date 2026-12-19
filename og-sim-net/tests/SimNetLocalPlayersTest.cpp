// SPDX-License-Identifier: MPL-2.0
#include "catch_amalgamated.hpp"

#include "OGSimNet/SimNetLocalPlayers.h"
#include "OGSimulation/Network/SimEnvelope.h"
#include "OGSimulation/Network/SimTransport.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace
{
using ogsimnet::DecodedLocalPlayerRefusal;
using ogsimnet::DecodedLocalPlayerRequest;
using ogsimnet::LocalPlayerDecodeRefusal;
using ogsimnet::LocalPlayerMessage;
using ogsimnet::LocalPlayerOp;
using ogsimnet::LocalPlayerRefusal;
namespace localPlayerCodec = ogsimnet::localPlayerCodec;
using TestShape = simEnvelope::Shape<2u, 4u, 9u>;

const std::vector<uint8_t> kJoinBody{0x01, 0x01, 0x01};
const std::vector<uint8_t> kLeaveBody{0x01, 0x02, 0x02};
const std::vector<uint8_t> kRefusalBody{0x01, 0x01, 0x03, 0x05};
const std::vector<uint8_t> kJoinMessage{0x02, 0x0B, 0x01, 0x01, 0x01};
const std::vector<uint8_t> kLeaveMessage{0x02, 0x0B, 0x01, 0x02, 0x02};
const std::vector<uint8_t> kRefusalMessage{0x02, 0x0C, 0x01, 0x01, 0x03, 0x05};

std::vector<std::byte> bytesOf(const std::vector<uint8_t>& values)
{
	std::vector<std::byte> out;
	for (const uint8_t value : values)
		out.push_back(static_cast<std::byte>(value));
	return out;
}

std::vector<uint8_t> u8Of(std::span<const std::byte> bytes)
{
	std::vector<uint8_t> out;
	for (const std::byte b : bytes)
		out.push_back(std::to_integer<uint8_t>(b));
	return out;
}

std::string requestRefusalOf(const std::vector<uint8_t>& values)
{
	const std::vector<std::byte> bytes = bytesOf(values);
	return ogsimnet::localPlayerDecodeRefusalName(localPlayerCodec::decodeRequest(bytes).refusal);
}

std::string refusalRefusalOf(const std::vector<uint8_t>& values)
{
	const std::vector<std::byte> bytes = bytesOf(values);
	return ogsimnet::localPlayerDecodeRefusalName(localPlayerCodec::decodeRefusal(bytes).refusal);
}

std::string guardedRefusalOf(bool request, const std::vector<uint8_t>& values, size_t length, uint8_t guard)
{
	std::vector<std::byte> storage(length + 16u, static_cast<std::byte>(guard));
	for (size_t i = 0u; i < length; ++i)
		storage[i] = static_cast<std::byte>(values[i]);
	const std::span<const std::byte> bytes(storage.data(), length);
	return ogsimnet::localPlayerDecodeRefusalName(
		request ? localPlayerCodec::decodeRequest(bytes).refusal : localPlayerCodec::decodeRefusal(bytes).refusal);
}

struct EnvelopeVerdict
{
	DecodeRefusal refusal = DecodeRefusal::None;
	SimMessageKind kind = SimMessageKind{};
	std::vector<uint8_t> body;
};

EnvelopeVerdict decodeEnvelope(SimLane lane, SimDirection direction, const std::vector<uint8_t>& message)
{
	const std::vector<std::byte> bytes = bytesOf(message);
	const DecodedSimMessage decoded = simEnvelope::decode<TestShape>(lane, direction, bytes);
	return EnvelopeVerdict{decoded.refusal, decoded.kind, u8Of(decoded.body)};
}
} // namespace

TEST_CASE("SimNetLocalPlayers.GoldenVectorsEncodeByteForByte", "[NetTransport][SimNetLocalPlayers]")
{
	CHECK(u8Of(localPlayerCodec::encodeRequest(LocalPlayerOp::Join, 1u).view()) == kJoinBody);
	CHECK(u8Of(localPlayerCodec::encodeRequest(LocalPlayerOp::Leave, 2u).view()) == kLeaveBody);
	CHECK(u8Of(localPlayerCodec::encodeRefusal(LocalPlayerOp::Join, 3u, LocalPlayerRefusal::SessionFull).view()) == kRefusalBody);
}

TEST_CASE("SimNetLocalPlayers.GoldenVectorsDecode", "[NetTransport][SimNetLocalPlayers]")
{
	const DecodedLocalPlayerRequest join = localPlayerCodec::decodeRequest(bytesOf(kJoinBody));
	REQUIRE(join.refusal == LocalPlayerDecodeRefusal::None);
	CHECK(join.op == LocalPlayerOp::Join);
	CHECK(join.localIndex == 1u);

	const DecodedLocalPlayerRequest leave = localPlayerCodec::decodeRequest(bytesOf(kLeaveBody));
	REQUIRE(leave.refusal == LocalPlayerDecodeRefusal::None);
	CHECK(leave.op == LocalPlayerOp::Leave);
	CHECK(leave.localIndex == 2u);

	const DecodedLocalPlayerRefusal refusal = localPlayerCodec::decodeRefusal(bytesOf(kRefusalBody));
	REQUIRE(refusal.refusal == LocalPlayerDecodeRefusal::None);
	CHECK(refusal.op == LocalPlayerOp::Join);
	CHECK(refusal.localIndex == 3u);
	CHECK(refusal.reason == LocalPlayerRefusal::SessionFull);
	CHECK(std::string(ogsimnet::localPlayerRefusalName(refusal.reason)) == "SessionFull");
}

TEST_CASE("SimNetLocalPlayers.GoldenVectorsTravelInKinds11And12OnTheControlLane", "[NetTransport][SimNetLocalPlayers]")
{
	std::array<std::byte, 16> out{};
	size_t used = simEnvelope::writeLocalPlayerRequest(out, localPlayerCodec::encodeRequest(LocalPlayerOp::Join, 1u).view());
	CHECK(u8Of(std::span<const std::byte>(out.data(), used)) == kJoinMessage);
	used = simEnvelope::writeLocalPlayerRequest(out, localPlayerCodec::encodeRequest(LocalPlayerOp::Leave, 2u).view());
	CHECK(u8Of(std::span<const std::byte>(out.data(), used)) == kLeaveMessage);
	used = simEnvelope::writeLocalPlayerRefusal(
		out, localPlayerCodec::encodeRefusal(LocalPlayerOp::Join, 3u, LocalPlayerRefusal::SessionFull).view());
	CHECK(u8Of(std::span<const std::byte>(out.data(), used)) == kRefusalMessage);

	const EnvelopeVerdict join = decodeEnvelope(SimLane::Control, SimDirection::ClientToServer, kJoinMessage);
	REQUIRE(join.refusal == DecodeRefusal::None);
	CHECK(join.kind == SimMessageKind::LocalPlayerRequest);
	CHECK(join.body == kJoinBody);
	CHECK(localPlayerCodec::decodeRequest(bytesOf(join.body)).localIndex == 1u);

	const EnvelopeVerdict refusal = decodeEnvelope(SimLane::Control, SimDirection::ServerToClient, kRefusalMessage);
	REQUIRE(refusal.refusal == DecodeRefusal::None);
	CHECK(refusal.kind == SimMessageKind::LocalPlayerRefusal);
	CHECK(refusal.body == kRefusalBody);
	CHECK(localPlayerCodec::decodeRefusal(bytesOf(refusal.body)).reason == LocalPlayerRefusal::SessionFull);

	CHECK(decodeEnvelope(SimLane::Control, SimDirection::ServerToClient, kJoinMessage).refusal == DecodeRefusal::WrongLane);
	CHECK(decodeEnvelope(SimLane::Control, SimDirection::ClientToServer, kRefusalMessage).refusal == DecodeRefusal::WrongLane);
	CHECK(decodeEnvelope(SimLane::SimInput, SimDirection::ClientToServer, kJoinMessage).refusal == DecodeRefusal::WrongLane);

	const EnvelopeVerdict otherBody = decodeEnvelope(SimLane::Control, SimDirection::ClientToServer, {0x02, 0x0B, 0x02, 0x01});
	REQUIRE(otherBody.refusal == DecodeRefusal::None);
	CHECK(requestRefusalOf(otherBody.body) == "Version");
}

TEST_CASE("SimNetLocalPlayers.EachDecoderRefusalIsProducedByName", "[NetTransport][SimNetLocalPlayers]")
{
	CHECK(requestRefusalOf(kJoinBody) == "None");
	CHECK(requestRefusalOf({}) == "Truncated");
	CHECK(requestRefusalOf({0x01, 0x01}) == "Truncated");
	CHECK(requestRefusalOf({0x00, 0x01, 0x01}) == "Version");
	CHECK(requestRefusalOf({0x02, 0x01, 0x01}) == "Version");
	CHECK(requestRefusalOf({0x02, 0x01}) == "Version");
	CHECK(requestRefusalOf({0x01, 0x01, 0x01, 0x00}) == "Overlong");
	CHECK(requestRefusalOf({0x01, 0x00, 0x01}) == "Op");
	CHECK(requestRefusalOf({0x01, 0x03, 0x01}) == "Op");
	CHECK(requestRefusalOf({0x01, 0x01, 0x07}) == "None");
	CHECK(requestRefusalOf({0x01, 0x01, 0x08}) == "LocalIndex");
	CHECK(requestRefusalOf({0x01, 0x02, 0xFF}) == "LocalIndex");

	CHECK(refusalRefusalOf(kRefusalBody) == "None");
	CHECK(refusalRefusalOf({}) == "Truncated");
	CHECK(refusalRefusalOf({0x01, 0x01, 0x03}) == "Truncated");
	CHECK(refusalRefusalOf({0x02, 0x01, 0x03, 0x05}) == "Version");
	CHECK(refusalRefusalOf({0x01, 0x01, 0x03, 0x05, 0x00}) == "Overlong");
	CHECK(refusalRefusalOf({0x01, 0x00, 0x03, 0x05}) == "Op");
	CHECK(refusalRefusalOf({0x01, 0x01, 0x08, 0x05}) == "LocalIndex");
	CHECK(refusalRefusalOf({0x01, 0x01, 0x03, 0x00}) == "Reason");
	CHECK(refusalRefusalOf({0x01, 0x01, 0x03, 0x07}) == "Reason");
	CHECK(refusalRefusalOf({0x01, 0x01, 0x03, 0x09}) == "Reason");
	CHECK(refusalRefusalOf({0x01, 0x02, 0x00, 0x08}) == "None");

	const DecodedLocalPlayerRefusal refused = localPlayerCodec::decodeRefusal(bytesOf({0x01, 0x02, 0x03, 0x07}));
	CHECK(refused.refusal == LocalPlayerDecodeRefusal::Reason);
	CHECK(refused.op == LocalPlayerOp::Join);
	CHECK(refused.localIndex == 0u);
}

TEST_CASE("SimNetLocalPlayers.EveryProperPrefixOfEveryGoldenVectorIsTruncated", "[NetTransport][SimNetLocalPlayers]")
{
	size_t prefixes = 0u;
	for (const auto& [request, golden] : {std::pair{true, kJoinBody}, std::pair{true, kLeaveBody}, std::pair{false, kRefusalBody}})
	{
		for (size_t length = 0u; length < golden.size(); ++length)
		{
			CAPTURE(golden, length);
			const std::string zeroGuard = guardedRefusalOf(request, golden, length, 0x00u);
			const std::string fullGuard = guardedRefusalOf(request, golden, length, 0xFFu);
			CHECK(zeroGuard == "Truncated");
			CHECK(fullGuard == "Truncated");
			++prefixes;
		}
	}
	CHECK(prefixes == 3u + 3u + 4u);
}

TEST_CASE("SimNetLocalPlayers.AnEncodedMessageAlwaysDecodesAndTheEncodersRefuseWhatTheDecodersRefuse", "[NetTransport][SimNetLocalPlayers]")
{
	size_t requests = 0u;
	for (int op = 0; op <= 0xFF; ++op)
	{
		for (int index = 0; index <= 0xFF; ++index)
		{
			const LocalPlayerMessage encoded = localPlayerCodec::encodeRequest(static_cast<LocalPlayerOp>(op), static_cast<uint8_t>(index));
			const DecodedLocalPlayerRequest decoded =
				localPlayerCodec::decodeRequest(bytesOf({0x01, static_cast<uint8_t>(op), static_cast<uint8_t>(index)}));
			const bool valid = decoded.refusal == LocalPlayerDecodeRefusal::None;
			if (encoded.empty() == valid)
				FAIL_CHECK("request op " << op << " index " << index << ": encoder and decoder disagree");
			if (valid)
			{
				const DecodedLocalPlayerRequest again = localPlayerCodec::decodeRequest(encoded.view());
				if (again.refusal != LocalPlayerDecodeRefusal::None || static_cast<int>(again.op) != op || again.localIndex != index)
					FAIL_CHECK("request op " << op << " index " << index << " does not round-trip");
				++requests;
			}
		}
	}
	CHECK(requests == 2u * 8u);

	size_t refusals = 0u;
	for (int op = 0; op <= 3; ++op)
	{
		for (int index = 0; index <= 9; ++index)
		{
			for (int reason = 0; reason <= 0xFF; ++reason)
			{
				const LocalPlayerMessage encoded = localPlayerCodec::encodeRefusal(
					static_cast<LocalPlayerOp>(op), static_cast<uint8_t>(index), static_cast<LocalPlayerRefusal>(reason));
				const DecodedLocalPlayerRefusal decoded = localPlayerCodec::decodeRefusal(bytesOf(
					{0x01, static_cast<uint8_t>(op), static_cast<uint8_t>(index), static_cast<uint8_t>(reason)}));
				const bool valid = decoded.refusal == LocalPlayerDecodeRefusal::None;
				if (encoded.empty() == valid)
					FAIL_CHECK("refusal op " << op << " index " << index << " reason " << reason << ": encoder and decoder disagree");
				if (valid)
				{
					const DecodedLocalPlayerRefusal again = localPlayerCodec::decodeRefusal(encoded.view());
					if (again.refusal != LocalPlayerDecodeRefusal::None || static_cast<int>(again.reason) != reason)
						FAIL_CHECK("refusal op " << op << " index " << index << " reason " << reason << " does not round-trip");
					++refusals;
				}
			}
		}
	}
	CHECK(refusals == 2u * 8u * 7u);
}

TEST_CASE("SimNetLocalPlayers.TheSevenRefusalReasonsHaveTheirWireValuesAndNames", "[NetTransport][SimNetLocalPlayers]")
{
	struct Reason
	{
		uint8_t value;
		const char* name;
	};
	const std::array<Reason, 7> reasons = {{
		{1u, "NotSupported"},
		{2u, "IndexOutOfRange"},
		{3u, "AlreadySeated"},
		{4u, "NotSeated"},
		{5u, "SessionFull"},
		{6u, "PrimaryStays"},
		{8u, "SpawnFailed"},
	}};
	for (const Reason& reason : reasons)
	{
		CAPTURE(reason.name);
		const DecodedLocalPlayerRefusal decoded = localPlayerCodec::decodeRefusal(bytesOf({0x01, 0x02, 0x01, reason.value}));
		REQUIRE(decoded.refusal == LocalPlayerDecodeRefusal::None);
		CHECK(std::string(ogsimnet::localPlayerRefusalName(decoded.reason)) == reason.name);
	}
	CHECK(std::string(ogsimnet::localPlayerRefusalName(static_cast<LocalPlayerRefusal>(7u))) == "Unknown");
	CHECK(std::string(ogsimnet::localPlayerOpName(LocalPlayerOp::Join)) == "Join");
	CHECK(std::string(ogsimnet::localPlayerOpName(LocalPlayerOp::Leave)) == "Leave");
}
