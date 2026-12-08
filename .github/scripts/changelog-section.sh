#!/usr/bin/env bash
# Prints the section of a version in `CHANGELOG.md` as the notes of its GitHub
# release: without the heading of the version, and with the headings in it one
# level up. Fails if the section is missing or empty.
#
# Usage: changelog-section.sh <version>
set -euo pipefail

if (($# != 1)); then
	echo "Usage: $0 <version>" >&2
	exit 2
fi
version=$1

fail() {
	echo "::error::$1"
	exit 1
}

cd "$(git rev-parse --show-toplevel)"
[[ -f CHANGELOG.md ]] || fail "No CHANGELOG.md."

# The section ends at the next heading of a version or at the link
# definitions. Lines in code blocks are copied as they are.
section=$(awk -v heading="## [$version]" '
	!found {
		if (index($0, heading) == 1 && (length($0) == length(heading) || substr($0, length(heading) + 1, 1) == " "))
			found = 1
		next
	}
	/^```/ { fenced = !fenced }
	!fenced && (/^## / || /^\[[^]]+\]: /) { exit }
	!fenced && /^###/ { sub(/^#/, "") }
	{ print }
' CHANGELOG.md)

# Blank lines at the start and the end are dropped.
section=$(printf '%s\n' "$section" | sed -e '/./,$!d')
[[ -n ${section//[[:space:]]/} ]] || fail "CHANGELOG.md has no section, or an empty one, for $version."
printf '%s\n' "$section"
