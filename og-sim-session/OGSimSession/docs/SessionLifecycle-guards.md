<!-- SPDX-License-Identifier: MPL-2.0 -->
# `SessionLifecycle.h` — guards

Prohibitions with a tagged site in og-sim-session's `OGSimSession/SessionLifecycle.h`. Ids are opaque, stable, and retired rather
than reused. The reasoning lives in `SessionLifecycle-rationale.md`.

**If this file and the source disagree, the source is authoritative and this file is stale.**

G-01 to G-08 moved from `UESimulationSession-guards.md` (OGSimulationUnreal) with the code they mark: G-01 to G-05 by
og-session-runtime task 29, when the prediction role's registration and unregistration left the Unreal session for this
engine-free header; G-06 to G-08 by task 30, the authority's (`SessionAuthorityLifecycle`). Each of them
names its old id; those ids are retired there with this file's id as their successor. G-09 to G-12 are new, from og-brawler-bevy
task 74b (which answer belongs to which registration; rationale §4.1, §5.1 and §10.6). What the compiler or a check holds is not
here: each door's thread (its first statement, `SessionThreadChecks::checkOp` against `SessionThreads.h`'s table, the drain's
hooks against the inbox row or, inside the teardown's stopped drain, the stopped-drain row), the role (an `OG_CHECK` in the
constructor), the port (three concepts with one negative per requirement), and, in the Unreal adapter, each line's category and
level (a `static_assert` in the game module's `UESessionClockLineRouteTest.cpp` or
`UESessionKnobsLineRouteTest.cpp`, `UESimulationSession.h` until og-session-runtime task 31).

---

## G-01 — a queued unregistration notifies the executor before it enqueues, behind both tests

**Tag site:** `SessionLifecycle.h`, `enqueueUnregister`, directly above
`if (m_systemsNotified.erase(id) != 0u && m_port.inStorage(id))`, before `client.unregisterCharacter`.

