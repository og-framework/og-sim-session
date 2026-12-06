<!-- SPDX-License-Identifier: MPL-2.0 -->
<!-- lint-external-ref: requestsPerMinute -- the design's fourth config member, dropped with the rate limit (the user's ruling of 2026-11-29) before any code had it; section 2 says so -->
# `SessionLocalPlayers.h` — rationale

The narrative behind `OGSimSession/SessionLocalPlayers.h`: the authority's table of **local-player seats**, which decides
whether a connection's request to seat or free one of its local players is admitted or refused, and the authority's
**local-player desk**, which carries og-sim-net's requests to that table and its answers to the host and back to the clients.
The header keeps its licence, its docs pointer and its code; everything that explains it lives here.

**If this file and `SessionLocalPlayers.h` disagree, the header is authoritative and this file is stale.** Fix this file; do
not soften the header to match it.

There is no guards file. The rules a wrong edit could break are a `static_assert`, an `OG_CHECK` (the desk's thread checks
among them), a concept with its negatives, a `[[nodiscard]]`, or an order a test pins: the refusal order (§4.3), and the
desk's event order and refusal rules (§10.7).

**Provenance.** The table is og-brawler-bevy task 52's (2026-11-30), the desk task 51's (2026-11-30), both from that
initiative's local co-op design, §6.3 ("the seats and the desk"). The desk (§9, §10) moves og-sim-net's ordered local-player
events (`LocalPlayerEvent`, `SimNetLocalPlayers.h`) from the runner to the frame thread, asks the table, calls the host and
sends the refusals back. `SessionRuntime.h` includes the header and builds the desk for an authority that asks for one
(`SessionRuntime-rationale.md` §10).

---

## §1 What it is for

A client with several players on one machine has one og-net connection. Each of its players is a **local player** with a
**local index** (0 to `kRosterMaxLocalIndex`, 7); index 0 is the connection's first player. og-sim-net carries a client's
`Join` and `Leave` requests to the server and the server's refusals back (`SimNetLocalPlayers-rationale.md` §1). Something on
the authority has to decide each request, and this table is that decision, kept pure:

- **no threads, no I/O, no logging, no allocation:** plain values in, an answer out. The desk owns the thread and the
  messages;
- **one table per session,** owned by the authority's desk, on the frame thread: only the host's entity table there knows
  every seat in use, pending ones and host characters included.

A granted request has no reply message of its own: a granted Join becomes the roster Add of the new character, and a granted
Leave its roster Remove (`SimNetLocalPlayers-rationale.md` §1). Only a refusal is sent, as a `LocalPlayerRefusal`.

## §2 The config: `LocalPlayerAdmissionConfig`

| member | default | meaning |
|---|---|---|
| `maxPerConnection` | 1 | the local indices a connection may hold: `0 .. maxPerConnection - 1` |
| `maxTotal` | `kMaxSimulatableSlots` (8) | the session's seats: connections' seats plus host characters (§6) |
| `seatPrimaryOnAttach` | `true` | the desk seats index 0 when a connection attaches (§10.3), and the table refuses a Leave of index 0 (`PrimaryStays`) |

- **The struct is declared in `SessionTypes.h`** since og-brawler-bevy task 51, because `SessionStart::localPlayers` names it
  (`SessionTypes-rationale.md` §4). `isValidAdmissionConfig` and its `static_assert` stay here.
- og-sim-session may not include og-brawler, so the game passes its numbers in.
- **The bounds** are `1 <= maxPerConnection <= kRosterMaxLocalIndex + 1` (8) and `1 <= maxTotal <= kMaxSimulatableSlots`.
  The upper bounds are what the rest of the stack can carry: a roster entry's local index stops at 7
  (`SimNetRoster.h`), and og-simulation has `kMaxSimulatableSlots` (8) simulatable slots (`BodySlotOccupancy.h`).
