<!-- SPDX-License-Identifier: MPL-2.0 -->
# `SessionRuntime.h` — rationale

`ogsession::SessionRuntime<TraitsT>` is one world's simulation session, engine-free: the composition, its start and its stop.
It is og-session-runtime task 31's composition of the components tasks 23–30 moved out of Unreal's `UESimulationSession`
(`SessionKnobs`, `SessionClock`, `SessionDisplay`, `SessionNetHooks`, `SessionTickGame`, `SessionLifecycle`) with the tick
backend that `TickDriverBackendUImpl` wrapped until then. The prohibitions are in `SessionRuntime-guards.md`.

## 1. What it owns, and in what order

The members are the session's, in the order they had in `UESimulationSession` (task 31 step (a) moved the declarations
verbatim, step (b) wrapped them in this class): the backend worlds (`Worlds`: the world host, built on the adapter's engine since task 33b; until then a world-host engine of
its own, then the world host),
the three adapters, the storage, the static data, the three peers (reconciliation, input resolution, net sync), the systems,
the integration layer, the manager, then the tick backend's members (its tick game, `SimulationTickBackend`, the runner's world
config and statics, the started driver, the runner), the thread checks, the clock's engine and the clock, the display, the net
hooks, the two lifecycles (one per role; the authority's bodies provider beside it), the link pointer, the server host, the
server, the local-player desk (og-brawler-bevy task 51, §10), the idle, the clock server, the authority's stopped flag and wake count, the frame probe, and the client's pending
registrations.

`compositionContractsHold` holds the order: every row of the Unreal session's (each message names its history and "moved by
og-session-runtime task 31"), plus the tick backend's rows (the manager, the worlds and the tick game before it, the runner
after it; were `TickDriverBackendUImpl`'s and the session's `m_physicsBackend` rows), and one new row, the authority
lifecycle after its bodies and the tick backend. (The worlds' engine-before-host row went with the worlds' own engine in
task 33b: `Worlds` is built from the constructor's engine argument and has no default constructor, so leaving it out does
not compile.) The latency diagnostics and the frame host's engine are the engine adapter's: the runtime holds both by
reference, and the Unreal session declares both before its runtime member (its `adapterContractsHold`). **An order row may
not name a reference member:** MSVC (14.38, 14.44) answers `__builtin_offsetof` of a reference member with 0 wherever it is
declared, so such a row holds vacuously there and fails only on clang (task 33b's probe); order a reference through the
constructor instead, as `Worlds` is.

## 2. `start`: `beginPlay`'s order, both roles

`start(SessionStart&&, const ConfigSource&, Link*)` runs what `UESimulationSession::beginPlay` ran after its refusals and its
diagnostics' begin: read the knobs (`readSessionKnobs`, no line), build the thread checks, then the configuration lambda, in
the role's order:

- **Prediction:** build the world (`buildWorld`: the statics split, the world host's config from the traits, the tick backend's
  build) → configure: the host's `onConfigure` (Unreal: the instance registry), the integration layer, the systems
  (`Game::emplaceSystems`), the manager, the clock, the display, the net hooks, the lifecycle, the three loggers, the neutral
  input (G-02), the tier consumer (G-03), attach the link (`attachClientLink`: the registered-removed callback, the stop handler,
  the client's lifecycle bind, `bindClientSession`, the `[SimNet.Host]` line; G-06), the global logger, the game's loggers, the
  diagnostic gates (host), the `[ResimProbe.Session]` line (host), the resim policy (G-04), the latency knobs, the game's
  `afterSessionConfigured` (host `onSessionConfigured`), the `[SimHost.Backend]` line → start stepping (`startStepping`, then the
  host's `beginFrames`) → `SimulationManager: … initialized`.
- **Authority:** keep the world's configuration and statics (`buildWorld(true)`) → start the runner (the engine's `startRunner`) → on
  the runner: build the world, run the configuration (as above, with the server host, the server, its lifecycle bind, the
  local-player desk and the server's local-player events when the start carries a config (§10), the clock server, the idle, the runner's RTT publish and join callbacks and the stop handler, the `[SimNet.Host]` line, then the session
  knobs and the floor, and no `[ResimProbe.Session]` line) → start the driver, release the start latch → on the frame thread,
  after `waitForStart`, the host's `beginFrames` → `SimulationManager: … initialized`.

`SessionRuntimeStartStopTest.cpp` transcribes both sequences from the step (a) commit (OGSimulation `5224ad5`, file:line per step) and
compares them with what the runtime does over fakes (a Jolt world host, a recording host, link, server and idle, the fake engine
and runner). Seen failing: poison P1 (steps started before `afterSessionConfigured`) fails the prediction case at the first moved
step.

## 3. `stop`: `endPlay`'s order

`stop()` stops the steps first (G-07: the host's `endFrames`, the runner's join, the tick backend's stop, which waits for an
outstanding step, G-05), then, if the session was configured: the authority's stopped flag, the host's component teardown, the
link's detach, the server's members (G-08), the host's component maps, the authority lifecycle's registered set, the tier
consumer, the display's held snapshot. It returns whether the session was configured; the Unreal session then unregisters its
instance and ends the diagnostics, as `endPlay` did. The authority's stop joins the runner before the server goes: the test's
server sentinel records a server destroyed before the join, and poison P2 (the server reset above `stopStepping`) trips it.

## 4. The engine adapter's port (`SessionRuntimeHost`)

The runtime calls back into the engine adapter for what is the engine's: the instance registry (`onConfigure`), the engine's
configuration lines and gates (`bindDiagnosticGates`, `afterPredictionConfigured`), the game's instance hook
(`onSessionConfigured`), the frame entry (`beginFrames`, `endFrames`), the input sample and the post-physics pass
(`sampleInput`, `onPostPhysics`), the routed message sink for lines that keep their level token (`logHost`: Unreal's
`RouteOGMessage`), the bodies' engine facts (`makeBodyRequest`, `bodyKeyOf`), the input provider's wrap, and the component
bookkeeping (`teardownComponents`, `forgetComponents`, `onLinkStopping`, `forEachRegisteredId`). The concept is checked in
`start`, where the host is complete (the host holds the runtime as a member). Lines that carry their own `[Level][Tag]` go to the
engine's `logRouted` (Unreal: `RouteOGLevelLine`): `[SimHost.Backend]` (the `[SimHost.` row, task 31; og-sim-session's own since task 36, `SessionLogRoutes.h`) and
`SimulationManager: … initialized` keep the category and level their `UE_LOG`s had.

Since og-session-runtime task 33b the header holds the concept's reference shape and one negative per requirement
(`sessionRuntimeHostSelfCheck`): a `bool` return for each of the thirteen `void` hooks (each is called as a statement), a
type that converts for `makeBodyRequest` and `wrapInputProvider`, a 32-bit key for `bodyKeyOf` (Unreal's key is an actor's
address), and a mutable host and a mutable request for the two const parameters. Its 37 deletion and weakening mutants are
all killed.

## 5. The traits

`TraitsT` names the game's engine-free facts (`Game`'s statics, `Composition`, `StaticData`, `Simulatable`, `PlayerInput`,
`NetConfig`), the engine's models (`EngineTraits`, `Engine`, `ClockEngine`, `Diagnostics`), the link and the server types (`Link`,
`Server`, `Idle`) and `worldConfig(isAuthority, staticData)`. The Unreal session's are `UESessionRuntimeTraits`
(`TickDriverBackendUImpl.h`). The runtime spells the core systems itself and asserts that the composition names the same types
(the user ruling of 2026-10-24); `Server` and `Idle` come from the traits so the start/stop test can replace them.

