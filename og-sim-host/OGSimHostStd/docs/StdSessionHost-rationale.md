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
- **`StdAdmission`:** og-net's admit hook on a server: the build identity compare, then the seat desk's free seats (§13).
- **`StdPort`:** the port the core is templated on (`HostPort-rationale.md` §2's Std column). It owns the game instance (§12), the
  og-net peer's threads, the lanes, the endpoint, the engine, the diagnostics, the pose table and the mailboxes, and keeps the
  tick driver between `beginFrames` and `endFrames`. Its link ownership is `Own`. Its bodies for the hooks og-brawler-bevy task 3b
  added are §11; the game's forwards are §12. A client's approved starts are §15.
- **`StdSessionHost`:** the port, then the core, and the frame sequence, the link's lifecycle and the connection handling (§2,
  §5, §7), the game's `beforeWorldBuild` (§12), the seats: the desk's host, the client's roster listing and the refused
  registrations (§13), and the client's start at the authority's state (§15).

## §2 A peer's lifetime, in Unreal's order

All on the peer's frame thread, the thread that built it inside its `PeerScope` (`StdPlatform-rationale.md` §1):

1. **`open`** is the net driver's start: the lanes' `beforeStart`, og-net's start, og-net's own I/O thread on a client (Unreal's
   `IoMode::OwnThread`; the server stays host-serviced, so its runner services og-net), `markStarted`, and a client's connect.
   It returns `false`, after one `[Error][SimHost.Open]` line, when og-net's start fails (a port in use, for example), and
   starts nothing else (§14).
2. **`startSession`** is `BeginPlay`: it fills the core's `HostStart` (§5), calls the game's `beforeWorldBuild` (§12) and starts
   the session with the shipped `[OGNetcode]` values the caller passes and the static world. A client's og-net I/O thread is the
   session's `NetIo` row (§4).
3. **`frame`** is one engine frame: the frame counter, the lanes' dispatch service (Unreal's `PostTickDispatch`), on an
   authority with a seat desk the desk's `poll` (§13), the core's registration pump, the driver's `startFrame` and `endFrame`,
   and the link's flush (`TickFlush`).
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
backend's high-resolution wait. Its third argument, `localPlayers` (empty by default), is the seat desk's configuration: on an
authority it goes into `HostStart::localPlayers`, and a client's is ignored (a client has no desk). The static world is the caller's; its physics-only flags are all zero (the core's default,
`SessionHostCore-rationale.md` §3), and the world identity is the endpoint configuration's build identity.

## §6 `InputMailboxes`: input posted on the frame thread, read on the step

`postInput(simId, input)` stores the latest input for a character; `mailboxProvider(simId)` is an input provider that returns the
latest posted input for that character, or the game's neutral input before the first post. The provider runs where the client's
steps run, so each slot has its own mutex, and a provider holds its slot by shared pointer. A caller registers a local character
with the provider (`Entity::provider`); a test may pass any other provider instead (the headless scenario scripts its input per
tick). Measured: `StdSessionHost.ALocalCharacterReadsTheLatestInputPostedForIt` (UDP) sees the authority integrate the posted
input and nothing but it or the neutral input.

## §7 Connections without a seat desk

An authority started with `localPlayers` seats its players through og-sim-session's desk (§13). Without it, the caller drives
`admitConnections(onChange)` each frame, the authority's handling of og-net's connection events as the headless test did it
inline: a connected client gets one seat, index 0, through the same seat host as the desk's (§13; its id and its character come
from the game's `seatEntity`), and a disconnect vacates it, removing the character. `onChange` sees each change, before the
removal for a leave. Since task 51b the host assigns no id itself: the ids are the game's.

