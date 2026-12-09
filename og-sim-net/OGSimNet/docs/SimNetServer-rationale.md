<!-- SPDX-License-Identifier: MPL-2.0 -->
<!-- lint-external-ref: UESimulatableOwnerBinding::receiveRemoteMoveBundle -- deleted by og-input-latency task P5-8 (the net-sync component, the pawn's subobject, the bundle builder and the owner binding's net half); kept in the history -->
# `SimNetServer.h` — rationale

`SimNetServer<Game, HostT, TransportT, PolicyT>` is the authority's sim session over og-net. It drains the server's inbox,
checks each input bundle against the roster, hands it to the reception coordinator with the same arguments the engine's input
path uses, and sends as soon as it can (§16): each relay when its bundle is drained, the corrections and the clock after each
batch of steps, the roster, the floor and the tier when they happen. With local-player events on, it also turns a client's
`LocalPlayerRequest` into an ordered event beside that connection's attach and detach, for the host to take (§17). The
prohibitions that govern its lines are in
`SimNetServer-guards.md`; the host services it calls are described
in `SimNetHost-rationale.md`.

**If this file and `SimNetServer.h` disagree, the header is authoritative and this file is stale.**

---

## §1 What the session owns

- **The reception coordinator** (`ServerReceptionCoordinator<SimNetConnectionHandle, Sims...>`). The session constructs it
  from the `TimeConfig` it borrows and is its only owner; a host reaches it through `coordinator()`. Its logger is the host's
  `log`, so every coordinator line (`[ServerReceive]`, `[Park]`, `[Release]`, `[DelayShift]`, `[InputDrop]` and the rest)
  reaches the host unchanged.
- **The liveness table** (`LivenessTable`, `SimNetConnections.h`), fed only by the connection events the session drains. Every
  coordinator address is a `SimNetConnectionHandle` taken from it, so a connection id that og-net reuses after a disconnect
  reads dead under its old handle.
- **The roster authority** (`RosterAuthority`, `SimNetRoster.h`).
- **One channel per character** (`Channel<SimT>`, §2), kept per simulatable type and found by sim id, each holding the
  transport's per-character adapter (`channelTransport(simId)`) inside a `SimNetBundleTransport`.
- **One `RelayRingStager` per character**, named with the character's debug name and logging through the host.
- **The per-connection send state:** the connections that have their Snapshot, in attach order; the last tier each was sent;
  the tick of the last correction each was sent per character.
- **The lifecycle queue** (§15): the registrations and unregistrations the host enqueued and no drain has applied yet, the
  simulation they apply to, and which sim ids the queue registered.

The session borrows the host, the transport and the `TimeConfig`; all three must outlive it. It hands `this` to the
coordinator's logger and to each stager, so it is neither copyable nor movable.

**Its threads.** The session has one owner thread: `drain()`, `releaseForStep`, `afterInlineBatch`, the publishes and every
send run on it, one consumer at a time, and in mode B the endpoint is serviced on it too (§16). `registerCharacter` and
`unregisterCharacter` may be called from another thread: they only enqueue a job that the next drain applies (§15). Which
host thread is the owner is the host's (og-sim's `ThreadingCrossings.md` points to the table). Until og-session-runtime
task 15 the session also had a frame-locked mode, drained and flushed once per frame.

## §2 The template

- **`Game`** is anything with a `Simulatables` type that is a `SimulatableList` (`SimNetGame`); a composition type such as the
  brawler's has one. The session is a partial specialization on that list, so `SimNetServer<Game, HostT, TransportT>` is all a
  host spells; the fifth parameter is the list itself and is not meant to be passed (a `static_assert` says so).
- **`HostT`** satisfies `SimNetServerHost` (`SimNetHost.h`).
- **`TransportT`** satisfies `SimNetServerTransport`: og-simulation's `ServerSimTransport` plus `inbox()` (with `drain` and
  `stats`) and `channelTransport(simId)`. `SimNetTransport` satisfies it; the tests use it over a recording
  endpoint and over og-net's `VirtualNetwork`.
- **`PolicyT`** is the correction policy (§10), `SendAllDirty` by default.
- **`Channel<SimT>` is `SessionChannel<SimT, ChannelTransport>`** (`SimNetChannel.h`), where `ChannelTransport` is the type
  the transport's `channelTransport(simId)` returns. `SimNetClient::Channel` is the same alias for the client's transport, so
  over one transport type the two sessions' channels are one type. A game's `SimulatableOwnerTraits` can then name that one
  type as both the prediction and the authority owner, and the host registers a server character the way the engine path does
  today: through `registerSimulatable`'s authority overload, with the channel as both owners. That registration also creates
  the remote-input store and binds the relay and correction callbacks on the authority, as the engine path does. A
  `static_assert` checks the alias for every simulatable; it folds over the variable template `kIsSessionChannel`, the form
  G-09 requires for the shape fold.
- **`HostT`'s optional `noteDelivered`** (§3): a `static_assert` refuses a host member of that name that the session could
  not call as `noteDelivered(SimLane, double)` (`SimNetDeliveryHookWellFormed`, `SimNetHost.h`).