## 6. The client's registration

`tryRegisterPrediction` is the client's pending record (bodies created, queued) moved from the Unreal adapter's `tryRegister`;
the adapter's hooks object creates the bodies, runs the game's `afterBodiesCreated` and polls the outcomes. The adapter keeps the
component map and maps the status onto the component's retry loop.

## 7. Threads: the og-net I/O thread and the stopped drain

`SessionStart::netIoThread`, when an engine knows og-net's I/O thread, makes the prediction role's `NetIo` row exact
(`SessionThreadChecks::setNetIoThread`): only that thread passes. Unreal's og-net does not expose its servicing thread, so the
Unreal session leaves it empty and the row keeps its older rule (not the frame, not a step). One scope guard,
`StoppedDrainScope` (`SessionThreads.h`), now sets and clears the stopped-drain flag of both the clock and the lifecycle.

**The latency diagnostics' thread checks** (og-session-runtime task 37). `checkDiagnosticsOp(op)` is what the Unreal
diagnostics port's `checkOp` calls (`SessionLatencyDiagnostics-rationale.md` §3): before `start` it checks nothing (the table
is built from the role at `start`); during a client's stopped drain (the clock's `inStoppedDrain`) it checks `DrainStopped`,
the drain's own row, because og-sim-net's receive handlers reach the receipt doors there; otherwise the door's row.

