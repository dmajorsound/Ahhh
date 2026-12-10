# Ahh! – working notes for Claude

Ahh! is a room / space plugin for film sound and animation students (VST3, AU, CLAP; macOS universal and Windows), by
dmajorsound (Bernd Dormayer). Formats: stereo, 5.1, 7.1 and Dolby Atmos formats up to 9.1.6 (a Dolby Atmos bed ends at
7.1.2; larger formats = bed + objects). Bernd mixes in Nuendo on an Intel Mac. Chat with Bernd in German; everything in
the plugin, the code and the commits in American English.

## Names

- The plugin is **Ahh**. The exclamation mark belongs only to the graphic name: "Ahh!" in the window title, logo,
  help, manual, installer titles and release titles. Files and host names never carry it: `Ahh.vst3`,
  `Ahh.component`, `Ahh.clap`, `Ahh_<version>_installer_mac.dmg`, "Ahh" in the host's plugin list.
- The old name Roomservice is history. Code, comments and docs say Ahh. Exception: the hidden IDs that hosts use to
  find the plugin in saved projects (plugin codes Dmjs/Rmsv, CLAP ID `com.dmajorsound.roomservice`, macOS package IDs,
  the Inno Setup AppId). Changing them would make existing projects lose the plugin - keep them, with a comment why.

## Where things are

- `jsfx/Ahh.jsfx` – THE SOURCE of the DSP and the whole window (EEL2 script language). Edit only this file.
- `gen/` – C++ generated from it by `tools/transpile.py`. Never edit by hand; commit it together with the jsfx.
- `src/` – JUCE plugin shell: `PluginProcessor`, `PluginEditor`, `engine`, `rt` (runtime), `JuceGfx` (drawing),
  `native.cpp` (hand-ported hot loops `ahh_taps` / `ahh_xtaps`, bit-identical to the script).
- `tools/` – transpiler (`eelgen.py`, `eelparse.py`, `eellex.py`, `transpile.py`) and checks.
- `test/` – reference cases (`cases/` stereo, `cases51/` 5.1), test host (`host/`), test tools (`bench/`, see below).
- `installer/` – macOS pkg/dmg and Windows Inno Setup; `release_notes.md`.
- `.github/workflows/build.yml` – builds every format and makes the release.
- Manual and product page live in another repo: `dmajorsound/website_software`, `software/ahh/manual.html` and
  `index.html` (English and German in one file, `data-lang`). Pushing its main deploys to dmajorsound.com by FTPS.

## Every change to the script

1. Edit `jsfx/Ahh.jsfx`. Comment the code cleanly – Bernd wants it readable.
2. `python3 tools/transpile.py jsfx/Ahh.jsfx gen`
3. `python3 tools/check_order.py` · `python3 tools/check_vopt.py jsfx/Ahh.jsfx` · `python3 tools/check_fonts.py`
4. Build the plugin (`cmake --build build`) or the test tools (below), look at the result, run the layout test.

EEL traps that have bitten before:
- Names are case-insensitive: `omH` = `omh`, `stB` = `stb`. Check a new name with `grep -ic "\bname\b" jsfx/Ahh.jsfx`.
- `==` and `!=` compare with a 1e-5 tolerance; use `===` / `!==` for exact.
- A `//` comment in the middle of a line swallows the rest of it. Count parentheses in long ternary chains.
- A function must be defined above its first use (`check_order.py`).
- Every variable `src/native.cpp` uses must be in `HOST_VISIBLE` in `tools/eelgen.py`.
- View options `vopt[n]` are saved with the project; keep old meanings, add bits instead of new slots when possible.

## Checks before anything goes out

- Sound: `test/runcases.sh` renders the reference cases; stereo and 5.1 must stay bit-identical unless the change is
  meant to change the sound (then say where and by how much).
- Layout: draw the views with `rstools shot` and `AHH_TEST_TEXTLOG`, then `python3 tools/check_layout.py logs/*.txt` (no
  overlaps, no cut texts). `tools/check_scales.sh <rstools>` does 18 views at 100/125/150/200 % (`DARK=1` for the dark
  look). Also look at the screenshots yourself – Bernd wants a double check for design and text errors, in every
  module, tab and window, light and dark. Light mode is WHITE, never gray (header and footer stay gray).
- Performance: `rstools perf 8 20 case.txt` (9.1.6) – compare before / after on this machine.
- Be honest about what was tested: everything here runs on a Linux test machine, not in Nuendo.

## Test tools (test/bench)

Build: `cmake -S test/bench -B test/bench/build -DCMAKE_BUILD_TYPE=Release && cmake --build test/bench/build -j8`
(JUCE in `../juce`: `git clone --depth 1 https://github.com/juce-framework/JUCE.git ../juce`; first build ~15 min;
more than -j4 can run out of memory). Binary: `test/bench/build/rstools_artefacts/Release/rstools`.
- `rstools shot out.png W H dark "click x y;move x y;idle n;set slider value"` – screenshot; x/y in the 760-wide design
  space. Env: `RS_SLIDERS="136:8"`, `AHH_TEST_HOSTFMT=8` (9.1.6 track), `AHH_TEST_NOBROWSER=1`, `AHH_TEST_TEXTLOG`.
- `rstools perf fmt seconds [sliders.txt]` – load in % of one core (mean, p99, max).
- `rstools hot fmt out.f64 amp [slider value]...` then `tools/twotone.py out.f64 channels` – distortion with a hot input
  (`GUARD=1` = Input Guard on).
- `rsbench` – reference renders (used by `test/runcases.sh`).
Formats: 0 stereo, 1 5.1, 2 7.1, 3 5.1.2, 4 5.1.4, 5 7.1.2, 6 7.1.4, 7 9.1.4, 8 9.1.6 (slider 136).

## Bernd's rules

- Before pushing anything to GitHub: send Bernd a visual of the change (whole screenshots, no stitched montages) and
  wait for his OK. Ask first when a decision is open – do not just build.
- In a plugin chat change only that plugin.
- Promo, demo and walkthrough videos (and tools made only for them) are for Bernd alone – never push them.
- Keep space around texts and graphics at every scale; no overlaps.
- Footer: "V x.y.z - developed with AI assistance". Installer names carry the version.
- After every build or release, post the direct GitHub download links.

## Release

1. Version in `CMakeLists.txt` (2x), `.github/workflows/build.yml` (VERSION, FILEVER, PKGVER), `installer/win/*.iss`,
   `README.md`, `jsfx/Ahh.jsfx` line 4 and the footer string (`#verstr`); transpile.
2. Commit as `git -c user.name="Bernd Dormayer" -c user.email="noreply@dmajorsound.com" commit`.
3. Push main, check `git ls-remote origin refs/heads/main` equals the local HEAD.
4. `gh workflow run build.yml -R dmajorsound/Ahhh --ref main -f release=vX.Y.Z`, wait for it to finish.
5. Links: `gh api repos/dmajorsound/Ahhh/releases/tags/vX.Y.Z -q '.assets[].browser_download_url'`
   (Mac dmg, Windows exe, both uninstallers).
6. Manual / product page in `website_software` when features change (EN and DE; version in the manual header).