**The prohibition.** ⛔ Keep the systems executor's notify here, before the enqueue, and keep both conditions. Do not move the
notify into the unregister's `applied` hook, and do not drop the notified-set test or the storage test. The enqueued job runs at
the top of the drain that follows (og-sim-net's `SimNetClient::drain` applies its lifecycle queue before the inbox), and
og-sim-net's `unregisterSimulatable` takes the character out of storage before the `applied` hook runs.

**What breaks if the edit is made.**
* Moved into `applied`, or after the drain: a system's `onCharacterUnregistered` reaches a character storage has already freed.
  The brawler's hit routing takes `&view.get<SimulatableBrawler>(id)` there (`BrawlerHitRoutingSystem.h`), so it reads a
  destroyed object.
* The notified-set test dropped: the executor is told of the removal of a character it was never told of (one whose register
  applied while an unregister was pending, `⛔G-02`). The brawler's systems erase by id or by pointer and tolerate it; the pair
  of notifies no longer matches (the tests' balance checks count it).
* The storage test dropped: the notify runs for an id og-sim-net already removed (a roster Remove in an earlier drain), and the
  hook's `view.get<>(id)` has nothing to return.

**What breaks if the tag moves.** Nothing mechanical; `SessionLifecyclePredictionTest.cpp`'s balance checks fail on the first two
edits.

*R0, og-session-runtime task 29:* verified on the tree: `SimNetClient::drain` runs `m_lifecycle.applyPending()` before the
inbox; `brawlerHitRouting::System::onCharacterUnregistered` (`BrawlerHitRoutingSystem.h`) takes `&view.get<SimulatableBrawler>(id)`.

*Was `UESimulationSession-guards.md` G-31 (og-input-latency task P5-17), moved by og-session-runtime task 29.*

---

## G-02 — the registration's executor notify is in its `applied` hook, and not when an unregister is pending

**Tag site:** `SessionLifecycle.h`, `onRegisterApplied`, directly above
`if (m_unregisterRequested.find(id) == m_unregisterRequested.end())`, which guards `m_port.notifyRegistered`.

**The prohibition.** ⛔ The queued registration's executor notify stays here: after og-sim-net's `registerSimulatable` put the
character in storage, on the drain's thread, and only when no unregister request for the id is pending. Do not move it to the
frame thread's finish (`tryRegister` on a queued id), and do not drop the pending-unregister test.

**What breaks if the edit is made.**
* Moved to the frame thread: the notify writes the systems' maps (the hit routing's root-body map, the score map) while a step
  may be reading them on a worker, and every step between the apply and the finish integrated the character with no
  hit-routing or hit-detection entry, so hits on it went unrouted.
* The pending-unregister test dropped: a character unregistered before its registration applied (its pawn ended play in
  between) is registered with the executor by its register job and removed from storage by the unregister job that follows it in
  the same drain, with no notify between (`⛔G-01` found it not notified). The executor keeps a pointer to a destroyed character.
  `SessionLifecycle.AnUnregisterWhileARegisterIsQueued` fails (seen: og-session-runtime task 29's poison P2b).

**What breaks if the tag moves.** Nothing mechanical.

*Was `UESimulationSession-guards.md` G-32 (og-input-latency task P5-17), moved by og-session-runtime task 29.*

---

## G-03 — a queued or registered character's bodies are released only after the step applied its unregistration

**Tag site:** `SessionLifecycle.h`, `requestUnregister`, directly above `return UnregisterRelease::AfterApplied;`.

**The prohibition.** ⛔ When the id is queued or registered and the steps run, the request is posted to the step and the answer is
`AfterApplied`. Do not answer `Now` here. The adapter runs its host work with the release when the answer is `Now` and without it
otherwise (`UESimulationSession::unregisterFromNewFramework` passes `release == UnregisterRelease::Now` as `releaseBodiesNow`),
holds the component, and releases its bodies on the `Unregistered` outcome (`pollOutcomes`) or at the teardown.

**What breaks if the edit is made.** The backend's unregistration releases the character's physics slot, unbinding its bodies from
the bind table on the frame thread (`JoltTickWorldHost::release`). The character is still in storage until a step's drain
applies the queued unregister, and that drain runs at the start of the first step that begins after the request is posted
(`SessionNetHooks::receiveForStep`, which applies the requests before it drains). The frame thread does not wait for the steps: a
step that began before the request was posted, past its drain, can still be running, and it integrates a character whose bodies
are no longer bound. (Before og-input-latency task P5-30 the drain ran after the integrate, so the first step after the post
integrated the character too.)

**What breaks if the tag moves.** Nothing mechanical; a leave in a smoke may survive it when no step falls in the window.

*R0, og-session-runtime task 29:* verified on the tree: `JoltTickWorldHost::release` calls `bindTable().releaseSlot(*slot)`;
`TickDriverBackendUImpl::onUnregistered_GameThread` reaches it on the frame thread.

*Was `UESimulationSession-guards.md` G-33 (og-input-latency task P5-17), moved by og-session-runtime task 29. Its site was the
adapter's `unregisterCharacterHostOnly(id, &owner, /*releaseBodiesNow=*/false)`; the decision is now this answer, which the
adapter's one call follows.*

---

## G-04 — the teardown stops the steps before it unregisters anything

**Tag site:** `SessionLifecycle.h`, `teardown`, directly above `m_port.stopSteps();`.

**The prohibition.** ⛔ The teardown's first statement after its once-only test stops the steps and waits for them. Do not move
anything above it, and do not drop it on the grounds that the adapter's `endPlay` already stopped them: the og-net lanes' stop
handler (the runtime's `onLinkStopping`) reaches the teardown with the steps still running.

**What breaks if the edit is made.** The teardown's frame-thread apply, its drain and its unregistrations then run while a step
drains the same og-sim-net client and runs the same simulation on a worker: two drains (og-sim's `SimInbox::drain` `OG_CHECK`s a
second consumer; a lifecycle queue applied by both is a data race), and storage changed under a running step.

**What breaks if the tag moves.** Nothing mechanical; a client that leaves while its steps run hits it.

*R0, og-session-runtime task 29:* the old entry named "og-sim-net's in-drain flag"; the check is og-sim's inbox
(`SimInbox::drain`, "one consumer at a time").

*Was `UESimulationSession-guards.md` G-34 (og-input-latency task P5-17), moved by og-session-runtime task 29.*

---

## G-05 — og-sim-net's unregistering hook notifies the executor only for a notified id still in storage

**Tag site:** `SessionLifecycle.h`, `onUnregistering`, directly above
`if (m_systemsNotified.erase(id) != 0u && m_port.inStorage(id))`.

**The prohibition.** ⛔ Keep both tests, and keep the notify in this hook. Do not drop the `erase` test, do not drop the storage
test, and do not move the notify after the hook returns.

**The consequence.** og-sim-net calls the hook before the facade of every queue-registered character's unregister (a roster
Remove, a queued unregister; `SimNetHost-rationale.md` §4a), on the drain's thread. Without the `erase` test the executor hears of
one unregistration twice (a queued unregister already notified at its enqueue, `⛔G-01`). Without the storage test the systems
hear of a character that is not there: until og-brawler-feature-separation task P4a (2026-12-12) the brawler's
`brawlerHitRouting::System::onCharacterUnregistered` took `view.get<SimulatableBrawler>(id)` of it, an implicit presence
check; since P4a no brawler unregister hook reads the storage, and nothing replaces that check. Moved out of the hook, the
notify runs after the facade destroyed the storage entry, where a system that reads the leaving character cannot, or not at
all for a roster Remove: the systems then keep the stale id, and a later hit report naming the character's root body reaches routing's `at()` (`BrawlerHitRoutingSystem.h:94`),
whose read is `SimulationObjectStorage::get`'s `OG_CHECK` "id not found" (`StorageView.h:112`,
`SimulationObjectStorage.h:60`), or, once the id is reused, the wrong character [derived; not run]
(og-input-latency task P5-17's F1 found the pointer form of this, before P4a).

**What breaks if the tag moves.** Nothing mechanical. The og-sim-net cases `SimNetLifecycleUnregisteringHook.*` pin that the hook
is called before the facade; `SessionLifecycle.ARosterRemovalBeforeAndAfterTheApply` pins the notify's place
(`notifyUnregistered` before `facade.unregister`).

*Was the prediction half of `UESimulationSession-guards.md` G-35 (og-input-latency task P5-19), split and moved by
og-session-runtime task 29; the authority's half was `UESimulationSession-guards.md` G-41, since task 30 this file's G-08.*

---

## G-06 — the authority's registration notifies the executor in the `applied` hook on the runner, and records it

**Tag site:** `SessionLifecycle.h`, `SessionAuthorityLifecycle::onRegisterApplied`, directly above `m_port.notifyRegistered(id);`.

**The prohibition.** ⛔ The executor's registration notify runs here, in og-sim-net's `applied` callback, on the runner, right
after the server's drain put the character in storage; and the next statement records the id in `m_systemsNotified`. Do not
move the notify to the frame thread's finish of the registration (`tryRegister`'s `applied` branch), and do not drop the
record.

**What breaks if the edit is made.**
* Moved to the frame thread: the executor's systems are stepped by the runner, so a frame-thread notify mutates them while a
  step reads them.
* The record dropped: `onUnregistering` (`⛔G-08`) finds no notified id at the character's unregistration and never tells the
  executor, so the systems keep the stale id: a later hit report naming the character's root body reaches routing's `at()` (`BrawlerHitRoutingSystem.h:94`),
  whose read is `SimulationObjectStorage::get`'s `OG_CHECK` "id not found" (`StorageView.h:112`,
  `SimulationObjectStorage.h:60`), or, once the id is reused, the wrong character [derived; not run]. Until og-brawler-feature-separation task P4a (2026-12-12) the
  brawler's hit-routing system kept a pointer into freed storage instead.

