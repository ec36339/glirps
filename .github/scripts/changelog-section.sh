#!/usr/bin/env bash
# Prints the section of a version in `CHANGELOG.md` as the notes of its GitHub
# release: without the heading of the version, and with the headings in it one
# level up. Fails if the section is missing or empty.
#
# Links relative to the repository, such as `docs/tutorial.md`, work in
# `CHANGELOG.md` but not on the page of a release, so they become links to the
# files at <ref>: by default the tag of the version, which exists only once the
# release is published. A commit makes them work in the draft as well.
#
# Usage: changelog-section.sh <version> [<ref>]
set -euo pipefail

if (($# < 1 || $# > 2)); then
	echo "Usage: $0 <version> [<ref>]" >&2
	exit 2
fi
version=$1
ref=${2:-v$version}
repository=${GITHUB_REPOSITORY:-ec36339/glirps}

fail() {
	echo "::error::$1"
	exit 1
}

cd "$(git rev-parse --show-toplevel)"
[[ -f CHANGELOG.md ]] || fail "No CHANGELOG.md."

# The section ends at the next heading of a version or at the link
# definitions. Lines in code blocks are copied as they are. A link target
# without a scheme that does not start with `#` or `/` is relative.
section=$(awk -v heading="## [$version]" -v base="https://github.com/$repository/blob/$ref/" '
	!found {
		if (index($0, heading) == 1 && (length($0) == length(heading) || substr($0, length(heading) + 1, 1) == " "))
			found = 1
		next
	}
	/^```/ { fenced = !fenced; print; next }
	fenced { print; next }
	/^## / || /^\[[^]]+\]: / { exit }
	/^###/ { sub(/^#/, "") }
	{
		out = ""
		rest = $0
		while (match(rest, /\]\([^)]+\)/)) {
			target = substr(rest, RSTART + 2, RLENGTH - 3)
			if (target !~ /^[A-Za-z][A-Za-z0-9+.-]*:/ && target !~ /^[#\/]/)
				target = base target
			out = out substr(rest, 1, RSTART - 1) "](" target ")"
			rest = substr(rest, RSTART + RLENGTH)
		}
		print out rest
	}
' CHANGELOG.md)

# Blank lines at the start and the end are dropped.
section=$(printf '%s\n' "$section" | sed -e '/./,$!d')
[[ -n ${section//[[:space:]]/} ]] || fail "CHANGELOG.md has no section, or an empty one, for $version."
printf '%s\n' "$section"
