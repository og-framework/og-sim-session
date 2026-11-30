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
- **`StdPort`:** the port the core is templated on (`HostPort-rationale.md` §2's Std column). It owns the og-net peer's threads,
  the lanes, the endpoint, the engine, the diagnostics, the pose table and the mailboxes, and keeps the tick driver between
  `beginFrames` and `endFrames`. Its link ownership is `Own`. Its bodies for the hooks og-brawler-bevy task 3b added are §11.
- **`StdSessionHost`:** the port, then the core, and the frame sequence, the link's lifecycle and the connection handling (§2,
  §5, §7).

## §2 A peer's lifetime, in Unreal's order

All on the peer's frame thread, the thread that built it inside its `PeerScope` (`StdPlatform-rationale.md` §1):

1. **`open`** is the net driver's start: the lanes' `beforeStart`, og-net's start, og-net's own I/O thread on a client (Unreal's
   `IoMode::OwnThread`; the server stays host-serviced, so its runner services og-net), `markStarted`, and a client's connect.
2. **`startSession`** is `BeginPlay`: it fills the core's `HostStart` (§5) and starts the session with the shipped
   `[OGNetcode]` values the caller passes and the static world. A client's og-net I/O thread is the session's `NetIo` row (§4).
3. **`frame`** is one engine frame: the frame counter, the lanes' dispatch service (Unreal's `PostTickDispatch`), the core's
   registration pump, the driver's `startFrame` and `endFrame`, and the link's flush (`TickFlush`).
4. **`close`** then **`stopSession`**: on a map change Unreal destroys the net driver before the world's `EndPlay` (in LoadMap), so
   the link's stop (and, through the runtime's stop handler, the client's component teardown) runs first and the runtime's `stop`
   second. The runtime supports both orders; this host takes that one.

## §3 `PoseTable`: the render sink

The presenter applies a character's pose only if the sink holds an anchor for it: it reads `readAnchor(id)` first and skips the
id when that is empty (og-tickdriver's `BasicTickDriverPresenter::applyRenderSnapshot`, in `TickDriverPresenter.h`). So the table holds a position for every
registered id from registration on (og-brawler-bevy design review M-4):

- the port's `afterRegistered` **seeds** the id at the origin; `onUnregistered` forgets it;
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

`StdPort` keeps the lanes before the endpoint, and `StdSessionHost` keeps the port before the core, each with a `static_assert`
on the offsets. Members are destroyed in reverse order: the core (and with it the runtime, which holds the link) first, then
og-net's endpoint, which calls the link's transport until it is destroyed, then the lanes. That is the headless host's order
(lanes, endpoint, runtime), kept across the split.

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
are the lines the core ran itself before, or nothing:

| Hook | Std body |
|---|---|
| `afterRegistered(simId, isAuthority, handle)` | seeds the pose table, as before; the handle is empty |
| `onUnregistered(simId, runnerKnewIt)` | forgets the pose, as before, whatever the runner answered |
| `makeBodyRequest(runtime, request)` | the request the core built: the body key from the entity key, the debug name, the role, the runtime's slot for the key and the static data |
| `releaseBodies(runtime, simId, handle)` | the runtime's `forgetBodies` (without the slot) and `releaseBodySlot` for the body key, which the core ran before `onUnregistered`; it now runs after it, and the pose forget does not touch the bodies |
| `releaseHeldBodies(runtime, simId, held)` | the same as `releaseBodies` with the empty handle: the Std body key is made from the sim id, so the held token (empty) is not needed |
| `bodiesCreated(simId, simulatable, handle, isAuthority)` | nothing, as the core's own hook was |
| `beforePresent()`, `afterPostPhysics()` | nothing |

The Std host leaves `HostStart::stepSeconds` at 0, so its step is still one tick of the game's tick rate as a float division.
`StdSessionHost::removeEntity(simId)` passes the core its empty handle (`removeEntity(simId, handle)`); the key it gives is
the one the queued or registered entity's handle gave before, since the Std key is made from the sim id.
A Std client may now remove its own character (`removeEntity`): the core asks the prediction lifecycle to unregister it and
holds it until it is unregistered (`SessionHostCore-rationale.md` §5). No scenario does that; the case
`StdSessionHost.AClientRemovesItsOwnCharacterAndReleasesItsHoldOnceUnregistered` does, over UDP.
