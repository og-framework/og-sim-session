<!-- SPDX-License-Identifier: MPL-2.0 -->
# `SessionHostCore.h` — rationale

`SessionHostCore<Port>` is og-sim-host's core (og-brawler-bevy task 3): the part of a session adapter that every engine
repeats and that does not depend on the engine. It is og-sim-session's `SessionRuntime` host (the runtime's `Host`, a
`SessionRuntimeHost`), and it holds the runtime. The engine's part is the port (`HostPort-rationale.md`).

It was the registration half of og-sim-session's headless test host, the Peer of HeadlessSessionHost.h (og-session-runtime
task 32), cut along the line of what Unreal's adapter also does (og-brawler-bevy layout review M-1):

- the entity table (`HostEntityTable.h`), with the engine handle's hold and release;
- the registration pump and what each lifecycle outcome does;
- the teardown when the link stops;
- the statics door into the session start, and the world it started with, with its identity.

og-brawler-bevy task 3b amended it from task 64's inventory of Unreal's adapter (amendments A1–A7: the one-attempt registration,
a client's own removal, the hooks that carry the engine handle, the port's body request, the step, the frame hooks); each is
named where it acts below.

The frame sequence, the pose table, the input mailboxes, og-net and the link's own lifecycle are not here: they are the Std
port's (`StdSessionHost-rationale.md`), and Unreal's are its own. The core includes no og-net and no Jolt header; the tier
lint's `OGSimHost` row in `module_tiers.psd1` forbids both, og-brawler, and every engine module, the ones of its own tier 4
too (OGNetUnreal, DVolume, ProceduralMountainSide), which the lint's upward-include arm does not see. So the core cannot
reach og-net through Unreal's lane endpoint either. The Std port's row forbids the same engine modules.

## §1 The runtime's traits

`HostRuntimeTraits<Port>` is the port's game traits plus the port's engine, clock engine, link, diagnostics, server and idle,
with `Host = SessionHostCore<Port>`; `HostRuntime<Port>` is the runtime over them. It is what the headless host's
`RuntimeTraits` was, with the engine's types taken from the port instead of fixed.

## §2 Members and their order

The core keeps a reference to the port and holds, in this order, the runtime, the entity table and the world.