- **One envelope shape for every simulatable.** An input set is walked with one bundle stride before any sim id in it is
  looked up (`simEnvelope::forEachInputBundle`), so every simulatable of the game must have the same input and state sizes. A
  `static_assert` checks it, through the variable template `kSimHasShape` (G-09 says why it is not written inline). A game
  that needs two shapes needs a set per shape, which is a wire change.
- **Two size checks:** a full relay ring of the game's input in its envelope fits one client inbox record
  (`kMaxSimMessageBytes`, 512 B), and so does a full `CorrectionStateBuffer` (384 B) in its envelope. A larger message would
  be refused as `tooLarge` by every client. The ring check is on the game's shape, because an input of up to 128 B is legal
  and its full ring is over 1 KiB. The correction check is on the constants, because the envelope's shape already caps a
  correction at the buffer's size.

## §3 The drain

`drain()` first applies the jobs of the lifecycle queue (§15), then hands every record in the inbox to the session in FIFO
order and returns how many records it handled, on the owner thread (§1, §16). The inbox's own single-consumer guard holds;
the session adds no thread check.

**The delivery hook.** When the host has `noteDelivered(SimLane, double recvSeconds)` (`SimNetDeliveryHook`), the session
calls it once for every `Message` record it drains, with the record's lane and og-net's receive time, before it decodes the
message. It is called for every message the inbox handed over, whatever the session then does with it: a malformed set, a
refused bundle and a message on the wrong lane are all delivered messages. It is never called for a `Connected` or
`Disconnected` record. A host without the member compiles unchanged and is never called.

