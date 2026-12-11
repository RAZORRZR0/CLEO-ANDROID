# CLEO-ANDROID for GTA San Andreas 2.11 (arm64)

A port of [CLEO Android](https://github.com/cleolibrary/CLEO-ANDROID) 2.0.1 by Alexander Blade to GTA: San Andreas 2.11 on 64-bit Android. It loads as a native plugin of [Mod Loader for Android](https://github.com/RAZORRZR0/modloader-android).

Upstream supports 32-bit III, VC, SA 2.00 and LCS; this fork supports SA 2.11 arm64 only. On any other build of `libGame.so` it logs that and does nothing.

## Installation
1. Build it, or take `libCLEO.so` from a release.
2. Make a folder `modloader/CLEO/` in the game's Mod Loader folder (`Android/data/com.rockstargames.gtasa/files/modloader/`).
3. Put `libCLEO.so` and your scripts in it:
   - `.csa` scripts start when the game starts or a save loads.
   - `.csi` scripts start from the CLEO menu.
   - `.cs` scripts are PC scripts: they start like `.csa` and run as they are (see [PC scripts](#pc-scripts)).
   - `.fxt` files hold their text.

To open the menu, swipe from the top of the screen to the bottom through the centre, or tap the CLEO tab that shows at the top for a few seconds after a save loads. The menu is a list you scroll by dragging. Tap a script to start it; tap a running one (marked ON) to stop it. Touches on the menu don't reach the game's buttons.

The menu's last row, Settings, edits the `.ini` files in the CLEO folder and its subfolders, the way Mod Loader's menu does: a tap turns a 0/1 or true/false value on or off and steps through `{a|b|c}` or `{0=Off|1=On}` options written in the key's comment; numbers and text open Android's keyboard, and a `{min..max}` range in the comment is kept to. Every change is saved at once, with the file's comments, spacing and line endings kept. A script reads its ini when it starts, so restart the script to see a change.

The `scripts/sa` folder has the SA scripts, ported to 2.11 and all started from the menu: car balance, car boost, car spawn, cheats, fight master, first person driving, flying, invincibility, jetpack, mission selector, open houses, passenger, regen and stats.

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
- `0DD1`, `0DDA`: give an offset from `libGame.so`. Use it with `add_ib 1`. Nothing is mapped that low on arm64, so `0DD8`, `0DD9` and `0DDE` also take such an offset with `add_ib 0`, as scripts written for 32-bit CLEO do.
- `0DD2`: takes an offset from `libGame.so`.
- `0DD8` with size 8 reads a pointer; one into `libGame.so` comes back as an offset (for `0DDE`), anything else as its low 32 bits.
- `0DD7`: gives 0.
- `0DD0`: gives a tagged label address that `0DD8`, `0DD9`, `0DF2`, `0DD1` and `0DDA` accept with `add_ib 0`.
- `0DDE`: `i` and `ref` go to integer registers, `f` to float registers, at most 8 of each. `resf` reads a float result.
- `0DE2` and `0DE3`: always report "not pressed"; 2.11 has no keyboard event to hook.

Mobile scripts have 40 local variables, so the timers `TIMERA` and `TIMERB` are `@40` and `@41` (`@32` and `@33` on PC). `.cs` scripts get this done for them.

Scripts that read or write SA 2.00 memory addresses were tied to that version and need changes. Widget ids also moved: on 2.11 the horn is widget 7, and 38 is the arcade minigame's power button. Everything else in the opcode list below works as before.

Not ported:
- Native CLEO plugins (`.so` using `cleo.h`). Mod Loader loads native plugins.
- File swapping. Mod Loader replaces files.

## PC scripts
A `.cs` script compiled for PC SA runs as it is: as each of its commands first runs, an operand that names local `@32` or `@33` (PC's timers) is changed to `@40` or `@41`. Commands are found from each opcode's parameter count (`src/pc_params.h`, made by `scripts/gen_pc_params.py` from [Sanny Builder Library](https://github.com/sannybuilder/library)'s `sa.json`), so data in the script isn't touched. Scripts a `.cs` starts with `0A92` or `0A94` are PC scripts too.

PC addresses work where 2.11 has the same thing by name. `src/pc_map.h` (made by `scripts/gen_pc_map.py` from [Plugin SDK](https://github.com/DK22Pac/plugin-sdk)'s SA sources, 2.11's `libGame.so` and the PC 1.0 US exe) pairs 3,823 PC functions and 1,007 PC variables with 2.11's of the same name:
- Memory opcodes (`0A8C`, `0A8D`, `2400`-`2402`, `2407`) on a PC variable's address use 2.11's variable. An offset into it is kept as it is: right for numbers and arrays of numbers, wrong for structures whose layout changed on 64-bit.
- Calls (`0AA5`-`0AA8`) go to 2.11's function of that name, with the arguments placed by 2.11's signature: floats in float registers, pointers translated. A call is refused, and logged, when 2.11's function takes a different number of arguments. A pointer result comes back as a handle; a float result is read with `0AE9`.
- An address with no 2.11 match (code patches, PC-only data) is logged in `cleo.log` once and does nothing.

- In a PC script, a field at a PC offset from a ped, car or object pointer (`0A96`-`0A98`) is found at 2.11's offset: position, model, ped health, max health, armour, state, type, weapon slots, car health, pedals, alarm, created-by and subclass. Other offsets are logged and do nothing.

What doesn't carry over: other PC structure fields, PC DLLs, the keyboard and the mouse.

## CLEO 4 and CLEO 5 opcodes
The opcodes of [CLEO 5](https://github.com/cleolibrary/CLEO5) and its plugins are built in (`src/cleo5.cpp` and `src/classic.cpp`), with CLEO 5's behaviour:
- CLEO functions (`0AB1`): their own locals, gosub stack and condition; string arguments; `2000` argument count, `2002` return with a condition, `2003` fail, and `0051` returns from a function with no gosub left. `0AA0`/`0AA1` gosub and return if false.
- Scripts: `0A92` streams a script file with arguments, `0A94` a `.cm` mission, `0A95` (saving: logged, not supported yet), `0459`/`0ABA` end scripts by name, `0A9F`, `2404`, `2405`, `2408`, `0AB3`/`0AB4` shared variables.
- Maths and bits: `0A8E`-`0A91`, `0AEE`, `0AEF`, `0B10`-`0B1E`, `2700`-`2708`.
- Memory: `0A8C`/`0A8D` (on labels and handles), `0AC7`-`0AC9`, `0AE9`, `2400`-`2403`, `2407`. `0AA2`/`0AA4` (no PC DLLs: they give 0), `0AA5`-`0AA8` (logged and skipped).
- Text: `0ACA`-`0AD1`, `0AD3`, `0AD4`, `0ADB`, `0ADC`, `0ADE`-`0AE0`, `0AED`, `0D49`, `2600`-`2609`. Text from `.fxt` files is kept per key, so files with hundreds of thousands of keys work. As with `033E`, `2605`'s text needs `03F0` and is hidden under a big message.
- Files and folders: `0A99`-`0A9E`, `0AAB`, `0AD5`-`0ADA`, `0AE4`-`0AE8`, `0B00`-`0B05`, `2300`-`2305`. Paths are resolved as CLEO 5 does: `cleo:` and `cleo\` are this plugin's folder, `root:` and `user:` the game's files folder (`Android/data/com.rockstargames.gtasa/files/`), `modules:` `cleo_modules` here. A path without one is relative to the folder `0A99` set: the game's files folder for a `.cs`, this plugin's folder for an Android script.
- Ini files: `0AF0`-`0AF5`, `2800`, `2801`, edited in place.
- Game: `0AB5`-`0AB8`, `0ABD`-`0ABF`, `0AD2`, `0ADD`, `0AE1`-`0AE3`, `0A96`-`0A98`.
- Debugging: `00C3`/`00C4`, `0662`-`0664`, `2100`-`2102`. Lines go to `cleo.log` and show at the top left for a few seconds.
- Keys: `0AB0`, `2080`-`2086`. A phone has no keyboard, so only keys a script presses with `2083` read as pressed.

- Audio streams: `0AAC`-`0AC5`, `2500`-`250C`. MP3 and 16-bit PCM WAV files play through the game's own OpenAL and mpg123, with the game's sound and music volume, its speed, pause menus and screen fades, as CLEO 5 does. 3D streams fade with distance and turn with the camera. OGG files and URLs don't play: the game has no decoder for them.

Not yet: module exports (`0AB1` with `"name@module"`). `scripts/cleo5_test.py` writes a test script that checks 74 of these opcodes in a game, PC scripts that check the timers and PC addresses, and an audio script with two test tones (it needs ffmpeg).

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
0DE6=1,draw_vehicle_picker %1d% ; this frame: the car spawner's controls and the model's name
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
