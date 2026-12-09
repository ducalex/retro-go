# Continue (Frodo C64 CRT)

## Status
- USB keyboard fix: done, committed+pushed (`b7f6d814`, `384de7bc`) on `Martendo32`.
- CRT `.crt` loading/running: **still broken** for tested Magic Desk dumps (hardware-confirmed).

## Repro (latest tested build)
- Build: `frodo Bootstrapped-67-g384de-dirty (Dec  8 2026 20:18:49)` / MARTENDO32-IPS-HDMI release.
- Files (`_tmp/`): `Bubble Bobble.crt` (type 19, exrom=0 game=1, 10x8K banks, name `BUBBLE BOBBLE`), `Frogger 64.crt` (type 19, exrom=0 game=1, 8x8K banks, name `FROGGER 64`).
- Behavior: cart loads (`CRT loaded...`), bank-scan writes visible, then cart disables itself (`CRT MagicDesk: write=80 bank=0 notEXROM=1 notGAME=1`) -> screen goes black.
- Still alive (not crash/WDT): Retro-Go menu still opens on black screen; long-press START opens virtual keyboard on black screen. No `C64 crashed at $XXXX` line. Same with/without USB joystick connected.

## What the CRT code does (bank 0 disasm)
- Both dumps copy/setup, then do `LDA #$80 / STA $DE00` (disable cart), set `$01=$36` (`CLI`), then `JMP $4460` (Bubble Bobble) / `JMP $224C` (Frogger 64).
- So failure is after intentional Magic Desk handoff to RAM, not CRT signature/type/load.

## Local uncommitted changes (compile-checked, dirty)
- `frodo/components/frodo/src/core/C64.cpp`: keep `startup_error` on `Cartridge::FromFile()` failure; call `TheCart->Reset()` after successful CRT load.
- `frodo/components/frodo/src/core/Cartridge.cpp`: 16K split-CHIP offset handling; `CRT loaded...` debug print; MagicDesk/Ocean bank clamp; MagicDesk restores default GAME/latches `disabled` and ignores ROM/IO1 after disable.
- `frodo/components/frodo/src/core/Cartridge.h`: MagicDesk `defaultNotGAME`/`disabled`.
- `frodo/components/frodo/src/core/CPUC64.cpp`: `new_config()` after cart IO1/IO2 writes; on $DE00 disable print `C64: cart disabled pc/ddr/pr/$01/ram4460=...`; `illegal_op()` calls `RequestQuit(1)` after first notify.

## Next steps
1. Rebuild/flash current dirty source:
   `python rg_tool.py --target martendo32-ips-hdmi release launcher retro-core frodo  --no-networking`
2. Run Bubble Bobble/Frogger64 and capture the `C64: cart disabled ...` debug line (shows PC/$01/RAM at $4460).
3. If handoff state looks wrong, inspect post-disable mapping/state (`$01` DDR/PR, KERNAL/BASIC/IO visible, VIC/CIA IRQ state) and why execution at $4460/$224C yields black screen but live CPU.
4. Test one known-good plain type-0 (8K/16K non-MagicDesk) `.crt` to separate MagicDesk-handoff bug from generic CRT regression.
5. After fix: clean up temporary debug prints, rebuild, hardware-test, then commit.
