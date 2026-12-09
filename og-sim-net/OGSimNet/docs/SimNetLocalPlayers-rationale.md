<!-- SPDX-License-Identifier: MPL-2.0 -->
# `SimNetLocalPlayers.h` — rationale

The narrative behind `OGSimNet/SimNetLocalPlayers.h`: the bodies of the two local-player messages, a client's request to
seat or free one of its local players and a server's refusal of such a request, with their `constexpr` codec. The header
keeps its licence, its docs pointer and its code; everything that explains it lives here.

**If this file and `SimNetLocalPlayers.h` disagree, the header is authoritative and this file is stale.** Fix this file; do
not soften the header to match it.

The header states no prohibition, so there is no guards file: each rule a wrong edit could break is a `static_assert` (§7).

**Provenance.** Written with the header by og-brawler-bevy task 49 (2026-11-30), the first of that initiative's local
co-op tasks, as a codec only. Task 50 (2026-11-30) added the server's ordered event and the client's refusal notice (§9), and
the code that sends and handles both messages: `SimNetServer-rationale.md` §17, `SimNetClient-rationale.md` §20 and
`SimNetLink-rationale.md` §11.

---

## §1 What the messages are for

A client with several players on one machine (local co-op) has one og-net connection. Its first player is seated when it
connects; every other player is a **local player** of that connection, numbered by its **local index**. Joining one mid-session
and removing one again need a word from the client to its server, and an answer when the server says no:

| kind | value | lane | direction | body |
|---|---|---|---|---|
| `LocalPlayerRequest` | 11 | `Control` | client to server | `version │ op │ localIndex` |
| `LocalPlayerRefusal` | 12 | `Control` | server to client | `version │ op │ localIndex │ reason` |

- The two kinds and their routes are og-simulation's envelope (`SimEnvelope.h`, `SimEnvelope-rationale.md` §3 and §11); the
  bodies are this header's. `LocalPlayerRequest` is the only kind a client sends on `Control`.
- **There is no success message.** A granted Join is the roster Add of a character whose entry carries that local index, in
  the owner's view; a granted Leave is that character's roster Remove (`SimNetRoster-rationale.md`). The server answers a
  request only when it refuses it.
- **There is no request id:** a connection has at most one seat per local index, so the op and the index name the request,
  and a refusal repeats both.
- A header `static_assert` checks that the envelope gives the request the `Control` lane upward and the refusal the `Control`
  lane downward, and that it decodes both kinds, so a route moved in `SimEnvelope.h` fails this header's build.

## §2 The layout

```
request  (3 B): version:u8 (= kLocalPlayerWireVersion = 1) │ op:u8 │ localIndex:u8
refusal  (4 B): version:u8 (= 1)                            │ op:u8 │ localIndex:u8 │ reason:u8
```

- **`version`** comes first, as in the roster's body: a body of another layout is refused by name (`Version`) and never
  misread. A change to either body bumps `kLocalPlayerWireVersion`, and with it the wire token (§6).
- **`op`** is `LocalPlayerOp`: 1 Join, 2 Leave.
- **`localIndex`** is 0 to `kLocalPlayerMaxIndex` (7). It is a roster local index: a granted Join is the roster Add of that
  index, so the bound equals `kRosterMaxLocalIndex`, and a `static_assert` keeps the two equal.
- **`reason`** is `LocalPlayerRefusal` (§3).
- **In its envelope** a request is 5 B and a refusal 6 B (a `static_assert` checks both, and that both fit one `SimInbox`
  record). They are sent only when a player joins or leaves; nothing goes per tick.
- **The envelope checks the lengths too.** `simEnvelope::localPlayer` restates the version and both body lengths, so the
  envelope can refuse a cut or padded body of version 1 (`Truncated`, `Overlong`) without knowing og-sim-net; a header
  `static_assert` ties this header's constants to those. A body of another version passes the envelope, so this decoder
  refuses it with `Version`.

