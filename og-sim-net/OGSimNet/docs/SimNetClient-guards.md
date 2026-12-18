<!-- SPDX-License-Identifier: MPL-2.0 -->
<!-- lint-external-ref: m_immediate -- the client's mode member, deleted by og-session-runtime task 13 (the server's by task 15); quoted in G-10's re-site note and retired G-06's entry -->
<!-- lint-external-ref: SimNetClientChannelTransport -- a RETIRED token -- og-input-latency task P5-1 renamed it SimNetBundleTransport and moved it to SimNetChannel.h; retired G-05 names it as it stood -->
<!-- lint-external-ref: SimNetClientChannelTransport::sendInputBundle -- a RETIRED member -- the site of retired G-05, kept as it stood; the live site is SimNetBundleTransport::sendInputBundle in SimNetChannel.h -->
# `SimNetClient.h` — guards

Every prohibition that governs a line of `SimNetClient.h`. Each entry has an **opaque, stable id**. In the header a single
line `// ⛔G-nn  docs/SimNetClient-guards.md` sits exactly where the forbidden edit would be typed.

**If this file and `SimNetClient.h` disagree, the header is authoritative and this file is stale.** Fix this file; do not
soften the header to match it.

⛔ **An id is never reused.** A guard that is deleted, or that becomes a compile-time check, is moved to §R and its number is
spent forever. A retired id may be **named** in prose; it may never again appear as a `⛔G-nn` **tag**.

⛔ **Nothing in this file is a rationale.** The narrative lives in `SimNetClient-rationale.md`. A guard is a prohibition plus
the consequence of ignoring it.

---

## G-01 — after a version mismatch, every correction is ignored

- **Site:** the `if (m_wireMismatch)` at the top of `onCorrection`.
- **Prohibition:** do not delete the check, do not move it below the version comparison or the channel lookup, and do not
  clear `m_wireMismatch` anywhere in the session.
- **Consequence:** a server whose correction layout differs from this build's would keep reaching the channels. A later
  correction that happens to carry this build's version byte would be injected with the other build's state bytes, and
  every mismatching one would call the host again, so the host's one Error line and toast would repeat on every correction.
- **What breaks if it moves:** `SimNetClient.AVersionMismatchFiresOneHostCallAndThenSilence` fails: a second
  `mismatch 10/9` host call, and corrections 22 and 24 delivered after the mismatch.

## G-02 — the stale filter runs before the log, the stamp and the store

- **Site:** the `if (!m_staleFilter.admit(message.simId, message.tick))` in `onCorrection`.
- **Prohibition:** do not delete the call, do not move it after the `[ReceiveCorrectionState]` line, the State stamp or
  `storeCorrection`, and do not replace it with a check of anything the channel or the correction cache holds.
- **Consequence:** og-net's SimState lane is plain unreliable and keeps no order between datagrams, so a correction older
  than one already injected would be injected after it, and reconciliation would rewind the character to the older state. A
  correction that reaches the session twice would be injected twice. Moved after the log or the stamp, a dropped correction would still print its line and
  stamp the latency budget as received.
- **What breaks if it moves:** `SimNetClient.NoCorrectionOlderThanOneAlreadyInjectedIsDeliveredUnderAScriptedReorder`
  fails (`{ 10, 12, 11, 12, 13, 9, 14 }` injected instead of `{ 10, 12, 13, 14 }`), and so does
  `SimNetClient.UnderTheEmulatorsDuplicateAndReorderNoOlderCorrectionIsInjected`. Moved after the log, the scripted case
  counts 8 `[ReceiveCorrectionState]` lines instead of 5.

## G-03 — a refused roster clears the transport's server connection

- **Site:** the `m_transport.setServerConnection(kInvalidSimConnection)` in `refuseRoster`.
- **Prohibition:** do not delete it, and do not make it wait for the host's disconnect.
- **Consequence:** the host disconnects after it reads `takeDisconnectRequest()`, which can be a frame later. Until then the
  client would keep sending input sets for characters whose roster it has refused, and the server would accept them as long
  as the connection is up.
- **What breaks if it moves:** `SimNetClient.ARevisionGapDisconnectsWithAReasonAndTheSessionFailsClosed` fails: the
  transport still names the server connection, and the frame's input set reaches the endpoint.

## G-04 — while refused, the session ignores every message