With a desk, `admitConnections` fails an `OG_CHECK`: the desk takes the connection's attach and detach in the order of og-sim-net's
event stream, after the requests that came before them, and reading og-net's connection events as well would seat a connection
twice, or keep a character a Join created after its connection's disconnect was already handled (task 51b's control (b)).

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
| the server's connection handling was the test's | og-sim-session's seat desk, or `admitConnections` without one | §7, §13 |
| the host assigned the sim ids (from 1) | the game's `seatEntity` | §13 |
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
| `onUnregistered(simId, runnerKnewIt)` | the game's `onUnregistered`, then the pose forget, whatever the runner answered, then the id's approved start, if any, is forgotten (§15) |
| `makeBodyRequest(runtime, request)` | the request the core built: the body key from the entity key, the debug name, the role, the runtime's slot for the key and the static data |
| `releaseBodies(runtime, simId, handle)` | the runtime's `forgetBodies` (without the slot) and `releaseBodySlot` for the body key, which the core ran before `onUnregistered`; it now runs after it, and the pose forget does not touch the bodies |
| `releaseHeldBodies(runtime, simId, held)` | the same as `releaseBodies` with the empty handle: the Std body key is made from the sim id, so the held token (empty) is not needed |
| `bodiesCreated(simId, simulatable, handle, isAuthority)` | the fold check, then the game's `afterBodiesCreated` (§12), then, on a client with the client start on, the game's `startFromAuthority` with the approved start (§15); task 3b's body was empty, as the core's own hook had been |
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
| `seatEntity(connection, localIndex, poseOf)`, returning `std::optional<std::pair<uint32_t, SimulatableT>>` (task 51b, §13) | none: Unreal's game mode spawns the pawn, and its roster takes the id |