- `isValidAdmissionConfig` states them as a `constexpr` function; the constructor `OG_CHECK`s it, and a `static_assert` checks
  that the defaults pass and that `kMaxSimulatableSlots` fits `maxTotal`'s `uint8_t`.
  - `OG_CHECK` is live in Unreal and in og-sim-session's headless test executable. The standalone CMake test executable
    compiles it out in Release (`tests/README.md`).
  - With an invalid config and the check compiled out, `admit` still refuses an index above `kRosterMaxLocalIndex`, and
    answers `SessionFull` when no holder (§3) is free, so it never shifts past bit 7 or writes past its array.
- **No request allowance.** The design's config had a fourth member, `requestsPerMinute`, with a `Busy` refusal. Both were
  dropped by the user's ruling of 2026-11-29: og-net's `Control` lane already limits each connection's message rate
  (`SimNetLocalPlayers-rationale.md` §3). So `admit` takes no time.

## §3 The state

- **One bit per seat.** `LocalPlayerSeatSet` holds a connection's seats as the bits of a `uint8_t`, bit *i* for local index *i*.
  A `static_assert` checks that `kRosterMaxLocalIndex` fits. `contains` answers `false` for an index above it.
- **Holders.** The table keeps `kMaxSimulatableSlots` holders, each a connection id and its seat set.
  - A holder whose set is empty is free. The connection id is not used as a marker.
  - **There is always a free holder when a Join needs one.** `admit` looks for a holder only after `seatsFree() > 0`, so
    `seatsHeld() < maxTotal <= kMaxSimulatableSlots`. Each non-empty holder has at least one seat, so fewer than
    `kMaxSimulatableSlots` holders are in use. An `OG_CHECK` states it.
- **Counts:** `seatsHeld()` (the bits set across all holders) and `hostCharacters()` (§6).

## §4 `admit`

`admit(op, conn, localIndex)` returns `std::nullopt` for "admitted", or the `LocalPlayerRefusal` to send.

### §4.1 What an admitted request does

- **A granted Join takes the seat at once.** The next request, from any connection, sees it. If the host then cannot create
  the character, the desk frees the seat again with `vacate` and sends `SpawnFailed` (§10.5).
- **A granted Leave changes nothing.** The desk frees the seat with `vacate` (§10.3). A refusal changes nothing either.
- `SessionLocalPlayers.EveryOpSeatStateAndIndexAtTheTwoCaps` checks both: after each row, the table equals its state before
  the call, except for the one seat a granted Join adds.

### §4.2 The reasons

The reasons are og-sim-net's `LocalPlayerRefusal` (`SimNetLocalPlayers.h`; their values and meanings are
`SimNetLocalPlayers-rationale.md` §3). `admit` gives five of the seven:

| reason | `admit` gives it when |
|---|---|
| `IndexOutOfRange` | `localIndex >= maxPerConnection` (any op) |
| `PrimaryStays` | a Leave of index 0 while `seatPrimaryOnAttach` |
| `AlreadySeated` | a Join of an index the connection holds |
| `NotSeated` | a Leave of an index the connection does not hold |
| `SessionFull` | a Join when `seatsFree() == 0` |

- `NotSupported` is the server's, with local-player events off (`SimNetServer-rationale.md` §17).
- `SpawnFailed` is the desk's: the seat was admitted, but the host could not create the character.
- There is no "connection full" reason. With indices limited to `0 .. maxPerConnection - 1`, a full connection can only get
  `AlreadySeated` or `IndexOutOfRange`.

### §4.3 The order

The checks run in this order, the one og-brawler-bevy's backlog fixed over design §6.1's reasons, and the first that applies
is the answer:

1. `IndexOutOfRange`;
2. `PrimaryStays`;
3. `AlreadySeated` (a Join) or `NotSeated` (a Leave);
4. `SessionFull` (a Join only).

Where two reasons apply at once, the order decides. Each such pair is pinned by a section of
`SessionLocalPlayers.TheRefusalOrderIsIndexThenPrimaryThenSeatThenSession`:

| both apply | answer | the section's request |
|---|---|---|
| `IndexOutOfRange`, `NotSeated` | `IndexOutOfRange` | a Leave of index 4 and of index 5 at cap 4 |
| `IndexOutOfRange`, `SessionFull` | `IndexOutOfRange` | a Join of index 4 at cap 4 in a full session |
| `PrimaryStays`, `NotSeated` | `PrimaryStays` | a Leave of an unseated index 0 |
| `PrimaryStays`, admitted | `PrimaryStays` | a Leave of a seated index 0 |
| `AlreadySeated`, `SessionFull` | `AlreadySeated` | a Join of a held index in a full session |
| `SessionFull` for a Leave | admitted | a Leave of a held index in a full session |

- Two pairs never meet. `IndexOutOfRange` and `PrimaryStays` cannot both apply, because index 0 is always below the cap
  (`maxPerConnection >= 1`). `IndexOutOfRange` and `AlreadySeated` cannot either, because a seat is only granted below the
  cap, and the cap is fixed for the table's life.
- **Why the order is a test, not a guard.** Moving a check above or below another is an ordering edit, which a tag at one of
  the checks would not stop. The order is not a `static_assert` either: `LocalPlayerSeats` is not `constexpr`.

## §5 `vacate` and `detach`

- `vacate(conn, localIndex)` frees one seat and returns `true`. It returns `false` and changes nothing if the connection does
  not hold that seat, or if the index is above `kRosterMaxLocalIndex`.
- `detach(conn)` frees every seat the connection holds and returns them as a `LocalPlayerSeatSet`, so the caller can free each
  character. For a connection with no seats it returns an empty set.
- `SessionLocalPlayers.DetachReturnsExactlyThatConnectionsSeats` and `SessionLocalPlayers.VacateFreesOnlyThatSeat` pin both.
  Neither touches another connection's seats or the host characters.

## §6 Host characters

A **host character** is one the host adds with no owning connection, such as a bot. It takes a session seat like any player,
so `seatsFree()` counts it.

- `hostCharacterAdded()` returns `false`, and counts nothing, when no seat is free. It is `[[nodiscard]]`: a host that added
  the character anyway would hold more characters than the table counts.
