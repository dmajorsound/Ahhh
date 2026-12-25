# Ahh! – working notes for Claude

Ahh! is a room / space plugin for film sound and animation students (VST3, AU, CLAP; macOS universal and Windows), by
dmajorsound (Bernd Dormayer). Formats: stereo, 5.1, 7.1 and Dolby Atmos formats up to 9.1.6 (a Dolby Atmos bed ends at
7.1.2; larger formats = bed + objects). Bernd mixes in Nuendo on an Intel Mac. Chat with Bernd in German; everything in
the plugin, the code and the commits in American English.

## Names

- The plugin is **Ahh**. The exclamation mark belongs only to the graphic name: "Ahh!" in the window title, logo,
  help, manual, installer titles and release titles. Files and host names never carry it: `Ahh.vst3`,
  `Ahh.component`, `Ahh.clap`, `Ahh_<version>_installer_mac.dmg`, "Ahh" in the host's plugin list.
- The old name Roomservice is history. Code, comments and docs say Ahh (C++ namespace `ahh`, classes `AhhProcessor` /
  `AhhEditor`, CMake target `Ahh`, test tools `ahhtools` / `ahhbench`, test variables `AHH_TEST_...`).
- Exception: the hidden IDs that hosts and installers use to find the plugin. Changing one would make existing
  projects lose the plugin - keep them, each has a comment why at its place:
  - plugin codes `Dmjs` / `AhhS` and `BUNDLE_ID com.dmajorsound.Roomservice` (`CMakeLists.txt`), CLAP ID
    `com.dmajorsound.ahh`
  - the state magic `RSV1` (`kStateMagic` in `src/PluginProcessor.cpp`)
  - macOS package IDs `com.dmajorsound.ahh.*` (`build.yml`), the Inno Setup `AppId` (`installer/win/ahh.iss`)
- The old name also stays where it means the old product: the installers and uninstallers remove `Roomservice.vst3`
  etc. and say so.
- There is no JSFX version any more (its test kit, the 1.0 reference script and the 5.1 concept were removed in
  December 2026). `jsfx/Ahh.jsfx` is not a leftover: it is the source the plugin is generated from.

## Where things are

- `jsfx/Ahh.jsfx` – THE SOURCE of the DSP and the whole window (EEL2 script language). Edit only this file.
- `gen/` – C++ generated from it by `tools/transpile.py`. Never edit by hand; commit it together with the jsfx.
- `src/` – JUCE plugin shell: `PluginProcessor`, `PluginEditor`, `engine`, `rt` (runtime), `JuceGfx` (drawing),
  `EditorNotes` (the footer notes: update, automation, log), `native.cpp` (hot loops by hand: `ahh_taps` / `ahh_xtaps` the
  reflections, `ahh_modes` the room modes), `delay` (fractional delay reads), `simd.h` (two doubles at once). The fast
  versions give the same numbers as the plain ones, to the bit - keep it that way.
- `tools/` – transpiler (`eelgen.py`, `eelparse.py`, `eellex.py`, `transpile.py`) and checks.
- `test/` – reference cases (`cases/` stereo, `cases51/` 5.1), test host (`host/`), test tools (`bench/`, see below).
- `src/RoomLibrary` / `RoomMenu` – My rooms, one file for all projects. `src/RoomLink` / `RoomLinkView` – linked rooms: tracks
  of a group (slider167) share room and listener. Self-tests: `ahh_rooms_test`, `ahh_link_test` (in the GitHub build).
- `src/ChannelRoom` – Input "Channels" (slider168, 5.1 … 9.1.6): every channel of a surround input has its own direct sound,
  first reflections and tail feed; the places come from the script (`cngeo`, `cnplace`). Off = costs nothing.
- `src/ErrorLog.cpp` – the log behind the red note in the footer (crashes, invalid output, unreadable states; export
  for support@dmajorsound.com). Self-test: `ahh_log_test` (in the GitHub build). Screenshots: `AHH_TEST_LOG` in `ahhtools shot`.
- `installer/` – macOS pkg/dmg and Windows Inno Setup; `release_notes.md`.
- `.github/workflows/build.yml` – builds every format and makes the release.
- Manual and product page live in another repo: `dmajorsound/website_software`, `software/ahh/manual.html` and
  `index.html` (English and German in one file, `data-lang`). Pushing its main deploys to dmajorsound.com by FTPS.

## Every change to the script

1. Edit `jsfx/Ahh.jsfx`. Comment the code cleanly – Bernd wants it readable: lines of at most 128 characters, a
   comment above the code it explains (no comments far out to the right), spaces between statements.
   `python3 tools/format_script.py jsfx/Ahh.jsfx` puts over-long lines right (it only moves comments and line breaks).
2. `python3 tools/transpile.py jsfx/Ahh.jsfx gen`
3. `python3 tools/check_order.py` · `python3 tools/check_vopt.py jsfx/Ahh.jsfx` · `python3 tools/check_fonts.py`
   · `python3 tools/check_threads.py`
4. Build the plugin (`cmake --build build`) or the test tools (below), look at the result, run the layout test.

EEL traps that have bitten before:
- Names are case-insensitive: `omH` = `omh`, `stB` = `stb`. Check a new name with `grep -ic "\bname\b" jsfx/Ahh.jsfx`.
- `==` and `!=` compare with a 1e-5 tolerance; use `===` / `!==` for exact.
- A `//` comment in the middle of a line swallows the rest of it. Count parentheses in long ternary chains.
- The keyboard belongs to the DAW: a view that needs typing must set `keywant` (end of `@gfx`, see `AhhEditor::syncKeyboard`).
  Shortcuts in tips are written `(key X)`, so they disappear while the shortcuts are off.
