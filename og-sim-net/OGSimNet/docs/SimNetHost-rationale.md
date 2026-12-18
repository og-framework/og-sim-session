<!-- SPDX-License-Identifier: MPL-2.0 -->
# `SimNetHost.h` — rationale

`SimNetHost.h` names the services a sim session needs from the program that runs it: a clock, an RTT reading, the server
tick, a log, and the latency-budget stamps. The server session (`SimNetServer.h`) takes a `SimNetServerHost`; the client
session takes a `SimNetClientHost`. In the game, P5's UE host implements them; in the tests, a fake does.

**If this file and `SimNetHost.h` disagree, the header is authoritative and this file is stale.**

---

## §1 Why a concept and not an interface

og-sim-net is engine-free and header-only. The sessions are templates over their host, so a call to a host service is a
direct call the compiler can inline, and a missing or mistyped service is a compile error at the session, not a runtime
failure. The header carries a reference shape of each host, declared and never defined, and `static_assert`s that it
satisfies its concept; this is the `TickDriverConcepts.h` pattern of og-simulation.

Every requirement is an exact return type (`std::same_as`), so a host cannot return a narrower type by accident. One
`static_assert` shows it for the RTT: a host whose `rttMs` returns `float` is not a `SimNetServerHost`.

## §2 `SimNetServerHost`

| service | what the server session uses it for |
|---|---|
| `nowSeconds() → double` | the `[SimNet.Window]` period (10 s of this clock) |
| `rttMs(conn) → double` | the RTT sample for each character bundle from `conn`, in milliseconds. A negative value means "no reading yet", which the coordinator never samples. Ph3 kept the engine's ping as the source; since og-session-runtime task 39 the session's host reads og-net's smoothed RTT (`SimNetServerHost-rationale.md` §6) |
| `receptionTick() → int32_t` | the server tick passed with each RTT sample, the value today's input path reads from the server clock (`getServerReceptionTick`) |
| `log(const char*)` | every line the session and the objects it owns emit: the coordinator's, the stagers' `[RelayFlush]`, `[Roster.InputRefused]` and `[SimNet.Window]`. A leading `[Warning]` or `[Verbose]` is the og-simulation severity convention; the host routes by tag |
| `stampServerReceived(simId, captureTick, recvSeconds)` | once per slot of every accepted bundle, before the coordinator sees it. `recvSeconds` is og-net's receive time for the whole message, for the host's NetReceived point |
| `stampHanded(simId, captureTick)` | once per entry of every relay ring the session sends, when it sends it |

The RTT stays a `double` end to end: the coordinator smooths it as a `double`, and narrowing it changes tier transitions.

## §3 `SimNetClientHost`

The client session's services. The server session does not use them; they are named here so both sessions share one
header.

| service | meaning |
|---|---|
| `nowSeconds() → double` | the host clock |
| `serverRttSeconds() → double` | the RTT to the server, in seconds, passed with each clock sample |
| `onTimingInfo(tick, rttSeconds)` | a server clock sample was received |
| `onRelayFloor(floor, replayed)` | the relay floor arrived, or was replayed to a listener bound after it arrived |
| `onConnectionTier(old, new, replayed)` | this connection's tier changed, or was replayed |
| `onRosterAdded(simId)`, `onRosterRemoved(simId)` | the roster mirror gained or lost a character |
| `onWireMismatch(received, expected)` | a correction carried another correction version than this build's |
| `log(const char*)` | as on the server |
| `stampClientReceived(stream, simId, tick, recvSeconds)` | the ClientReceived stamp: `SimNetStream::Input` for a relay ring's entries, `SimNetStream::State` for a correction |

`SimNetStream` is the session's own two-value enum, so the header names no type of og-simulation's latency probe.

## §4 The optional delivery hook, `noteDelivered`

| service | meaning |
|---|---|
| `noteDelivered(lane, recvSeconds)` | optional, on either host: one message record was drained, on `lane`, received by og-net at `recvSeconds`. Called once per `Message` record, before the session decodes it, and never for a connection event |

