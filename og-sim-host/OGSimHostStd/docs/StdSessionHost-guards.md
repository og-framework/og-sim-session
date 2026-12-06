<!-- SPDX-License-Identifier: MPL-2.0 -->
# `StdSessionHost.h` — guards

Prohibitions with a tagged site in og-sim-host's `OGSimHostStd/StdSessionHost.h`. Ids are opaque, stable, and retired rather
than reused. The reasoning lives in `StdSessionHost-rationale.md` (§13, the seats; §15, the client's start).

**If this file and the source disagree, the source is authoritative and this file is stale.**

What the compiler holds is not here: the seat host's shape (`SessionSeatHost`), the game's seat hook (`StdGameInstanceHooks`
and its negatives), `m_admission` before the endpoint (the port's offset `static_assert`), `open`'s result
(`[[nodiscard]]`), the client-start hook's shape (`StdGameClientStartHookWellFormed`, asserted in the port's constructor, and
its negatives), and that only a game with that hook can turn the client start on (`startClientsAtAuthority`'s `requires`
clause).

---

## G-01 — the admit hook compares the build identity before anything else

**Tag site:** `StdSessionHost.h`, directly above `if (helloIdentity != m_identity)` in `StdAdmission::decide`.

**The prohibition.** ⛔ Never remove the identity compare from the Std host's og-net admit hook, and never let a seat check
decide before it. A hello whose build identity differs from the endpoint configuration's is refused `BuildMismatch`.

**Why.** og-net's handshake compares the build identity itself only when no admit hook is set
(`ServerHandshake::decideAdmission`, og-net's `Handshake.cpp`): with a hook, the hook alone decides. The Std host installs a
hook on every server to refuse `ServerFull` once the seat desk has no seat free, so the compare must live in the hook.
A host's build identity also folds in what its peers must agree on beyond the code (the C ABI's world identity: the spawn
points and the kill plane, og-brawler-bevy task 4), so without the compare a client with other spawn points or another kill
plane is admitted, and its predictions diverge from the authority's.

**What breaks if it moves.** Below the seat check, a full server answers a client of another build `ServerFull` (the wrong
reason, and a retry would later admit it). Removed, any build is admitted.

**Seen failing (task 51b).** The hook without the compare: `HeadlessSession.TheSeatDesksAdmitHookStillRefusesAnotherBuildIdentity`
fails: the client of identity `0x5B` is admitted and seated (`reason=Rejected reject=BuildMismatch` lines 0 == 1, seats granted
2 == 1).

*Added by og-brawler-bevy task 51b (task 54's N1 and task 51's review N4).*

---

## G-02 — with the client start on, a client's bodies need an approved start

**Tag site:** `StdSessionHost.h`, directly above `OG_CHECK(approval != m_approvedStarts.end(), …)` in `StdPort::bodiesCreated`.

**The prohibition.** ⛔ Never remove this `OG_CHECK`, and never turn it into a branch that skips the start. With the client start
on (`startClientsAtAuthority`), every client entity comes through the gated `adoptRoster`, which approves its start before it
adds the entity, so a client's `bodiesCreated` always finds an approval.

**Why.** An entity added any other way, a direct `addEntity` on a client (og-brawler-bevy's direct add of its own brawler,
before its task 76d), has no approved state. Without the check it registers at its prototype's state and the game's
`startFromAuthority` is never called: the start the switch promises silently does not happen, and the character stands where
its prototype put it, on ground no gate checked.

**What breaks if it moves.** Below the hook call, the call reads the map's end iterator. As a branch that returns, the entity
registers with no start and no line says so.

**Seen failing (task 76b).** `StdSessionHost.AClientEntityAddedOutsideTheGatedAdoptionTripsTheStartCheck` (hidden,
`[.][StdSessionHostDeath]`) adds the client's own character directly with the switch on; the run aborts at this check
(`OG_CHECK failed: approval != m_approvedStarts.end()`). With the check replaced by `if (approval == m_approvedStarts.end())
return;` the character registers with no `startFromAuthority` call and the case reaches its `FAIL`.

*Added by og-brawler-bevy task 76b.*

---

## G-03 — the start is the state the gate approved: never re-read the held copy

**Tag site:** `StdSessionHost.h`, directly above `m_game.startFromAuthority(simulatable, simId, std::as_const(approval->second.state),
approval->second.authorityTick);` in `StdPort::bodiesCreated`. The approval is erased after the call and its line.

**The prohibition.** ⛔ Never hand the game's `startFromAuthority` anything but the approval's state and tick: not a fresh
`heldFirstState(simId)` read, not a newer correction.

**Why.** The gate, `adoptRoster`'s `startGate`, approved that state. og-brawler-bevy's gate opens once the ground around that
state's position is applied (its task 76 design, §4.3: 76b starts from the state the gate approved). A held copy read later is newer
than the approval whenever a step ran between the approval and the bodies, for example when `createBodies` stays Pending for a
frame, and its position may be off the ground the gate checked.

**What breaks if it moves.** A re-read starts the character at a state the gate never saw. Nothing fails at once; the character
starts on ground that may not be there.

**Seen failing (task 76b).** `StdSessionHost.AClientWithTheSwitchStartsEachCharacterFromTheStateItsGateApproved` runs the
driver's steps once after the approval, so a newer copy is held when `bodiesCreated` runs. With the hook given a re-read
(`heldFirstState(simId)->readInto(…)`) the hook's tick is later than the approved one (137 against 131) and the case fails.
Without those steps the re-read returns the approved copy and the mutant survives: the Std host's `frame` pumps registrations
before its steps, and an attached client session drains its corrections at the start of each step (§15 of the rationale).

*Added by og-brawler-bevy task 76b.*
