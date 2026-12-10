#!/bin/bash
# Ahh: build the plug-in on this Mac (VST3 and Audio Unit, for this Mac's processor only) and install it into your own
# plug-in folders. For a quick test of a change - the released installers come from .github/workflows/build.yml.
# Usage (Terminal):  bash build_mac.sh
set -e
cd "$(dirname "$0")"
HERE="$(pwd)"
JUCE_COMMIT=d60b7a78030661574a615b586d9325ba7a7fa7dd   # JUCE 9.0.5

echo "== 1/5 Checking the tools"
if ! xcode-select -p >/dev/null 2>&1; then
  echo "The Xcode Command Line Tools are missing. A window opens in a moment: click 'Install',"
  echo "wait until it has finished, then start this script again."
  xcode-select --install
  exit 1
fi
CMAKE="$(command -v cmake || true)"
[ -z "$CMAKE" ] && [ -x /Applications/CMake.app/Contents/bin/cmake ] && CMAKE=/Applications/CMake.app/Contents/bin/cmake
if [ -z "$CMAKE" ]; then
  echo "CMake is missing: download the macOS .dmg from https://cmake.org/download/, drag CMake.app into"
  echo "'Applications', then start this script again."
  exit 1
fi
echo "   cmake: $CMAKE"

echo "== 2/5 Getting JUCE (the first time only)"
if [ ! -d "$HERE/../juce/.git" ]; then
  git clone https://github.com/juce-framework/JUCE.git "$HERE/../juce"
fi
git -C "$HERE/../juce" fetch --quiet origin "$JUCE_COMMIT" 2>/dev/null || true
git -C "$HERE/../juce" checkout --quiet "$JUCE_COMMIT"

# x86_64 on Intel, arm64 on Apple Silicon: only build for this Mac (faster than a universal build)
ARCH="$(uname -m)"
echo "== 3/5 Setting up the project ($ARCH)"
"$CMAKE" -S "$HERE" -B "$HERE/build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES="$ARCH"

echo "== 4/5 Building (5 to 15 minutes the first time)"
"$CMAKE" --build "$HERE/build" --config Release --target Ahh_VST3 Ahh_AU --parallel "$(sysctl -n hw.ncpu)"

echo "== 5/5 Installing"
VST3="$HERE/build/Ahh_artefacts/Release/VST3/Ahh.vst3"
AU="$HERE/build/Ahh_artefacts/Release/AU/Ahh.component"
mkdir -p ~/Library/Audio/Plug-Ins/VST3 ~/Library/Audio/Plug-Ins/Components
# the previous build goes first - and Roomservice, as the plug-in was called up to 1.0.4 (same ids: a host would
# otherwise find it twice)
PLUGINS=~/Library/Audio/Plug-Ins
rm -rf "$PLUGINS/VST3/Ahh.vst3" "$PLUGINS/Components/Ahh.component"
rm -rf "$PLUGINS/VST3/Roomservice.vst3" "$PLUGINS/Components/Roomservice.component"
cp -R "$VST3" ~/Library/Audio/Plug-Ins/VST3/
cp -R "$AU" ~/Library/Audio/Plug-Ins/Components/
# ad-hoc signature: macOS on Apple Silicon does not load unsigned code
codesign --force --deep -s - ~/Library/Audio/Plug-Ins/VST3/Ahh.vst3 >/dev/null 2>&1 || true
codesign --force --deep -s - ~/Library/Audio/Plug-Ins/Components/Ahh.component >/dev/null 2>&1 || true
killall -9 AudioComponentRegistrar >/dev/null 2>&1 || true   # (hosts read the Audio Unit list again)
echo
echo "Done. Installed:"
echo "  ~/Library/Audio/Plug-Ins/VST3/Ahh.vst3"
echo "  ~/Library/Audio/Plug-Ins/Components/Ahh.component"
echo "In REAPER: Options > Preferences > Plug-ins > VST > 'Re-scan', then the FX 'Ahh (dmajorsound)'."
