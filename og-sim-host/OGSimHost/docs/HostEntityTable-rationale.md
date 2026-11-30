<!-- SPDX-License-Identifier: MPL-2.0 -->
# `HostEntityTable.h` — rationale

`HostEntityTable` is the core's bookkeeping of the engine's characters (og-brawler-bevy task 3): what the headless test host
kept in three sets and a counter, and what Unreal's adapter keeps in its component maps. It stores; `SessionHostCore` decides
(`SessionHostCore-rationale.md` §4 and §5). It is templated on the core's entity type and on the port's entity policy
(`HostPort-rationale.md` §3).

## §1 The five collections

| Collection | Keyed by | Holds | Filled | Emptied |
|---|---|---|---|---|
| pending | sim id | the entity as the engine queued it | `queue` (the core's `addEntity`; a second queue of an id replaces the first) | the pump, when the runtime answers `Ready` or `Refused`; `dropPending` |
| registered | sim id | the character's handle | `markRegistered` (false if the id is already there) | `eraseRegistered`; `forget` |
| gone | sim id | nothing | `markGone`: the session or the roster removed the character, and the engine's own removal must not unregister it again | `eraseGone`; `forget` |
| held | sim id | the policy's held token, while the authority's runner creates the bodies | `hold` (a second hold of an id releases the first) | `release`, `releaseAll`; `forget`; the destructor |
| held until unregistered | sim id, oldest first | the policy's held token of a character a client removed itself (§5) | `holdUntilUnregistered` | `releaseOldestUnregistered`, `releaseAllUnregistered`; `forget`; the destructor |

The pending, registered, gone and held collections are ordered maps or sets, so `forEachRegisteredId`, `forEachRegistered` and
`registeredIds` visit the ids in ascending order, as the headless host's set did. The pending map is iterated in the same
order by the pump. The fifth is og-sim-session's `SessionHeldForUnregister`, the type Unreal's adapter holds its removed
components in (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:217`).

## §2 Which handle and which key a character has

`handleOf(simId)` answers, in order: the handle the character was registered with; else its pending entity's handle; else an
empty handle. `findHandle(simId)` is the first only: a pointer to the registered character's handle, or null.

`keyOf(simId)` is the policy's entity key of `handleOf(simId)`, computed when it is asked for (og-brawler-bevy task 3b, A3d).
The table keeps no key. Unreal's handle is a weak pointer to the component and its key is the component's address; when the
component is gone the weak pointer reads null and the key is the empty one, which Unreal passes when it unregisters such a
character (`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:384`,
`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:498`). The authority lifecycle turns that key into a body
key through the host's `bodyKeyOf`, and Unreal's `bodyKeyOf` reads the component the key points at
(`og-simulation-ue: Source/OGSimulationUnreal/TickDriverBackendUImpl.h:72-76`). A key kept from the registration would be the
address of a component that no longer exists. Task 3 kept that key; `HostAttachPort.AGoneComponentIsUnregisteredWithTheEmptyKey`
(og-sim-host's tests) has a mock policy that counts reads of a gone component, and it counted one with the kept key and counts
none now.

The Std key does not depend on the handle, so every answer gives the same key there.

## §3 What `forget` keeps

`forget` (the runtime host's `forgetComponents`) clears the registered, gone, held and held-until-unregistered collections and
keeps the pending one: a character queued by the engine is still the engine's, and stays queued for the pump, which runs only
while a session does (`SessionHostCore::pumpRegistrations`). The headless host cleared its registered and gone sets only;
Unreal also drops its held components and its components held until unregistered
(`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:390-396`), and the table does all four. Dropping a hold
releases its held token through the policy and releases no bodies: the session that owned them is gone.

## §4 The refusal counter

`countRefusal` and `refusals` count the registrations the runtime refused, for the tests (every scenario asserts zero).

## §5 The hold until a client's own removal is applied (task 3b, A2)

When a client removes its own character and og-sim-session's prediction lifecycle answers that the removal applies later
(`UnregisterRelease::AfterApplied`), the core makes a held token from the removal's handle through the policy and keeps it
(`holdUntilUnregistered`). On Unreal the token is the strong pointer that keeps the component, and with it the actor whose
bodies the release reads, alive until then.

- **`releaseOldestUnregistered(simId, releaseBodies)`** runs when the lifecycle reports `Unregistered` for the id: it hands the
  oldest hold's token to `releaseBodies`, then releases the token. A character removed twice before the first removal is
  applied has two holds, released in order, as Unreal's.
- **`releaseAllUnregistered(releaseBodies)`** does that for every hold, at a client's teardown.
- **`heldUntilUnregistered(simId)`** is the number of holds for the id, for the tests.

**The release goes through the token, not the handle** (og-brawler-bevy task 3b's review, F1). Unreal removes the character
from the component's `EndPlay`, which runs inside the engine's actor destruction, and the same call then marks the actor and
its components as garbage. A weak object pointer reads null for an object marked
as garbage; a strong object pointer's `Get` returns the object. The `Unregistered` outcome arrives frames after the removal,
so by then only the token still reaches the component, and Unreal releases through it
(`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:570-578`,
`og-simulation-ue: Source/OGSimulationUnreal/UESimulationSession.h:407-411`). So the table keeps the token alone, and the core
hands it to the port's `releaseHeldBodies` (`HostPort-rationale.md` §2). The registered paths keep the handle and
`releaseBodies`, where Unreal reads the weak pointer. Measured with og-sim-host's mock attach port, whose handle's key reads 0
once its component is "not alive": `HostAttachPort.AHeldCharacterIsReleasedThroughItsTokenAfterItsComponentIsGone` releases the
bodies once, under the component's live key; released through the handle (task 3b's first version), the key was 0.
