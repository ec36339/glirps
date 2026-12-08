#!/usr/bin/env bash
# Checks that a version can be released. Needs `gh` and, in GH_TOKEN, a token.
#
# `source` checks that the version is the one in the sources of the commit, that
# `CHANGELOG.md` has its section, and that CI passed for that commit on
# `develop`.
#
# `unused` checks that no tag and no release has the version. GitHub lists draft
# releases only to a token that may write contents, and a draft has no tag, so
# only such a token finds a draft.
#
# Usage: check-release.sh source|unused <version>
set -euo pipefail

if (($# != 2)) || [[ $1 != source && $1 != unused ]]; then
	echo "Usage: $0 source|unused <version>" >&2
	exit 2
fi
mode=$1
version=$2
: "${GITHUB_REPOSITORY:?}"

fail() {
	echo "::error::$1"
	exit 1
}

if ! [[ $version =~ ^(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)$ ]]; then
	fail "Not a version of the form 1.2.3: $version"
fi
tag=v$version

if [[ $mode == source ]]; then
	: "${GITHUB_REF:?}" "${GITHUB_SHA:?}"
	if [[ $GITHUB_REF != refs/heads/develop ]]; then
		fail "Releases are made from develop, not from $GITHUB_REF."
	fi

	source_version=$(sed -nE '/^project\(glirps$/,/\)/s/^[[:space:]]*VERSION ([0-9.]+)[[:space:]]*$/\1/p' CMakeLists.txt)
	if [[ $source_version != "$version" ]]; then
		fail "CMakeLists.txt has the version '$source_version', not $version."
	fi
	# The README tells users which release to fetch.
	if ! grep -qE "GIT_TAG ${tag//./\\.}\$" README.md; then
		fail "README.md does not fetch the tag $tag."
	fi
	if ! grep -qF "find_package(glirps ${version%.*} CONFIG" README.md; then
		fail "README.md does not ask for version ${version%.*} of the package."
	fi
	if ! grep -qF "FIND_PACKAGE_ARGS ${version%.*} CONFIG" README.md; then
		fail "README.md does not ask for version ${version%.*} in FIND_PACKAGE_ARGS."
	fi
	# The notes of the release are taken from it.
	bash .github/scripts/changelog-section.sh "$version" >/dev/null

	passed=$(gh api --method GET "repos/$GITHUB_REPOSITORY/actions/workflows/ci.yml/runs" \
		-f head_sha="$GITHUB_SHA" -f branch=develop -f event=push -f status=success --jq .total_count)
	if ((passed == 0)); then
		fail "CI has not passed for $GITHUB_SHA on develop."
	fi
else
	# The listing matches by prefix, so the name is compared in full.
	tags=$(gh api "repos/$GITHUB_REPOSITORY/git/matching-refs/tags/$tag" \
		--jq ".[] | select(.ref == \"refs/tags/$tag\") | .ref")
	if [[ -n $tags ]]; then
		fail "The tag $tag exists already."
	fi
	releases=$(gh api --paginate "repos/$GITHUB_REPOSITORY/releases" \
		--jq ".[] | select(.tag_name == \"$tag\") | .html_url")
	if [[ -n $releases ]]; then
		fail "There is a release or draft for $tag already: $releases"
	fi
fi

echo "Release check '$mode' passed for $version."
