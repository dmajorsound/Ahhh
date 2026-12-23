# Ahh! 1.5.7

A room and space plug-in for film sound and animation students, by dmajorsound: a source and a listener in a room you
can see - direct sound, reflections, late reverb, barriers, motion and delay. Stereo, 5.1, 7.1 and the Dolby Atmos
formats up to 9.1.6 in one plug-in (a Dolby Atmos bed ends at 7.1.2; the larger formats are bed + objects).

Formats: VST3 and CLAP (macOS and Windows), Audio Unit (macOS). macOS builds are universal (Apple Silicon and Intel).
AAX for Pro Tools (macOS and Windows) is being built: not signed by PACE yet, so it loads only in Pro Tools Developer
and is not in the released installers.

Manual and downloads: <https://dmajorsound.com/software/ahh/> · Releases: <https://github.com/dmajorsound/Ahhh/releases>

## How the plug-in is built

The sound and the whole window are written in one script, `jsfx/Ahh.jsfx` (EEL2, the language of REAPER's JSFX). That
script is **the source**. `tools/transpile.py` translates it to C++ (`gen/`), and a small JUCE shell (`src/`) runs the
generated code as a plug-in. No script interpreter runs inside the plug-in: everything is compiled C++.

The translator reproduces the arithmetic of REAPER's EEL2 exactly, so the plug-in sounds like the script, bit for bit:

- operator precedence as in `eel2.y` (for example `a*b/c` = `a*(b/c)`, `a+b-c` = `a+(b-c)`, unary minus before `^`)
- the optimizer rewrites of `nseel-compiler.c` that change numbers (`x/0` → `x*0`, `0*x` → 0, `(a^b)^c` → `a^(c*b)` …)
- fuzzy comparisons (`==` within 0.00001), truth = |x| ≥ 0.00001, `%` on magnitudes, bit operations on int64
- an assignment flushes denormals, infinities and NaN (as `nseel_asm_assign` does)
- `local()` variables keep their value between calls; arguments are evaluated in EEL order
- memory of 8 million slots with the index rule `trunc(x + 0.00001)`; strings with the JSFX number ranges
- `@serialize` stores float32, as REAPER does

For the same reason the compiler flags `-ffp-contract=off` (MSVC: `/fp:precise`) must stay: with fused multiply-add or
fast-math the arithmetic no longer matches the script.

## Where things are

| Folder | What it holds |
| --- | --- |
| `jsfx/Ahh.jsfx` | The source of the sound and the window. Edit only this file. |
| `gen/` | C++ generated from the script. Never edit by hand; commit it together with the script. |
| `src/` | The JUCE shell: `PluginProcessor` (host parameters, audio, state), `PluginEditor` (the window, 30 frames a second), `engine` (runs the script's sections), `rt` (runtime: memory, strings, FFT, state), `JuceGfx` (the script's drawing commands on JUCE), `native.cpp` and `delay` (hand-written hot loops - taps, room modes, delay reads - bit-identical to the script), `UpdateCheck` (the update note in the footer). |
| `tools/` | The translator (`transpile.py`, `eellex.py`, `eelparse.py`, `eelgen.py`) and the checks run on every build. |
| `test/` | Reference cases (`cases/` stereo, `cases51/` 5.1) and the test tools (`bench/`, `host/`). |
| `installer/` | macOS package and disk image, Windows installer (Inno Setup), release notes. |
| `.github/workflows/` | `build.yml` builds every format and the installers and publishes a release. |

## Changing the plug-in

```
# 1. edit jsfx/Ahh.jsfx, then translate it and run the checks
python3 tools/transpile.py jsfx/Ahh.jsfx gen
python3 tools/check_order.py jsfx/Ahh.jsfx     # every function is defined above its first call
python3 tools/check_vopt.py jsfx/Ahh.jsfx      # view options and sound settings stay apart
python3 tools/check_fonts.py jsfx/Ahh.jsfx     # every character is in the built-in font
```

## Building

You need CMake 3.22 or newer, a C++17 compiler and JUCE 9.0.5 (commit `d60b7a7`) next to this folder.

```
git clone https://github.com/juce-framework/JUCE.git ../juce
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target Ahh_VST3      # macOS also: Ahh_AU; with clap-juce-extensions: Ahh_CLAP; AAX: Ahh_AAX
```

The result is `build/Ahh_artefacts/Release/VST3/Ahh.vst3`. On a Mac, `bash build_mac.sh` does all of this and installs
the plug-in into your plug-in folders. The released installers come from the GitHub workflow (Actions → Build).

## Tests

All tests run on a Linux machine without a DAW. They do not replace listening in a host.

- `test/golden.py` – the sound against a frozen reference: every case in `test/cases/`, `test/cases51/` and
  `test/casesatmos/` (7.1 and Dolby Atmos) rendered with `ahhtools render` and compared with `test/golden/`. Runs in
  the GitHub build; a release is only published when the sound is unchanged and the layout test finds nothing new
  (`test/layout_known.txt` lists the findings that were looked at and accepted).
- `test/runcases.sh` – null test: every case in `test/cases/` and `test/cases51/` through the original script (ysfx,
  `test/refrender.cpp`) and through the generated C++ (`test/natrender.cpp`); the two must be bit-identical.
- `test/bench/` – `ahhtools shot` (screenshot of the window without a host), `ahhtools perf` (CPU load),
  `ahhtools hot` (distortion with a hot input) and `ahhbench` (time per frame of the window).
- `tools/check_scales.sh` – draws 18 views at 100, 125, 150 and 200 % and checks them for overlapping or cut texts
  (`tools/check_layout.py`).
- `test/host/` – a small VST3 host: null test through the built plug-in, state round trip, the editor on screen.

## Names and hidden IDs

The plug-in is called **Ahh**; "Ahh!" with the exclamation mark is the graphic name (window title, logo, manual,
installer and release titles). Files and host names never carry it: `Ahh.vst3`, `Ahh.component`, `Ahh.clap`.

A few identifiers that users never see still carry the plug-in's first name, Roomservice, or must stay as they are for
another reason: the plug-in codes (`Dmjs` / `AhhS`), the bundle identifier `com.dmajorsound.Roomservice`, the CLAP id,
the macOS package identifiers, the Inno Setup `AppId` and the magic number at the start of a saved state (`RSV1`).
Hosts and installers find the plug-in by them - changing one would make existing projects lose the plug-in. Each has a
comment at its place in the code.

## Legal

Dolby and Dolby Atmos are registered trademarks of Dolby Laboratories Licensing Corporation. Ahh! is not affiliated
with, sponsored or endorsed by Dolby Laboratories.

Fonts: Mulish and Arimo (SIL Open Font License, see `resources/fonts/`). FFT: WDL (`third_party/wdl`).