- **`SimNetDeliveryHook<H>`** is true when a host has it, with exactly that call shape and a `void` result. Each session calls it
  under `if constexpr`, so a host without it compiles unchanged and pays nothing.
- **An optional member fails silently when it is misspelled**, so the header also checks the other direction.
  `SimNetHostHasNoDeliveryMember<H>` is true when `H` has no member named `noteDelivered` of any kind or access: it derives a
  probe from `H` and a struct with one `int noteDelivered`, and takes `&Probe<H>::noteDelivered`, which is ambiguous, and so
  ill-formed, exactly when `H` has such a member too. `SimNetDeliveryHookWellFormed<H>` is "has the hook, or has no member of
  that name", and each session `static_assert`s it for its host. So a host whose `noteDelivered` takes other arguments (for
  example og-net's endpoint shape, which also takes the current time), returns a value, or is private, does not compile
  instead of never being called.
- The probe derives from `H`, so a host class must not be `final`.
- **Self-check:** reference hosts with the hook satisfy their role's concept and the hook; the plain reference hosts are well
  formed without it; a host with a three-argument `noteDelivered`, and one with a private `noteDelivered`, are not well formed.

## §4a The optional unregistering hook, `onLifecycleUnregistering`

| service | meaning |
|---|---|
| `onLifecycleUnregistering(simId)` | optional, on either host: a character the session registered through its lifecycle queue is about to leave the simulation. Called by the session's `unregisterLifecycle`, on the drain's thread, **before** the facade (`unregisterSimulatable`) runs, so the character is still in storage |

