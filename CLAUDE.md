# CLAUDE.md — Claude Code entry point

@AGENTS.md

## On-device testing

- Guide device tests **one step at a time** — give one action, hear the user's result, then give the next.
- Give input instructions (touches, key presses) as a **list of individual actions**, not prose.

## Documents

- `AGENTS.md`: shared rules for all agents — every rule lives there. This file imports it and adds only Claude Code working practice.
- `CLAUDE.local.md` (if present, gitignored): machine-specific notes (toolchain paths, devices). Never commit it.

## Claude Code working practice

- **Subagents only when useful**: do intertwined implementation and fixes in the main session. Use subagents for (1) independent work in parallel, (2) isolating noisy output (wide searches, full test runs, build logs), (3) independent review that hasn't seen the process, (4) read-only work with reduced tools.
- If the same fix fails twice, don't try a third time — start fresh with a prompt that includes what was learned.
- Reviews default to a stronger model than the one that wrote the code.

## Flashing and serial logs

- **Before the first flash: back up all 32 MB** with `esptool read_flash 0 0x2000000 <file>` and store it outside the repo (e.g. a backups folder next to the repo); it is how the device goes back to its previous firmware.
- Identify the board by its USB serial / MAC (see CLAUDE.local.md), not by port name, and confirm which build to flash before flashing.
- Attach a serial logger that does not reset the board **before** flashing or resetting, so boot messages are captured.
- After a diagnostic or bench build, flash the normal build back.
- Ask before flashing; build everything first so the only remaining step is the flash.
- Open serial ports only when needed. A port held by another process belongs to another session — don't open or kill it; ask the user.

## Builds and commits

- Don't pipe test or build output through `tail`/`head` in a way that hides the exit code. Check the exit status before committing.
- Subagents commit only files they staged, and never a partial commit that breaks the build.
