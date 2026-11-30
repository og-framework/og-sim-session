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
behaves as it did before task 4c, and its assertions are unchanged. There is no shared base class with empty hooks: each game
writes its own, so a real game cannot inherit an empty hook it meant to write.

## §2 The scenario

The authority runs 2 s, client 1 joins, then client 2; 600 ticks of scripted input follow (`scriptedInput(id, tick)`); client 2
leaves at tick 240 and a new client 2 joins at tick 300. The authority admits each connection with the Std host's
`admitConnections` and logs a `[Test.Event]` line when one leaves; a client registers its own character from the roster (local,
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