- `hostCharacterRemoved()` with no host character counted is an `OG_CHECK`, and changes nothing.
- `SessionLocalPlayers.HostCharactersTakeSessionSeats`: with one host character and seven seats, the eighth Join is
  `SessionFull`. With host characters left out of the total, it was admitted: a ninth character
  (`"Admitted" == "SessionFull"`, then `9 == 8`; og-brawler-bevy task 52's control).

## §7 `seatsFree()`

`maxTotal - seatsHeld() - hostCharacters()`, never below 0. It is what a Join's `SessionFull` and `hostCharacterAdded` read.
The desk publishes it as an atomic for og-net's admit hook, so a new connection can be refused at its handshake when the session
is full (§10.5).

`SessionLocalPlayers.SeatsPlusHostCharactersNeverExceedMaxTotal` runs 20000 pseudo-random steps (one fixed seed) of every operation on five configs,
against a model of its own. After each step it checks that seats plus host characters never exceed `maxTotal`, that
`seatsFree()` is the rest, and that every connection's seats equal the model's. Each run reaches `maxTotal`, meets
`SessionFull` and a refused host character, and (where the config allows one) grants a Leave.

## §8 The tests

`tests/SessionLocalPlayersTest.cpp`, tagged `[Session][SessionLocalPlayers]`, so `[@og]` and CTest run them.

| case | what it pins |
|---|---|
| `SessionLocalPlayers.TheAdmissionConfigBounds` | §2's bounds and defaults (`STATIC_REQUIRE`), and the constructor keeps the config |
| `SessionLocalPlayers.EveryOpSeatStateAndIndexAtTheTwoCaps` | every op, index (0 to 9 and 255), asker seat state, full or not, and `seatPrimaryOnAttach`, at caps (4, 8) and (1, 8), against §4.3's order; every reason and both grants occur at each cap; a refusal changes nothing |
| `SessionLocalPlayers.TheRefusalOrderIsIndexThenPrimaryThenSeatThenSession` | §4.3's table, with the answers written out |
| `SessionLocalPlayers.HostCharactersTakeSessionSeats` | §6 |
| `SessionLocalPlayers.SeatsPlusHostCharactersNeverExceedMaxTotal` | §7 |
| `SessionLocalPlayers.DetachReturnsExactlyThatConnectionsSeats` | §5 |
| `SessionLocalPlayers.VacateFreesOnlyThatSeat` | §5 |

**Each was seen failing** (og-brawler-bevy task 52). Each mutation of the header was built, run and restored:

| mutation | fails |
|---|---|
| host characters left out of `seatsFree()` | `HostCharactersTakeSessionSeats`, `SeatsPlusHostCharactersNeverExceedMaxTotal`, `DetachReturnsExactlyThatConnectionsSeats` |
| `PrimaryStays` after the seat checks | the order case (`"NotSeated" == "PrimaryStays"`), the table case, the random case |
| `SessionFull` before `AlreadySeated` | the order case (`"SessionFull" == "AlreadySeated"`), the table case, the random case |
| `IndexOutOfRange` after the seat checks | the order case (`"NotSeated" == "IndexOutOfRange"`), the table case, the random case |
| `SessionFull` for a Leave too | the order case (`"SessionFull" == "Admitted"`), the table case, the random case |
| `detach` keeps the holder | `DetachReturnsExactlyThatConnectionsSeats`, the random case |
| `detach` clears every holder | `DetachReturnsExactlyThatConnectionsSeats`, the random case |

## §9 The desk: what it adds to the table

The table answers one request at a time and knows nothing of threads, connections or characters. An authority needs more:

- og-sim-net's server hands over its local-player events on the **runner**, after each drain, in one ordered stream with the
  connections' `Attached` and `Detached` (`SimNetServer-rationale.md` §17). Its refusals must be sent from the runner too;
  og-sim-net's two calls check no thread themselves.
- The table, and the host that creates and removes the characters, live on the **frame thread** (§1).
- A refusal is a message to a client; a grant is not (§1), it becomes the host's character and then the roster's Add.

`SessionAuthorityPlayers`, the desk, joins the two threads. It is og-brawler-bevy task 51's, from the design's §6.3, and it is
the only owner of the authority's `LocalPlayerSeats`.

- **No "vacating" state.** A seat is free the moment its Leave is admitted. The design's reason: the authority lifecycle
  already orders a re-join behind the unregister (both go through one request queue), and a body request that finds no free
  physics slot waits as `BodiesPending` and is retried.
- **No rate limit.** og-net's `Control` lane limits each connection's messages (§2).

## §10 `SessionAuthorityPlayers`

### §10.1 The API and its threads

| member | thread (`SessionOp` row) | what |
|---|---|---|
| `SessionAuthorityPlayers(threads, config)` | any; the runtime builds it on the runner (`SessionRuntime-rationale.md` §10) | builds the table from the config; an `OG_CHECK` requires the authority's thread checks |
| `exchange(server)` | runner (`ExchangePlayerEvents`) | §10.2 |
| `poll(host)` | frame (`PollPlayerEvents`) | §10.3 |
| `spawnFailed(conn, localIndex)` | frame (`PollPlayerEvents`) | §10.5 |
| `hostCharacterAdded()` (`[[nodiscard]] bool`), `hostCharacterRemoved()` | frame (`PollPlayerEvents`) | §10.5 |
| `seatsFree()` | any | §10.5 |
| `config()`, `seats()` | the frame thread's reads | the config, and the table for a reader that wants a connection's seats |

- **Each member that changes state checks its row first** (`SessionThreadChecks::checkOp`; `SessionThreads-rationale.md` §3).
  The two rows are an authority's; a client has neither (a seventh `static_assert` in `SessionThreads.h`).
- **One mutex** guards the two queues the threads share: the events the runner took and the frame has not polled
  (`m_inbound`), and the refusals the frame queued and the runner has not sent (`m_outbound`). It is taken once per exchange and
  twice per poll, never while the host is called or a refusal is sent. Everything else is one thread's: the table, the batch
  being polled and its refusals are the frame thread's; the batch being sent is the runner's.
- **The desk copies the thread checks** (`SessionThreadChecks` holds a pointer to the world host's thread context, which the
  runtime keeps), as `SessionNetHooks` and the other components do.

### §10.2 `exchange(server)`: the runner's half

Called by `SessionNetHooks::beforePump` through the port's `exchangePlayerEvents`, right after `server->drain()`
(`SessionNetHooks-rationale.md` §2). Under the mutex it:

1. takes the drain's events with `takeLocalPlayerEvents`, appending each to `m_inbound` in order;
2. drops each queued refusal for a connection whose `Detached` it takes (§10.4);
3. swaps the queued refusals out.

Then, outside the mutex, it sends each with `sendLocalPlayerRefusal`. A refusal is sent once: the queue it came from is empty
after the swap.

### §10.3 `poll(host)`: the frame's half, event by event

`poll` swaps the taken events out under the mutex and handles them in the stream's order. For each event:

| event | what the desk does | the host's calls |
|---|---|---|
| `Attached(conn)` | without `seatPrimaryOnAttach`, nothing. With it, `admit(Join, conn, 0)`: granted, the seat is the connection's primary | `seatGranted(conn, 0)` |
| | refused (the session filled after og-net's handshake admitted the connection) | `refuseConnection(conn)`, unless the batch holds the connection's `Detached` later (§10.4) |
| `JoinRequested(conn, i)` | `admit(Join, conn, i)`: granted | `seatGranted(conn, i)` |
| | refused | none; the refusal is queued (§10.4) |
| `LeaveRequested(conn, i)` | `admit(Leave, conn, i)`: granted, then `vacate(conn, i)` | `seatVacated(conn, i)` |
| | refused | none; the refusal is queued |
| `Detached(conn)` | `detach(conn)` | `seatVacated(conn, i)` for each seat it held, in index order |

- **`seatGranted` answering `false`** means the host could not create the character: the desk vacates the seat again and queues
  `SpawnFailed` for the Join (index 0 for a primary). The host is not told to vacate a seat whose character it never made.
- **A seat is the table's from the moment it is admitted,** before the host's call: a later event in the same batch sees it.
- **Every host call is made outside the mutex,** so the host may call the desk's frame members (`hostCharacterAdded` and the
  others) from inside them. `spawnFailed` is for a failure after `seatGranted` answered `true`; for one during it, the host
  answers `false`.
- **Index 0 under `seatPrimaryOnAttach`** is seated by the `Attached`, so a client's `Join(0)` is `AlreadySeated` and its
  `Leave(0)` is `PrimaryStays` (§4.3). Without it, index 0 is joined and left like any other.
- At the end of the poll, the batch's refusals go to the outgoing queue under the mutex, except those for a connection whose
  `Detached` the runner took while the batch was being handled (§10.4).

### §10.4 Refusals, and the connections already gone

A refusal is queued on the frame thread and sent on the runner at the next exchange, through og-sim-net's
`sendLocalPlayerRefusal`, which counts it and logs `[SimNet.LocalPlayer] role=server conn= op= index= result=<reason>`. og-net
drops a send to a connection it no longer has, but og-sim-net still counts and logs it (og-brawler-bevy task 50's review,
note N3).

**So the desk sends no refusal to a connection whose `Detached` it has already seen.** "Seen" means taken from the server: the
desk drops the refusal at whichever of four points first knows of the `Detached`:

| the refusal is | the `Detached` is | where it is dropped |
|---|---|---|
| decided in a poll | later in the same batch | not queued (`queueRefusal`) |
| decided in a poll | taken by an exchange during that poll (in `m_inbound` at the poll's end) | not moved to the outgoing queue |
| `SpawnFailed` from `spawnFailed` | taken, not yet polled (in `m_inbound`) | not queued |
| queued, not yet sent | in the exchange's own take | removed from the outgoing queue before the send |

- **The order is what decides, not the connection id.** A refusal is dropped only for a `Detached` that follows the event it
  answers, so after a `Detached` and a new `Attached` with the same id, a refusal for the new connection is sent.
- **The backstop follows the same rule:** an `Attached` refused for a full session calls `refuseConnection` only when the batch
  holds no later `Detached` for it.
- A refusal to a connection that disconnects after the exchange sent it is not prevented; og-net drops it.

### §10.5 `spawnFailed`, the host characters and `seatsFree()`

- **`spawnFailed(conn, localIndex)`** is for a registration that fails after `seatGranted` answered `true` (og-sim-session's
  authority lifecycle reports `Refused` or `BodiesUnresolvable`, `SessionLifecycle-rationale.md` §10.6). It vacates the seat and
  queues `SpawnFailed`. A seat the connection no longer holds (it left, it was detached, or `spawnFailed` already ran) changes
  nothing and sends nothing. The host is not called.
- **`hostCharacterAdded()`** forwards the table's `[[nodiscard]] bool` (§6): `false` when no seat is free, and nothing is
  counted. So seats plus host characters never exceed `maxTotal` through the desk either, with the checks compiled out too
  (task 52's review, note N1).
- **`seatsFree()`** reads an atomic copy of the table's `seatsFree()`, stored (relaxed) after every change the desk makes: a
  grant, a failed spawn, a Leave, a detach, a host character. og-net's `admit` hook reads it on og-net's servicing thread (the
  runner on a dedicated server) to refuse a handshake with `ServerFull` while it is 0; the hook is the host's (og-brawler-bevy
  task 51b). A `static_assert` requires the atomic to be lock-free.
- **The atomic is a hint, the table is the decision.** Two handshakes can pass the hook before a poll seats either. The table
  still decides each `Attached`, and the one that finds the session full is refused with `refuseConnection` (§10.3).

### §10.6 The two concepts

- **`SessionSeatHost`** is what `poll` calls: `seatGranted(conn, localIndex)` returning exactly `bool` (an `int` would convert
  silently), `seatVacated(conn, localIndex)` and `refuseConnection(conn)`, both returning `void`. Its reference shape and six
  negatives (each member missing, each with the wrong return) are in `sessionLocalPlayersSelfCheck`.
- **`SessionPlayerServer`** is what `exchange` calls: og-sim-net's `takeLocalPlayerEvents(fn)` and
  `sendLocalPlayerRefusal(conn, op, localIndex, reason)` returning `void`. Its reference shape and three negatives are beside
  it. og-sim-net's `SimNetServer` models it: the runtime's port instantiates `exchange` with og-sim-net's server in every session
  built over it, so the Unreal and Std hosts' builds check it.

### §10.7 The tests

`tests/SessionLocalPlayersTest.cpp` drives the desk with a fake server (a list of pending events, and the refusal lines it is
asked to send, formatted by og-sim-net's own `formatLocalPlayerLine`) and a fake host (it records each call and can fail a
chosen spawn). The exchange runs on a runner thread that configured the authority's thread context; the poll runs on the test's
thread, the frame.

| case | what it pins |
|---|---|
| `SessionLocalPlayers.TheDeskTurnsTheEventsIntoTheHostsCallsInStreamOrder` | §10.3's table, in the stream's order, for one take and for two takes polled together; nothing reaches the host before the poll; without `seatPrimaryOnAttach` an attach seats nobody |
| `SessionLocalPlayers.TheDeskSendsEachRefusalOnceAtTheNextExchange` | each reason `admit` gives reaches the client as one `[SimNet.LocalPlayer]` line at the next exchange, once; the full-session backstop |
| `SessionLocalPlayers.AJoinThenADisconnectInOneDrainGivesNoRefusalLine` | §10.4: each drop point, the control with no `Detached` (both lines sent), a reused connection id, the backstop |
| `SessionLocalPlayers.ASpawnThatFailsFreesTheSeatAndSendsSpawnFailed` | `seatGranted` answering `false`, for a joiner and for a primary; `spawnFailed` after a grant, and of a seat not held |
| `SessionLocalPlayers.SeatsFreeFollowsEverySeatChangeAndReadsOnAnyThread` | §10.5: the atomic after each kind of change, read on the frame and on the runner; a host character refused when full |
| `SessionRuntime.OnlyAnAuthorityStartedWithLocalPlayersBuildsTheDeskAndTurnsTheServersEventsOn` (`SessionRuntimeStartStopTest.cpp`) | the runtime's wiring (`SessionRuntime-rationale.md` §10) |

**Two hidden cases** (`[.][SessionLocalPlayersDeath]`, run by name) show the thread checks fire, on the test's own thread, where
`OGSimulationTests` reports a failed `OG_CHECK` as a failed case:

- `SessionLocalPlayers.ExchangePlayerEventsFromTheFrameThreadTripsTheCheck`: the exchange called on the frame thread. This
  check is the only thing that keeps og-sim-net's two calls on the runner (task 50's review, note N2).
- `SessionLocalPlayers.PollPlayerEventsFromTheRunnerTripsTheCheck`: the test's thread configures the authority's context, so it
  is the runner, and the frame is another thread; the poll called there.

Each must stop at the check and never reach its `FAIL`.

**Seen failing** (og-brawler-bevy task 51; each mutation built, run and restored byte-equal):

| mutation | fails |
|---|---|
| the exchange puts each event in front of the ones taken before it | the order case (`{ "granted 2/2", "granted 2/1", … } == { "granted 1/0", "granted 2/0", … }`), and 4 more of the 5 cases |
| a refusal queued although its connection's `Detached` follows in the batch | the N3 case, the one-take section (`rig.takeLines().empty()`: `false`) and the reused-id section |
| the poll's end moves every refusal out | the N3 case, the section where an exchange runs during the poll (conn 9's `IndexOutOfRange` line is sent) |
| `spawnFailed` queues `SpawnFailed` for a connection whose `Detached` was taken | the N3 case, the late-spawn-failure section |
| the exchange keeps the queued refusals of a connection whose `Detached` it takes | the N3 case, the next-take section (conn 9's line is sent) |
| the backstop refuses a connection whose `Detached` follows in the batch | the N3 case, the full-session section (`"refuseConnection 2"` appears) |
| the exchange sends nothing | the refusal case, the N3 control and the spawn case (`{  } == { … }`) |
| the exchange sends its queue but never empties it | the refusal case (`rig.takeLines().empty()`: `false`, each line again) |
| a failed spawn keeps its seat | the spawn case (`6 == 7`, `7 == 8`) |
| a late `spawnFailed` sends nothing | the spawn case (`{  } == { "… op=Join index=2 result=SpawnFailed" }`) |
| the atomic not updated after a grant | the `seatsFree` case (`4 == 2`, also on the runner), the refusal and spawn cases |
| the exchange's thread check removed | its hidden case reaches its `FAIL` ("did NOT fire the ExchangePlayerEvents check") |
| the poll's thread check removed | its hidden case reaches its `FAIL` ("did NOT fire the PollPlayerEvents check") |
| `seatGranted` may return anything convertible to `bool` | the build: `SessionSeatHost` self-check `HostSeatGrantedReturnsInt` (`C2338`) |
| the port no longer requires `exchangePlayerEvents` | the build: `SessionNetHooksPort` self-check `PortWithoutPlayerExchange` (`C2338`) |
| the authority's `ExchangePlayerEvents` row on the frame thread | the build: `SessionThreads.h`'s desk-rows `static_assert` (`C2338`) |
| `beforePump` never calls `exchangePlayerEvents` | the tick game's authority-wake order case (entry 3) and the runtime case (`0 > 0` takes) |
| `beforePump` calls it before the drain | the tick game's authority-wake order case (entries 2 and 3 swapped) |
| the runtime ignores the start's config | the runtime case (`nullptr != nullptr`, `0 == 1`) |
| the runtime turns the server's events on without a config | the runtime case (`1 == 0`) and the authority's start transcription (24 events against 23) |