**What breaks if the tag moves.** Nothing at compile time; a hit after a leave reaches a stale id (until P4a, freed storage),
or a join races a step. `SessionLifecycleAuthorityTest.cpp`'s transcription cases count the notifies (`manager.notifyRegistered` in the drain,
`manager.notifyUnregistered` in the hook).

*R0, og-session-runtime task 30:* verified on the tree: og-sim-net's `SimNetServer::applyRegister` calls `registerSimulatable`
and then the `applied` hook, in `drain()`, which `SessionNetHooks::beforePump` calls on the runner.

*Was `UESimulationSession-guards.md` G-36 (og-input-latency task P5-19), moved by og-session-runtime task 30.*

---

## G-07 — the authority releases a character's bodies through og-sim-net's queue once a registration was posted

**Tag site:** `SessionLifecycle.h`, `SessionAuthorityLifecycle::run(authorityRequest::Unregister&)`, directly above
`if (!request.registerPosted)`.

**The prohibition.** ⛔ When a registration was posted to the runner for this id (registered, or still in flight), release the
bodies only in the `applied` callback of `SimNetServer::unregisterCharacter`. Do not release them directly, and do not drop
`registerPosted` from the request or the test.

**What breaks if the edit is made.** The registration reaches og-sim-net's lifecycle queue in a runner request and is applied
by the server's drain after every request of that wake (`SessionNetHooks::beforePump`: the requests, then the drain). A direct
release then runs before a registration still in the queue: the character is registered afterwards with released bodies, its
slot free for the next join, and no owner left on the frame thread to unregister it. Through the queue the unregister is applied
after the registration (the queue is FIFO), the systems are notified first (`⛔G-08`), and the bodies go after the facade, in
that order.