- **One order, three rings.** The transport gives Control and the connection events rings of their own in the inbox
  (`SimNetTransport-rationale.md` §10, §11). The inbox hands records out in the order they were pushed across all three
  (og-simulation's `SimInbox-rationale.md` §3), so a connection's Control messages come before its messages on the other lanes
  exactly when og-net delivered them first, as with one ring, never before its `Connected`, and never after its
  `Disconnected`. A connection the event ring had no room to announce never reaches the session: neither its events nor its
  messages.
- **The quota is given back by the drain.** Each message handed out is subtracted from its connection's inbox quota by the
  inbox's own drain, after the session's callback returns. The session does nothing for it.
- **A connection closed for its Control quota is named.** The transport disconnects a connection whose undrained Control
  messages would pass its slot's quota, and pushes its `Disconnected` with the cause `ControlQuota`
  (`SimNetTransport-rationale.md` §10). The session logs that record before it detaches the connection:
  `[Warning][SimNet.Disconnect] role=server conn=<id> cause=controlQuota (more undrained Control messages than its slot's quota)`,
  and counts it (`quotaDisconnects`, in `stats()` and on the window line, §12).

| record | what the session does |
|---|---|
| `Connected` | the liveness table, then **attach**: the connection joins the attached list and is sent its roster Snapshot, then the relay floor if one was published (§11); then, with local-player events on, an `Attached` event (§17) |
| `Disconnected` | the liveness table, then **detach**: the connection leaves the attached list, and its last tier and last-sent correction ticks are forgotten; then, with local-player events on, a `Detached` event (§17) |
| a message | decoded as client-to-server on its lane (`simEnvelope::decode`); a `LocalPlayerRequest` is handled first (§17); anything else but an `InputBundleSet` is counted as `badDecode` |

- The reception coordinator's claims for a disconnected wire are not dropped here. They go at the next reap at a dwell
  boundary (§7), when the handle reads dead, exactly as an engine connection's claims do today.
- **The set is all or nothing.** `decode` walks the set before it accepts it, and `forEachInputBundle` walks it again before
  it calls back, so a set with one bad bundle is counted once and none of its bundles reaches the roster check.
- Kinds that are legal client to server but not handled in Ph3 (the clock ping of Ph4) are refused by the decoder today, and
  are counted as `badDecode` with everything else.

## §4 One character bundle

For each `(simId, bundle)` of an accepted set, in the set's order:

1. **The roster check** (C-2; G-01). `checkInput(sender, simId)`: `UnknownSim` (no live entry, a removed character included)
   is counted as `unknownSim` and nothing is logged, because it is expected: a client's sends for a character cross that
   character's Remove on the wire. `NotOwner` is counted as `refusedNotOwner` and logged as `[Roster.InputRefused] conn= simId= reason=NotOwner`. A
   refused bundle reaches nothing else: no stamp, no RTT sample, no coordinator call.
2. **The bundle is copied** into one `InputBundleBuffer`, the codec buffer the coordinator walks. A bundle that does not fit
   it is counted as `badDecode`; the envelope's own length check already bounds it.
3. **One ServerReceived stamp per slot**, `stampServerReceived(simId, captureTick, recvSeconds)`, with the receive time the
   transport recorded for the whole message. The host turns that into its ServerReceived and NetReceived points.
4. **One RTT sample per bundle** (G-02): `noteRttSample(handle, simId, host.receptionTick(), host.rttMs(sender), *this)`. On the
   session's host the round trip is og-net's smoothed RTT for the sender, −1 until og-net has a sample (`SimNetServerHost-rationale.md`
   §6, og-session-runtime task 39).
5. **`receiveInputBundle<SimT>(simId, handle, localIndex, bundle, *this, *this, recvSeconds)`**, with the local index from
   the roster, the session as both the delivery and the relay sink, and the message's receive time, which the coordinator
   appends to each `[ServerReceive]` line as ` recvSeconds=` (`ServerReceptionCoordinator-rationale.md` §8; og-input-latency
   P5-38). It is the value step 3 stamps.

Steps 3 to 5 are the order of the engine's input path, `UESimulatableOwnerBinding::receiveRemoteMoveBundle`: the
ServerReceived stamps per slot, then the RTT sample, then `receiveInputBundle` with the session as both sinks. Three things
of that path are not here:

- **The fallback with no coordinator** (deliver every slot undelayed). The session always has its coordinator.
- **The diagnostics' wire sample** (`noteWireSample`). It is a host diagnostic; a host that wants it takes it in `rttMs`.
- **The engine's player slot.** The engine reads it from the child connection; the session uses the roster's local index,
  which the host set from the same value at `addCharacter`.

`SimT` is the simulatable type whose channel map holds the sim id. The session finds it by sim id, and the type then selects
the input type the bundle is decoded as.

## §5 The malformed-slot path is unreachable through the drain

The coordinator delivers a slot undelayed, through `deliverRemoteInput`, only when its player slot is out of range (over
`ConnectionSlotKey`'s `kMaxPlayerSlot`, 7). The session's player slot is the roster's local index, and a bundle reaches the
coordinator only when the roster accepted it, which needs an owner equal to the sender. `RosterAuthority::add` refuses an
owned character whose local index is not 0..7. So the drain never produces an out-of-range slot. The session still
implements `deliverRemoteInput`, because the coordinator's sink concept requires it, and it routes by sim id like the release
does. The decision-equivalence test drives that sink through the coordinator directly, with slot 8.

## §6 The sinks

- **`deliverRemoteInput(id, captureTick, input)`** and the **release callback** both deliver to the channel of that sim id
  (`deliverDelayedRemoteInput`). The release callback returns false when there is no such channel, and the coordinator then
  drops the claim, as it did for a gone engine component under the Unreal session's own reception (until og-input-latency
  task P5-7).
- **`relayRemoteInput(id, captureTick, dA, input)`** stages into the character's `RelayRingStager`. Nothing is sent here. The
  session flushes the bundle's character's stager as soon as the coordinator returns (§9 step 1, §16).
- **`sendConnectionTierToOwningClient(id, tier)`** makes the session the coordinator's `ConnectionTierSink`. It looks up the
  character's owner in the roster and calls `publishTier(owner, tier)` (§8). An authority-local character has no owner, and
  nothing is sent.
- A sim id is a `uint8_t`; the coordinator's ids are `unsigned int`. An id of 0 or over 255 names no character and is ignored.

**`releaseForStep(firstTick, numSteps)`** drains the coordinator once per simulatable type of the game, in the list's order.
For a one-type game (the brawler) that is today's single drain. For more types, each drain walks every claim and dequeues only
its own type's queue; the drain-tick marker it sets is an assignment, and `[DelayShift]` logs only when a wire's delay
changes, so the repeated walk adds no line and changes no decision. The `[ReleaseBatch]` line stays the host's.
An optional third argument, `stepSeconds`, is the host's time of the release; it is passed unchanged to every drain, and the
coordinator appends it to each `[Release]` line as ` stepSeconds=` (`ServerReceptionCoordinator-rationale.md` §8). Without
it the lines are as before (og-input-latency P5-37).

## §7 The reap

`afterInlineBatch(serverTick)` reaps: `reapConnections(serverTick)`, once per batch of steps, with the batch's next tick, after
that batch's corrections and clock (§16). The coordinator documents why it is per frame and not per step: the reap is the only
feed of the receipt gate's server tick, and its dwell gate is `serverTick % tierMinDwellTicks == 0`. At a boundary it drops
every claim whose wire's handle is dead. Because the reap arms the receipt gate, a host's first `afterInlineBatch` must carry
a real tick: a capture judged against tick 0 is outside the gate's domain and dropped. Until og-session-runtime task 15 the reap was a member of its own, which
the frame-locked host called after its steps; its body moved into `afterInlineBatch`, the tick driver's hook name.

## §8 The tier

- `publishTier(conn, tier)` sends `ConnectionTier` on Control to that connection only, and only when the value differs from
  the last one sent to it. Two local players on one wire are two owners to the coordinator, and each publishes on its own
  tier change; the session sends the wire's value once. (Until og-input-latency task P5-9 two components wrote one per-wire relay
  property, which also replicated once.)
- **The first tier is always sent, tier 0 included** (og-input-latency P6-2). A connection that was never sent a tier runs the
  no-tier fallback on the client (og-sim's `ReplicatedTierConsumer`, the worst tier's delay), not tier 0, so a first tier 0 is
  a change the client must hear: below a relay delay floor of 4 it lowers the client's delay, which the client pays as a
  prediction Skip. Until P6-2 this bullet read "Tier 0 is never a first value", on the false premise that such a connection
  "is at tier 0 on the client"; the coordinator's dedup carried the same premise and changed with it.
