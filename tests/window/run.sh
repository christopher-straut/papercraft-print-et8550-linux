#!/bin/sh
# Runs one step of window-check and compares what the window showed with tests/window/expected/STEP.txt.
# ctest runs this once for each step listed in tests/CMakeLists.txt.
#
#   run.sh window-check-program folder-for-the-run step
#
# The step gets everything of its own in the folder for the run: a home folder, settings, the pages the
# stand-in lp kept (sent/), the files the step makes (made/), the pictures of the window (pictures/), what
# the window showed (shown.txt) and what the programs complained of (complaints.txt). The stand-ins of tests/window/programs come first on
# PATH, and the app is given nothing else of the desktop that starts it but the folders a Qt of your own
# is in, so the step neither reaches a printer nor asks the printer system, and shows the same on every
# computer.
#
# To keep what the window shows now as the expected text, after reading the difference:
#
#   UPDATE_EXPECTED=1 ctest --test-dir build -R '^window-'
set -u
program=$1
run=$2
step=$3
here=$(cd "$(dirname "$0")" && pwd)
expected=$here/expected/$step.txt

rm -rf "$run"
mkdir -p "$run/home" "$run/config" "$run/sent" "$run/pictures" "$run/made" "$run/only-lp" "$run/runtime" \
    "$run/font-cache"
chmod 700 "$run/runtime"
cp "$here/programs/lp" "$run/only-lp/lp"
sed "s|CACHE|$run/font-cache|" "$here/fonts.conf" > "$run/fonts.conf"

env -i PATH="$here/programs:$PATH" MINPATH="$run/only-lp" LATE_PROGRAMS="$here/late-programs" \
    HOME="$run/home" XDG_CONFIG_HOME="$run/config" XDG_RUNTIME_DIR="$run/runtime" LC_ALL=C.UTF-8 TZ=UTC \
    OUT="$run/sent" CASE=x PRINTERS="$run/printers" MADE="$run/made" \
    FONTCONFIG_FILE="$run/fonts.conf" QT_QPA_PLATFORM="offscreen:configfile=$here/screen.json" \
    ${LD_LIBRARY_PATH:+"LD_LIBRARY_PATH=$LD_LIBRARY_PATH"} ${QT_PLUGIN_PATH:+"QT_PLUGIN_PATH=$QT_PLUGIN_PATH"} \
    "$program" "$here/files" "$run/pictures" "$step" > "$run/shown.txt" 2> "$run/complaints.txt"
status=$?

# A number that depends on the computer, such as a size in pixels, and the folders the build is in aren't
# compared. The step itself says "!!" when something doesn't fit in the window.
sed -f "$here/compared.sed" -e "s|$here/files|FILES|g" -e "s|$run|RUN|g" "$run/shown.txt" > "$run/compared.txt"

failed=0
if [ "$status" -ne 0 ]; then
    echo "window-check ended with status $status"
    failed=1
fi
if grep -q '!!' "$run/shown.txt"; then
    echo "The step found problems:"
    grep '!!' "$run/shown.txt"
    failed=1
fi
if ! grep -q "^font 'DejaVu Sans'$" "$run/shown.txt"; then
    echo "The window wasn't drawn with the font DejaVu Sans. On Debian, install fonts-dejavu-core."
    failed=1
fi
if [ -n "${UPDATE_EXPECTED:-}" ] && [ "$failed" -eq 0 ]; then
    cp "$run/compared.txt" "$expected"
    echo "kept as $expected"
elif [ ! -f "$expected" ]; then
    echo "There is no expected text for this step: $expected"
    failed=1
elif ! diff -u "$expected" "$run/compared.txt"; then
    echo "The window shows something else than $expected (lines with - are expected, lines with + are shown now)."
    failed=1
fi
if [ "$failed" -ne 0 ]; then
    echo "--- what the programs complained of ($run/complaints.txt)"
    sort "$run/complaints.txt" | uniq -c
    echo "--- pictures of the window: $run/pictures"
fi
exit "$failed"