**What breaks if the tag moves.** Nothing mechanical. A pawn that leaves within a frame or two of joining keeps a registered
character in the simulation. The 500 transcribed scripts of `SessionLifecycleAuthorityTest.cpp` take this path (a register
posted, then unregistered before its drain).

*R0, og-session-runtime task 30:* verified on the tree: `SimNetServer::applyUnregister` runs `unregisterLifecycle` (the host's
hook, then the facade) before `applied(target)`, and `removeCharacter` after it; the requests run before `server->drain()` in
`SessionNetHooks::beforePump`.

*Was `UESimulationSession-guards.md` G-37 (og-input-latency task P5-19), moved by og-session-runtime task 30.*

---

## G-08 — the authority's unregistering hook notifies the executor only for a notified id still in storage

**Tag site:** `SessionLifecycle.h`, `SessionAuthorityLifecycle::onUnregistering`, directly above
`if (m_systemsNotified.erase(id) != 0u && m_port.inStorage(id))`.

**The prohibition.** ⛔ Keep both tests, and keep the notify in this hook. Do not drop the `erase` test, do not drop the storage
test, and do not move the notify after the hook returns.

**What breaks if the edit is made.** og-sim-net's server calls the hook before the facade of every queue-registered character's
unregister (a queued unregister, `removeCharacter`; `SimNetHost-rationale.md` §4a), on the runner. Without the `erase` test the
executor could hear of an unregistration for an id it was never told of. Without the storage test the systems hear of a
character that is not there: until og-brawler-feature-separation task P4a (2026-12-12) the brawler's
`brawlerHitRouting::System::onCharacterUnregistered` took `view.get<SimulatableBrawler>(id)` of it, an implicit presence
check; since P4a no brawler unregister hook reads the storage, and nothing replaces that check. Moved out of the hook, the
notify runs after the facade destroyed the storage entry, where a system that reads the leaving character cannot (until P4a
the hit-routing system then kept a pointer to the destroyed brawler).

**What breaks if the tag moves.** Nothing mechanical. The og-sim-net case
`SimNetLifecycleUnregisteringHook.TheServerHookRunsBeforeTheFacadeWhileTheCharacterIsInStorage` pins that the hook is called
before the facade; `SessionLifecycleAuthorityTest.cpp`'s transcription compares the notify's place (`manager.notifyUnregistered`
before `facade.unregister`).

*Was `UESimulationSession-guards.md` G-41 (the authority's half of G-35, og-input-latency task P5-19; split by og-session-runtime
task 29), moved by og-session-runtime task 30. The Unreal session's `onSimNetLifecycleUnregistering` forwards here; the og-sim-net
server's host that calls it is og-sim-net's `SimNetServerHostCore` since og-session-runtime task 31a, through Unreal's
`UESimNetServerHostPort` (`UESimNetHost.h`), until task 31 moves that host into the runtime.*

---

## G-09 — a roster Remove does not finish a queued registration before the registration's own job has answered

**Tag site:** `SessionLifecycle.h`, `finishQueued`, directly above
`if (record.rosterRemoved && !record.applied && !record.refused)`, which answers `Pending`.

**The prohibition.** ⛔ While the record has seen its id's `RosterRemoved` but neither `Registered` nor `Refused`, the finish
answers `Pending` and waits for the job's answer. Do not refuse on the roster Remove alone, and do not drop this test.

**What breaks if the edit is made.** The record is erased while its job still sits in og-sim-net's client queue. If the roster
added the id back before that job applies, the job applies on the new channel: og-sim-net registers the character and the
executor is told, but nothing on the frame thread knows of it any more, so no unregistration is ever queued (the teardown queues
only `m_queued` and `m_registered`). The character stays registered in og-sim-net's client for the rest of the session.
`SessionLifecycle.ARosterRemoveAndReAddWhileTheRegistrationWaitsInTheQueue`, section "the finish runs after the roster Remove and
before the registration's job applies", fails (seen: task 74b's poison `p1_wait_only`).