Each hook returns `void`. The rule for the names and the order: Unreal's name, and Unreal's parameters in Unreal's order, with
the engine-only ones dropped (the world, the character, the session) and the net mode as `bool isAuthority`. So a later Unreal
delegation reads one to one. The port's constructor checks the concept for `Game`, the traits' simulatable and static data, and
`Game::AuthorityPresentationSlice`. `stdGameSelfCheck` holds a conforming game and twelve negatives: nine with one requirement
missing each, `seatEntity` returning the sim id only (§13), `onUnregistered(simId, bool)` (the port's arity), and `beforeWorldBuild(staticData, isAuthority,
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

## §13 Seats (og-brawler-bevy task 51b)

og-sim-session's seat desk (`SessionAuthorityPlayers`, its `SessionLocalPlayers-rationale.md`) decides which seats exist; the Std
host makes and removes the characters. The desk exists on an authority whose `startSession` was given `localPlayers`.

**The poll.** `frame` calls the desk's `poll` with the host's seat host before the core's registration pump, on the frame thread
(the desk's `PollPlayerEvents` row). The seat host (`StdSessionHost::SeatHost`, checked against og-sim-session's `SessionSeatHost`
by a `static_assert` in the constructor) implements the desk's three calls:

| desk call | the host |
|---|---|
| `seatGranted(conn, index)` | asks the game for the seat's entity: `seatEntity(conn, index, poseOf)` returns the sim id and the prototype, or nothing. Nothing answers `false` (the desk frees the seat and sends `SpawnFailed`). Otherwise it records the seat, logs `[SimHost.Seat] granted conn= index= id=`, and queues the entity (owner `conn`, remote, local index `index`, no provider) for the same frame's pump |
| `seatVacated(conn, index)` | forgets the seat, logs `[SimHost.Seat] vacated …` and removes the entity (`removeEntity` handles a pending and a registered one) |
| `refuseConnection(conn)` | logs `[Warning][SimHost.Seat] refused conn=…: the session is full; disconnecting` and asks og-net to disconnect it (a command, safe on the frame thread) |

`poseOf(simId)` is the render sink's anchor, the host's latest authority pose of that id, which a game uses to place a joiner
beside its primary (og-brawler's `BrawlerStdGame`, through `placeAt` before the bodies exist).

**Never `spawnFailed` from inside `seatGranted`** (task 51's review N1): a failure known at once is `return false`. A refusal
that comes later, a registration the runner refuses, reaches the core's `pumpRegistrations(onRefused)`; the host then forgets the
seat, runs the port's `onUnregistered` for the id (the game forgets it), logs `[Warning][SimHost.Seat] spawnFailed …` and calls
the desk's `spawnFailed(conn, index)`. A seat granted or vacated for a connection the host is closing after `refuseConnection` is
handled like any other; the connection's later `Detached` vacates the rest (task 51's review N3).

**The ids are the game's.** The host keeps no counter. og-sim-session's test game (`HsGame`) has its own; og-brawler's
`BrawlerStdGame` takes them from its `BrawlerSeatPolicy` (never reused; exhaustion answers nothing, so `SpawnFailed`).

**The admit hook.** `StdPort` builds og-net's endpoint with a configuration whose `admit` is `StdAdmission`'s (server only; a
caller's own hook is refused by an `OG_CHECK`). It refuses a hello whose build identity differs from the configuration's
(`BuildMismatch`), then, once `startSession` has attached the desk, one that finds no free seat (`ServerFull`, the desk's
lock-free `seatsFree()`, read on og-net's servicing thread, the authority's runner). The identity compare is G-01: og-net skips its
own compare when a hook is set. A handshake that races past the count meets the desk's backstop (`refuseConnection`). The host
detaches the desk in `stopSession` and in its destructor. The hook lives in `m_admission`, declared before the endpoint
(the port's offset `static_assert`).

**The client.** `forEachRosterEntry(fn)` lists the roster entries the client's link holds (og-sim-net's locked bindings, task 50);
they fill once the session is attached, so before `startSession` a client reads og-sim-net's roster as before.
`adoptRoster(prototypeOf, localProvider)` queues an entity for every entry it does not know yet whose bind step is `Ready`: local
(with `localProvider(simId)` and the entry's local index) when the roster says so, remote otherwise. Since og-brawler-bevy task
76b it forwards to `adoptRoster(prototypeOf, localProvider, startGate)` with a gate that always answers `true`; with the client
start off (the default) that overload runs this loop and never calls the gate (§15).

**The tests.** og-sim-session's `HeadlessSession.LocalPlayersJoinAndLeaveEngineFree`, `…TheSeatDesksAdmitHookStillRefusesAnotherBuildIdentity`,
`…AJoinThenADisconnectInOneDrainLeavesNoCharacterForTheDeadConnection` and `…ACharacterAddedAtCapacityBeforeTheRemovedOnesReleaseWaitsForItsSlot`
(`HeadlessScenario-rationale.md` §5 to §8); og-brawler-tests' `BrawlerStdGame.AJoinerOfIndexOneStandsBesideItsPrimaryAtItsFirstAuthorityPose`.

## §14 `open`'s result

`open` returns `bool` and is `[[nodiscard]]`. Before task 51b it `OG_CHECK`ed og-net's start, so a port in use aborted the
process; the C ABI probed the port first to avoid that, which still raced (task 4's A8). Now a failed start logs one line and
returns `false`; the host stays closed and may be destroyed. og-sim-host's `StdSessionHost.OpenOnAPortInUseReturnsFalseWithoutAnAbort`
opens a second server on the first's UDP port: `false`, the line once, no abort.

## §15 The client's start at the authority's state (og-brawler-bevy task 76b)

A client can start each character it adopts from the authority's state its link already holds, instead of from the
prototype's: og-sim-net's held first state, the newest correction of each listed, unregistered character (og-sim-net's
`SimNetLink-rationale.md` §12). No wire change. It is off by default, and Unreal compiles none of this header.

**The game's hook.** `StdGameClientStartHook<Game, Simulatable>` is an optional game member,
`startFromAuthority(simulatable, simId, const StateType& state, authorityTick) -> void`, where `StateType` is the simulatable's
`StateType`. It is not one of `StdGameInstanceHooks`, so `HsGame` and the concept's twelve negatives (§12) are unchanged.
`StdGameClientStartHookWellFormed` is "has the hook, or has no member of that name": the name probe
(`stdGameMemberNames::ClientStartProbe`) is the pattern of og-sim-net's optional host hooks (`SimNetHost-rationale.md` §4a). The
port's constructor `static_assert`s it, so a member of that name with another shape (a mutable state, another return type,
private) does not compile; it would never be called. `stdGameSelfCheck` holds a game with the hook and those three negatives.

**The switch.** `StdSessionHost::startClientsAtAuthority()` is declared `requires StdGameClientStartHook<Game, Simulatable>`, so
a game without the hook cannot turn it on: the refusal is at compile time. It `OG_CHECK`s a client before `startSession`, then
enables og-sim-net's hold (`editBindings().enableFirstStateHold()`) and the port's client starts (`enableClientStarts`).
**Before `startSession`:** the held copies begin at the link's attach, which the client's session start makes (the Std link's
`bindClientSession` calls `SimNetLink::attachSession`, whose `seedFrom` clears every copy), and `enableFirstStateHold` itself
refuses a table that already lists an entry.

**The gated adoption.** `adoptRoster(prototypeOf, localProvider, startGate)`, where the gate is
`bool startGate(uint32_t simId, const StateType& state, uint32_t authorityTick)`:

- **Switch off:** the loop of §13. The gate is never called.
- **Switch on,** for each listed entry the core does not know yet whose bind step is `Ready` (the verdict is og-sim-net's,
  unchanged):
  1. the entry's wait, `{ since, lastWarned }`, inserted at `now` (`monotonicSeconds()`, read once per call) if it is missing;
  2. `heldFirstState(simId)`; none means it waits;
  3. the copy decoded into a value-initialized `StateType` with `readInto`, whose return value is the tick, and the gate asked
     with the state as const;
  4. on `true`: `approveClientStart(simId, { state, tick, now - since })`, the wait erased, and the entity queued exactly as
     §13's loop queues it (local flag, provider and local index).
  5. Otherwise it waits: once `kClientStartWaitWarnSeconds` (2.0) have passed since the wait began or since its last line, it
     logs `[Warning][SimHost.ClientStart] simId= waits to start: seconds= held=` (seconds since the wait began; held is
     whether step 2 found a copy). So the line repeats every 2 s while the wait lasts.
- **After the loop:** the waits of ids not listed this call are forgotten, and every approval whose id the core no longer
  knows is swept (`sweepClientStarts`).
- **The two-argument overload** forwards with a gate that always answers `true`. So a host that turns the switch on without a
  gate of its own still waits for a held state and starts from it.

**Why the sweep.** An approval is consumed by `bodiesCreated` and forgotten by the port's `onUnregistered`.

- **A client's refusal comes after the bodies, so it never leaves an approval.** On a client, `Refused` comes only from
  `SessionLifecycle::finishQueued`. `SessionRuntime::tryRegisterPrediction` queues a registration only on a call after the one
  that ran `bodiesCreated`, which consumed the approval. A verdict mismatch before the bodies is an `OG_CHECK` abort
  (`SessionLifecycle.h:378`), not a refusal.
- **What the sweep covers:** an approved entity that still has no bodies and is removed while the core has no session.
  `SessionHostCore::removeEntity` drops it from the pending entities and returns (`SessionHostCore.h:217-219`) before
  `onUnregistered`, so its approval stays. With a session, `removeEntity` reaches `onUnregistered` and then
  `forgetClientStart`.
- **Why it matters:** a left-over approval would let a later direct `addEntity` of that id pass G-02.
- **No case covers it:** seeing it needs a stop and then a second session on the same host.

**There is no timeout, by design** (og-brawler-bevy's task 76 design, §4.3). A start without ground is unsound, so the wait has
no end of its own: its bound is the terrain provider's contract, and the 2 s line makes a broken contract visible.
og-brawler-bevy's tasks 20 and 58 gate on it.

**The hook call.** `StdPort::bodiesCreated`, after the fold check and the game's `afterBodiesCreated`, inside
`if constexpr (StdGameClientStartHook<Game, SimulatableT>)`, on a client with the switch on:

1. finds the approval, and `OG_CHECK`s that it exists (G-02);
2. calls the game's `startFromAuthority` with the approval's state and tick (G-03);
3. logs `[SimHost.ClientStart] simId= authorityTick= waitedSeconds=`;
4. erases the approval.

**Order and threads.** The hook runs after `afterBodiesCreated` and before the registration is queued: the runtime calls
`bodiesCreated` on the first `tryRegisterPrediction` call that creates the bodies, and the lifecycle's `tryRegister`, which marks
the bindings registered through `markRegisteredIfReady` (`SessionLifecycle.h:368`), runs on a later call. Everything here runs
on the client's frame thread: `adoptRoster`, the core's pump inside `frame` that calls `bodiesCreated`, and the link's stop that
calls `onUnregistered`. The registration's mark does too (`tryRegister` checks `SessionOp::TryRegister`, a frame-thread row of
the prediction table, `SessionThreads.h:76`). So nothing registers the id between the gate's read and the hook. The
approvals need no lock.

**Why the approved state (G-03).** The gate approved that state: og-brawler-bevy's gate opens once the ground around its
position is applied, so the start must be that state, not a newer one. In the Std host the two can differ only when a step runs
between the approval and the bodies: `frame` pumps the registrations before the driver's steps, and an attached client session
drains its corrections at the start of each step (the link's `drainClient_Step`). When `createBodies` succeeds on the first pump
after the approval, a re-read would return the approved copy itself. When it stays Pending for a frame, a re-read would return a
newer one.

**What is not changed.** og-sim-net's verdict and `markRegisteredIfReady` are untouched (`SimNetLink-rationale.md` §12): a held
state never holds back a registration. The Std host waits in `adoptRoster`, before it queues the entity, instead. `SessionHostCore.h`
is not changed either: the approvals and the hook are the Std port's, so the core stays shared with Unreal's future port
(og-brawler-bevy tasks 65 to 67). Unreal starts a client's character at the server actor's location through its own replication,
and does not use this.

**The tests** (og-sim-host, UDP, one authority and one client over `ClientStartGame`, which records `startFromAuthority`):

- `StdSessionHost.AClientWithTheSwitchStartsEachCharacterFromTheStateItsGateApproved`: the client turns the switch on before
  `open`, and after each `frame` calls `adoptRoster` with a gate that refuses its first 5 calls and sleeps 100 ms before the
  `true` on the 6th. Right after that approval the case runs the driver's steps once (`startFrame`, then `endFrame` in block mode
  1), so a newer copy is held when `bodiesCreated` runs, and checks that it is. The client's sequence for its id is
  `afterBodiesCreated`, `startFromAuthority`, `afterRegistered`, `onUnregistered`; there is one start, every call is on the frame
  thread, the hook's tick and script part equal the 6th gate call's, the script part's `integrations` and `inputSum` match the
  authority's first records for the id (the last of them within a tick of the hook's tick), and the entity is first known in
  the frame of the 6th call.
- `StdSessionHost.AClientWaitingToStartLogsEveryTwoSeconds`: a gate that opens 4.5 s after its first call; exactly two waiting
  lines (seconds 2.0 and 4.0, `held=1`), then one start line with `waitedSeconds` of at least 4.5.
- `StdSessionHost.TheClientStartSwitchNeedsTheGameHook`, at compile time: `startClientsAtAuthority` cannot be called on a host
  of `HsGameTraits` and can on one of `ClientStartTraits`.
- `StdSessionHost.AClientEntityAddedOutsideTheGatedAdoptionTripsTheStartCheck` (hidden, `[.][StdSessionHostDeath]`): a direct
  `addEntity` on a client with the switch on aborts at G-02.
