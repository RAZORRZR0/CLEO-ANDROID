# CLEO-ANDROID for GTA San Andreas 2.11 (arm64)

A port of [CLEO Android](https://github.com/cleolibrary/CLEO-ANDROID) 2.0.1 by Alexander Blade to GTA: San Andreas 2.11 on 64-bit Android. It loads as a native plugin of [Mod Loader for Android](https://github.com/RAZORRZR0/modloader-android).

Upstream supports 32-bit III, VC, SA 2.00 and LCS; this fork supports SA 2.11 arm64 only. On any other build of `libGame.so` it logs that and does nothing.

## Installation
1. Build it, or take `libCLEO.so` from a release.
2. Make a folder `modloader/CLEO/` in the game's Mod Loader folder (`Android/data/com.rockstargames.gtasa/files/modloader/`).
3. Put `libCLEO.so` and your scripts in it:
   - `.csa` scripts start when the game starts or a save loads.
   - `.csi` scripts start from the CLEO menu.
   - `.fxt` files hold their text.

To open the menu, swipe from the top of the screen to the bottom through the centre. The `scripts/sa` folder has example scripts.

`cleo.log` in the same folder records what was loaded.

## Building
```
./build.sh
```
It needs the Android NDK and a built [modloader-android](https://github.com/RAZORRZR0/modloader-android) checkout next to this one, or set `ML=/path`. It hooks through Mod Loader's ShadowHook and gives `build/libCLEO.so`.

## How it works
- Script code runs from a buffer inside the plugin, and the script's base pointer is set to the start of its code. CLEO scripts use negative label offsets, which the game's own jumps already resolve against that base.
- `CRunningScript::Process` has `ProcessOneCommand` inlined. Its command loop is pointed at the real `ProcessOneCommand` (found by its instruction bytes), and that function is hooked for the CLEO opcodes.
- Every game address comes from an exported symbol or a byte pattern. The `libGame.so` build ID is checked first.

## Changes from upstream for scripts
Script variables are 32-bit and pointers are 64-bit, so opcodes that deal with addresses work in offsets:
- `0DD1`, `0DDA`: give an offset from `libGame.so`. Use it with `add_ib 1`.
- `0DD2`: takes an offset from `libGame.so`.
- `0DD7`: gives 0.
- `0DD0`: gives a tagged label address that `0DD8`, `0DD9`, `0DF2`, `0DD1` and `0DDA` accept with `add_ib 0`.
- `0DDE`: `i` and `ref` go to integer registers, `f` to float registers, at most 8 of each. `resf` reads a float result.
- `0DE2` and `0DE3`: always report "not pressed"; 2.11 has no keyboard event to hook.

Scripts that read or write SA 2.00 memory addresses were tied to that version and need changes. Everything else in the opcode list below works as before.

Not ported:
- Native CLEO plugins (`.so` using `cleo.h`). Mod Loader loads native plugins.
- File swapping. Mod Loader replaces files.

## CLEO+
All 318 opcodes of [CLEO+](https://github.com/JuniorDjjr/CLEOPlus) are built in, with CLEO+'s opcode numbers and parameters, so its Sanny Builder opcode list applies. `cleo.log` lists the groups that loaded, e.g. `CLEO+: math on, ..., events on`. `scripts/plus_test.py` writes a test script that checks 73 of them in a game.

Differences on Android:
- Pointers that opcodes return (memory, lists, render objects, special models, task and bone pointers) are 32-bit handles, accepted back by every opcode that takes a pointer.
- No mouse, keyboard, clipboard, SA-MP or co-op: those opcodes report nothing pressed, empty, or 0. The fire key is the touch fire button; "select weapon" is the weapon button.
- `GET_CURRENT_SAVE_SLOT` comes from the menu's load or save slot.
- The weapon damage event for cars fires from `CVehicle::InflictDamage`, so it misses damage that goes through other paths.
- The kill target of a player ped is its lock-on target.
- `LOAD_ALL_PRIORITY_MODELS_NOW` uses the game's `LoadAllRequestedModels`, which can stall while the game is loading.
- The extended-vars id is a string (`"AUTO"` or a name), as in CLEO+; a number there crashes, as on PC.

## Opcodes (Sanny Builder SCM.INI)
```
; CLEO ANDROID
0DD0=2,%1d% = get_label_addr %2p%
0DD1=2,%1d% = get_func_addr_by_cstr_name %2d%
0DD2=1,context_call_func %1d% ; deprecated, use 0DDE instead
0DD3=2,context_set_reg %1d% value %2d% ; deprecated, use 0DDE instead
0DD4=2,%1d% = context_get_reg %2d% ; deprecated, use 0DDE instead
0DD5=1,%1d% = get_platform
0DD6=1,%1d% = get_game_version
0DD7=1,%1d% = get_image_base
0DD8=4,%1d% = read_mem_addr %2d% size %3d% add_ib %4d%
0DD9=5,write_mem_addr %1d% value %2d% size %3d% add_ib %4d% protect %5d%
0DDA=3,%1d% = get_pattern_addr_cstr %2d% index %3d%
0DDB=3,get_game_ver_ex name_hash %1d% ver_hash %2d% ver_code %3d%
0DDC=2,set_mutex_var %1d% to %2d%
0DDD=2,%1d% = get_mutex_var %2d%
0DDE=-1, call_func %1d% add_ib %2d%
0DE0=3,%1d% = get_touch_point_state %2d% mintime %3d%
0DE1=5,%1d% = get_touch_slide_state from %2d% to %3d% mintime %4d% maxtime %5d%
0DE2=1,%1d% = get_menu_button_state
0DE3=2,%1d% = get_menu_button_pressed mintime %2d%
0DF2=2,create_menu %1d% items %2d% 
0DF3=0,delete_menu
0DF4=2,%1d% = get_menu_touched_item_index maxtime %2d%
0DF5=1,set_menu_active_item_index %1d%
0DF6=1,%1d% = get_menu_active_item_index
```

## License
BSD 3-Clause, see LICENSE. Original work (C) Alexander Blade.
The CLEO+ port in `src/plus` is MIT, see LICENSE.CLEOPlus. Original work (C) Valdir da Costa Júnior.
