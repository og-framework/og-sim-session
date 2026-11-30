<!-- SPDX-License-Identifier: MPL-2.0 -->
# `HostPort.h` — rationale

`HostPort.h` states what an engine supplies to og-sim-host's core (`SessionHostCore.h`): the **platform port**. It was written
by og-brawler-bevy task 3 against both adapters of the time: og-sim-session's headless test host (rebuilt on this core as the
Std port, `OGSimHostStd/`) and Unreal's session adapter in og-simulation-ue. Unreal does not use the core yet; the port is
shaped so that it can (phase B1u), and `HostAttachPortTest.cpp` (in og-sim-host's `tests/`) builds the core over an
Unreal-shaped mock port to keep that true.

Citations of Unreal files use the form `og-simulation-ue: <path>`, a path inside the og-simulation-ue repository. The doc lint
leaves that form unparsed (it counts it as unchecked), so these documents also lint where og-simulation-ue is not checked out.

## §1 The port is the existing concepts plus three members

Nothing here replaces a concept that exists. The port requires:

- og-sim-session's `SessionEngine` for `Engine` (it refines og-tickdriver's `TickDriverEngine`; the engine's runner models
  `SessionRunner`, both in og-sim-session's `SessionEngine.h`);
- a `ConfigSource` (the same header), which the port passes to `SessionHostCore::start`;
- og-sim-net's link as the runtime's `Link`, with the server and idle types that go with it (`Server`, `Idle`);
- og-tickdriver's `TickDriverRenderSink` for `RenderSink`.

The three new members (og-brawler-bevy layout review M-1):

- **Link ownership**, `kLinkOwnership`: `LinkOwnership::Own` (the port builds and starts its link: the Std port) or
  `LinkOwnership::Attach` (the link belongs to something else and the port finds it: Unreal's net driver owns its lanes, and
  the session finds them through the driver, `og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:262-274`).
  What the core does differently for each is `SessionHostCore-rationale.md` §2 and §3.
- **The entity handle's hold and release**, `EntityPolicy` (§3).
- **The render sink** as a port member, `renderSink()`. The sink type existed; the port now owns one.

## §2 `HostPlatformPort`, member by member

The table is the port as `HostPlatformPort` and `HostPortHooks` (§4) require it: what the Std port supplies, and what Unreal
supplies today in the code the core would take over. The Unreal column is the plan for B1u. og-brawler-bevy task 64's
inventory of Unreal's adapter measured what the port still lacked for Unreal, and og-brawler-bevy task 3b added it:
amendments A1–A7, marked in the table and in §6. Line numbers are those of the tree task 3b was written against.

| Member | What the core does with it | Std port (`StdSessionHost.h`) | Unreal, today |
|---|---|---|---|
| `GameTraits` | the base of the runtime's traits (`HostRuntimeTraits`) | the game's traits, a template parameter | the game half of UESessionRuntimeTraits (`og-simulation-ue: Source/OGSimulationUnreal/TickDriverBackendUImpl.h:197-217`) |
| `Engine`, `engine()` | the runtime's frame engine | `ogsimhoststd::Engine` (`StdPlatform.h`) | SimulationEngineUImpl (`og-simulation-ue: Source/OGSimulationUnreal/UESessionEngine.h`), owned by UETickDriverHost (`og-simulation-ue: Source/OGSimulationUnreal/UETickDriverHost.h:57`) |
| `ClockEngine` | the runtime's clock engine | `ogsimhoststd::ClockEngine` | UESessionClockEngine (`og-simulation-ue: Source/OGSimulationUnreal/TickDriverBackendUImpl.h:208`) |
| `Link`, `link()`, `kLinkOwnership` | passed to the runtime at start; checked at the first frame | the port's own `Lanes` (Own) | UESimNetLanes, found on the og-net driver (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:262-274`; Attach) |
| `Diagnostics`, `diagnostics()` | the runtime's latency-diagnostics port | a no-op `Diagnostics` | UELatencyBudgetDiagnostics (`og-simulation-ue: Source/OGSimulationUnreal/TickDriverBackendUImpl.h:212`) |
| `Server`, `Idle` | the runtime's server and idle types | og-sim-net's `SimNetServer` over the lanes, `SimNetIdle` over the endpoint | the same over UESimNetLanes and OGNetUnreal's SimLaneEndpoint (`og-simulation-ue: Source/OGSimulationUnreal/TickDriverBackendUImpl.h:210-211`) |
| `EntityPolicy` | the entity table's handle, hold and keys (§3) | an empty handle, the key 0x1000 + sim id | the component, kept weakly while registered (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:212`) and held strongly while the runner creates its bodies (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:184`); its keys are the component's address (`og-simulation-ue: Source/OGSimulationUnreal/TickDriverBackendUImpl.h`) |
| `RenderSink`, `renderSink()` | given to the runtime's present each frame | `PoseTable` | the render-target table (`og-simulation-ue: Source/OGSimulationUnreal/UERenderTargetTable.h:35-36`), inside UESessionPresentation |
| `isAuthority()` | the role | the endpoint's role | the net mode is not NM_Client (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:313`) |
| `presentControls()` | the presenter's controls | the defaults with the game's `kParkSnap` (task 4c) | the console variables (`og-simulation-ue: Source/OGSimulationUnreal/UEPresentControls.h`) |
| `logHost(line)` | the runtime host's log line | the peer's sink | RouteOGMessage (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:133`) |
| `onConfigure()`, `bindDiagnosticGates()`, `afterPredictionConfigured()`, `onSessionConfigured()` | forwarded runtime-host hooks | nothing, but `onSessionConfigured()` calls the game's `afterSessionConfigured` (task 4c) | the session registry's add, the diagnostic gates, the resim probe's session line, the game's afterSessionConfigured (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:125-128`) |
| `sampleInput()` | forwarded | nothing | the game binding's sampleInput (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:131`) |
| `beginFrames(driver)`, `endFrames()` | the frame hookup | keeps the driver for `StdSessionHost::frame` | the frame host's tick functions, registered and unregistered (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:130`, `og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:341-346`) |
| `afterVisualization()` | after a client's display refresh | nothing | the game's afterVisualization (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:367`) |
| `presentAuthoritySlice(simId, slice)` | each slice of the authority's presentation | the game's `presentAuthoritySlice` (task 4c) | the game's presentAuthoritySlice (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:359-362`) |
| `afterRegistered(simId, isAuthority, handle)` (A3a) | after a character is registered, with its handle | the game's `afterRegistered`, then seeds the pose table (task 4c) | the game's afterRegistered and the render target, registered from the component's actor (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:487-489`, `og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:526-528`, `og-simulation-ue: Source/OGSimulationUnreal/TickDriverBackendUImpl.h:145-169`) |
| `onUnregistered(simId, runnerKnewIt)` (A3b) | after a character leaves; `runnerKnewIt` is the authority runner's answer to the unregister request, false on a client | the game's `onUnregistered`, then forgets its pose (task 4c) | the game's onUnregistered and the latency forget; on the authority, the render target's removal when the runner knew the id (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:497-503`, `og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:560-561`) |
| `releaseBodies(runtime, simId, handle)` (A3c) | a registered or just-removed client character's bodies, after `onUnregistered` | the runtime's `forgetBodies` and `releaseBodySlot` for the body key | the bodies' release, skipped when the component is gone, the slot release skipped when the actor is (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:562-563`, `og-simulation-ue: Source/OGSimulationUnreal/TickDriverBackendUImpl.h:151-158`) |
| `releaseHeldBodies(runtime, simId, held)` (A2, A3c) | the bodies of a character a client removed itself, when its `Unregistered` outcome arrives or at the teardown, through the held token the table kept (`HostEntityTable-rationale.md` §5) | the same release as `releaseBodies`; the Std key does not need the token | the release through the strong pointer's `Get`, because the component's weak pointer reads null by then (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:570-578`, `og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:407-411`) |
| `makeBodyRequest(runtime, request)` (A4) | the body request for the runtime's `makeBodyRequest` | the body key, the debug name, the role, the runtime's slot for the key and the static data | the game binding's slot request: the replicated slot, `recordAuthoritativeSlot` and the actor's name (`og-simulation-ue: Source/OGSimulationUnreal/TickDriverBackendUImpl.h:107-121`, `og-simulation-ue: Source/OGSimulationUnreal/TickDriverBackendUImpl.h:171-178`) |
| `createBodies(runtime, request, simId, simulatable)` | a client's first-call body creation | the runtime's `acquireAndBind` | the character's own capsule (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:166-173`, `og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:185-188`) |
| `bodiesCreated(simId, simulatable, handle, isAuthority)` (A5) | once a character's bodies exist, on both roles | the fold check, then the game's `afterBodiesCreated` (task 4c) | the fold check and the game's afterBodiesCreated (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:163`, `og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:436-451`) |
| `beforePresent()`, `afterPostPhysics()` (A7) | first and last in the post-physics pass, on both roles | nothing | outside Shipping, the test hitch's sleep; the latency window's tick (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:351-354`, `og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:363`, `og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:368`) |
| `wrapInputProvider(request, provider)` | a client's input provider, before it is queued | unchanged | the latency diagnostics' wrap (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:136-139`) |

What task 3's port did not cover of Unreal's adapter, and where it stands after task 3b:

- **Presentation.** Unreal presents through its presentation object with the binding's park-snap flag
  (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:355`). The inventory found that this is the runtime's
  `present` with the port's controls and render sink (the presentation object's `present`,
  `og-simulation-ue: Source/OGSimulationUnreal/UESessionEngine.h:164-168`), so Unreal's port supplies the controls and the sink.
  The post-physics pass's other two engine steps, the test hitch and the latency tick, are the frame hooks (A7).
- **A client that removes its own character.** Unreal's component removal on a client asks the prediction lifecycle to
  unregister and holds the component until the lifecycle reports `Unregistered`
  (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:542-550`,
  `og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:570-578`). The core now does the same (A2,
  `SessionHostCore-rationale.md` §5).
- **Refusals before the session.** Unreal refuses a registration that arrives without a session and logs it
  (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:425-429`,
  `og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:511-515`). The core's one-attempt registration answers
  `NoSession` then (A1, §6), so the refusal and its log stay Unreal's. The pump still leaves such an entity queued until a
  session exists.

## §3 `HostEntityPolicy`: the handle, the hold and the keys

The entity table (`HostEntityTable.h`) keeps an engine **handle** per pending and per registered character. A handle is
`std::semiregular`: the table copies it, and a character it no longer holds is unregistered with the key of an empty handle,
as Unreal unregisters with an empty key when the component is gone (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:498`).

- `hold(handle)` returns a **held** token, which the table keeps while the authority's runner creates the character's bodies;
  `release(held)` ends it. On Unreal the token is a strong object pointer that keeps the component alive across the
  runner's body creation (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:184`). The Std port's token is empty.
- `entityKeyOf(handle, simId)` is the runtime's `EntityKey` for the character, and `bodyKeyOf(key)` its 64-bit body key (the
  value the runtime host's `bodyKeyOf` returns). The Std key is made from the sim id; Unreal's from the component.
- `debugNameOf(handle, simId)` is the registration request's debug name.

## §4 `HostPortHooks`: the hooks that take the runtime's types

Eight hooks take types the port cannot name in its own definition: the tick driver, the runtime, the body request and the
authority's presentation slice all depend on `HostRuntime<Port>`, which is built from the port. They are member templates of
the port, and `SessionHostCore` checks them with the real types (`HostPortHooks<Port, Driver, Runtime, BodyRequest,
Simulatable, InputProvider, Slice>`) where those types exist.

The five that make, release and report a character's bodies are their own concept, `HostBodyHooks` (`makeBodyRequest`,
`createBodies`, `bodiesCreated`, `releaseBodies` and `releaseHeldBodies`), and the two entity hooks and the two frame hooks of `HostPlatformPort` are
`HostEntityHooks` and `HostFrameHooks`. They are split out so that the self-checks (§5) can test each with small stand-in
types instead of a whole port.

