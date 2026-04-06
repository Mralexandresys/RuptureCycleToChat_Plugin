# RuptureCycleToChat_Plugin

French README: `README.fr.md`

`RuptureCycleToChat_Plugin` is a dedicated-server plugin for StarRupture. It reads the server-side rupture cycle state and answers rupture info requests through the in-game chat so client-side tools can reconstruct the current cycle.

The plugin is intended for dedicated servers. It is not needed on standalone clients.

## Features

- Reads the rupture cycle directly from the server-side `UCrEnviroWaveSubsystem`
- Intercepts the client chat command `get info arcadia`
- Answers with a compact structured payload through the vanilla game chat
- Reuses an existing `PlayerState` as the chat sender for the response
- Queues and retries a response briefly if no valid chat sender exists yet

## Payload format

The current payload is intentionally minimal and stable:

```text
[RUPTURE_CYCLE] seq=<n> wave=<Wave> stage=<Stage> step=<Step> elapsed=<seconds>
```

Example:

```text
[RUPTURE_CYCLE] seq=42 wave=Heat stage=Growback step=MoonPhase elapsed=179.774
```

The payload is prefixed with `<Default>` before being sent to the chat system so the message is rendered with a neutral style in the HUD.

## Request/response flow

The plugin does not poll or push rupture updates on its own anymore.

Current flow:

- the client-side consumer sends `get info arcadia` through `ServerChatCommit`
- the server plugin captures the request via a `ProcessEvent` hook
- it reads the current rupture state from `UCrEnviroWaveSubsystem`
- it answers once in chat with the structured payload shown above
- if no valid `PlayerState` sender exists yet, it queues the response and retries from world-ready, tick, and player-join paths

## Project status

This plugin is focused on one responsibility only: bridge the authoritative server rupture state into a transport that existing clients can already receive on demand.

It does not expose an HTTP API and does not try to replicate custom state outside the game's built-in chat pipeline.

For build and development details, see `DEVELOPERS.md`.

## Plugin configuration

The plugin creates `Plugins/config/RuptureCycleToChat_Plugin.ini` with:

```ini
[General]
Enabled=0

[Chat]
MessagePrefix=[RUPTURE_CYCLE]

[Diagnostics]
VerboseLogs=0
```

- `Enabled`: enables or disables the plugin (`1` or `0`)
- `MessagePrefix`: prefix added to every structured chat payload
- `VerboseLogs`: enables lifecycle, hook, and response logs

## Deployment model

- install `RuptureCycleToChat_Plugin.dll` on the dedicated server
- install the client-side consumer separately if needed (for example `MapExtension_Plugin`)
- no server-side web UI is required

## License

The plugin code is distributed under the MIT license. See `LICENSE`.

Third-party components and references are documented in `THIRD_PARTY_NOTICES.md`.

## Credits

- Thanks to `AlienXAXS` for `StarRupture-ModLoader`, the mod loader that made this plugin possible:
  `https://github.com/AlienXAXS/StarRupture-ModLoader`
- Thanks to the StarRupture developers for the game itself.

## Disclaimer

This is a modding tool. Use it at your own risk.

The authors cannot be held responsible for regressions, incompatibilities, or dedicated-server issues caused by its use.