**The golden vectors**, reproduced byte for byte by `SimNetLocalPlayers.GoldenVectorsEncodeByteForByte`, decoded by
`SimNetLocalPlayers.GoldenVectorsDecode`, and carried in their envelopes by
`SimNetLocalPlayers.GoldenVectorsTravelInKinds11And12OnTheControlLane` (og-sim-net) and
`SimEnvelope.LocalPlayerGoldenVectorsTravelByteForByteInKinds11And12` (og-simulation-tests):

| message | body | envelope (version 2) |
|---|---|---|
| Join, local index 1 | `01 01 01` | `02 0B 01 01 01` |
| Leave, local index 2 | `01 02 02` | `02 0B 01 02 02` |
| refusal of a Join of local index 3: `SessionFull` | `01 01 03 05` | `02 0C 01 01 03 05` |

## §3 The values

`LocalPlayerOp` and `LocalPlayerRefusal` are the wire's bytes; a `static_assert` pins every value, so a reorder or an
insertion fails the build instead of re-labelling a peer's messages.

| value | `LocalPlayerRefusal` | the server's reason (its seat desk; og-brawler-bevy tasks 50 and 51) |
|---|---|---|
| 1 | `NotSupported` | the server runs no seat desk, for example an engine-driven server |
| 2 | `IndexOutOfRange` | the index is not below the server's per-connection cap |
| 3 | `AlreadySeated` | a Join of an index that already has a seat |
| 4 | `NotSeated` | a Leave of an index with no seat |
| 5 | `SessionFull` | every seat of the session is taken |
| 6 | `PrimaryStays` | a Leave of index 0 while the server seats index 0 itself |
| 8 | `SpawnFailed` | the host could not create the character |

- **7 is assigned to nothing.** The design gave it to a `Busy` reason for a request allowance, which was dropped with the rate
  limit (the user's ruling of 2026-11-29); og-net's default lane table already caps each connection's `Control` lane at 200
  messages a second (`kControlMessagesPerSecond`). The other values kept their numbers. A reason byte 7 is refused as `Reason`.
- **There is no "connection full" reason:** with indices limited to `0` … `cap − 1`, a full connection can only produce
  `AlreadySeated` or `IndexOutOfRange`.
- A `static_assert` counts the valid bytes: two ops, seven reasons, and neither 0 nor 7 among them.
- `localPlayerOpName`, `localPlayerRefusalName` and `localPlayerDecodeRefusalName` give each value its enumerator's name, for
  log lines; any other value reads `Unknown`.

## §4 The decoders

`localPlayerCodec::decodeRequest(bytes)` and `localPlayerCodec::decodeRefusal(bytes)` take a body (the envelope's decoded
body) and return the fields with a `LocalPlayerDecodeRefusal`:

| `LocalPlayerDecodeRefusal` | when |
|---|---|
| `None` | decoded; the fields are valid |
| `Truncated` | an empty body, or a body of version 1 shorter than its length |
| `Version` | the first byte is not `kLocalPlayerWireVersion` |
| `Overlong` | a body of version 1 longer than its length |
| `Op` | the op is neither 1 nor 2 |
| `LocalIndex` | the local index is above 7 |
| `Reason` | (refusal only) the reason is not one of §3's seven |

- **The order:** empty, version, length, op, index, reason. The first failure is the answer, so a body of another version is
  `Version` whatever its length.
- **A refused decode carries only its refusal;** its other fields keep their defaults (Join, index 0, `NotSupported`) and mean
  nothing.
- **What a receiver does with a refused body is its own;** nothing receives these messages yet.
- **Every read is checked against the span first.** `SimNetLocalPlayers.EveryProperPrefixOfEveryGoldenVectorIsTruncated`
  holds each cut body in a buffer filled with 0x00 in one run and 0xFF in the other: a decode that read past the cut would
  give two answers.

## §5 The encoders

`localPlayerCodec::encodeRequest(op, localIndex)` and `localPlayerCodec::encodeRefusal(op, localIndex, reason)` return a
`LocalPlayerMessage`: a 4-byte buffer and the length written.

- **An encoder writes nothing for a value its decoder would refuse** (an op, index or reason out of range): the message is empty
  (`size == 0`), and `simEnvelope::writeLocalPlayerRequest` and `writeLocalPlayerRefusal` write nothing for an empty body.
- So every message an encoder writes decodes to the same fields. `SimNetLocalPlayers.AnEncodedMessageAlwaysDecodesAndTheEncodersRefuseWhatTheDecodersRefuse`
  checks it for every op and index byte of a request, and for every reason byte of a refusal over four ops and ten indices.

## §6 The wire token

A peer of another local-player layout must be refused at login, not admitted into a session whose requests it misreads. So
the version joins og-sim-net's wire-token fragment (`SimNetVersion.h`, `OGSimNet-rationale.md` §7) as its third field,
`pl<kLocalPlayerWireVersion>`: `ro1.ck2.pl1`. Together with og-simulation's fragment (`r3.b3.e2`, the envelope's version
2 included) a game's token starts `r3.b3.e2.ro1.ck2.pl1`, 20 of the token's 32 characters; a game may add a fragment of
its own (until 2026-12-09 og-simulation's fragment began with `c15.` and the whole token was `c15.r3.b3.e2.ro1.ck2.pl1`,
24 characters).