- A function must be defined above its first use (`check_order.py`).
- One function may serve the audio thread and the window (no `g_` / `a_` copies any more), as long as every local is
  assigned before it is read (`check_threads.py`).
- Every variable `src/native.cpp` uses must be in `HOST_VISIBLE` in `tools/eelgen.py`.
- View options `vopt[n]` are saved with the project; keep old meanings, add bits instead of new slots when possible.

## Checks before anything goes out

- Sound: `python3 test/golden.py <ahhtools>` renders every reference case (`cases/` stereo, `cases51/` 5.1,
  `casesatmos/` 7.1 and Atmos) and compares it with the frozen sound in `test/golden/`; it must say "unchanged" unless
  the change is meant to change the sound (then say where and by how much, and freeze it again with `--update` after
  Bernd's OK). `test/runcases.sh` compared the generated C++ with the script in ysfx (stereo and 5.1); it cannot load the script any
  more, because the script calls native functions (`ahh_taps`, `dlyreadhq`, ...) that only the plug-in has.
- Layout: draw the views with `ahhtools shot` and `AHH_TEST_TEXTLOG`, then `python3 tools/check_layout.py logs/*.txt` (no
  overlaps, no cut texts). `tools/check_scales.sh <ahhtools>` does 28 views at 100/125/150/200 % (`DARK=1` for the dark
  look; `KNOWN=test/layout_known.txt` fails only on findings not looked at and accepted before). Also look at the
  screenshots yourself – Bernd wants a double check for design and text errors, in every module, tab and window,
  light and dark. Light mode is WHITE, never gray (header and footer stay gray).
- Performance: `ahhtools perf 8 20 case.txt` (9.1.6) – compare before / after on this machine.
- Be honest about what was tested: everything here runs on a Linux test machine, not in Nuendo.

## Test tools (test/bench)

Build: `cmake -S test/bench -B test/bench/build -DCMAKE_BUILD_TYPE=Release && cmake --build test/bench/build -j8`
(JUCE in `../juce`: `git clone --depth 1 https://github.com/juce-framework/JUCE.git ../juce`; first build ~15 min;
more than -j4 can run out of memory). Binary: `test/bench/build/ahhtools_artefacts/Release/ahhtools`.
- `ahhtools shot out.png W H dark "click x y;move x y;drag x y x2 y2 keys hold;wheel x y notches;idle n;set slider value"` – screenshot; x/y in
  the 760-wide design space. Also `print slider`, `save file` / `load file` (project state) for tests of snapshots, undo, A/B. Env: `AHH_TEST_SLIDERS="136:8"`, `AHH_TEST_HOSTFMT=8` (9.1.6 track), `AHH_TEST_NOBROWSER=1`, `AHH_TEST_TEXTLOG`.
- `ahhtools perf fmt seconds [sliders.txt]` – load in % of one core (mean, p99, max).
- `ahhtools hot fmt out.f64 amp [slider value]...` then `tools/twotone.py out.f64 channels` – distortion with a hot input
  (`GUARD=1` = Input Guard on).
- `ahhtools render case.txt out.f64` – one reference case (built-in 3 s test signal), used by `test/golden.py`. Lines
  `-2 seconds` = the lines after it change at that time while it plays, `-3 hertz` = a steady sine as the input.
- `ahhbench` – time per frame of the window while the mouse drags.
- C++ in `src/`, `test/` and `tests/` is formatted with `clang-format -i` (rules in `.clang-format`; not `gen/`).
Formats: 0 stereo, 1 5.1, 2 7.1, 3 5.1.2, 4 5.1.4, 5 7.1.2, 6 7.1.4, 7 9.1.4, 8 9.1.6 (slider 136).

## Bernd's rules

- Before pushing anything to GitHub: send Bernd a visual of the change (whole screenshots, no stitched montages) and
  wait for his OK. Ask first when a decision is open – do not just build.
- In a plugin chat change only that plugin.
- Promo, demo and walkthrough videos (and tools made only for them) are for Bernd alone – never push them.
- Keep space around texts and graphics at every scale; no overlaps.
- Rationale lives in the code: every idea, decision and reason as a short comment directly above the code it concerns
  (why it was built, why it is solved this way, which alternative was rejected and why), with date and occasion:
  `Rationale (2026-12-14, PR #3, Bernd's decision): ...` (occasions: request, bug, test, PR #n, commit). When code
  changes, update the rationale comments, never delete them. Write only what notes, commits and PRs support.
  `grep -rn "Rationale (" jsfx src tools test` lists them.
- Footer: "V x.y.z - developed with AI assistance". Installer names carry the version.
- After every build or release, post the direct GitHub download links.

## Release

1. Version in `CMakeLists.txt` (2x), `.github/workflows/build.yml` (VERSION, FILEVER, PKGVER), `installer/win/*.iss`,
   `README.md`, `jsfx/Ahh.jsfx` line 4 and the footer string (`#verstr`); transpile.
2. Commit as `git -c user.name="Bernd Dormayer" -c user.email="noreply@dmajorsound.com" commit`.
3. Push main, check `git ls-remote origin refs/heads/main` equals the local HEAD.
4. `gh workflow run build.yml -R dmajorsound/Ahhh --ref main -f release=vX.Y.Z`, wait for it to finish. The job
   "Sound unchanged, layout clean" must pass, or no release is published.
5. Links: `gh api repos/dmajorsound/Ahhh/releases/tags/vX.Y.Z -q '.assets[].browser_download_url'`
   (Mac dmg, Windows exe, both uninstallers).
6. Manual / product page in `website_software` when features change (EN and DE; version in the manual header).
