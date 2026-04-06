# RuptureCycleToChat_Plugin

## Scope
- This directory is its own git repository.

## What to read first
1. `README.md`
2. `DEVELOPERS.md`

## Key rules
- Keep the plugin focused on one job: read authoritative server rupture state and answer `get info arcadia` through chat.
- Keep the payload compact and stable unless the client parser is updated at the same time.
- Do not add unrelated server utilities here.
- Do not rely only on early world-init callbacks; keep late bootstrap and request-time paths.

## Build and validation
- If C++ files in this repo change, run `../build_server.sh debug --summary` or `../build_server.sh release --summary` from the root repo.
- After a server build, review `../summarize_build.sh server`.
- Validate dedicated-server chat responses and confirm the client can reconstruct the rupture cycle from the payload.