## 8. Held components (task 29's L1)

`SessionHeldForUnregister` (`SessionLifecycle.h`) holds each component an `AfterApplied` unregistration keeps, in order per id;
each `Unregistered` outcome releases the oldest. A second hold for one id no longer replaces the first.

## 9. Codegen: the moved code is optimized now

`UESimulationSession.h` keeps its `OGSIM_OPTIMIZE_OFF` … `OGSIM_OPTIMIZE_ON` pair around its out-of-class members, and the code
step (a) moved stood inside it: the composition's rows, `beginPlay`'s configuration and `endPlay`'s order. This header has no
such pair (og-sim-session's headers have none), so since step (b) that code compiles with the build's optimization: in a
Development build, optimized where it was unoptimized before. The order is the source's in both (the start/stop test and the
smokes' start-up lines check it), and the `static_assert` rows are compile-time, so no row changes meaning. A debugger stepping
through `start` or `stop` sees optimized code; the Unreal adapter's own members are still in its pair.

## 10. The local-player desk (og-brawler-bevy task 51)

`SessionStart::localPlayers` (`SessionTypes-rationale.md` §4) asks for the authority's local-player desk,
`SessionAuthorityPlayers` (`SessionLocalPlayers-rationale.md` §10). It is empty by default, and the Unreal adapter leaves it
empty, so an Unreal session builds no desk and its server's local-player events stay off.

- **Built in `attachServerLink`,** on the runner, right after the server's lifecycle bind, for an authority whose start carries
  the config: the desk is emplaced over the thread checks and the config, and the server's `enableLocalPlayerEvents()` is called.
  That is before the runner's first drain, which og-sim-net's `OG_CHECK` requires so that the event stream holds an `Attached`
  for every connection (`SimNetServer-rationale.md` §17). A client's start never reaches `attachServerLink`, so a client's
  config builds nothing.
- **`authorityPlayers()`** returns the desk, or null without one. The engine adapter calls it on the frame thread after `start`
  returned: `start` waits on the runner's start latch (`waitForStart`), which the runner releases after the configuration, so
  the frame thread sees the desk the runner built.
- **The runner's half** goes through the net hooks: the `NetPort`'s `exchangePlayerEvents(server)` calls the desk's `exchange`
  after each drain when there is a desk, and does nothing when there is none (`SessionNetHooks-rationale.md` §2).
- **The frame's half is the adapter's:** it calls the desk's `poll` with its seat host each frame, and its og-net `admit` hook
  reads `seatsFree()` (`Porting.md` item 10). The runtime does not call `poll`, because the host that creates and removes the
  characters is the adapter's.
- **Its life.** The desk is not reset by `stop` or by the link's stop: it holds no reference to the server or the link, and
  with the server gone the port has nothing to hand it.
- **The test.** `SessionRuntime.OnlyAnAuthorityStartedWithLocalPlayersBuildsTheDeskAndTurnsTheServersEventsOn`: an authority
  without the config has no desk and its server records no `enableLocalPlayerEvents` and no take; with the config the desk
  carries it, the call comes after the lifecycle bind and before the runner's start latch is released, and the runner takes
  the events; a client with the config has no desk.

## 11. A full slot table waits (og-brawler-bevy task 51b, the lead's ruling R1)

`AuthorityBodies::create` returns `false` while the authority world holds `kMaxSimulatableSlots` slots and the request's key holds
none. The authority lifecycle then posts `BodiesPending`, and the host's next registration attempt asks again (`SessionLifecycle.h`,
`run(CreateBodies)`); that is the wait og-brawler-bevy's local co-op design states (§6.3, §6.11). It logs
`[SimHost.Slot] wait=Full owner=<debug name> inUse=<n>` once per key in each full episode. The logged-key set (runner only) is
cleared whenever `create` finds fewer than `kMaxSimulatableSlots` slots held, whenever any key's bodies are released (a slot is
free, so every waiter asks again), and when it holds 256 keys (`kFullWaitsLoggedCap`). So it holds only keys that waited since the
table last had room, and never more than 256. A session that never fills its table logs nothing, so Unreal's smoke tag set is
unchanged.

