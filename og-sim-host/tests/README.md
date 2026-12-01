<!-- SPDX-License-Identifier: MPL-2.0 -->
# og-sim-host tests

Catch2 tests of og-sim-host, built by `../CMakeLists.txt` into `og_sim_host_tests` (CMake only; Unreal builds none of them). The
executable defines `OG_CHECKS_LIVE` (the CMake option `OG_SIM_HOST_LIVE_CHECKS`, ON by default), so a failed `OG_CHECK` prints and
exits with code 3 whatever `NDEBUG` says. Every `[@og]` case is its own CTest entry, label `og_sim_host`. The test game and the
headless scenario are og-sim-session's `HeadlessScenario.h` (in og-sim-session's `tests/`).

| Case | What it shows |
|---|---|
| `StdSessionHost.OneAuthorityAndTwoClientsRunTheScriptedSessionOverUdp` | og-sim-session's headless scenario, with all its assertions, over og-net's UDP backend on 127.0.0.1 (the server on an ephemeral port), one `std::thread` per peer |
| `StdSessionHost.PosesExistForEveryBrawlerAfterTheFirstPresentedFrame` | over UDP, a server and two clients: every character a client has registered has an applied pose after the first frame that follows the registration, and every character the server registered has one, read while both clients are still connected |
| `StdSessionHost.WithoutAHeldAnchorThePresenterAppliesNoPose` | the same with a sink whose `readAnchor` returns nothing: no pose is applied anywhere (the negative of the case above) |
| `StdSessionHost.ALocalCharacterReadsTheLatestInputPostedForIt` | a client's character registered with the input mailbox's provider: the authority integrates the posted input |
| `StdSessionHost.AClientRemovesItsOwnCharacterAndReleasesItsHoldOnceUnregistered` | over UDP, a client removes its own character: the record goes at once, one hold is kept, and it is released once the prediction lifecycle reports the character unregistered |
| `StdSessionHost.OpenOnAPortInUseReturnsFalseWithoutAnAbort` | a second server opened on the first's UDP port: `open` returns `false`, logs `[Error][SimHost.Open]` once, and the host is destroyed without an abort (og-brawler-bevy task 51b) |
| `HostAttachPort.TheCoreRegistersACharacterOnALinkItDoesNotOwn` | the core over an Unreal-shaped attach port (the link is a mock net driver's, the handle a component pointer held while the runner creates the bodies): it registers a character, holds and releases the handle, and unregisters it when the link stops and the session ends |
| `HostAttachPort.AClientRegistersFromTheRosterOnALinkItDoesNotOwnAndTearsDownOnLinkStop` | a Std authority and a mock attach client over og-net's test network: the client registers its own character from the roster on its driver's link, and the driver's close tears it down (unregistered once, its bodies released once) |
| `HostAttachPort.AGoneComponentIsUnregisteredWithTheEmptyKey` | the authority unregisters a character whose component is gone with the empty key, so the policy never reads the gone component |
| `HostAttachPort.ACoreWithoutASessionAnswersNoSession` | before a session starts, one registration attempt answers `NoSession` and the bind step is empty |
| `HostAttachPort.TheSessionStartCarriesTheRequestedStepOrOneTick` | the session start carries a requested step bit for bit, and one tick of the tick rate when none is requested; it reads `sessionStartFor`, because the core's `start` is `sessionStartFor` followed by the runtime's `start` with that value |
| `HostAttachPort.AHeldCharacterIsReleasedThroughItsTokenAfterItsComponentIsGone` | a mock attach client removes its own character, which is held until unregistered; its component then goes "not alive" (its handle's key reads 0), and the bodies are still released once, through the held token, under the component's live key |
| `HostAttachPort.ACharacterRemovedBeforeReadyHasItsBodiesReleasedOnceUnderItsLiveKey` | a mock attach client registers through `tryRegisterNow` alone and is removed after its bodies exist and before `Ready`: the bodies are released once, under the component's key from the removal's handle |

`HostAttachPortTest.cpp` also checks at compile time that the mock attach port models the core's port, that nothing but its net
driver can construct its link, and it explicitly instantiates the core over it: a core that built its own link would not compile.

Two hidden cases run only by name, as their own CTest entries, and pass when their check fires:

| CTest entry | Case | It passes when the output shows |
|---|---|---|
| `og_sim_host_udp_thread_check_fires` | `StdSessionHost.StartFrameFromASecondThreadTripsTheThreadCheckOverUdp` | `OG_CHECK failed: isAllowed(op)` from `SessionThreads.h` |
| `og_sim_host_udp_netio_check_fires` | `StdSessionHost.AServiceNetOpOffOgNetsIoThreadTripsTheExactRowOverUdp` | the same |
