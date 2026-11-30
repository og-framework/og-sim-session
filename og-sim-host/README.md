<!-- SPDX-License-Identifier: MPL-2.0 -->
# og-sim-host

og-sim-host is the generic session host: the part of a session adapter that every engine repeats, written once over
og-sim-session's `SessionRuntime`, and the port each engine fills in. It holds two libraries:

| Folder | Library | What it is | Includes |
|---|---|---|---|
| `OGSimHost/` | `og_sim_host` (header-only) | **The core.** The runtime's host: the entity table with the engine handle's hold and release, the registration pump and its outcomes, the teardown when the link stops, the statics door into the session start and the world identity, over an engine's platform port | og-simulation, og-tickdriver, og-sim-net, og-sim-session; never og-net, og-simulation-jolt, a game or an engine module |
| `OGSimHostStd/` | `og_sim_host_std` (header-only) | **The Std port.** The platform port over the C++ standard library and og-net: `std::thread`, the steady clock, og-net's UDP backend and host services, the frame sequence, the pose table and the per-character input mailboxes | the core, and og-net; never og-simulation-jolt, a game or an engine module |

The core is for every engine; the Std port is for an engine that has no threads, clock or sockets of its own to offer (an
engine-less server, the tests, Bevy, likely Godot). Unreal keeps its own port. Why each file is as it is: `<Library>/docs/`.

## Layout

```
og-sim-host/
  .ubtignore  CMakeLists.txt  CONTRIBUTING.md  README.md  LICENSES/
  OGSimHost/     the core (HostPort.h, HostEntityTable.h, SessionHostCore.h), docs/
  OGSimHostStd/  the Std port (StdPlatform.h, StdSessionLink.h, StdSessionHost.h), docs/
  tests/         Catch2 tests, built by CMakeLists.txt (tests/README.md)
```

## Build

`CMakeLists.txt` defines:

- `og_sim_host` and `og_sim_host_std`, the two interface libraries; the include root is this folder, so a file includes
  `OGSimHost/…` or `OGSimHostStd/…`;
- `og_sim_host_header_check`: compiles each header of both folders in a translation unit of its own, with exceptions and RTTI
  off, as the Unreal modules compile;
- `og_sim_host_tests` and og-sim-session's `og_sim_session_headless_tests`, which runs og-sim-session's headless scenario on the
  Std host. Both are built when `OGNET_CATCH2_DIR` and `OG_SIMULATION_TESTS_DIR` are set and an `og_simulation_jolt` target
  exists; each `[@og]` case is a CTest entry (labels `og_sim_host` and `og_sim_session`).

og-sim-session comes from the parent project when its target `og_sim_session` exists, or else from `OG_SIM_SESSION_DIR`, which
takes og-sim-net, og-simulation, og-net and og-simulation-jolt in turn:

```
cmake -S og-sim-host -B <out> -DOG_SIM_SESSION_DIR=<og-sim-session> -DOG_SIM_NET_DIR=<og-sim-net> -DOG_SIMULATION_DIR=<og-simulation> -DOG_NET_DIR=<og-net> -DOG_SIMULATION_JOLT_DIR=<og-simulation-jolt> -DOGNET_CATCH2_DIR=<Catch2 v3 amalgamated> -DOG_SIMULATION_TESTS_DIR=<og-simulation-tests>
cmake --build <out> --config Release
ctest --test-dir <out> -C Release
```

`<out>` is never inside a source folder. The repository's root `CMakeLists.txt` adds this folder after og-sim-net and
og-sim-session.

## Unreal

The repository's root `.ubtignore` keeps Unreal's build tool out of this folder (its own `.ubtignore` keeps it out when the
folder is mounted alone). Unreal's test module has an include path to this folder for og-sim-session's headless test and
compiles none of its sources. Only `OGSimHost/` is ever to be added to an Unreal module; the tier lint forbids
`OGSimulationUnreal` to include `OGSimHostStd/`.

## Licence

Mozilla Public License 2.0 (`LICENSES/MPL-2.0.txt`). Contributions: `CONTRIBUTING.md`.
