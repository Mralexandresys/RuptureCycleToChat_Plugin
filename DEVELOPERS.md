# RuptureCycleToChat_Plugin developers

## Repository layout

- plugin source: `RuptureCycleToChat_Plugin/`
- standalone project file: `RuptureCycleToChat_Plugin/RuptureCycleToChat_Plugin.vcxproj`
- standalone solution file: `RuptureCycleToChat_Plugin/RuptureCycleToChat_Plugin.sln`

## Runtime module layout

- `plugin.cpp`: plugin metadata, startup, shutdown, world/tick/player hooks, and rupture chat broadcast logic
- `plugin_config.cpp` / `plugin_config.h`: config schema and typed config accessors
- `plugin_helpers.h`: shared plugin logging and helper macros
- `dllmain.cpp`: DLL entrypoint

Keep the plugin focused on one responsibility: reading server rupture state and broadcasting it through chat. Do not add unrelated server utilities here.

## Prerequisites

- Visual Studio 2022 (17.8 or newer) with the Desktop development with C++ workload and the Windows 10 SDK
- A checkout of `StarRupture-ModLoader` that sits next to this repository so that `Shared.props`, `Version_Mod_Loader/`, and `StarRupture SDK/` are resolvable

## Plugin build

1. Open `StarRupture-ModLoader.sln` in Visual Studio 2022, or open `RuptureCycleToChat_Plugin/RuptureCycleToChat_Plugin.sln` for standalone work.
2. Select `Server Debug|x64` or `Server Release|x64`.
3. Build `RuptureCycleToChat_Plugin`.

The DLL is written to:

```text
build\\Server Debug\\Plugins\\RuptureCycleToChat_Plugin.dll
build\\Server Release\\Plugins\\RuptureCycleToChat_Plugin.dll
```

## WSL build helper

From the root repository:

```bash
./build_server.sh debug
./build_server.sh release
./build_server.sh release --summary
```

See `../build_server.md` for the full script behavior.

## Standalone developer workflow

Expected checkout layout:

```text
StarRupture-ModLoader/
  Shared.props
  Version_Mod_Loader/
  StarRupture SDK/
  RuptureCycleToChat_Plugin/
```

Workflow:

1. Clone `StarRupture-ModLoader`.
2. Clone this repository into `StarRupture-ModLoader/RuptureCycleToChat_Plugin/`.
3. Open `RuptureCycleToChat_Plugin/RuptureCycleToChat_Plugin.sln`.
4. Build `Server Debug|x64` or `Server Release|x64`.

No manual edit of the parent `.sln` or other `.vcxproj` files is required for this workflow.

## Runtime contract

- source of truth: `UCrEnviroWaveSubsystem` on the dedicated server
- transport: `ACrGameStateBase::MulticastClientChatCommit(...)`
- payload:

```text
[RUPTURE_CYCLE] seq=<n> wave=<Wave> stage=<Stage> step=<Step> elapsed=<seconds>
```

The payload is intentionally minimal. If you change it, update the client parser at the same time.

## Known runtime constraints

- the plugin may load after some normal world init callbacks were already missed; keep the late bootstrap path from current world / tick / player join
- chat broadcast needs a valid `PlayerState` sender; queue and retry if no sender is available yet
- the current retry model is request-scoped, not periodic broadcast: flush pending replies from world-ready, tick, and player-join paths
- chat rendering uses rich text; keep the `<Default>` prefix on plugin messages unless a better neutral style tag is confirmed

## Packaging a release

1. Build `Server Release|x64`.
2. Copy `build/Server Release/Plugins/RuptureCycleToChat_Plugin.dll`.
3. Include `README.md`, `README.fr.md`, `DEVELOPERS.md`, `LICENSE`, and `THIRD_PARTY_NOTICES.md`.
4. Optionally include a sample `Plugins/config/RuptureCycleToChat_Plugin.ini`.

## GitHub Actions release

`RuptureCycleToChat_Plugin` also ships a manual GitHub Actions release workflow.

1. Open **Actions** in the `RuptureCycleToChat_Plugin` repository.
2. Run the `Release` workflow.
3. Provide `plugin_version` such as `v0.2`.
4. Optionally provide `build_author`. If left empty, the workflow uses the GitHub user who started it.
5. Choose whether the GitHub release should be created as a draft.

The workflow:

1. fetches the latest published release tag from `AlienXAXS/StarRupture-ModLoader`
2. checks out that modloader release
3. checks out `RuptureCycleToChat_Plugin` into the expected `StarRupture-ModLoader/RuptureCycleToChat_Plugin` path
4. builds the plugin against that modloader release
5. creates a plugin tag in the format `ML-YYYY.MM.DD-HHMMSS-vX.Y`
6. publishes a GitHub release in the plugin repository

## Release identifier

`plugin.cpp` exports `MODLOADER_BUILD_TAG` and embeds the plugin author in `PluginInfo.author`. For tagged builds, define the build tag at compile time so the loader exposes the correct version string. If needed, override the embedded author the same way.

Recommended helper-script usage:

```bash
../build_server.sh release --build-tag "ML-2026.04.04-214044-v0.2" --build-author "Mralexandresys"
```

If the tag macro is not set, builds fall back to `"dev"`. If the author macro is not set, builds fall back to `"Mralexandresys"`.