- **Site:** the `if (m_refused)` at the top of `onMessage`.
- **Prohibition:** do not delete the check, do not narrow it to the Control lane, and do not clear `m_refused` anywhere but on
  a new `Connected`.
- **Consequence:** after a refusal the mirror no longer matches the server's roster (P7's C-6: a roster is never partially
  applied, and the session stops trusting the stream). Rings and corrections that follow would still be routed by sim id into
  channels the server may already have removed or reassigned.
- **What breaks if it moves:** `SimNetClient.ARevisionGapDisconnectsWithAReasonAndTheSessionFailsClosed` fails: the ring and
  the correction sent after the gap are delivered (`{ r3@12, c3@12, c3@13 }`), and `ignoredWhileRefused` stays 0.

## G-07 — a ring is held only for a sim id the roster has never listed

- **Site:** the `if (m_everListed.test(simId) || …)` in `holdRing`.
- **Prohibition:** do not delete the `m_everListed` test, and do not drop the cap on the number of held rings.
- **Consequence:** a held ring waits for its character's channel. A server never reuses a sim id, so a ring for a character
  the roster has removed would wait forever, and once `kRosterMaxEntries` such rings are held, the rings of characters that are
  still to be added are dropped. Without the cap, a server could make the client hold a ring for every sim id.
- **What breaks if it moves:** `SimNetClient.TheRosterCreatesChannelsBeforeTheHostEventAndDestroysThemAfterIt` fails: one
  held ring and one `unknownSim` where none and two are expected.

## G-08 — the return after the duplicate-channel check

- **Site:** the `if (m_channels.find(simId) != m_channels.end())` in `onRosterAdded`, right after its `OG_CHECK`.
- **Prohibition:** do not delete the return.
- **Consequence:** it runs only where `OG_CHECK` is compiled out. Without it, a second channel for the sim id would be built and
  destroyed at once by `emplace`, which keeps the existing entry, and the held ring would then be stored through a reference
  to the destroyed channel: a use after free.
- **What breaks if it moves:** nothing in a checked build, where the `OG_CHECK` stops first. The case that reaches it is the
  poison arm that keeps a removed channel (rationale §12).

## G-09 — `onClock` only latches the tick; the drain delivers the newest one

- **Site:** the `m_pendingClock = tick;` in `onClock`.
- **Prohibition:** do not call `onTimingInfo` from `onClock`, and do not deliver more than one clock tick per drain.
- **Consequence:** every clock message queued since the last drain becomes its own RTT sample and authority tick. At a join
  that is 10 to 17 samples in one frame, all with the same RTT reading (og-input-latency's Ph3 gate run, task P5-25),
  so one reading fills the estimator's sample count with that many samples (the clock's re-centre window,
  `TimeConfig::recentreSettleSamples`, counted them and filled that many samples early until og-input-latency P3-11; it
  counts the clock's advances since).
- **What breaks if it moves:** `SimNetClient.QueuedClockTicksReachTheHostAsTheNewestOnePerDrain` fails at
  `REQUIRE(s.host.timing.size() == 1u)` with `16 == 1`: one host call per queued tick where one is expected.

---

## G-10 — `bindListener` and `unbindListener` only post a request

- **Site:** the `m_listenerRequest.store(ListenerRequest::Bind, …)` in `bindListener`.
- **Prohibition:** do not apply the bind (the floor and tier replay) or the unbind in the caller's call, and do not drop the
  request so that the next drain never applies it.
- **Consequence:** the drain runs on the step's thread and writes the latched floor and tier and reads the bound flag there. A
  bind applied in the caller's call runs the replay on the binding thread, which need not be the drain's: the host's
  tier-delay and floor writes would then run on that thread while a step task drains, which is the crossing the step-start
  drain removes, and the plain latches race.
- **What breaks if it moves:** `SimNetClientImmediate.InImmediateModeTheNextDrainAppliesTheListenerBind` fails at its first
  `CHECK(host.calls.empty())` after `bindListener()`, and
  `SimNetClientImmediate.EveryRelayStoreCorrectionCacheAndEstimatorWriteRunsOnAStepTaskNeverOnTheGameThread` counts the floor
  and tier replays on the test's main thread, the binding thread.
- **Re-sited** by og-session-runtime task 13 (2026-11-24): the site was the `if (m_immediate)` in `bindListener`; its other
  arm, a frame-locked session's bind applied at once, went with the frame-locked client, so the post is the whole member.

---

## G-11 — the drain applies the lifecycle queue before it reads any record

- **Site:** the `m_lifecycle.applyPending();` at the top of `drain()`.
- **Prohibition:** do not move the apply after the inbox's drain, and do not apply the queue from anywhere but `drain()`.
- **Consequence:** a correction that arrives in the same drain as its character's registration reaches the channel before
  NetSync has bound its callbacks there: it is stored in the channel and never injected, so the first correction after a join is
  lost (a relay ring is read again at bind, a correction is not). Applied from another member, the facades run on that caller's
  thread, which need not be the drain's, while a step reads the containers they write: the crossing the queue closes (og-sim
  `ThreadingCrossings.md` row 11).