- A disconnect forgets the connection's last tier, so a reconnect under the same id starts again from "never sent".

## §9 The sends

Each send leaves the transport at once (`SimNetTransport-rationale.md` §7), so the order below is the order on the wire.

1. **Relays, at receipt** (§16). Inside the drain, the accepted bundle's character's stager flushes with `relayResendEntries`,
   clamped by `latencyKnobs::clampRelayResendEntries` and read from the borrowed `TimeConfig` on every call, so a live change
   takes effect at the next bundle. A flush that publishes
   nothing sends nothing: the published ring is then byte-identical to the last one, as an unchanged replicated property is
   not sent again. A published ring goes as a `RelayRing` to every connection but the character's owner (`relay(owner, …)`;
   G-04); an authority-local character's owner is `kInvalidSimConnection`, which skips no one. Then one Handed stamp per entry
   of the published ring whose capture tick is not `kNoInputCaptureTick`, as the UE path's ring-flushed callback does.
2. **Corrections**, in `afterInlineBatch`. Every channel whose correction was written since the last batch (`takeDirty`) is a
   candidate, in sim-id
   order. The buffer is read through the const accessor (G-05). For each attached connection the policy selects from the
   candidates (§10), and each selected one goes as a `CorrectionState` (`corrVersion` = the shape's `kStateVersion`, the
   version the game's state declares through `SimulationStateVersion`, og-simulation `SimulationStateVersion-rationale.md`;
   every simulatable has that one shape, G-09; then the buffer's used prefix) by `sendState`. So a correction goes to every
   attached connection once per write.
3. **The clock**, in `afterInlineBatch`, as a `ClockPublish` to every connection (`broadcastClock`), when the tick last
   published differs from the tick last sent. Publishing the same tick twice sends it once; two publishes between batches send
   the last.
4. **The reap** (§7) and **the window line** (§12), at the end of `afterInlineBatch`.

**Roster messages, the floor, the tier and local-player refusals are not part of a batch's sends.** They are sent when they
happen (attach, `addCharacter`, `removeCharacter`, `publishFloor`, `publishTier`, `sendLocalPlayerRefusal` and a request the
session refuses itself, §17), in call order with the session's other sends.

**Broadcasts can precede a Snapshot.** Relays and the clock go by `broadcastExcept`, to every connection og-net has. A
connection whose `Connected` is still in the inbox gets them before the session attaches it and sends its Snapshot. A client
drops a ring for a sim id it does not know (P2-11's `unknownSim`); a clock needs no roster. Corrections go to attached
connections only.

## §10 The correction seam

- **`CorrectionCandidate {simId, ageTicks, bytes, substituted}`.** `bytes` is the size of the message as sent (envelope
  included). `ageTicks` is per receiver: the correction's tick minus the tick of the last correction of that character sent to
  that receiver, or `kNeverSentAgeTicks` if none was. `substituted` is always false in Ph3; it is a field for P3's policy.
- **`CorrectionSelection`**: the indices of the candidates to send, in the order to send them, at most one per candidate.
- **`CorrectionPolicy`**: `policy.select(receiver, candidates, budgetBytes, selection)`. The selection is an out parameter of
  a concrete type because a requires-expression cannot declare an `auto` parameter.
- **`SendAllDirty`** selects every candidate in order and ignores the budget. The session counts a receiver's frame whose
  selected bytes exceed the budget as `overBudget` and sends it in full. og-net's SimState queue age is the backstop.
- **The budget** is a constructor argument, per receiver per flush. `correctionAllowanceBytes(lanes, budget, tickFrequency)`
  computes og-net's SimState share of the connection budget per tick: with the default lane table and budget at 60 Hz it is
  1,250 B, about 3.7 brawler corrections.

## §11 The roster

- **`addCharacter<SimT>(simId, physicsSlot, ownerConn, localIndex, debugName)`** adds the roster record (`ownerConn` =
  `kInvalidSimConnection` for an authority-local character), creates the channel and the stager, sends the Add to every
  attached connection in its own view, and returns a pointer to the channel for the host to register with NetSync.
- **It fails closed** (G-10). Before anything else it refuses an add whose sim id already has a character (`SimIdLive`), or
  whose physics slot is held by a live entry (`SlotLive`; `kRosterNoSlot` never collides). A refusal returns `nullptr`,
  leaves the roster, the channels, the stagers and the sends as they were, counts `addRefused` and logs
  `[Warning][Roster.Refused] role=server simId= slot= reason=SimIdLive|SlotLive` through the host. The roster checks the
  same two things with `OG_CHECK`s; where those are compiled out, the old path added a second roster record, `emplace` kept
  the first channel and destroyed the new one, and the reference it returned dangled.
- **The roster's own refusals** (G-11, from task P5-23). `RosterAuthority::add` returns `Full` when no roster slot is free
  (`kRosterMaxEntries` characters, a pending Remove included) and `DuplicateOwnerSlot` when the owner and local index are a live
  entry's (`SimNetRoster-rationale.md` §4). `addCharacter` turns either into the same `nullptr`, the same `addRefused` count and
  the same line, `[Warning][Roster.Refused] role=server simId= slot= reason=Full|DuplicateOwnerSlot`, before it creates the
  channel or the stager or sends anything. The roster changed nothing, so nothing is undone. The `slot=` field is the one the
  host passed, `255` for `kRosterNoSlot`.
- **What it does not refuse.** A sim id that was removed is not live, so the session passes it on; the roster then refuses it
  with its own `OG_CHECK`, because an authority never reuses a sim id (`SimNetRoster-rationale.md`). A removed character's
  physics slot is free again. The roster's other preconditions (a slot or local index out of range, an owner of
  `kInvalidSimConnection`, an owner with no local index) stay its `OG_CHECK`s; admission and the host keep them out.
- The client's own `[Roster.Refused] reason=` line (`SimNetRoster.h`'s formatter, a refused roster stream) shares the tag; the
  server's carries `role=server` and the leading `[Warning]`.
