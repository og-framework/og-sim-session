<!-- SPDX-License-Identifier: MPL-2.0 -->
# `HeadlessScenario.h` — rationale

`HeadlessScenario.h` (in og-sim-session's `tests/`) is the headless session scenario and its test game: one authority and two
clients, engine-free, in one process, each a host of og-sim-host's Std port (`StdSessionHost.h`, og-sim-host's `OGSimHostStd/`).
It was the body of `HeadlessSessionIntegrationTest.cpp` (og-session-runtime task 32), moved into a header by og-brawler-bevy task
3 so that two networks run the same scenario with the same assertions:

- og-sim-session's `HeadlessSession.OneAuthorityAndTwoClientsRunTheScriptedSessionEngineFree` runs it over og-net's test network
  (`VirtualNetwork.h`, in og-net's `tests/`), in the Unreal test target and in the standalone build;
- og-sim-host's `StdSessionHost.OneAuthorityAndTwoClientsRunTheScriptedSessionOverUdp` runs it over og-net's UDP backend on
  127.0.0.1 (standalone build only).

The host the scenario runs was og-sim-session's own headless test host until task 3; its rationale is now og-sim-host's
(`SessionHostCore-rationale.md`, `StdSessionHost-rationale.md`, `StdPlatform-rationale.md`, `StdSessionLink-rationale.md`).

## §1 The test game

`HsSim` is a simulatable with two physics parts (a capsule and a radial sphere offset from it) and a script part that counts its
integrations and sums its inputs; its input is one integer. Each integrate logs `{id, tick, input}` to the authority's
`IntegrateLog` and moves the capsule by a velocity made from the input. `HsGame`, `HsComposition` and `HsGameTraits` are the
game, the composition and the traits over og-simulation-jolt; the engine traits are og-simulation-jolt's `StdJoltEngineTraits`
over the Std port's engine and log line (`StdJoltEngineTraits-rationale.md`). The owner type of both roles is og-sim-host's
`ogsimhoststd::Channel<HsSim>`.

The Std port owns an instance of the game and calls its instance hooks (og-sim-host's `StdSessionHost-rationale.md` §12, since
og-brawler-bevy task 4c). `HsGame` has them all, each empty: `beforeWorldBuild`, `afterSessionConfigured`, `afterBodiesCreated`,
`afterRegistered`, `onUnregistered` and `presentAuthoritySlice`, and a `spawnPositionOf` that returns `std::nullopt`. Its
`kParkSnap` is +∞, the presenter's default, so the port's present controls stay exactly `PresentControls{}`. So the scenario
behaves as it did before task 4c, and its assertions are unchanged. Since og-brawler-bevy task 51b `HsGame` also has the seat
hook, `seatEntity`, which hands out sim ids from a counter of its own (1, 2, 3, …) with a `prototypeOf(id)` prototype: the Std host
no longer assigns ids. There is no shared base class with empty hooks: each game
writes its own, so a real game cannot inherit an empty hook it meant to write.

## §2 The scenario

The authority runs 2 s, client 1 joins, then client 2; 600 ticks of scripted input follow (`scriptedInput(id, tick)`); client 2
leaves at tick 240 and a new client 2 joins at tick 300. Since task 51b the authority seats each connection through
og-sim-session's seat desk with one seat per connection (`oneSeatPerConnection()`: `maxPerConnection = 1`), so the primary of
each connection is seated on attach and vacated on detach; before, the Std host's `admitConnections` did that and the server
logged a `[Test.Event]` line on a leave, which no assertion read. A client registers its own character from the roster (local,
with the scripted provider) and every other character the roster carries (remote). Each peer logs into its own `PeerLog`.

## §3 The network a scenario runs over

`runHeadlessScenario(net)`, `runServer(net, …)` and `runClient(net, …)` take a network with four members:

| Member | `VirtualNet` (og-sim-session's test) | `UdpNet` (og-sim-host's test) |
|---|---|---|
| `backendFor(hostIndex, role)` | the test network's host | a new og-net `BsdDatagramBackend` bound to 127.0.0.1 |
| `serverBindPort()` | 7777 | 0, an ephemeral port |
| `serverOpened(hostIndex)` | nothing | reads the port the OS gave the server |
| `serverAddress()` | the test network's address of host 1, port 7777 | 127.0.0.1 at that port |

## §4 The assertions

`runHeadlessScenario` holds the assertions the test case held, unchanged: the sim ids the clients got (1, 2, 3), that each
registered its own character, no refusal anywhere, the client's og-net I/O thread, the start-up tags of every peer, the backend
line, the steady-state resim windows and requests, no local divergence after a join, the rejoining client's single hard resync
and no first-RTT cause, and the share of scripted inputs the authority applied with their delay (the relay floor, 6 ticks).

## §5 The local-player scenario (og-brawler-bevy task 51b)

`runLocalPlayersScenario(net)`, run by `HeadlessSession.LocalPlayersJoinAndLeaveEngineFree` over the test network. The authority's
desk has `maxPerConnection = 4` and `maxTotal = 8`. A director on the test thread posts commands; each client runs them on its own
frame thread (`sendLocalPlayerRequest`) and lists its roster every frame with `forEachRosterEntry`, adopting new entries with
`adoptRoster` (its local characters with `coopProvider`).

| when | what | ids |
|---|---|---|
| start | clients 1 and 2 connect; each primary is seated on attach | 1, 2 |
| tick 60 | client 2 joins indices 1, 2, 3 | 3, 4, 5 |
| tick 120 | client 1 joins index 1 | 6 |
| tick 240 | client 2 disconnects: four characters go | |
| tick 360 | client 1 leaves index 1 | |
| then | client 3 connects and joins 1, 2, 3; client 1 joins 1, 2; client 4 connects: 8 seats | 7–10, 11, 12, 13 |
| full | client 1 joins index 3: `SessionFull`; client 5's handshake: `ServerFull` | |
| full | client 1 sends Leave(2) and Join(2) in one frame | 14 |

The assertions: every seat's character is registered on the authority; every client's roster additions carry its own seats'
indices and `0xFF` for the others; every seated character's authority integrations match its client's `coopInput` at 80 % or more,
at a delay of the relay floor to 4 ticks more; client 1 sees client 2's four characters removed after the disconnect; at 8 seats
client 1's Join answers `SessionFull` and adds no grant and no local character, and client 5's log holds `reason=Rejected
reject=ServerFull` with no backstop line on the server; the same-frame swap gives one roster removal and one addition, a new id,
and no `[Roster.Refused]` line in the whole run. On a failure the INFO lines quote the server's seat refusals, its og-net
connections and its roster refusals.

**The input.** `coopInput(id, tick)` = 1 + (tick × (id mod 16 + 1) + id) mod 17. Its slope in the tick differs per id, so one id's
sequence is not another's at any delay. `scriptedInput`'s id term is an offset only: any id's script equals another's at some
delay, so with it only the delay told a crossed input apart (task 51b's control `inputs_crossed` showed it: a joiner given id + 1's
script matched fully at delay 14). The survey (task 51b's notes): over 6 runs × 14 ids, matched ≥ 0.865 of the integrations
(the first ~12 ticks precede the first input), every life ≥ 94 ticks, delay 6 in 81 of 84; the other three (7, 8, 8) were all
the joiner right after the same-frame swap.

**The same-frame swap at 8 seats** waits for the old character's slot (og-sim-session's `SessionRuntime-rationale.md` §11): the new
character's bodies are requested before the runner has released the old one's, in most runs (2 of 3 in the survey). The scenario
does not assert the wait; the churn case (§8) does.

## §6 The other build identity (task 51b)

`HeadlessSession.TheSeatDesksAdmitHookStillRefusesAnotherBuildIdentity`: an authority with the desk; a client whose build identity
is `0x5B…` (the authority's is `0x5A…`) is refused `reason=Rejected reject=BuildMismatch`, and a client of the same identity is
seated. With the hook set, og-net does not compare the identity itself (`StdSessionHost-guards.md` G-01).

## §7 A Join then a disconnect in one drain (task 51b)

`HeadlessSession.AJoinThenADisconnectInOneDrainLeavesNoCharacterForTheDeadConnection`: a seated client sends Join(1), runs one frame
and closes. The server must have queued the Join, and afterwards hold no seat and no registered character. The desk sees the Join
and the `Detached` in their stream order, so the character the Join created is removed by the detach.

## §8 Churn at capacity (task 51b, R1)

`HeadlessSession.ACharacterAddedAtCapacityBeforeTheRemovedOnesReleaseWaitsForItsSlot`: an authority alone registers 8 host
characters (no owner, local indices 0–7), then runs ten cycles: remove the newest, add the next id, and pump at once. Every joiner
registers and takes a slot; at least one logs `[SimHost.Slot] wait=Full`. A single cycle with a 10 ms pause before the pump waited
in 2 of 5 runs; with the immediate pump, 50 of 50 cycles over five runs. This is the path a disconnect and a new connection at
8 seats take on the host: a vacated and a granted seat in one poll.

## §9 A waiter forgotten at a full table (task 51b, rework 1)

`HeadlessSession.AWaiterForgottenAtAFullTableLogsAgainWhenItWaitsAfterARelease`: an authority alone registers 8 host characters.
Id 9 asks for bodies through the core's per-call `tryRegisterNow` (Unreal's registration style: the caller asks again, the host's
pending table does not), so nothing posts its request again. It logs one `wait=Full`. Five frames later the host has collected its
`BodiesPending` answer (the core no longer holds it for the runner), so its removal sends no `Unregister`: it is forgotten. Then
id 8 is removed (a release) and id 10 registered in its place, so the table is full again. Id 9 asks again: its second wait must log
a second line. Round 1's per-key erase kept id 9's key and failed (`1 == 2`, five runs of five); the bounded set (og-sim-session's
`SessionRuntime-rationale.md` §11) passes (five of five). The case does not tell the two clears apart: id 10's own request finds the
table with room after id 8's release and clears the set by itself (a control reverting only the release's clear passed).
