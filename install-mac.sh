#!/bin/bash
# The Little Elephant — build and install on macOS (Apple Silicon).
#   bash install-mac.sh            build, test, install
#   bash install-mac.sh --clean    throw away the old build folder first
#   bash install-mac.sh --no-tests skip the tests
set -u
cd "$(dirname "$0")" || exit 1

CLEAN=0; TESTS=1
for a in "$@"; do
  case "$a" in
    --clean) CLEAN=1 ;;
    --no-tests) TESTS=0 ;;
    *) echo "Unknown option: $a"; exit 1 ;;
  esac
done

say() { printf '\n\033[1m== %s\033[0m\n' "$1"; }
fail() { printf '\n\033[31mSTOPPED: %s\033[0m\n' "$1"; exit 1; }

[ "$(uname -s)" = "Darwin" ] || fail "This script is for macOS."
[ -f CMakeLists.txt ] && [ -d plugin ] || fail "Run this from inside the little-elephant folder."

say "Checking tools"
xcode-select -p >/dev/null 2>&1 || fail "Xcode command-line tools are missing. Run: xcode-select --install   then run this script again."
if ! command -v cmake >/dev/null 2>&1; then
  command -v brew >/dev/null 2>&1 || fail "CMake is missing and Homebrew is not installed. Install CMake (https://cmake.org/download) and run this again."
  echo "Installing CMake with Homebrew..."
  brew install cmake || fail "Could not install CMake."
fi
echo "cmake: $(cmake --version | head -1)"
if [ "$TESTS" = 1 ]; then
  command -v node >/dev/null 2>&1 && echo "node: $(node --version)" || echo "node: not found (the comparison against the Electron will be skipped)"
  python3 -c "import numpy, scipy" >/dev/null 2>&1 && echo "python: numpy and scipy found" || echo "python: numpy/scipy not found (the comparison against the Electron will be skipped or fail; fix with: python3 -m pip install --user numpy scipy)"
fi

if [ "$CLEAN" = 1 ]; then say "Removing the old build folder"; rm -rf build; fi

say "Configuring (the first time, this downloads JUCE — a few minutes)"
cmake -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 || fail "Configure failed. The error is above."

say "Building"
cmake --build build -j "$(sysctl -n hw.ncpu)" || fail "Build failed. The error is above."

TEST_RESULT="skipped"
if [ "$TESTS" = 1 ]; then
  say "Running the tests"
  if ctest --test-dir build --output-on-failure; then TEST_RESULT="all passed"; else TEST_RESULT="SOME FAILED (see above) — the plugin was still installed"; fi
fi

say "Installing"
VST3="$HOME/Library/Audio/Plug-Ins/VST3/The Little Elephant.vst3"
AU="$HOME/Library/Audio/Plug-Ins/Components/The Little Elephant.component"
ART="build/plugin/LittleElephant_artefacts"
find_built() { find "$ART" -maxdepth 3 -name "$1" -print -quit 2>/dev/null; }

# The build copies the VST3 and AU into ~/Library itself. If it did not, copy them now.
install_bundle() {  # $1 = built bundle name, $2 = destination
  local src; src="$(find_built "$1")"
  [ -n "$src" ] || { echo "NOT BUILT: $1"; return 1; }
  if [ ! -d "$2" ] || [ "$src" -nt "$2" ]; then
    mkdir -p "$(dirname "$2")" && rm -rf "$2" && cp -R "$src" "$2" || { echo "COULD NOT COPY: $1"; return 1; }
  fi
  echo "ok: $2"
}
OK=1
install_bundle "The Little Elephant.vst3" "$VST3" || OK=0
install_bundle "The Little Elephant.component" "$AU" || OK=0

APP_SRC="$(find_built "The Little Elephant.app")"
APP_DST=""
if [ -n "$APP_SRC" ]; then
  if [ -w /Applications ]; then APP_DST="/Applications/The Little Elephant.app"; else mkdir -p "$HOME/Applications"; APP_DST="$HOME/Applications/The Little Elephant.app"; fi
  rm -rf "$APP_DST" && cp -R "$APP_SRC" "$APP_DST" && echo "ok: $APP_DST" || { echo "COULD NOT COPY the standalone app"; APP_DST=""; }
else
  echo "NOT BUILT: the standalone app"
fi

# Make macOS notice the new Audio Unit without a restart.
killall -9 AudioComponentRegistrar >/dev/null 2>&1

[ "$OK" = 1 ] || fail "The plugin was not installed completely. See the lines above."

say "Done"
echo "Tests:      $TEST_RESULT"
echo "VST3:       $VST3"
echo "Audio Unit: $AU"
[ -n "$APP_DST" ] && echo "Standalone: $APP_DST"
echo
echo "Next: quit Live if it is open, start it again, and rescan plug-ins"
echo "(Preferences > Plug-Ins > Rescan). Then load The Little Elephant on a MIDI track."
