# src/

Port infrastructure code (added starting in Milestone M1):
- `src/boot/` — XBE boot, memory map setup, runtime defaults
- `src/overrides/` — hand-written overrides of lifted functions (every entry MUST be registered in `config/overrides.json` and pass Gate G3)
- `src/platform/` — host-specific layers (PC SDL2/Vulkan, Nintendo Switch `libnx`/Horizon). Host wall-clock time is legal **only** under `src/platform/`.

**Never** place lifted game code (`gen/`) or hand-rewritten game logic here.
