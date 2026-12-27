#!/bin/sh
# Runs packaging/draft-release.sh with a stand-in for gh and compares the calls the script makes with
# the calls it should make. Nothing reaches GitHub.
#
#     sh run.sh FOLDER
#
# FOLDER is a place for the files of the run. Most cases run a copy of the script in a folder with a
# debian/changelog of its own, so the notes compared stay the same from version to version.
set -u
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
mkdir -p "$1"
run=$(cd "$1" && pwd)
failed=0

# The script under test runs the gh found first on PATH. That has to be the stand-in.
found=$(PATH="$here/programs:$PATH" command -v gh)
[ "$found" = "$here/programs/gh" ] || { echo "!! the gh on PATH is $found, and the stand-in was expected"; exit 1; }

mkdir -p "$run/tree/packaging" "$run/tree/debian" "$run/gh-config"
cp "$repo/packaging/draft-release.sh" "$run/tree/packaging/"
: > "$run/package.deb"
cat > "$run/tree/debian/changelog" <<'EOF'
papercraft-print-et8550 (2.3.4) trixie; urgency=medium

  * The app shows the first change of this version, on a line long
    enough to go on.
  * The app shows the second change.

 -- Someone <someone@example.org>  Fri, 01 Jan 2027 00:00:00 +0000

papercraft-print-et8550 (2.3.3) trixie; urgency=medium

  * The app leaves out a change of an older version.

 -- Someone <someone@example.org>  Thu, 31 Dec 2026 00:00:00 +0000
EOF
cat > "$run/tree/debian/control" <<'EOF'
Source: papercraft-print-et8550
Homepage: https://example.org/project
EOF

# script SCRIPT RELEASE TAG PACKAGE: runs a script with the stand-in and keeps the calls of gh.
script() {
    : > "$run/calls.txt"
    PATH="$here/programs:$PATH" CALLS="$run/calls.txt" RELEASE="$2" GH_CONFIG_DIR="$run/gh-config" \
        sh "$1" "$3" "$4" > "$run/said.txt" 2>&1 < /dev/null
}

# try NAME RELEASE STATUS TAG PACKAGE: runs the copy of the script and compares its exit status and
# its calls of gh with STATUS and with the calls given on standard input.
try() {
    name=$1
    cat > "$run/$name.expected"
    script "$run/tree/packaging/draft-release.sh" "$2" "$4" "$5"
    status=$?
    sed "s|$run|RUN|g" "$run/calls.txt" > "$run/$name.calls"
    if [ "$status" -ne "$3" ]; then
        echo "!! $name: the script ended with status $status, and $3 was expected"
        cat "$run/said.txt"
        failed=1
    elif ! diff -u "$run/$name.expected" "$run/$name.calls"; then
        echo "!! $name: the calls of gh are not the calls expected"
        failed=1
    else
        echo "ok $name"
    fi
}

try a-new-tag none 0 v2.3.4 "$run/package.deb" <<'EOF'
gh [release] [view] [v2.3.4] [--json] [isDraft] [--jq] [.isDraft]
gh [release] [create] [v2.3.4] [RUN/package.deb] [--draft] [--verify-tag] [--title] [Papercraft Print ET-8550 2.3.4] [--notes] [- The app shows the first change of this version, on a line long
  enough to go on.
- The app shows the second change.

See the [README](https://example.org/project#installing-on-debian-13) for install instructions.]
EOF

try a-tag-with-a-draft draft 0 v2.3.4 "$run/package.deb" <<'EOF'
gh [release] [view] [v2.3.4] [--json] [isDraft] [--jq] [.isDraft]
gh [release] [upload] [v2.3.4] [RUN/package.deb] [--clobber]
EOF

try a-tag-with-a-published-release published 1 v2.3.4 "$run/package.deb" <<'EOF'
gh [release] [view] [v2.3.4] [--json] [isDraft] [--jq] [.isDraft]
EOF

try a-tag-of-another-version none 1 v2.3.5 "$run/package.deb" < /dev/null

try a-package-that-does-not-exist none 1 v2.3.4 "$run/missing.deb" < /dev/null

# The files of the repository itself: the script finds a version in debian/changelog and a homepage in
# debian/control, and the README has the heading the notes link to.
version=$(head -n 1 "$repo/debian/changelog" | cut -d'(' -f2 | cut -d')' -f1)
homepage=$(grep '^Homepage: ' "$repo/debian/control" | cut -d' ' -f2)
if ! script "$repo/packaging/draft-release.sh" none "v$version" "$run/package.deb"; then
    echo "!! the files of the repository: the script failed"
    cat "$run/said.txt"
    failed=1
elif ! grep -qF "[--title] [Papercraft Print ET-8550 $version]" "$run/calls.txt"; then
    echo "!! the files of the repository: the title does not hold version $version"
    failed=1
elif [ -z "$homepage" ] || ! grep -qF "See the [README]($homepage#installing-on-debian-13)" "$run/calls.txt"; then
    echo "!! the files of the repository: the notes do not link to the README at $homepage"
    failed=1
elif ! grep -qx '## Installing on Debian 13' "$repo/README.md"; then
    echo "!! the files of the repository: the README has no heading 'Installing on Debian 13'"
    failed=1
else
    echo "ok the files of the repository"
fi

exit $failed