## §7 The compiler's checks

All in the header; each message ends with the section it replaced.

- the op and reason values (§3);
- the version and both body lengths equal `simEnvelope::localPlayer`'s (§2);
- the index bound equals `kRosterMaxLocalIndex` (§2);
- the envelope's routes and body layouts for kinds 11 and 12 (§1);
- the message sizes, 5 B and 6 B, inside one `SimInbox` record (§2);
- two ops and seven reasons are valid bytes, and 0 and 7 are not (§3);
- a Join request becomes `JoinRequested` and a Leave `LeaveRequested` (§9).

## §8 The tests

`tests/SimNetLocalPlayersTest.cpp` (tag `[NetTransport][SimNetLocalPlayers]`, so og-simulation-tests' `[@og]` alias runs it):
the golden vectors (§2); every decoder refusal by its name (§4); every cut golden vector `Truncated`; the encoders against the
decoders (§5); the seven reasons' values and names.

**Seen failing before they were trusted** (og-brawler-bevy task 49):
- on a poisoned copy of the header, built and run: the reason check removed (the refusal-name case and the encoder case
  fail), local index 8 accepted (both fail), the request encoder without its range check (the encoder case fails);
- each `static_assert` of §7 on a scratch copy compiled by clang, with its own message: `SpawnFailed` renumbered 7, a reason
  byte 9 accepted, the index bound 8, the request body 4 B (here: the size assertion too; in `SimEnvelope.h`: the tie), and
  `LocalPlayerRequest` moved to the `SimInput` lane in `SimEnvelope.h`.

## §9 The server's event and the client's refusal notice (og-brawler-bevy task 50)

- **`LocalPlayerEvent {kind, conn, localIndex}`** is one entry of the server session's ordered stream
  (`SimNetServer-rationale.md` §17). `Kind` is `Attached` and `Detached` (a connection's attach and detach; `localIndex` is
  `kRosterNotLocal`, 255, because they name no seat) and `JoinRequested` and `LeaveRequested` (a well-formed request, with its
  index). `localPlayerRequestEventKind(op)` maps a request's op to its kind (a `static_assert` checks both), and
  `localPlayerEventKindName` names a kind for logs and test output. The struct compares with `==`.
- **`LocalPlayerRefused {op, localIndex, reason}`** is a decoded refusal as a client host stores it: the link's queue holds
  these (`SimNetLink-rationale.md` §11), and it compares with `==`.
- Neither is on the wire: the event never leaves the server, and the notice is the refusal's three fields after
  `decodeRefusal`.