## §5 The self-checks

`hostPortSelfCheck` gives each concept a conforming shape and negatives:

- **`HostEntityPolicy`:** one negative per requirement: the hold returns the held token (not the handle), the release takes
  the held token, the body key is 64-bit, the entity key takes the sim id, the handle is copyable and default-constructible.
- **One amendment, at least one negative (task 3b):** A1 (`tryRegisterNow` answering the runtime's `RegisterStatus`; a
  `bindStepFor` without the empty answer; a `removeEntity` without the handle), A2 (one table shape per `HostUnregisterHold`
  requirement, each missing only that member, and one that releases a hold through the handle; a `releaseHeldBodies` that
  takes the handle), A3a (`afterRegistered` without the handle), A3b (`onUnregistered` without the runner's answer), A3c
  (`releaseBodies` without the handle), A3e (`findHandle` by value; the ids without their handles), A4 (`makeBodyRequest`
  without the runtime), A5 (`bodiesCreated` without the handle), A6 (Unreal's shipped step against the derived one), A7 (no
  hook before the present; no hook after the pass). Each message names its amendment and what it replaced.
- **Seen failing (task 3b and its rework):** with one requirement removed from its concept (for A6, a `hostStepSeconds` that
  always derives), the header check fails on that requirement's negative self-check and on no other. Changing
  `HostUnregisterHold`'s release callback to take the handle also fails the conforming shape, which takes the token.

`HostPlatformPort` is checked where a port is used: in the core's constructor, by the Std port's instantiation and by the mock
attach port's. The core checks itself against `HostRegistration` and `HostHandleLookup`, and its table against
`HostUnregisterHold`, in the same place.

## §6 What the engine calls on the core, and the step (task 3b)

- **`HostRegisterStatus`** is the answer of `SessionHostCore::tryRegisterNow` (A1): the runtime's `Pending`, `Ready` and
  `Refused`, plus `Abandoned` (a client whose roster says the character is the other role's, or which has no link: the
  component stops retrying, as Unreal's `clientBindStep` answers Abandon,
  `og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:430-433`) and `NoSession` (no session yet: the engine
  refuses and logs it itself). `HostRegistration` is the concept of that call, of `bindStepFor` (the runtime's bind step, for
  an engine that asks before it registers) and of `removeEntity(simId, handle)`. The removal takes the engine's handle, as
  Unreal's removal takes the component (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:533`): a
  character registered through `tryRegisterNow` has no table record before `Ready`, though its bodies may exist, so only the
  caller's handle gives its key, its hold and its release (`SessionHostCore-rationale.md` §5).
- **`HostHandleLookup`:** `findHandle(simId)` (a pointer, null for an id that is not registered) and
  `forEachRegistered(fn(simId, handle))`, for the game hooks that read Unreal's id-to-component map today (the brawler's
  authority presentation slice and its input sample, through
  `og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:110-113`) (A3e).
- **`HostUnregisterHold`:** the table's hold of a client's removed character until it is unregistered (A2,
  `HostEntityTable-rationale.md` §5).
- **`hostStepSeconds(requested, tickFrequencyHz)`** is the session's step (A6): the requested step when it is not 0, else one
  tick as a float division (`double(1.f / 60.f)` = 0.016666667535901070 s at 60 Hz, the headless host's). Unreal's step is
  the physics settings' `AsyncFixedTimeStepSize`, 0.016667 in the brawler game's engine configuration, which as a float
  is 0.016666999086737633 s (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:306`,
  `og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:319`): 20 ppm longer, so deriving it would move every step
  deadline of Unreal's session.