- **`removeCharacter(simId, reason)`**: a character registered through the lifecycle queue is unregistered first (§15, G-13),
  then the stager's `finalReport` (`[RelayFlush] teardown`), then the roster's `remove` and
  `removeFor` in one statement (G-03), then the Remove to every attached connection, then the coordinator's `forgetOwner(simId)`
  (on the engine path the Unreal session's own reception forget did the same until og-input-latency task P5-7, which
  routed the game's unregistration here), then the channel, the
  stager and the per-receiver correction ticks are erased.
- The ordering duties the roster leaves to the session (`SimNetRoster-rationale.md` §6) hold: a connection gets its Snapshot
  when it attaches, before any Add or Remove to it; every attached connection gets every Add and Remove when it happens, so in
  revision order; `removeFor` is in the same statement as `remove`. The transport sends each at once, in call order, so the
  wire keeps that order (`SimNetTransport-rationale.md` §7).
- **The floor.** `publishFloor(f)` sends `RelayFloor` to every attached connection when the value changes, the first value
  included (0 too). A connection that attaches later gets the current value right after its Snapshot.

## §12 `[SimNet.Window]`

Every 10 s of the host's `nowSeconds`, checked at the end of `afterInlineBatch` (§16):

`[Warning][SimNet.Window] role=server drains= msgs= maxDepth= drops= tooLarge= badDecode= refusedNotOwner= unknownSim= statesSent= relaysSent= overBudget= quotaRefused= controlHighWater= quotaDisconnects= eventsRefused= eventHighWater=`

- Every field but `controlHighWater` and `eventHighWater` counts the window only. `maxDepth` is the most records one drain
  handled; `drops` (all lanes), `tooLarge`, `quotaRefused` (all lanes: messages refused because their connection held its
  inbox quota, on Control its Control quota) and `eventsRefused` are the inbox's counters' growth over the window.
  `quotaDisconnects` is the `Disconnected` records with the cause `ControlQuota` that the window's drains handled (§3).
- `eventsRefused` counts the connection events the inbox's event ring refused for want of room. A refused `Connected` leaves
  its connection unannounced, and the transport closes it (`SimNetTransport-rationale.md` §11, the coalescing rule); a
  correct peer meets it only when more connections open in one drain gap than the ring is sized for (400 on a default server).
- `controlHighWater` and `eventHighWater` are the most records the inbox's Control ring and event ring have ever held, since
  the transport was made, not since the window began; they show how close each ring came to its size
  (`SimNetTransport-rationale.md` §10 and §11).
- The window starts at the first check, and the first line also counts what happened before it.
- The leading `[Warning]` is the og-simulation logger convention for the line's severity, as the `[RelayFlush]` line has:
  a dedicated server runs its net categories at Warning, so a lower line would not exist where it is needed.
- **With local-player events on (§17) the line has two more fields at its end**, `localPlayerRequests=` and
  `localPlayerRefusals=` (the window's well-formed requests and the refusals sent, `kSimNetServerLocalPlayersWindowFormat`). A
  `static_assert` checks that this format is the one above with exactly those two fields appended, and the line-size check
  covers its eighteen counters. **With events off the line is the one above, byte for byte**, so an Unreal server, which never
  turns them on, writes the line it always wrote; `SimNetServer.WithLocalPlayerEventsOffARequestIsRefusedNotSupportedAndTheWindowLineIsUnchanged`
  compares it with this file's golden, and the same line after a refused request keeps the off format.
- `SimNetServerStats` (`stats()`) holds the session's own counters since construction: the line's `drains`, `msgs`
  (`messages`), `badDecode`, `refusedNotOwner`, `unknownSim`, `statesSent`, `relaysSent`, `overBudget` and `quotaDisconnects`,
  plus the clocks, tiers, floors and roster messages sent, the refused adds (`addRefused`, §11), the empty bundles its
  channels dropped (`emptyBundles`, `SimNetChannel-rationale.md` §10), and the local-player requests and refusals
  (`localPlayerRequests`, `localPlayerRefusals`, §17, in either mode). `addRefused` and `emptyBundles` are not on the line; the
  last two are on it only with events on. `maxDepth` is kept per window only, and the inbox's counters are
  the transport's (`inbox().stats()`).

## §13 Returns after checks

Four checks have a return (or `continue`) right after them: a policy selecting too many candidates, `removeCharacter` of an
unknown sim id, a selected index past the candidates, and a local-player refusal the codec cannot encode. They run only where
`OG_CHECK` is compiled out (Shipping, and the standalone build with `NDEBUG`). The first three keep those builds from writing or
reading out of bounds (G-06, G-07, G-08); the fourth keeps them from sending an empty Control message and counting it as a
refusal (G-15).

## §14 Tests

`SimNetServerTest.cpp` (`[NetTransport][SimNetServer]`), with a two-simulatable mock game and a fake host, drives each
server through `drain()` then `afterInlineBatch(tick)`; a case whose server reaps against a receipt gate sets its tick before
its first pump (§7):

- **Decision equivalence:** twelve frames of scripted arrivals over two connections and three characters (redundant slots,
  so duplicates; one out-of-domain capture; one late capture; one truncated set; then a slot-8 bundle through the coordinator)
  give the same coordinator log, the same deliveries, the same relay rings and the same tier per frame as a coordinator fed
  directly with the engine path's arguments.
- The roster check; the tier once per connection change, and again after a reconnect; the tier over og-sim-net's own server host
  core with og-net's stats as the round trip (og-session-runtime task 39): no tier while og-net has no sample, the first sample
  (10 ms) sends tier 0, and a step to 120 ms sends tier 1, then 2, at the samples an independent model of the tier rule
  (seed, `rttSmoothingAlpha`, the boundaries plus `tierHysteresisMs`, `tierMinDwellTicks`) predicts, one wire sample per reading;
  the floor on every change, a first 0 included; the reap at the next dwell boundary; removal; the window line; the over-budget count; each receiver's candidate
  age, with only attached connections asked; and, over `VirtualNetwork`, the Snapshot and floor before deltas, the relay to
  all but the owner, corrections once per write to every connection, and the clock once per changed tick.
- `addCharacter`'s refusal: a live sim id (of either simulatable type) and a live slot are refused, counted and logged, and
  the first channel, its stager, the roster's revision and a new connection's Snapshot are unchanged; two characters with no
  slot are both added; a removed character's slot is free again.
- The roster's refusals through `addCharacter`: a second live owner and local index, then a ninth character, each return
  `nullptr`, count, log its line (`reason=DuplicateOwnerSlot`, `reason=Full` with `slot=255`), create no channel or stager,
  send nothing and leave the roster's revision and a new connection's Snapshot unchanged; after a removal the refused sim id is
  added.
- The channel is the session channel type, and an empty bundle is counted in `emptyBundles`; a host with `noteDelivered`
  sees one call per message record (a malformed set, a refused bundle and a message on the wrong lane included) with its lane
  and receive time, and none for connection events.
- Local-player requests and events (§17, og-brawler-bevy task 50): with events off, the window case's own scene gives its golden
  line byte for byte, no `[SimNet.LocalPlayer]` line and no event; a Join(1) then gets `NotSupported` (the bytes
  `02 0C 01 01 01 01` to its connection), one line, no event, and the next window line keeps the off format. With events on, a
  connection that connects, sends Join(1) and Leave(1) and drops inside one drain gives exactly `Attached, JoinRequested(1),
  LeaveRequested(1), Detached`, with the `events=on` line and two `Queued` lines and no refusal sent; two connections whose
  requests and drops interleave over two drains give the inbox's order; a request body of version 2 and one of index 8 are
  `badDecode` and queue nothing; the host's `SessionFull` goes out as `02 0C 01 01 03 05` with its line; and the window line
  carries `localPlayerRequests=1 localPlayerRefusals=1`.
- Six hidden `[.][OGSimDeath]` cases: one per `OG_CHECK` (five, the two of task 50 included), and one that re-adds a removed
  sim id and reaches the roster's never-reused check.

`SimNetIsolationTest.cpp` (`[NetTransport][SimNetIsolation]`) checks the window line's inbox fields on a real transport: the
quota refusals and the Control high-water mark, a quota disconnect, and, over two windows, a refused `Connected` and the event
ring's high-water mark (the refusal counted in its own window only, the high-water mark kept).

`SimNetLifecycleQueueTest.cpp` (`[Lifecycle]`) covers the lifecycle queue (§15) with the client's (`SimNetClient-rationale.md`
§15).

`SimNetAuthorityLoopTest.cpp` covers the server on the authority loop (§16), with og-simulation's tick-driver fakes
(`TickDriverFakes.h`), a `FreeRunning` driver whose game binds the three hooks and forwards `idleUntil` to `SimNetIdle`, and two
clients over `VirtualNetwork` in virtual time (a wrapper backend advances the one clock when og-net waits, and runs the clients'
frames when it gets to them) (`[NetTransport]`):

- a SimInput that arrives mid-idle is relayed in the same wake: the Handed stamp equals the ServerReceived time for every
  relayed capture (at least 444: 148 steps of 3 characters), and none is left unrelayed; this is the seen-failing arm of
  `SimNetIdle`'s mapping;
- the authority consumes one move per character per step, more than half of them non-zero, logs its coordinator decisions and
  refuses no arrival;
- a 200 ms stall of the frame thread (its `endFrame` passes stop) changes nothing on the runner: the same inputs, decisions and
  stamps, one step per wake, every capture relayed at once;
- the server sends corrections, the clock and relays at once.

Until og-session-runtime task 15 each of the first three also ran the same scene frame-locked on an Inline driver and compared
(the frame-locked relay waited a frame, about 16.3 ms; with a 200 ms game-thread stall it stepped 13 ticks in one frame and never
relayed 15 captures); those arms went with the frame-locked server, and the first two cases were renamed for what they still
check. A `[Lifecycle]` case checks the refused-registration line (§15). One hidden `[.][OGSimDeath]` case fires `SimNetIdle`'s
check on a service result with no wake reason; the three that fired the mode `OG_CHECK`s went with those checks in task 15.

## §15 Registration through the lifecycle queue (Ph4)

The server session has the client's lifecycle queue (`SimNetClient-rationale.md` §18), for the authority's characters.

- **The calls.** `bindLifecycle(storage, reconciliation, inputResolution, netSync)` once, before the first registration (an
  `OG_CHECK` refuses a second bind and a registration before it).
  `registerCharacter<SimT>(simId, physicsSlot, ownerConn, localIndex, debugName, simulatable, applied)` and
  `unregisterCharacter<SimT>(simId, reason, applied)` only enqueue a job, so the host may call them from another thread than
  the drain's. `applied` is optional and is called on the drain's thread with the channel, or `nullptr` when the job did
  nothing.
- **The apply point** is the top of `drain()`, before any record (G-12), in enqueue order.
- **Register:** `addCharacter<SimT>` with the job's arguments (its refusals are §11's: counted in `addRefused`, logged, and
  here also `lifecycleStats().registersRefused`, a second line,
  `[Warning][SimNet.Lifecycle] role=server simId=<id> refused=SimIdLive|SlotLive|Full|DuplicateOwnerSlot` with the reason the
  add gave, like the client's refused register, and `applied(nullptr)`), then `registerSimulatable`'s authority overload with
  the new channel as both owners. A `static_assert` checks that the
  game's `SimulatableOwnerTraits` names `Channel<SimT>` as both owners.
- **Unregister:** `unregisterSimulatable` with the channel as both owners (unpublish first), then `applied(channel)`, then
  `removeCharacter(simId, reason)`, which destroys the channel. An unregister of a sim id the queue has not registered is
  counted (`unregistersIgnored`) and does nothing.
- **`removeCharacter` of a queue-registered character** unregisters it first (G-13, counted as `removalUnregisters`), so the
  session never destroys a channel NetSync holds.
- **The host hears of it before the facade.** Both unregister paths go through `unregisterLifecycle`, which calls the host's
  optional `onLifecycleUnregistering(simId)` before `unregisterSimulatable`, while the character is still in storage (G-14;
  `SimNetHost-rationale.md` §4a), so a host that registers every character through the queue hears of every unregister
  there.
- **Where it runs.** The apply runs where the server drains, on the owner thread, which then also sends (§16). A host that
  does not enqueue (the tests) calls `addCharacter` and `removeCharacter` itself, on the drain's thread.
- `lifecycleRegistered(simId)` and `lifecycleStats()` (`SimNetLifecycleStats`) belong to the drain's owner. The tests are in
  `SimNetLifecycleQueueTest.cpp` (`SimNetClient-rationale.md` §15).

## §16 The server on the authority loop (Ph4)

- **One mode since og-session-runtime task 15.** From Ph4 until then the session took a mode from its transport's config flag:
  sending at once (this section) or frame-locked, drained and flushed at the engine's frame points, with an `OG_CHECK` refusing
  each mode's calls in the other. The Unreal server stopped selecting the frame-locked mode in task 14, and task 15 deleted it
  with the flag; the client lost its frame-locked mode in task 13 (`SimNetClient-rationale.md` §16).
- **Three calls**, all on the owner thread:
  - **`drain()`**: the lifecycle queue, then the inbox (§3, §15). A host that drains on every wake of its loop, activity
    wakes included, drains a datagram in the wake it woke.
  - **Relay at receipt.** Inside the drain, once `receiveInputBundle` has returned for a bundle the roster accepted, that
    character's stager flushes with `relayResendEntries` read from the borrowed `TimeConfig` (clamped as in §9) and its ring goes
    to every connection but the owner at once, with its Handed stamps: §9's step 1 for that one character (`flushRelays(simId)`).
    A bundle the roster refused, or one that does not decode, flushes nothing.
  - **`afterInlineBatch(serverTick)`**, after each batch of steps: the corrections (§9 step 2), then the clock (step 3), then
    the reap (§7), then the window line (§12). The host writes the batch's corrections (NetSync's `sendCorrectionAll`) and
    publishes the clock before it calls it, so both leave after the batch that made them.