- **What breaks if it moves:** `SimNetLifecycleQueue.ARegisterThenTheFirstArrivalInTheSameDrainReachesTheRegisteredCharacter`
  fails at `CHECK( rig.landings() == 1u )` with `0 == 1`.

---

## G-12 — a roster Remove unregisters a queue-registered character before anything else

- **Site:** the `if (unregisterLifecycle(simId))` in `onRosterRemoved`.
- **Prohibition:** do not delete it, and do not move it below the host's `onRosterRemoved` call or the channel's erase.
- **Consequence:** the channel is the character's owner in NetSync: the sender map holds a pointer to it and the arrival
  callbacks are bound on it. Without the unregister the channel is destroyed with the roster entry while NetSync still holds
  it, so the next send walks a destroyed owner, and the storage, the cache and the resolver's containers keep a character no
  roster lists. Below the host's call, the host is told of a removal while the character is still registered.
- **What breaks if it moves:** `SimNetLifecycleQueue.AnUnregisterThenALateArrivalIsACountedUnknownSimId`, its section "the
  roster removes the character before the unregister is applied", fails at `CHECK_FALSE( *storageHadItAtTheHostEvent )`,
  `CHECK( rig.fullyGone(kRemote) )`, `removalUnregisters == 1u` and `unregistersIgnored == 1u`.

---

## G-13 — the host hears of a queue-registered character's unregister before the facade runs

- **Site:** the `if constexpr (SimNetLifecycleUnregisteringHook<HostT>)` in `unregisterLifecycle`.
- **Prohibition:** do not delete the call, and do not move it below `m_unregisterLifecycle(*this, simId)`.
- **Consequence:** the host's game systems keep per-character ids (the brawler's hit routing maps each character's root body
  to its id). The host's answer, the systems executor's unregister notify, is where they forget the character, and a system
  whose unregister hook reads the leaving character needs it still in storage; below the facade the storage entry is already
  destroyed. Without the call nothing tells the systems at all for a roster Remove, so they keep the stale id: a later hit
  report naming the character's root body reaches routing's `at()` (`BrawlerHitRoutingSystem.h:94`), whose read is
  `SimulationObjectStorage::get`'s `OG_CHECK` "id not found" (`StorageView.h:112`, `SimulationObjectStorage.h:60`), or, once the
  id is reused, the wrong character [derived; not run]. The session's own unregistrations notify on their own, so only the
  Remove path shows the loss. Until og-brawler-feature-separation task P4a (2026-12-12) routing held the character's
  `SimulatableBrawler` and its unregister read the character (`view.get(id)`), so the systems kept pointing at freed storage;
  that read was also an implicit presence check on a misordered notify, and nothing replaces it: since P4a no brawler unregister
  hook reads the storage.
- **What breaks if it moves:** `SimNetLifecycleUnregisteringHook.TheClientHookRunsBeforeTheFacadeWhileTheCharacterIsInStorage`,
  sections "a roster Remove of a queue-registered character" and "a queued unregister", fail at
  `REQUIRE( rig.host.calls.size() == 1u )` (deleted) or `CHECK( rig.host.calls[0].inStorage )` (moved below the facade).

---

## G-14 — the held SimClock sample is fed at the first tick after the bind, ahead of that tick

- **Site:** the `const std::optional<SimClockRttSample> held = feedHeldClockSample();` in `deliverNewestClock`.
- **Prohibition:** do not move the feed below `m_host.onTimingInfo(*tick, roundTripSeconds)`, do not drop it, and do not
  feed the held sample in `applyBind` (the bind) instead or as well.