- **The runtime is built with the port's diagnostics and engine,** so the port is built before the core and outlives it. The
  Std host keeps the port first and the core second for that reason (`StdSessionHost.h`'s offset assert).
- **The port is a reference, not a base or a member.** A port names `HostRuntime<Port>` in its own definition (its link's type
  needs it), and the core names the port's types: a core inside the port, or deriving from it, would look into an incomplete
  class.
- **Link ownership at destruction.** With `LinkOwnership::Attach` the destructor calls the runtime's `detachLink`, which
  unbinds the runtime from a link that outlives it, as Unreal's session destructor does
  (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:69-74`). With `LinkOwnership::Own` it does nothing: the
  link is the port's and is destroyed after the core, as the headless host's was.
- **The core never builds a link.** It takes `Port::link()` at start. `HostAttachPortTest.cpp` (in og-sim-host's `tests/`)
  builds the core over a mock attach port whose link only its "net driver" can construct; a core that built a link of its own
  does not compile there (og-brawler-bevy task 3's seen-failing run).

## §3 `start`: the statics door, the step and the world identity

`start(hostStart, config, world)` starts the runtime on the port's link with the `SessionStart` that `sessionStartFor(hostStart,
world)` fills:

- the role from the port;
- **the step (A6):** `HostStart::stepSeconds` when the port sets it, else one tick of the game's
  `NetConfig::tickFrequencyHz` as a float division, the headless host's step (`hostStepSeconds`, `HostPort-rationale.md` §6).
  Unreal's step is its physics settings' fixed step, which is not the derived value, so Unreal's port sets it. The Std port
  leaves it 0;
- the catch-up cap, the authority's idle slack, the high-resolution wait and og-net's I/O thread from `HostStart`, which the
  port fills (the Std values are `StdSessionHost-rationale.md` §5; Unreal fills them from its tick host, its runner's idle-slack
  reading and the driver's endpoint, `og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:317-323`);
- the static world from `HostWorld::statics`, with one physics-only flag per shape: `HostWorld::physicsOnlyShapes`, or all zero
  when it is empty (the headless host's rule). A flag count that differs from the shape count fails an `OG_CHECK`;
- **the local players (task 51b):** `HostStart::localPlayers`, og-sim-session's `LocalPlayerAdmissionConfig`, copied into
  `SessionStart::localPlayers`. Empty by default: the runtime then builds no seat desk and og-sim-net's server keeps its
  local-player events off (og-sim-session's `SessionRuntime-rationale.md` §10). The Std host sets it on an authority only
  (`StdSessionHost-rationale.md` §13); Unreal's port leaves it empty.

`sessionStartFor` is public so that a test reads the start exactly as `start` hands it to the runtime, which does not expose it:
`HostAttachPort.TheSessionStartCarriesTheRequestedStepOrOneTick` checks that a requested 0.016666999086737633 s is handed on
bit for bit and that 0 gives `double(1.f / 60.f)`.

The core keeps the `HostWorld` it started with (`world()`). Its `identity` is the 32 bytes the port's og-net endpoint was
configured with as its build identity, so a peer with another world is refused at og-net's handshake. Today the Std port copies
its endpoint configuration's build identity there; design D12 folds the world manifest into it later (task 11).

A port that owns its link has built it before the session starts; `start` checks that `link()` is not null for such a port.
The core does not check an attach port's link: Unreal decides whether a session may start without its driver's lanes before
it reaches the runtime (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:276-292`), and an attach port
keeps that decision.

## §4 Registration

`addEntity` queues a character the way an engine object exists before it is registered; `pumpRegistrations`, which the port
calls once per frame, retries each queued one until it is registered or refused. That is the headless host's pump, unchanged
in order and outcome. Since task 3b each attempt is `tryRegisterNow(entity)` (A1), which an engine that retries on its own
schedule calls directly instead of queueing: Unreal's component retries from its own timer, and queueing it into the pump would
move each attempt to the pump's frame point and order the attempts by sim id.

One attempt:

- **No session:** `NoSession`. The engine refuses and logs it (Unreal does).
- **On the authority:** the runner path (`SessionAuthorityLifecycle::tryRegister`) with the request made from the entity, after
  collecting the lifecycle's outcomes. An authority whose runner lifecycle does not exist yet answers `Pending`.
- **On a client:** the roster's bind step first (`bindStepFor`, the runtime's `bindStep` with the engine's word on whether it is
  local). No step (no link) or a role mismatch is `Abandoned`, as Unreal's `clientBindStep` answers Abandon
  (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:430-433`); `Wait` is `Pending`; then
  `SessionRuntime::tryRegisterPrediction` with the entity's input provider. A client's first call creates the bodies through
  the port's `createBodies` with the request from the port's `makeBodyRequest` (A4).
- **The request** carries the sim id, the policy's entity key and debug name, the owner connection, the local index and the
  engine's word on locality.
- **`Ready`:** the character is recorded with its handle; a client then tells the runtime its bodies are registered
  (`bodiesRegistered`), and the port's `afterRegistered(simId, isAuthority, handle)` runs (A3a). **`Refused`:** counted
  (`HostEntityTable-rationale.md` §4).
- **The client's order, for Unreal's port (task 65b).** On a client the core runs `bodiesRegistered` first and the port's
  `afterRegistered` second. Unreal's adapter runs the game's afterRegistered first, then registers the bodies
  (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:527-528`, whose second line runs `bodiesRegistered`,
  `og-simulation-ue: Source/OGSimulationUnreal/TickDriverBackendUImpl.h:147`). It is task 3's order, not task 3b's. Under the
  core, Unreal's port calls the game in `afterRegistered`, after the bodies are registered; task 65b records whether that
  order matters to the game (the brawler's afterRegistered is roster bookkeeping).

The pump keeps an `Abandoned` entity queued, as it kept every non-ready bind step before task 3b; only `Ready` and `Refused`
leave the queue. (A role mismatch does not get that far in a checked build: the runtime's `bindStep` fails its own check.)

**The hold.** When the authority's lifecycle asks for the character's bodies (the hooks' `bodiesRequested`), the table holds the
entity's handle; the lifecycle's `BodiesBound` or `BodiesPending` outcome for that id releases it. That is Unreal's rule for the
component it holds while the runner creates the bodies
(`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:461-470`). The headless host had no hold.

**The bodies' creation.** When the bodies exist, on either role, the port's `bodiesCreated(simId, simulatable, handle,
isAuthority)` runs (A5): Unreal checks the fold there and runs the game's afterBodiesCreated
(`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:436-451`). The Std body is empty.

**The local index.** An entity carries `localIndex` and `requestFor` copies it into the request, so the authority registers a
client's second local player under its own index (local co-op). og-sim-net's roster keys a character by its owner and local
index, so without the copy a connection's second character registers as index 0 and the roster refuses it
`[Roster.Refused] … reason=DuplicateOwnerSlot` (og-brawler-bevy task 51b's control (a)). Since task 51b the Std host seats its
players through og-sim-session's seat desk (`StdSessionHost-rationale.md` §13).

**Refused registrations (task 51b).** `pumpRegistrations(onRefused)` hands every entity whose attempt answered `Refused` to
`onRefused`, after the pass over the pending entities; the pass still drops it, as before. `pumpRegistrations()` passes a no-op.
The callback runs after the loop, so it may add or remove entities. The Std host frees the refused seat there and tells the desk
(`spawnFailed`), which answers the client `SpawnFailed` (`StdSessionHost-rationale.md` §13).

**The game's lookups (A3e).** `findHandle(simId)` and `forEachRegistered(fn(simId, handle))` give the engine's game the
registered characters' handles (`HostPort-rationale.md` §6).

## §5 Leaving

Every leave runs the port's `onUnregistered(simId, runnerKnewIt)` (A3b). `runnerKnewIt` is the authority runner's answer to the
unregister request: Unreal removes the character's render target only when the runner knew the id
(`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:497-503`). On a client there is no runner and it is false;
a client's render target goes with its bodies. Where a leave releases a client character's bodies, the port's
`releaseBodies(runtime, simId, handle)` runs **after** `onUnregistered` (A3c), Unreal's order: the game, the latency forget,
then the bodies (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:559-564`). The Std body is the runtime's
`forgetBodies` and `releaseBodySlot` for the character's body key, the two lines the core ran itself before task 3b, before
`onUnregistered`. The Std port's `onUnregistered` forgets the character's pose, which does not touch its bodies, so the new
order changes nothing the Std host does.

- **The removal's handle.** `removeEntity(simId, handle)` takes the engine's handle, and the key, the hold and an immediate
  release all come from it, as Unreal's removal takes the component
  (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:533`, its key at `:544`). The table has no record of a
  character registered through `tryRegisterNow` before `Ready`, though its bodies may already exist: a client's first
  attempt creates them, and the authority's runner holds them while the attempt is pending. Task 3b's first version took
  the handle from the table, which gave the empty handle there and released the bodies under the empty key.
  `HostAttachPort.ACharacterRemovedBeforeReadyHasItsBodiesReleasedOnceUnderItsLiveKey` (og-sim-host's tests) removes a
  client character after its bodies exist and before `Ready`: they are released once, under the component's key. The Std
  host passes its empty handle: its key is made from the sim id.
- **The authority removes a character** when the engine says so (`removeEntity`): the queued entry is dropped, and unless the
  session already removed it (gone), the runner is asked to unregister it with its key and the record is erased.
- **A client removes its own character** (`removeEntity` on a client, A2): unless it is gone, the prediction lifecycle is
  asked to unregister it, and the runtime forgets the registration it may still have pending. When the lifecycle answers that
  the removal applies later (`AfterApplied`), the table keeps a held token made from the handle until the lifecycle reports
  `Unregistered`, and that outcome releases the bodies through the token (the port's `releaseHeldBodies`) and then the token
  (`HostEntityTable-rationale.md` §5: on Unreal the removed component's weak pointer reads null by then). Either way the
  record is erased and the runtime forgets the id at once; when the lifecycle answers `Now`, the bodies are released at once
  too, through the handle. This is
  Unreal's component removal on a client (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:542-550`,
  `og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:570-578`). It does not mark the id gone: the engine removed
  it, and nothing will remove it again. Measured over UDP (`StdSessionHost.AClientRemovesItsOwnCharacterAndReleasesItsHoldOnceUnregistered`):
  the record is erased at the removal, one hold is kept, and it is released within the frames that follow. With the
  `Unregistered` outcome ignored, the hold is never released.
- **A client loses a character** when the roster removes it (the lifecycle's `RosterRemoved` outcome for a registered id) or
  when its session tears down: the record is erased and marked gone, the runtime forgets the id, and the bodies are released.
- **The teardown** (`teardownComponents`, a client's, when the prediction lifecycle's teardown says it ran): the characters held
  until unregistered have their bodies released through their tokens (`releaseHeldBodies`), every registered character leaves
  as above, and the runtime forgets its queued registrations.
- **The link's stop** (`onLinkStopping`): a client tears down first, and the teardown must leave no character registered (an
  `OG_CHECK`, Unreal's check at the same place); then every character still registered is unregistered on the runner and marked
  gone.

The client half of this is `HostAttachPort.AClientRegistersFromTheRosterOnALinkItDoesNotOwnAndTearsDownOnLinkStop` (task 3's
review N2): a Std authority and a mock attach client over og-net's test network. The client's link is its mock driver's,
opened with og-net's own I/O thread and connected; the client registers its own character from the roster, and the driver's
close stops the link, which tears the client down. Measured: with the teardown call removed from `onLinkStopping`, the check
above fails. With the whole client branch removed, the character is still unregistered (the loop that follows erases its
record), but its bodies are never released, and the case's `bodyReleases == 1` fails.

## §6 The runtime host's hooks

The core forwards the hooks that are the engine's to the port: `onConfigure`, `bindDiagnosticGates`,
`afterPredictionConfigured`, `onSessionConfigured`, `sampleInput`, `endFrames`, `logHost`, `wrapInputProvider` and, since
task 3b, `makeBodyRequest` (A4: Unreal builds the body request through its game binding's slot request,
`og-simulation-ue: Source/OGSimulationUnreal/TickDriverBackendUImpl.h:107-121`; the Std body is the request the core built
itself before). It does three itself:

- **`beginFrames(driver)`** checks that a client's link session is bound before the port takes the driver: the runtime calls it
  after it attached the link and started stepping, and before any frame, so the link's roster seed and bound flag reach the
  steps by that order (og-sim-net's `SimNetLink-rationale.md` §5; og-sim-session's `SessionRuntime-guards.md` G-06 asserts the
  same order from the runtime's side). The N2 case above runs the check on an attach port's client link.
- **`onPostPhysics`** runs the port's `beforePresent`, presents with the port's controls and render sink, collects the
  lifecycle's outcomes, then on the authority hands each presentation slice to the port, and on a client refreshes the display
  view and runs the port's `afterVisualization`; last, on both roles, the port's `afterPostPhysics` (A7). Unreal sleeps its
  non-shipping test hitch before the present and ticks its latency window last
  (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:349-369`). On an authority the present also drains the
  presenter's registration ring. Unreal branches on whether the session runs prediction, the core on the role; once a session
  has started both are the net mode.
- **`bodyKeyOf`, `forEachRegisteredId`, `teardownComponents`, `forgetComponents`, `onLinkStopping`** are the table's (§4, §5).

## §7 The compile-time contracts

The constructor asserts six things, each with its message: the port models `HostPlatformPort`; its template hooks take the
runtime's own types (`HostPortHooks`); the core models og-sim-session's `SessionRuntimeHost`; the core models
`HostRegistration` and `HostHandleLookup`, and its table `HostUnregisterHold` (`HostPort-rationale.md` §6).
