<!-- SPDX-License-Identifier: MPL-2.0 -->
# `StdSessionHost.h` — guards

Prohibitions with a tagged site in og-sim-host's `OGSimHostStd/StdSessionHost.h`. Ids are opaque, stable, and retired rather
than reused. The reasoning lives in `StdSessionHost-rationale.md` (§13, the seats).

**If this file and the source disagree, the source is authoritative and this file is stale.**

What the compiler holds is not here: the seat host's shape (`SessionSeatHost`), the game's seat hook (`StdGameInstanceHooks`
and its negatives), `m_admission` before the endpoint (the port's offset `static_assert`), and `open`'s result
(`[[nodiscard]]`).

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