- **Consequence:** the held sample is the client's only SimClock reading from before its world. Fed after the first authority
  tick, or never, the tick reaches the estimator unseeded: the join's hard resync lands on the floor target and a second
  resync follows when the reading arrives (` cause=firstRtt`, og-input-latency P3-11). Fed at the bind, it reaches the
  estimator before the Unreal session applies its latency knobs, so the estimator's one-way switch of its RTT source follows
  the compiled default and an ini `ClockRttSource=Engine` arm has already switched (rationale §19).
- **What breaks if it moves:** below the tick (seen failing, og-session-runtime task 20):
  `ClockSampleLatch.TheNewestUnboundSampleIsHeldAndSeedsTheEstimatorBeforeTheFirstAuthorityTick` fails at "the first event is
  the newest unbound sample (71 ms, not 87 ms)" and "the first authority tick follows the sample", and
  `ClockSampleLatch.TheSessionsHoldMatchesTheUELatchItReplacedOnScriptedJoins` at `REQUIRE( sameEvent(...) )`. Fed at the bind
  as well (seen failing, same task): the seed case at `REQUIRE( rig.host.lines.size() == 1u )` with `0 == 1`,
  `ClockSampleLatch.ABoundSampleSupersedesTheHeldOne` at `REQUIRE( session.events.size() == 2u )` with `3 == 2`, and the
  transcription at its event count.

---

## G-15 — the stored-correction hook runs after the stale filter and the store, through the const accessor

- **Site:** the `m_host.onCorrectionStored(message.simId, std::as_const(*target).getSyncedCorrectionStateBuffer());` in
  `onCorrection`, inside its `if constexpr (SimNetCorrectionStoredHook<HostT>)`.
- **Prohibition:** do not call the channel's mutable `getSyncedCorrectionStateBuffer()` here (do not drop the
  `std::as_const`), and do not move the call above `storeCorrection` and its `correctionsStored` count, the stale filter
  (G-02), the arrival channel or the version checks (G-01).
- **Consequence:** the mutable accessor marks the channel dirty (`SimNetChannel-guards.md` G-01), the flag a publishing
  server's flush reads. The call runs for every stored correction on every client whose host has the hook, whether or not
  the host's hold is enabled; Unreal's client host is og-sim-net's `SimNetLinkClientHost`, which has it. So every Unreal
  client channel would turn dirty, where today it never does. Above the store, the host is handed the channel's previous
  buffer instead of the one just stored; above the stale filter, the arrival channel or the version checks, it is also
  handed corrections the session drops (stale, duplicate, for a sim id with no channel, or after a version mismatch). The
  link's held first state (`SimNetLink-rationale.md` §12) could then hold a state older than one already injected.
- **What breaks if it moves:** `SimNetClient.AStoredCorrectionReachesTheHookAfterTheStaleFilterAndLeavesTheChannelClean`
  fails: with the mutable accessor at `CHECK_FALSE( channel->isDirty() )`; moved above the stale filter at
  `CHECK( s.host.storedCorrections == Stored{{kSimA, 20u}} )` (both seen failing, og-brawler-bevy task 76a).

Added by og-brawler-bevy task 76a.

---

## §R Retired ids

### G-05 — RETIRED by og-input-latency task P5-1 (2026-11-17): moved to `SimNetChannel-guards.md` G-05

The empty-bundle drop left `SimNetClient.h` with its class: `SimNetClientChannelTransport` became the role-neutral
`SimNetBundleTransport` in `SimNetChannel.h`, which both sessions' channels hold. The prohibition is unchanged and lives in
`SimNetChannel-guards.md` as G-05. The entry as it stood here:

- **Site:** the `if (bundle.empty())` in `SimNetClientChannelTransport::sendInputBundle`.
- **Prohibition:** do not delete the check, and do not forward the empty span to the wrapped transport.

### G-06 — RETIRED by og-session-runtime task 13 (2026-11-24): none: removed by og-session-runtime task 13

`flushFrame`'s frame-locked branch went with the frame-locked client. Every client sends at capture: `afterCaptureTick_Step`
opens and ends each tick's input set on the step's thread, and `flushFrame` ends none. The session's own `endInputSends()` went
too, and with it the transport concept's `endInputSends()` requirement (`SimNetInputWindowTransport` keeps it for the send at
capture). The entry as it stood:

- **Site:** the `m_transport.endInputSends()` in `flushFrame`'s frame-locked branch (`if (!m_immediate)`).
- **Prohibition:** do not delete it, and do not move it after `m_transport.flushFrame()`.