**Why the set is cleared, not only erased per key (task 51b's review F1, rework 1).** Round 1 erased a key only when that key
acquired or was released. A waiter removed after the host collected its `BodiesPending` answer and before its request was posted
again has neither `bodiesBound` nor `runnerBusy`, so the lifecycle's `requestUnregister` pushes no `Unregister` and no `release`
runs for its key (`SessionLifecycle.h`, `requestUnregister`). Its entry then stayed for the runtime's life: one more per such
waiter, and a key that came back (Unreal's key is its handle's) waited silently. With the clears, a forgotten waiter's entry
lasts at most until the table has room again or any slot is released; the cap bounds a host that adds and removes waiters at a
full table without ever releasing one.

**Why the check is here.** og-tickdriver's `TickSlotTable::acquire` answers a full table on the authority with an `OG_CHECK`, a
caller's error there, and that contract stays. With seats, a full table is reachable in a correct session: at 8 seats a Leave and
a Join of one index in one frame, or a disconnect and a new connection before the departed character's release, queue the new
character's `CreateBodies` before the runner has applied the old one's `unregisterCharacter`, whose callback releases the slot
(`run(Unregister)`). Without the check that aborts the authority; G-09 marks it.

**The count.** The world host's `slotsInUse()` (og-simulation-jolt's `JoltTickWorldHost`, its slot table's size), read on the
runner, where every acquire and release runs. `SessionSlotCount` requires it (a negative per shape in `sessionSlotCountSelfCheck`),
and the runtime `static_assert`s it for its engine traits' world host.

**Unreal.** Unreal's sessions run this code. Its full table needs 8 characters plus one more whose bodies are requested before a
departed one's slot is released: a player's departure and another's login handled within one runner step of each other at 8
players (a login while 8 are present is refused by the game mode's player cap). That is possible in principle and has not been
observed or measured. There `OG_CHECK` is `checkf` (`OGAssert.h`): before task 51b a Development server aborted on it and a
Shipping one, with the check compiled out, waited silently (`acquire` returns no slot, which the lifecycle treats as
`BodiesPending`). Now both wait and log one line. Gate 56 records it as an intended difference.

**Tests.** og-sim-session's `HeadlessSession.ACharacterAddedAtCapacityBeforeTheRemovedOnesReleaseWaitsForItsSlot` (ten churn cycles
at 8 characters, each a removal, an addition and an immediate pump; every joiner registers, at least one waits; 50 of 50 cycles
waited over five runs), the co-op scenario's same-frame swap at 8 seats (`HeadlessScenario-rationale.md` §5), and
`HeadlessSession.AWaiterForgottenAtAFullTableLogsAgainWhenItWaitsAfterARelease` (§9 there). Seen failing: with the check removed,
`TickSlotTable.h`'s `OG_CHECK(decision.outcome == BodySlotOutcome::Assigned)` fires; with round 1's per-key erase in place of the
clears, the forgotten waiter's second wait logs nothing (`1 == 2`).
