<!-- SPDX-License-Identifier: MPL-2.0 -->
<!-- lint-external-ref: publishRunnerRtt_GameThread -- Unreal's per-frame game-thread RTT publish for the authority runner, deleted by og-session-runtime task 39; kept in the history -->
# `StdSessionLink.h` — rationale

`StdSessionLink.h` is the Std port's link adapter and the server host's port: what Unreal's sim lanes and the server half of
its og-sim-net host are (`og-simulation-ue: Source/OGSimulationUnreal/UESimNetLanes.h`,
`og-simulation-ue: Source/OGSimulationUnreal/UESimNetHost.h`). It was og-sim-session's test file HeadlessSessionLink.h
(og-session-runtime task 32), moved here by og-brawler-bevy task 3 with the changes in §3. It is design §3.6's item 6, "create a
`SimNetLink` when the peer starts, service it each frame, stop it with the peer", plus the runtime's `Link` doors.

## §1 `Lanes`: a `SimNetLink` with the runtime's doors

`ogsimhoststd::Lanes` derives from og-sim-net's `SimNetLink` and adds what `SessionRuntime` calls on its `Link` that the link
itself does not have:

- **The engine's driver doors**, named as Unreal's `IOGNetSimLanes` callbacks: `beforeStart` (start the link on the endpoint, before
  og-net starts), `afterDispatch` (a client's frame service), `beforeStop` (join the runner, run the stop handler, unbind, stop the
  link). `markStarted` and `flushFrame` are the link's own.
- **The runtime's doors:** `hostServiced` (true on a server: the runner services og-net through `SimNetIdle`), `ackSrttSeconds`,
  the step and stopped drains, the stop handler, the authority runner's two callbacks and the client session's bind and unbind.

The link's services and the attached session's hooks live in a private base, `LinkParts`, built before the link: the link holds
both by reference from its constructor on (the order Unreal's lanes keep with their member order and a `static_assert`; bases
are built in the order they are listed, and `LinkParts` is listed before the link, so no assert is needed). The base's members are called
`m_linkServices` and `m_linkSessionHooks` because `SimNetLink` has a private `m_services` of its own, and a second member of that
name in a base made every use ambiguous.

`SessionHooks` forwards the link's session calls to the runtime's doors (`SessionRuntime::onTimingInfoReceived` and the others),
as Unreal's link session does; the client receive stamp goes nowhere (this host keeps no latency diagnostics).

## §2 `ServerHost`: og-sim-net's server host over a port

The runtime builds its `Link::ServerHost` with the endpoint and its own address (`SessionRuntime::attachServerLink`).
`ServerHost` is og-sim-net's `SimNetServerHostCore` over `ServerPort`, which is both the core's services and its session (as
Unreal's server host port is). The port lives in a private base, `ServerPortPart`, so it is built before the core that holds
it by reference: the split og-session-runtime task 31a's Unreal server host uses.

- The round trip is the core's own since og-session-runtime task 39: `SimNetServerHostCore::rttMs` reads og-net's statistics for
  the connection through the endpoint's `stats` (`StdPlatform-rationale.md` §5, `SimNetServerHost-rationale.md` §6). The core
  runs every door on the thread that built it, the authority runner, and og-net's statistics are safe to read there. Until task
  39 the port read them itself (`rttMs`), and the headless lanes had an empty `publishRunnerRtt_GameThread` beside Unreal's copy.
- `receptionTick` and `onLifecycleUnregistering` go to the runtime; the two server stamps and the wire sample
  (`noteWireSample`) go nowhere.

## §3 What changed from HeadlessSessionLink.h

| Was | Is | Why |
|---|---|---|
| namespace headlessSession, a test header | namespace `ogsimhoststd`, the Std port | the host became a product node |
| `LinkParts`, `Lanes` and the channel alias were templated on the game's traits and named the headless runtime | `LinkParts` and `Lanes` take the composition and the runtime type; the channel alias takes the simulatable | the runtime is the core's (`ogsimhost::HostRuntime<StdPort>`), which the link cannot name from the game's traits |
| it included og-sim-session's `SessionRuntime.h` for its types | it includes og-sim-net's channel, link, server-host and transport headers and og-simulation's time estimator | the link needs no runtime definition: it holds the runtime by pointer |

The doors, their order, the services, the hooks and the server host are unchanged.