- **Why it exists.** A game's systems may keep per-character ids: the brawler's hit routing maps each character's root body
  to its id. They forget the character in the systems executor's unregister notify, and a system whose unregister hook reads
  the leaving character needs it still in storage, so the notify runs before the facade. The session's own unregistrations can
  notify first (the host does it before it enqueues), but a roster `Remove` reaches the facade inside the session, with no host
  code before it. Without the hook such a removal leaves the systems with the stale id: a later hit report naming the character's
  root body reaches routing's `at()` (`BrawlerHitRoutingSystem.h:94`), whose read is `SimulationObjectStorage::get`'s `OG_CHECK`
  "id not found" (`StorageView.h:112`, `SimulationObjectStorage.h:60`), or, once the id is reused, the wrong character [derived;
  not run]. When task P5-19 added the hook (og-input-latency task P5-17's finding F1) routing held pointers into the storage and
  its unregister read the character (`view.get(id)`), so the removal left the systems pointing at freed storage. Since
  og-brawler-feature-separation task P4a (2026-12-12) no brawler unregister hook reads the storage, so that read's implicit
  presence check on a misordered notify is gone, and nothing replaces it.
- **When it is called.** In `SimNetClient::unregisterLifecycle` (a roster `Remove` or a queued unregister of a queue-registered
  character) and in `SimNetServer::unregisterLifecycle` (`removeCharacter` or a queued unregister of one). A character the queue
  never registered (a host that adds its characters itself, as the tests do) does not reach it: `unregisterLifecycle` returns before the call.
- **Shape and checks.** The same pattern as `noteDelivered` (§4): `SimNetLifecycleUnregisteringHook<H>` is the call shape
  `onLifecycleUnregistering(uint8_t) -> void`, called under `if constexpr`; `SimNetHostHasNoUnregisteringMember<H>` is the name
  probe (a second `Names` struct, so the two probes stay independent); `SimNetLifecycleUnregisteringHookWellFormed<H>` is "has the
  hook, or has no member of that name", and both sessions `static_assert` it. A host whose member returns a value, or is private,
  does not compile.
- **Self-check:** reference hosts with the hook satisfy their role's concept and the hook; the plain reference hosts are well
  formed without it; a host whose `onLifecycleUnregistering` returns `bool`, and one with a private one, are not well formed.

## §4b The optional SimClock sample hook, `onClockSample`

| service | meaning |
|---|---|
| `onClockSample(const SimClockRttSample&)` | optional, client host only: one SimClock ping/pong measured by `SimNetClockClient` (`SimNetClock.h`), as og-simulation's `SimClockRttSample` (`NetworkTimeEstimator.h`: the RTT, theta, the four stamps, the server tick and its age), was drained. Called by the client session on the drain's thread, ahead of the envelope decode, once per clockSample record, in drain order, while its listener is bound; while it is unbound the session holds the newest and calls the hook with it just before the first clock tick after the bind (`SimNetClient-rationale.md` §19) |

- **Why it exists.** The clock client turns each pong into a clockSample record and pushes it into the inbox on og-net's
  servicing thread (`SimNetClock-rationale.md` §6, §7). The record's version byte is one no envelope carries, so before this hook
  the client session's decode refused it and counted it as a `badDecode`, and a host that wanted the samples had to drain the
  records out of the inbox first (og-input-latency task P2-20's finding F1). The hook is the drain's own door for them: the host
  hands the sample to its clock's estimator on the thread that already writes the estimator (`onTimingInfo`'s), so no new
  thread crossing (og-input-latency task P3-10). The sample is the estimator's own type, so the host passes it through: until
  og-session-runtime task 20 it was og-sim-net's `SimNetClock` sample type, which the Unreal session copied field by field.
- **Shape and checks.** The same pattern as `noteDelivered` (§4) and `onLifecycleUnregistering` (§4a):
  `SimNetClockRttSampleHook<H>` is the call shape `onClockSample(const SimClockRttSample&) -> void`, called under
  `if constexpr`; `SimNetHostHasNoClockSampleMember<H>` is the name probe (its own `Names` struct);
  `SimNetClockRttSampleHookWellFormed<H>` is "has the hook, or has no member of that name", and the client session
  `static_assert`s it. This header names `SimClockRttSample` (global namespace, og-simulation) by a forward declaration only, so
  it stays free of the estimator's includes; a reference parameter of an incomplete type is enough for the concept.
- **Without the hook** a host compiles unchanged: the session still reads the record ahead of the decode and drops it, counted
  (`SimNetClientStats::clockSamples` and `clockSamplesUnheard`), never as a `badDecode`. The server session has no such record:
  the server's clock answers pings on the servicing thread and pushes nothing for its session.
- **Self-check:** a client host with the hook is still a client host, has the hook, and the probe sees it; the plain reference
  client host is well formed without it; a host whose `onClockSample` takes a second argument, and one with a private one, are
  not well formed.

## §4c The optional local-player refusal hook, `onLocalPlayerRefused` (og-brawler-bevy task 50)

| service | meaning |
|---|---|
| `onLocalPlayerRefused(LocalPlayerOp, uint8_t localIndex, LocalPlayerRefusal)` | optional, client host only: the server refused this client's request to seat (Join) or free (Leave) that local index, for that reason (`SimNetLocalPlayers-rationale.md` §3). Called by the client session on the drain's thread, once per well-formed `LocalPlayerRefusal` message, in drain order (`SimNetClient-rationale.md` §20) |

- **Why it exists.** A refusal is the only answer a request can get besides the roster Add or Remove it asked for. A client
  that never heard it would wait for that Add forever. og-sim-net's link stores it for the engine's frame thread
  (`SimNetLink-rationale.md` §11).
- **Shape and checks.** The pattern of §4b: `SimNetLocalPlayerRefusedHook<H>` is the call shape, called under `if constexpr`;
  `SimNetHostHasNoLocalPlayerRefusedMember<H>` is the name probe (its own `LocalPlayerRefusedNames` struct);
  `SimNetLocalPlayerRefusedHookWellFormed<H>` is "has the hook, or has no member of that name", and the client session
  `static_assert`s it. The header names the two enums by opaque declarations (`enum class LocalPlayerOp : uint8_t;`), so it stays
  free of `SimNetLocalPlayers.h`'s includes; an opaque enum with its underlying type is a complete type, and a declaration with
  another underlying type would not compile against the definition.
- **Without the hook** a host compiles unchanged: the session counts each refusal it drains as
  `SimNetClientStats::localPlayerRefusalsDropped`, never as a `badDecode`. The server session has no such message.
- **Self-check:** a client host with the hook is still a client host, has the hook, and the probe sees it; the plain reference
  client and server hosts are well formed without it; a host whose `onLocalPlayerRefused` takes two arguments, one whose hook
  returns `bool`, and one with a private hook are not well formed.

## §4d The optional stored-correction hook, `onCorrectionStored` (og-brawler-bevy task 76a)

| service | meaning |
|---|---|
| `onCorrectionStored(uint8_t simId, const CorrectionStateBuffer& buffer)` | optional, client host only: the client session has just stored this correction for `simId` in its channel, and `buffer` is the stored buffer. Called by the client session on the drain's thread, last in `onCorrection`: after the wire checks, the arrival channel, the stale filter and a successful `storeCorrection` (`SimNetClient-rationale.md` §7, step 7, and §21) |

- **Why it exists.** A client can start a new character at the authority's state from the correction it already receives,
  without a wire change. og-sim-net's link host uses the hook to hold each listed, unregistered character's newest correction
  for the frame thread (`SimNetLink-rationale.md` §12); og-sim-host's Std host starts a character from it
  (og-brawler-bevy task 76b).
- **Shape and checks.** The pattern of §4b: `SimNetCorrectionStoredHook<H>` is the call shape
  `onCorrectionStored(uint8_t, const CorrectionStateBuffer&) -> void`, called under `if constexpr`;
  `SimNetHostHasNoCorrectionStoredMember<H>` is the name probe (its own `CorrectionStoredNames` struct);
  `SimNetCorrectionStoredHookWellFormed<H>` is "has the hook, or has no member of that name", and the client session
  `static_assert`s it. The header names `CorrectionStateBuffer` (global namespace, og-simulation) by a forward declaration only,
  as it does `SimClockRttSample`.
- **The buffer is read through the channel's const accessor** (`std::as_const(*target)`): the mutable
  `getSyncedCorrectionStateBuffer()` marks the channel dirty (`SimNetChannel-guards.md` G-01). So the hook leaves the channel's
  `isDirty()` as it was (`SimNetClient-guards.md` G-15).
- **The link's client host has it.** `SimNetLinkClientHost::onCorrectionStored` returns while no session is attached, and
  otherwise hands the buffer to the bindings' `holdFirstState`, which does nothing (one atomic load) until
  `enableFirstStateHold` was called. Unreal's client host is that link host and never enables the hold. Because the hook is
  optional for the session, `SimNetLink`'s constructor also `static_assert`s `SimNetCorrectionStoredHook<ClientHost>`: a link
  host that lost the hook would compile and silently never hold.
- **Without the hook** a host compiles unchanged and the session stores each correction as before. The server session has no
  such call.
- **Self-check:** a client host with the hook is still a client host, has the hook, and the probe sees it; the plain reference
  client and server hosts are well formed without it; a host whose hook takes a mutable buffer, one whose hook returns `bool`,
  and one with a private hook are not well formed.

## §5 Tests

The reference shapes are the header's self-check. `SimNetServerTest.cpp` instantiates the server session with a fake host
that records every stamp and line, and with a host that records `noteDelivered`; `SimNetClientTest.cpp` does the same for the
client session. `SimNetLifecycleUnregisteringHookTest.cpp` gives both sessions a host with `onLifecycleUnregistering` that records whether the
character is still in storage at the call (§4a). The route test (`[SimNetClockRoute]`) drives a real `SimNetClockClient` ping and pong
into a client session with and without `onClockSample`, and the hold test (`[SimNetClockHold]`) the hold while the listener is
unbound (§4b; `SimNetClient-rationale.md` §15, §19). `SimNetClientTest.cpp` drives a refusal into a client session with and
without `onLocalPlayerRefused` (§4c; `SimNetClient-rationale.md` §20). Its scripted client host has `onCorrectionStored`, and
`SimNetClient.AStoredCorrectionReachesTheHookAfterTheStaleFilterAndLeavesTheChannelClean` checks the calls, the stored bytes
and the clean channel (§4d); `SimNetFirstStateHoldTest.cpp` covers the link host's hold (`SimNetLink-rationale.md` §12).
