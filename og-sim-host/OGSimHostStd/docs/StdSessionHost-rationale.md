<!-- SPDX-License-Identifier: MPL-2.0 -->
# `StdSessionHost.h` — rationale

`StdSessionHost.h` is og-sim-host's Std port and the host built on it (og-brawler-bevy task 3): one process's session over the
C++ standard library and og-net, for an engine-less server, a test, Bevy, and likely Godot. It is og-sim-session's former
headless test host (HeadlessSessionHost.h, og-session-runtime task 32) cut in two: the engine-free registration half became
og-sim-host's core (`SessionHostCore-rationale.md`), and what remains is here. Its engine services are `StdPlatform.h` and its
link adapter `StdSessionLink.h`.

## §1 What it is made of

- **`Diagnostics`:** the runtime's latency-diagnostics port with every stamp a no-op, and the input provider type og-sim-net's
  client takes (`SimNetClient::InputProvider`'s shape).
- **`EntityPolicy`:** the core's entity policy. A Std character is its sim id: the handle and the held token are empty, and the
  entity key, which is also the body key, is 0x1000 + the sim id (the headless host's key).
- **`PoseTable`:** the render sink (§3).
- **`InputMailboxes`:** one input slot per character (§6).
- **`StdGameInstanceHooks`:** the concept the port's game satisfies, and its self-check `stdGameSelfCheck` (§12).
- **`StdPort`:** the port the core is templated on (`HostPort-rationale.md` §2's Std column). It owns the game instance (§12), the
  og-net peer's threads, the lanes, the endpoint, the engine, the diagnostics, the pose table and the mailboxes, and keeps the
  tick driver between `beginFrames` and `endFrames`. Its link ownership is `Own`. Its bodies for the hooks og-brawler-bevy task 3b
  added are §11; the game's forwards are §12.
- **`StdSessionHost`:** the port, then the core, and the frame sequence, the link's lifecycle and the connection handling (§2,
  §5, §7), and the game's `beforeWorldBuild` (§12).

## §2 A peer's lifetime, in Unreal's order

All on the peer's frame thread, the thread that built it inside its `PeerScope` (`StdPlatform-rationale.md` §1):

1. **`open`** is the net driver's start: the lanes' `beforeStart`, og-net's start, og-net's own I/O thread on a client (Unreal's
   `IoMode::OwnThread`; the server stays host-serviced, so its runner services og-net), `markStarted`, and a client's connect.
2. **`startSession`** is `BeginPlay`: it fills the core's `HostStart` (§5), calls the game's `beforeWorldBuild` (§12) and starts
   the session with the shipped `[OGNetcode]` values the caller passes and the static world. A client's og-net I/O thread is the
   session's `NetIo` row (§4).
3. **`frame`** is one engine frame: the frame counter, the lanes' dispatch service (Unreal's `PostTickDispatch`), the core's
   registration pump, the driver's `startFrame` and `endFrame`, and the link's flush (`TickFlush`).
4. **`close`** then **`stopSession`**: on a map change Unreal destroys the net driver before the world's `EndPlay` (in LoadMap), so
   the link's stop (and, through the runtime's stop handler, the client's component teardown) runs first and the runtime's `stop`
   second. The runtime supports both orders; this host takes that one.

## §3 `PoseTable`: the render sink

The presenter applies a character's pose only if the sink holds an anchor for it: it reads `readAnchor(id)` first and skips the
id when that is empty (og-tickdriver's `BasicTickDriverPresenter::applyRenderSnapshot`, in `TickDriverPresenter.h`). So the table holds a position for every
registered id from registration on (og-brawler-bevy design review M-4):

- the port's `afterRegistered` **seeds** the id at the game's `spawnPositionOf(id)`, or at the origin when the game has none
  (§12); `onUnregistered` forgets it;
- `readAnchor(id)` returns the held position: the seed, then the last applied one;
- `applyRootPose(id, position, rotation)` stores the pose, marks it applied and returns the position (an id the table does
  not hold returns nothing);
- `poses()` copies the table for the frame thread to read. A mutex guards the table: the presenter writes it on the frame
  thread, and nothing stops a caller from reading it from another.

Measured (og-sim-host's `StdSessionHost.PosesExistForEveryBrawlerAfterTheFirstPresentedFrame`, over UDP): every character a client
has registered has an applied pose after the first frame that follows its registration. With `readAnchor` returning nothing
(the test's `NoAnchorPoseTable`) no pose is ever applied, on the server or on either client
(`StdSessionHost.WithoutAHeldAnchorThePresenterAppliesNoPose`).

## §4 og-net's I/O thread in the session's thread table

The runtime makes a prediction role's `NetIo` row exact when `SessionStart::netIoThread` is set (og-session-runtime task 31).
Unreal leaves it unset (its og-net servicing thread is not exposed); this host sets it from the thread og-net started
(`PeerThreads::started`), and `startSession` refuses to start a client before that thread runs. The forbidden-thread cases,
`HeadlessSession.AServiceNetOpOffOgNetsIoThreadTripsTheExactRow` (og-sim-session) and
`StdSessionHost.AServiceNetOpOffOgNetsIoThreadTripsTheExactRowOverUdp` (og-sim-host), run a prediction `ServiceNet` op on a fresh
thread and must trip the check.

## §5 The session start

`startSession` asks for 60 catch-up steps and, on the authority, the 0.5 ms idle slack the Unreal smoke prints, and the
backend's high-resolution wait. The static world is the caller's; its physics-only flags are all zero (the core's default,
`SessionHostCore-rationale.md` §3), and the world identity is the endpoint configuration's build identity.

## §6 `InputMailboxes`: input posted on the frame thread, read on the step

`postInput(simId, input)` stores the latest input for a character; `mailboxProvider(simId)` is an input provider that returns the
latest posted input for that character, or the game's neutral input before the first post. The provider runs where the client's
steps run, so each slot has its own mutex, and a provider holds its slot by shared pointer. A caller registers a local character
with the provider (`Entity::provider`); a test may pass any other provider instead (the headless scenario scripts its input per
tick). Measured: `StdSessionHost.ALocalCharacterReadsTheLatestInputPostedForIt` (UDP) sees the authority integrate the posted
input and nothing but it or the neutral input.

## §7 Connections: today's handling behind one function

`admitConnections(prototypeOf, onChange)` is the authority's handling of og-net's connection events, as the headless test did it
inline: a connected client gets the next sim id (from 1) and a character made from `prototypeOf(simId)`; when it disconnects, its
character is removed. `onChange` sees each change, before the removal for a leave. Local co-op (task 51) replaces this one call
site with og-sim-session's seat desk; until then every character has local index 0.

## §8 The UDP backend

`udpBackendOptions(role, bindAddress)` makes og-net's `BsdDatagramBackend` options with the backend's log routed to the peer's
sink. The bind address picks the interface (127.0.0.1 in the tests); the port is the endpoint configuration's `bind.port`, and 0
asks the OS for an ephemeral one, which the backend's `localAddress` then reports. The backend is the caller's and must outlive
the host: the endpoint holds it by reference.

## §9 Members and their order

`StdPort` keeps the game first, then the lanes before the endpoint, and `StdSessionHost` keeps the port before the core, each
with a `static_assert` on the offsets. Members are destroyed in reverse order: the core (and with it the runtime, which holds the
link) first, then og-net's endpoint, which calls the link's transport until it is destroyed, then the lanes, and the game last.
So every game hook the core or the link's stop calls finds the game alive. The lanes-endpoint-runtime part is the headless host's
order, kept across the split.

The port keeps the tick driver as an untyped pointer and casts it back in `driver()`: the driver's type is the runtime's, which
is built from the port, and the port cannot name it in its own member list.

## §10 Differences from the headless host's three files

Every difference between this port (with `StdPlatform.h` and `StdSessionLink.h`) and og-sim-session's former HeadlessPlatform.h,
HeadlessSessionLink.h and HeadlessSessionHost.h. `StdPlatform-rationale.md` §6 and `StdSessionLink-rationale.md` §3 list the
first two files' own changes.

| The headless host | og-sim-host | Where now |
|---|---|---|
| Peer was the runtime's host and did the registration | the registration, outcomes, teardown and start are the core's; `StdSessionHost` is the port plus the core | `SessionHostCore.h` |
| the three sets and the refusal count | the entity table, which also keeps each character's key and handle and the held tokens | `HostEntityTable.h` |
| Peer::keyOf (0x1000 + sim id) | `EntityPolicy::entityKeyOf` | §1 |
| the debug name was "headless" + id | `EntityPolicy::debugNameOf` gives "std" + id | §1 |
| the null render sink | the pose table, seeded at registration | §3 |
| no input mailboxes | `postInput`, `mailboxProvider` | §6 |
| the server's connection handling was the test's | `admitConnections` | §7 |
| og-net's test network only, the host built its backend from the network | any og-net backend, the caller's; UDP through `udpBackendOptions` | §8, `StdPlatform-rationale.md` §4 |
| no hold on the authority | the table holds the entity's handle while the runner creates its bodies (empty for Std) | `SessionHostCore-rationale.md` §4 |
| a leave did nothing for the engine | every leave runs the port's `onUnregistered` (the pose table forgets the id) | `SessionHostCore-rationale.md` §5 |
| the start check of og-net's I/O thread was the host's | it stays the Std host's; the core does not check it (Unreal leaves the thread unset) | §4 |
| members lanes, endpoint, runtime in one class | lanes and endpoint in the port, the runtime in the core; port before core | §9 |

Unchanged: the frame sequence, the open and close order, the session start's values, the registration pump's order and outcomes,
the client's bind step, the teardown on the link's stop, and the first-frame check that a client's link is attached.

## §11 The port's bodies for task 3b's hooks

og-brawler-bevy task 3b added hooks to the port from Unreal's inventory (`HostPort-rationale.md` §2, A3–A7). Their Std bodies
are the lines the core ran itself before, or nothing; task 4c added the game's calls to three of them (§12):

| Hook | Std body |
|---|---|
| `afterRegistered(simId, isAuthority, handle)` | the game's `afterRegistered`, then the pose table's seed; the handle is empty |
| `onUnregistered(simId, runnerKnewIt)` | the game's `onUnregistered`, then the pose forget, whatever the runner answered |
| `makeBodyRequest(runtime, request)` | the request the core built: the body key from the entity key, the debug name, the role, the runtime's slot for the key and the static data |
| `releaseBodies(runtime, simId, handle)` | the runtime's `forgetBodies` (without the slot) and `releaseBodySlot` for the body key, which the core ran before `onUnregistered`; it now runs after it, and the pose forget does not touch the bodies |
| `releaseHeldBodies(runtime, simId, held)` | the same as `releaseBodies` with the empty handle: the Std body key is made from the sim id, so the held token (empty) is not needed |
| `bodiesCreated(simId, simulatable, handle, isAuthority)` | the fold check, then the game's `afterBodiesCreated` (§12); task 3b's body was empty, as the core's own hook had been |
| `beforePresent()`, `afterPostPhysics()` | nothing |

The Std host leaves `HostStart::stepSeconds` at 0, so its step is still one tick of the game's tick rate as a float division.
`StdSessionHost::removeEntity(simId)` passes the core its empty handle (`removeEntity(simId, handle)`); the key it gives is
the one the queued or registered entity's handle gave before, since the Std key is made from the sim id.
A Std client may now remove its own character (`removeEntity`): the core asks the prediction lifecycle to unregister it and
holds it until it is unregistered (`SessionHostCore-rationale.md` §5). No scenario does that; the case
`StdSessionHost.AClientRemovesItsOwnCharacterAndReleasesItsHoldOnceUnregistered` does, over UDP.

## §12 The game instance (og-brawler-bevy task 4c)

The port owns one instance of the game, `GameTraitsT::Game`, and calls it where Unreal's session adapter calls its game. That is
the porting guide's item 8 for this host (og-sim-session's `Porting.md`). Before task 4c the Std hooks at those positions were
empty or presentation only, so a Std game had no per-session state and no hook. The std-game design (og-brawler-bevy, Revision 1,
§4.4 and §5.1) is the specification.

**Ownership.** `StdPort` keeps `Game m_game` as its first member, constructed in place from the trailing arguments of its
constructor; `StdSessionHost`'s constructor passes on its own arguments after the backend and the endpoint configuration (og-brawler's
game takes its configuration there). With none, the game is default-constructed. `game()` on the host and on the port is the instance, for the frame
thread. One host is one game: an authority and two clients in one process have three. §9 gives the destruction order.

**The concept.** `StdGameInstanceHooks<GameT, SimulatableT, StaticDataT, SliceT>` requires:

| requirement | Unreal's game hook it is |
|---|---|
| `beforeWorldBuild(isAuthority, compositionExists, staticData)` | `beforeWorldBuild(world, netMode, compositionExists, staticData)` |
| `afterSessionConfigured(isAuthority)` | `afterSessionConfigured(netMode)` |
| `afterBodiesCreated(simulatable, simId, isAuthority)` | `afterBodiesCreated(simulatable, character, id, isAuthority, netMode)` |
| `afterRegistered(simId, isAuthority)` | `afterRegistered(id, isAuthority)` |
| `onUnregistered(simId)` | `onUnregistered(id)` |
| `presentAuthoritySlice(simId, slice)` | `presentAuthoritySlice(session, id, slice)` |
| `spawnPositionOf(simId) const`, returning `std::optional<glm::vec3>` | none: Unreal reads the capsule |
| a `float` `kParkSnap` | `TraitsT::EngineBinding::kParkSnap` |

Each hook returns `void`. The rule for the names and the order: Unreal's name, and Unreal's parameters in Unreal's order, with
the engine-only ones dropped (the world, the character, the session) and the net mode as `bool isAuthority`. So a later Unreal
delegation reads one to one. The port's constructor checks the concept for `Game`, the traits' simulatable and static data, and
`Game::AuthorityPresentationSlice`. `stdGameSelfCheck` holds a conforming game and ten negatives: eight with one requirement
missing each, `onUnregistered(simId, bool)` (the port's arity), and `beforeWorldBuild(staticData, isAuthority,
compositionExists)` (the design's revision 0). There is no game base class with empty hooks: a game that inherited one would
compile with a hook it forgot.

**The forwards.** Unreal's lines are `og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h`'s.

| Std | what it does | Unreal |
|---|---|---|
| `StdSessionHost::startSession` | `game.beforeWorldBuild(isAuthority(), runtime.configured(), runtime.editStaticData())`, then the core's start | `:304` before the runtime's start at `:324` |
| `StdPort::onSessionConfigured` | `game.afterSessionConfigured(isAuthority())` | `:128` |
| `StdPort::bodiesCreated` | an `OG_CHECK` that every physics declaration has its own and its parent body id, then `game.afterBodiesCreated(simulatable, simId, isAuthority)` | the `DO_CHECK` fold check `:443-449`, then the game `:450` |
| `StdPort::afterRegistered` | `game.afterRegistered(simId, isAuthority)`, then the pose seed (§3) | the game, then the render target: `:488-489` (authority), `:527-528` (client) |
| `StdPort::onUnregistered` | `game.onUnregistered(simId)`, then the pose forget | the game, then the latency forget and the render target: `:500-503`, `:560-563` |
| `StdPort::presentAuthoritySlice` | `game.presentAuthoritySlice(simId, slice)` | `:359-362` |
| `StdPort::presentControls` | `PresentControls{}` with `parkSnap = Game::kParkSnap` | `:355`, the present with the binding's park snap |

The core calls each Std hook at the position where Unreal's adapter calls its game, so the game sees Unreal's order. The
recording case below shows it per peer.

**What differs from the design's §5.1:**

- The fold check is one `OG_CHECK` over both ids. Unreal has two `checkf`s that print the id; `OG_CHECK` takes a literal
  message.
- `presentAuthoritySlice` is an instance hook here. Unreal's is a static of the game, called as `Game::presentAuthoritySlice(*this,
  id, slice)` with the session as its first parameter; the Std game has its instance instead.
- **Threads.** §5.1 has every hook on the peer's frame thread. That holds for every hook except one: on an **authority**,
  `afterSessionConfigured` runs on the session's runner. og-sim-session's runtime configures an authority's session inside the
  runner it starts (`SessionRuntime::runAuthorityLoop`), and og-tickdriver's backend runs that configuration before it releases
  the runner's start latch (`SimulationTickBackend::runAuthorityLoop`). The frame thread waits on that latch inside
  `startSession`, and the latch is mutex-guarded. So the call is ordered after `beforeWorldBuild` and before the frame thread
  goes on, and the game needs no lock for it. Unreal's authority runs the same runtime, so its `afterSessionConfigured` runs the
  same way. A client configures its session on the frame thread. The game's log lines still reach its own peer's log: the
  runner's thread carries the peer's context (`StdPlatform-rationale.md` §1).

**The present controls (N2).** `presentControls()` is `PresentControls{}` with the game's park snap. For a game whose `kParkSnap`
is +∞ (the headless test game's) the controls are exactly `PresentControls{}`; for og-brawler's `BrawlerStdGame` the park snap is
500. Every other field is the presenter's default, as Unreal's console variables are at their shipped defaults.

**The seed (part P of the task).** `afterRegistered` seeds the pose table at `game.spawnPositionOf(simId)`, or at the origin
when that is empty. On the authority the first presented frames then start at the spawn position rather than correcting from the
origin. Nothing simulated reads the pose table.

**The tests:**

- `StdSessionHost.ThePortCallsItsGamesHooksInUnrealsOrderOnEachPeersFrameThread` (og-sim-host, UDP): an authority and one client
  over a recording game. The authority's sequence is `beforeWorldBuild(1, 0)`, `afterSessionConfigured(1)`,
  `afterBodiesCreated(1, 1)`, `afterRegistered(1, 1)`, `onUnregistered(1)`; the client's is the same with 0 for the role. The
  authority's `onUnregistered` comes from `admitConnections`' removal when the client leaves, and the client's from its link's
  stop. `presentAuthoritySlice` is left out of the sequence: the runner publishes the slices, so they are not ordered against
  registration. The authority presents at least one slice, all for id 1, and the client none. Every call is on its peer's frame
  thread except the authority's `afterSessionConfigured`, which is on another thread while the frame thread is in `startSession`.
- `StdSessionHost.ThePresentControlsAreTheDefaultsWithTheGamesParkSnap`: the headless game's controls equal `PresentControls{}`
  field by field.
- og-brawler-tests' `OGBrawlerStdTests` has the brawler's: `BrawlerStdGame.TheStdPortsPresentControlsAreTheDefaultsWithTheBrawlersParkSnap`
  (the defaults with 500) and `BrawlerStdGame.ClientsJoinAtTheirSpawnSlotsAndALeaversSlotGoesToTheNextJoiner` (spawn slots,
  poses, the release, the clients' seed and the pose table's seeds, over og-net's test network).