**What breaks if the tag moves.** Nothing mechanical. og-sim-net's roster never reuses a sim id (`RosterAuthority::add`), so a
conforming server never re-adds the id; the wait matters only to a roster source that does, and it happens only in the race
(a serial script answers the job in the drain before the inbox's Remove).

*og-brawler-bevy task 74b (task 74's mechanism 1).*

---

## G-10 — a registration that applied after its id's roster Remove is unregistered through the queue when it is refused

**Tag site:** `SessionLifecycle.h`, `finishQueued`, directly above `if (record.appliedAfterRemoval)`, which counts the post in
`m_ownUnregisters[id]` and posts the id to `m_requests`.

**The prohibition.** ⛔ When the finish refuses a record whose `Registered` came after its `RosterRemoved`, it posts the id as an
unregistration request and counts it, and `pollOutcomes` takes that many `Unregistered` answers for the id out of the stream
before it looks at `m_unregisterPending`. Do not drop the post, do not drop the count or its consumption, do not mark the
post in `m_unregisterPending`, and do not set `appliedAfterRemoval` from anything but that order of the two answers
(`pollOutcomes`, on `Registered`).

**What breaks if the edit is made.**
* The post dropped: the job applied on a channel the roster added back after the Remove. og-sim-net holds the character, the
  executor was told (`notifyRegistered`), and the finish answers `Refused`, so nothing ever unregisters it: no executor notify
  of the removal, and og-sim-net's client keeps the id. Both sections of
  `SessionLifecycle.ARosterRemoveAndReAddWhileTheRegistrationWaitsInTheQueue` fail (seen: poison `p1_push_only`).
* Posted on every refusal, not only after that order: an unregistration reaches og-sim-net for a registration it refused, or one
  its roster Remove already unregistered (the job applied, then the Remove, in the same or a later drain).
  `SessionLifecycle.ThousandSerializedScriptsMatchTheTranscription` then differs from the transcription (seen: poison
  `g10_push_always`, seed 31).

* The count, or its consumption, dropped: the post's `Unregistered` reaches `m_unregisterPending`. If a newer registration of
  the id was queued and abandoned meanwhile, its unregistration is pending there, the adapter holds its component (`⛔G-03`),
  and the post's answer releases that hold one step before the newer job applies and is unregistered.
  `SessionLifecycle.TheG10UnregistrationsAnswerIsNotANewerUnregistrationsAnswer` fails at `heldAfterG10Answer` (seen: task 74b
  rework 1's poisons `rw1_no_own_count` and `rw1_no_own_consume`).
* The post also marked in `m_unregisterPending` (the review's `m6_push_marks_pending`): the count takes the post's answer, the
  pending entry stays, and a later roster Remove of a newer, `Ready` registration of the id is dropped as "pending", so the
  adapter never runs its host work for it.
  `SessionLifecycle.AfterTheG10UnregistrationTheNextRegistrationsRosterRemoveReachesTheAdapter` fails at
  `registeredAfterRemove` (seen).

**Why the count takes the right answer.** The post enters `m_requests` before any later `requestUnregister` of the id pushes
there; `applyRequests` enqueues `m_requests` in order; og-sim-net's client queue is FIFO and one drain thread posts each
`Unregistered` from its job's `applied` hook. So the post's `Unregistered` comes before the answer of any unregistration
requested after it.

**What breaks if the tag moves.** Nothing mechanical. The post's `Unregistered` is never handed to the adapter, which holds
nothing for a refused registration. The teardown clears the counts after its stopped drain and its poll.

*og-brawler-bevy task 74b (task 74's mechanism 1); the count by its rework 1 (review finding F1).*

---

## G-11 — an unregistration that abandons a queued registration counts the job's answer that is still to come

**Tag site:** `SessionLifecycle.h`, `requestUnregister`, directly above the test of `m_queued` that increments
`m_abandonedAnswers[simId]`.

**The prohibition.** ⛔ When `requestUnregister` erases a queued record whose answer has not been polled (neither `applied` nor
`refused`), count it, and let `pollOutcomes` skip that many `Registered` and `Refused` answers for the id before any record
sees them (`consumeAbandonedAnswer`). Do not drop the count, do not skip after the record lookup, and do not count a record
whose answer was already polled.

**What breaks if the edit is made.** `pollOutcomes` matches an answer to a record by id alone. The abandoned job still answers, and
the answer goes to whatever record the id has by then: a newer registration of the same id. A stale `Refused` makes the newer
one refused though og-sim-net then applies it, so it is never unregistered (the character stays registered in og-sim-net's
client, `notifyRegistered` without `notifyUnregistered`); a stale `Registered` marks it applied before its own job has answered.
`SessionLifecycle.AnAbandonedRegistrationsLateAnswerIsNotTheNextRegistrationsAnswer` fails (seen: poisons `p2_whole` and
`p2_skip_only`). Counting a record whose answer was already polled swallows the newer registration's own answer, and it stays
`Pending` for good, since no other answer for the id is coming:
- an `applied` record: `SessionLifecycle.AnUnregisterAfterTheAnswerWasPolledLeavesTheNextRegistrationsAnswer` fails (seen:
  poison `g11_count_polled`);
- a `refused` record: `SessionLifecycle.AnUnregisterAfterTheRefusalWasPolledLeavesTheNextRegistrationsAnswer` fails (seen: the
  review's `m5b_count_ignores_refused`, task 74b rework 1).

**Why skipping in order is right here.** One drain thread applies og-sim-net's client queue in order
(`DeferredLifecycleQueue::applyPending` is FIFO) and posts each job's answer from its `applied` hook, and only the frame thread
polls. An abandoned job entered the queue before any newer registration of its id, so its answer comes first.

**What breaks if the tag moves.** Nothing mechanical. The teardown clears the counts after its stopped drain and its poll, which
answer every job still queued.

*og-brawler-bevy task 74b (task 74's mechanism 2).*

---

## G-12 — the authority registers no new record for an id while an abandoned request's answer is still to come

**Tag site:** `SessionLifecycle.h`, `SessionAuthorityLifecycle::tryRegister`, directly above
`if (m_abandonedAnswers.find(id) != m_abandonedAnswers.end())`, which answers `Pending`.

**The prohibition.** ⛔ `requestUnregister` records an id whose record it erases while a runner request is in flight
(`runnerBusy`); `pollOutcomes` lifts it on that request's answer, whichever kind it is, before any record sees it; until then
`tryRegister` answers `Pending` for the id and creates no record. Do not drop the wait, do not replace it with the prediction's
count-and-skip alone (`⛔G-11`), do not drop the skip in `pollOutcomes`, and do not record an id whose erased record has no
request in flight: the insert is guarded by `runnerBusy` (`if (pendingOnRunner && pending->second.runnerBusy)` in
`requestUnregister`), because only a request in flight will answer and lift the wait.

**What breaks if the edit is made.**
* The wait and the skip dropped (task 74b's poison `p3_whole`, the code before it): the abandoned request's answer lands on the
  newer record. A stale `Refused` (the server's roster refused the abandoned registration) refuses the newer registration and
  leaves the bodies its own request bound (`bodies.held() == 1`). A stale `BodiesBound` polled while the runner's wake is between
  two requests frees the newer record's runner while its own body request is still in flight; its next answer frees it again
  while its `Register` is in flight, the frame posts a second `Register`, og-sim-net refuses that one (`simIdLive`) and the
  newer record is refused: the character stays registered with og-sim-net's server and the executor is never told of its
  removal.
* The wait alone dropped (`p3_count_only`): the skip may take the wrong answer. In one wake the runner posts a newer record's
  `BodiesBound` while it runs the requests, and og-sim-net's drain posts the abandoned `Register`'s `Refused` or `Registered`
  after them (`SessionNetHooks::beforePump`), so the answers of two records of one id do not arrive in request order.
* The skip dropped (`p3_skip_only`): the id waits for ever.
* The insert made for every erased record, busy or not (the review's `m13_auth_insert_always`): a record whose bodies were
  bound and whose answers were all polled has no request in flight, so no answer comes and the id waits for ever: it can never
  be registered again. `SessionLifecycleAuthority.AnUnregisterWithNoRunnerRequestInFlightLetsTheIdRegisterAgain` fails,
  `"Pending" == "Ready"` after twelve frames (seen, task 74b rework 1).

`SessionLifecycleAuthority.AnAbandonedRegistrationsLateAnswerIsNotTheNextRegistrationsAnswer` fails in both sections for
`p3_whole` and `p3_skip_only`, and in the `Refused` section for `p3_count_only`.

**What breaks if the tag moves.** Nothing mechanical. A record is busy with one request at a time and each request answers once,
so an id waits for at most one answer. Once the runner has stopped, `tryRegister` answers `Pending` anyway.

*og-brawler-bevy task 74b (assumption A6 of task 74's report); the `runnerBusy` condition by its rework 1 (review finding F2).
What ends the wait: `SessionLifecycle-rationale.md` §10.6.*