- **Every send leaves when it is made.** The transport hands each send to the endpoint at once
  (`SimNetTransport-rationale.md` §7), so the roster messages, the floor and the tier also go when they happen. The server has
  no flush: a send from another thread would race the owner thread, which alone services the server's endpoint in mode B
  (`SimNetIdle-rationale.md` §3).
- **One thread.** The drain, the sends, the reap and the window run on the owner thread, and in mode B og-net services the
  endpoint on that thread too, through `SimNetIdle`. og-net queues a send made on its servicing thread and flushes it at the
  start of its next pass, so a relay sent in a drain leaves in the same wake, before the owner idles.
- **The stager counts bundles.** A ring is published when its bundle is drained, so the stager's counters and its
  `[RelayFlush] window` line count bundles, and a burst does not collect in one flush past the stage's eight entries, where
  the oldest are dropped (`stageOverflowDrops`). Until og-session-runtime task 15 a frame-locked server published a ring once
  per frame per character, at the frame flush, and counted frames.
- **The server's `[SimNet.Lifecycle]` line** (§15) is written when a queued registration is refused.

## §17 Local-player requests and the ordered event stream (og-brawler-bevy task 50)

A client asks the authority for a second local player (or gives one back) with a `LocalPlayerRequest` on the Control lane
(`SimNetLocalPlayers-rationale.md` §1). The server session does not decide: it hands the request to its host in one ordered
stream with the connection events, and sends the refusals the host asks for. The authority's seat desk that decides is
og-sim-session's (task 51). The design is og-brawler-bevy's local co-op design, §6.2.

