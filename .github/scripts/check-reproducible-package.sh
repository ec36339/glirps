#!/usr/bin/env bash
# Checks that the JavaScript release package is reproducible: a second build of
# the same commit, in another folder and another environment, gives the same
# zip file byte for byte.
#
# Usage: check-reproducible-package.sh <build-dir>
# Run from the repository root, after building the `wasm` preset there.
set -euo pipefail

if (($# != 1)); then
	echo "Usage: $0 <build-dir>" >&2
	exit 2
fi
build_dir=$1

shopt -s nullglob
zips=("$build_dir"/package/glirps-js-*.zip)
if ((${#zips[@]} != 1)); then
	echo "::error::Expected one package in $build_dir/package, found ${#zips[@]}."
	exit 1
fi
zip=${zips[0]}

# The second build is configured like the first.
suffix=$(sed -n 's/^GLIRPS_JS_VERSION_SUFFIX:[A-Z]*=//p' "$build_dir/CMakeCache.txt")
node=$(sed -n 's/^GLIRPS_JS_NODE:[A-Z]*=//p' "$build_dir/CMakeCache.txt")

# The second build is of HEAD, so the first one must be too.
changes=$(git status --porcelain)
if [[ -n $changes ]]; then
	echo "::error::The working tree has changes, which a second build of HEAD would lack:"
	echo "$changes"
	exit 1
fi

work=$(mktemp -d)
second=$work/source
cleanup() {
	if [[ -e $second ]]; then
		git worktree remove --force "$second" || true
	fi
	rm -rf "$work"
}
trap cleanup EXIT

# Another umask and time zone, so that a package that depends on them differs.
(
	umask 077
	export TZ=Asia/Tokyo
	git worktree add --detach "$second" HEAD
	cd "$second/extras/js"
	npm ci --ignore-scripts
	cmake --preset wasm "-DGLIRPS_JS_VERSION_SUFFIX=$suffix" "-DGLIRPS_JS_NODE=$node"
	cmake --build --preset wasm --target glirps_js_package
)

second_build=$second/out/build/wasm
second_zip=$second_build/package/${zip##*/}
if ! cmp "$zip" "$second_zip"; then
	echo "::error::Two builds of the same commit made different packages."
	sha256sum "$zip" "$second_zip"
	if diff -r "$build_dir/package/staging" "$second_build/package/staging"; then
		echo "The files in them are equal, so only the zip container differs."
	fi
	exit 1
fi

echo "Reproducible package check passed."
