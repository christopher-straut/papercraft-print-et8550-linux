#!/bin/sh
# Makes a draft release on GitHub for a version tag and attaches the package the CI built from that
# tag. The last job of .github/workflows/ci.yml runs it:
#
#     draft-release.sh TAG PACKAGE
#
# TAG is the version tag, such as v1.0.0, and PACKAGE is the .deb file. The title and the notes come
# from debian/changelog. GitHub shows a draft only to the people who can change the repository, until
# one of them publishes it.
#
# For a tag that has a draft already, the script replaces the package of the draft and keeps its title
# and notes. For a tag with a published release, the script changes nothing and fails.
set -eu

[ $# -eq 2 ] || { echo "usage: draft-release.sh TAG PACKAGE" >&2; exit 2; }
tag=$1
package=$2
source=$(dirname "$0")/..

[ -f "$package" ] || { echo "the package $package does not exist" >&2; exit 1; }

version=$(sed -n '1s/^[^ ]* (\([^)]*\)).*/\1/p' "$source/debian/changelog")
[ "$tag" = "v$version" ] ||
    { echo "the tag $tag does not match version $version in debian/changelog" >&2; exit 1; }

state=$(gh release view "$tag" --json isDraft --jq .isDraft 2>/dev/null) || state=none
case $state in
true)
    gh release upload "$tag" "$package" --clobber
    exit 0 ;;
false)
    echo "the release $tag is published, and its package stays as it is" >&2
    exit 1 ;;
esac

# The changes of this version: the lines of the newest entry, between its heading and its signature.
changes=$(sed -n '2,/^ -- /p' "$source/debian/changelog" |
    sed -e '/^ -- /d' -e 's/^  \* /- /' -e 's/^  //' -e '/./,$!d')
homepage=$(sed -n 's/^Homepage: //p' "$source/debian/control")
notes="$changes

See the [README]($homepage#installing-on-debian-13) for install instructions."

gh release create "$tag" "$package" --draft --verify-tag \
    --title "Papercraft Print ET-8550 $version" --notes "$notes"