- **Off by default.** `enableLocalPlayerEvents()` turns the stream on; an `OG_CHECK` requires that no drain has run yet, so
  the stream holds an `Attached` for every connection the session ever attaches. It logs
  `[SimNet.LocalPlayer] role=server events=on` once. Unreal's server never calls it.
- **A request is handled before the input-set check** (`onMessage`). Its body is decoded with `localPlayerCodec::decodeRequest`;
  a body the codec refuses (another version, an op that is not Join or Leave, an index above 7) is counted as `badDecode`, like
  every malformed message, and nothing else happens. A version-1 body of the wrong length never gets here: the envelope refuses
  it first (og-simulation's `SimEnvelope-rationale.md` §11), and it is `badDecode` the same way; a body of another version passes the envelope
  and the codec refuses it as `Version`. A well-formed request counts `localPlayerRequests` and then:
  - **events off:** the session answers at once with `NotSupported` (`sendLocalPlayerRefusal`);
  - **events on:** it appends `JoinRequested` or `LeaveRequested` with the connection and the index, and logs
    `[SimNet.LocalPlayer] role=server conn=<c> op=<Join|Leave> index=<i> result=Queued`.
- **Connection events** (`onRecord`): with events on, `Connected` appends `Attached` after the attach, and `Disconnected`
  appends `Detached` after the detach (their `localIndex` is `kRosterNotLocal`, 255: they name no seat). A record with
  `kInvalidSimConnection` appends nothing, as it attaches nothing.
- **Why one stream closes the design's gap G5.** The inbox hands out Control messages and connection events in the order they
  were pushed (§3), and the session appends each event while it handles its record, so the stream is the inbox's order. A
  request can never be seen after its own connection's `Detached`, and a `Detached` never before a request that arrived first.
  A host that read connection events from the endpoint's connection handler on another thread could see them in either order.
- **`takeLocalPlayerEvents(fn)`** calls `fn` once per event, in order, then clears them. Events not taken stay for the next
  take, across drains; there is no per-drain or per-connection limit (the user, 2026-11-29): og-net's Control lane already caps
  a connection's messages (`kControlMessagesPerSecond`, 200), and the transport closes a connection whose undrained Control
  messages pass its quota (§3). The events move to a second vector before the calls, so `fn` may call
  `sendLocalPlayerRefusal`; it runs on the owner thread, as the drain does.
- **`sendLocalPlayerRefusal(conn, op, localIndex, reason)`** encodes the refusal (`localPlayerCodec::encodeRefusal`), sends it on
  Control to that connection at once, counts `localPlayerRefusals` and logs
  `[SimNet.LocalPlayer] role=server conn=<c> op=<op> index=<i> result=<reason>`. A refusal the codec cannot encode is an
  `OG_CHECK`; where checks are off it sends nothing (G-15). It runs on the owner thread: the server has no flush, and a send from
  another thread would race the owner (§16).
- **One line per request and per refusal.** A request with events off has one line, its `NotSupported` refusal; with events on
  it has its `Queued` line, and the host's refusal, if any, a second. The `[SimNet.` route row (`SimNetLogRoutes.h`) takes the
  line at Log level; the line has no level token.
- **A pull API on purpose.** The host concepts gain no server-side member and `SimNetServerHost.h` is not touched: the host takes
  the events when it wants them. The window line keeps its off format (§12).
- **Threads.** Everything above runs on the owner thread (the authority's runner). The host's desk takes the events and sends
  its refusals from there too, after `drain()`.
