<!-- SPDX-License-Identifier: MPL-2.0 -->
# `StdPlatform.h` — rationale

`StdPlatform.h` is the Std port's engine: what an engine already has before it hosts a session (a clock, a log, threads, a
runner, an executor and an og-net peer), written over the C++ standard library and og-net. It was og-sim-session's test file
HeadlessPlatform.h (og-session-runtime task 32), moved here by og-brawler-bevy task 3 with the changes in §6. The host that uses
it is `StdSessionHost.h`; the link adapter is `StdSessionLink.h`. On Unreal the same parts are the session engine, the
authority runner and OGNetUnreal's lane endpoint (`og-simulation-ue: Source/OGSimulationUnreal/UESessionEngine.h`,
`og-simulation-ue: Source/OGSimulationUnreal/UEAuthorityRunner.h`).

## §1 One peer, one context

`ogsimhoststd::PeerContext` is what Unreal has once per process: the log (`UE_LOG` and the log routes) and the frame counter
(`GFrameCounter`). A process may run several peers (the tests run an authority and three clients in one), so each peer has its
own context, and every thread a peer owns finds it through the thread-local `t_peer`:

- the peer's frame thread sets it (`PeerScope`) before it builds the peer;
- every thread the peer starts inherits it from the thread that starts it: `PeerThreads::startThread` (og-net's I/O thread and
  the executor's worker) and `Runner` (the authority runner) copy the starting thread's `t_peer` into the new thread.

So a line logged anywhere in a peer, by the runtime, og-sim-net, og-net or the Jolt world host, lands in that peer's sink. The
sink is called from every thread the peer has, so it must be safe to call concurrently (the tests' sink takes a mutex). A
process that wants one log for all its peers gives every peer's context the same sink.

The frame counter is shared for a reason found by running it: until og-session-runtime task 33b the runtime built a second
engine inside its worlds (`SessionRuntime::Worlds`, default-constructed), and the Jolt world host checks the frame number its
shadow world was restored on against its own engine's (`JoltTickWorldHost::overwriteShadowPoses_GameThread`). With one counter
per engine instance that check failed on the first frame. On Unreal every engine instance reads `GFrameCounter`; here every
engine of a peer reads its context's `frames`. Since task 33b `Worlds` builds its world host on the adapter's engine, so a
peer has one engine (and one executor thread, not two); the counter stays the context's, which needs nothing more.

## §2 `Engine`: the SessionEngine model

`ogsimhoststd::Engine` models og-sim-session's `SessionEngine` (`SessionEngine.h`; the `static_assert` below the class says so):

- **Time:** `std::chrono::steady_clock` in seconds, the same clock og-net's `StdHostServices::nowSeconds` reads, so the receive
  stamps og-net hands the link and the times the session reads agree (on Unreal both are `FPlatformTime::Seconds`).
- **The executor:** og-tickdriver's `ThreadChainExecutor`, one worker thread per engine, in order. Its `deferUntil` always
  returns false, so the driver's end of frame waits for the step instead of deferring (`ThreadChainExecutor-guards.md` G-01).
- **The runner factory:** `startRunner` builds a `Runner` (§3).
- **`kHostDiagnostics`** is true, as on a non-Shipping Unreal build.

## §3 `Runner`

A `std::thread` that runs the runtime's body once, the start latch (`waitForStart`, `releaseStart`) the runtime's authority start
waits on, and the stop flag the authority loop polls. `join` sets the flag and joins; a second `join` does nothing (the link's stop
and the runtime's stop both join). `Host::sleepUntil` sleeps on the steady clock.

## §4 `Endpoint`: the og-net peer, over any backend

`ognet::NetEndpoint` over a datagram backend, with the members og-sim-net's link, transport, server host and idle need
(`SimNetLinkEndpoint`, `SimNetServerHostEndpoint`, `SimNetIdleEndpoint`). The backend is chosen at construction: og-net's
`BsdDatagramBackend` (UDP) for a real peer, og-net's test network (`VirtualBackend`) for og-sim-session's headless test.

**The endpoint type does not depend on the backend.** A simulatable names one owner type for each role
(`SimulatableOwnerTraits`), and og-sim-net's channel type names the endpoint type (`ogsimhoststd::Channel`, `StdSessionLink.h`).
One game type, the headless test's, runs over both backends, so the backend is behind a small virtual interface (`Net`, one
`NetOf<Backend>` per backend type) that holds the `NetEndpoint<PeerThreads, Backend>` itself. og-net's endpoint already erases
its backend into function pointers, so the backend's optional reports (its local address and its receive-error counts) behave
exactly as they would under a `NetEndpoint` held directly.

Two additions to og-net's endpoint:

- **Connection events for the engine.** The transport installs its own connection handler; the endpoint keeps it and installs one
  of its own in front of it, which records each event for the frame thread (`takeConnectionEvents`) and then forwards it. On a
  server this is how the engine learns that a client connected or left, as Unreal learns it from its net driver. On a client it
  keeps the server's connection id for the round trip (§5).
- **The high-resolution wait** is the backend's when it reports one (`BsdDatagramBackend::hasHighResolutionWait`), and false
  otherwise (the test network has none).

`noteDelivered` does nothing: on Unreal it feeds the `[OGNet.Window]` row of the driver's diagnostics, which this host does not
have. The endpoint owns og-net's endpoint and holds the backend by reference: the backend outlives the host
(`StdSessionHost-rationale.md` §4).

## §5 Round trips

The link's services ask for the server's round trip (`Endpoint::serverSrttSeconds`), and og-sim-net's server host core reads each
connection's through the endpoint's `stats` (`SimNetServerHost-rationale.md` §6). Both read og-net's own connection statistics
(`ConnectionStats::smoothedRttSeconds`), which og-net publishes under a lock, so any thread may read them. A connection without a
sample reads `ogsimnet::kSimNetLinkNoRttSeconds` on the client and `ogsimnet::kSimNetServerNoRttMs` on the server. Unreal's server
reads the same since og-session-runtime task 39; Unreal's client keeps the engine ping for its timing info (`rttSource=EnginePing`
on the `[SimNet.Host]` line is the runtime's text and does not change).

## §6 What changed from HeadlessPlatform.h

| Was | Is | Why |
|---|---|---|
| namespace headlessSession, a test header in og-sim-session's `tests/` | namespace `ogsimhoststd`, og-sim-host's Std port (`OGSimHostStd/`) | the host became a product node (P-A, og-brawler-bevy task 3) |
| the endpoint held `NetEndpoint<PeerThreads, VirtualBackend>` and took the virtual network's backend | the endpoint takes any og-net `DatagramBackend` and erases it (§4); the host's `open` calls the endpoint's `start`, `startOwnThread`, `connect` and `stop` instead of reaching through a `net()` accessor | UDP (og-net's BSD backend) and the test network run one game type |
| `hasHighResolutionWait` was always false | the backend's, when it has one | the BSD backend reports a real one |
| it included og-net's test network | it includes only og-net's library headers | the Std port is product code; only the tests include the test network |
| the null render sink lived here | the pose table lives in `StdSessionHost.h` | the render sink is a port member (layout review M-1) |
| the engine's check and assert said headlessSession::Engine | they say `ogsimhoststd::Engine` and name what they were | the rename |

Everything else (the peer context and its inheritance, the threads, the runner, the engine's members and the executor, the clock
engine, the connection events, the round trips) is unchanged.
