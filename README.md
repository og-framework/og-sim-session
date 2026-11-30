<!-- SPDX-License-Identifier: MPL-2.0 -->
# og-sim-session

The engine-free session libraries of og-simulation: what one world needs to run og-simulation's simulation over the
network, whatever engine hosts it. Nothing here includes a game-engine header.

| Folder | Library | What it is | Depends on |
|---|---|---|---|
| `og-sim-net/` | `og_sim_net` (header-only) | The layer that carries og-simulation's network traffic over og-net | og-simulation, og-net |
| `og-sim-session/` | `og_sim_session` (header-only) | The session runtime: the ports an engine supplies, the role's threads, the clock, the display, the lifecycle and the tick driver's game | og-simulation (with og-tickdriver), og-sim-net |
| `og-sim-host/` | `og_sim_host` and `og_sim_host_std` (header-only) | The generic session host: a core templated on an engine's platform port (`OGSimHost/`), and the Std port over the C++ standard library and og-net's UDP backend (`OGSimHostStd/`) | og-sim-session; the Std port also og-net |

Each folder has its own `README.md` (its layout and targets), `CMakeLists.txt`, `CONTRIBUTING.md` and `LICENSES/`, and
builds on its own. The rationale for each source file is in `<Library>/docs/` inside its folder.

## Layout

```
og-sim-session/
  .ubtignore  .gitignore  CMakeLists.txt  CONTRIBUTING.md  LICENSE  LICENSES/  README.md
  og-sim-net/       OGSimNet/ (the library, docs/), tests/
  og-sim-session/   OGSimSession/ (the library, docs/), tests/
  og-sim-host/      OGSimHost/ (the core, docs/), OGSimHostStd/ (the Std port, docs/), tests/
```

## Build

The libraries take their dependencies from checkouts you name. og-simulation-jolt is optional: only og-sim-session's and
og-sim-host's tests link it. The tests are built when `OGNET_CATCH2_DIR` (a directory holding `catch_amalgamated.hpp` and
`catch_amalgamated.cpp`, Catch2 v3) and `OG_SIMULATION_TESTS_DIR` (an og-simulation-tests checkout) are both set; they
register one CTest entry per `[@og]` case when that directory also holds `Catch.cmake`.

Every folder at once, from this repository's root:

```
cmake -S . -B <out> -DOG_SIMULATION_DIR=<og-simulation> -DOG_NET_DIR=<og-net> -DOG_SIMULATION_JOLT_DIR=<og-simulation-jolt> -DOGNET_CATCH2_DIR=<Catch2 v3 amalgamated> -DOG_SIMULATION_TESTS_DIR=<og-simulation-tests>
cmake --build <out> --config Release
ctest --test-dir <out> -C Release
```

One folder alone:

```
cmake -S og-sim-net -B <out> -DOG_SIMULATION_DIR=<og-simulation> -DOG_NET_DIR=<og-net> -DOGNET_CATCH2_DIR=<Catch2 v3 amalgamated> -DOG_SIMULATION_TESTS_DIR=<og-simulation-tests>
cmake -S og-sim-session -B <out> -DOG_SIM_NET_DIR=<this repository>/og-sim-net -DOG_SIMULATION_DIR=<og-simulation> -DOG_NET_DIR=<og-net> -DOGNET_CATCH2_DIR=<Catch2 v3 amalgamated> -DOG_SIMULATION_TESTS_DIR=<og-simulation-tests>
cmake -S og-sim-host -B <out> -DOG_SIM_SESSION_DIR=<this repository>/og-sim-session -DOG_SIM_NET_DIR=<this repository>/og-sim-net -DOG_SIMULATION_DIR=<og-simulation> -DOG_NET_DIR=<og-net> -DOG_SIMULATION_JOLT_DIR=<og-simulation-jolt> -DOGNET_CATCH2_DIR=<Catch2 v3 amalgamated> -DOG_SIMULATION_TESTS_DIR=<og-simulation-tests>
```

`<out>` is never inside a source folder. A parent project that already defines the targets `og_simulation`, `og_net`,
`og_tickdriver` or `og_simulation_jolt` supplies them instead of the directories, and no `-D` is needed for it. Every target
compiles as C++20; the floating-point mode comes from each library's own target (`/fp:precise` on MSVC,
`-ffp-contract=off` elsewhere).

## Consumers

- **og-simulation-ue**, the Unreal plugin shell, mounts this repository once as a submodule. The root `.ubtignore` keeps
  Unreal's build tool out of it; the plugin's `OGSimulationNet` and `OGSimulationSession` modules add `og-sim-net/OGSimNet`
  and `og-sim-session/OGSimSession` back, and its test module adds the two `tests/` folders and an include path to
  `og-sim-host/` (the headless test runs og-sim-host's Std host). No module compiles og-sim-host yet; only the core,
  `og-sim-host/OGSimHost`, is ever to be added to an Unreal module.
- **og-brawler-bevy** takes it as a submodule and builds it with CMake.

## Licence

Mozilla Public License 2.0 (`LICENSE`, `LICENSES/MPL-2.0.txt`). Contributions: `CONTRIBUTING.md`.
