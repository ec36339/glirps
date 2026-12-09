#!/usr/bin/env bash
# Reports clang-tidy findings in every C++ source file that git tracks under the
# given folders, and in the project headers that they include. Runs one process
# per file, as many at a time as there are processors.
#
# Any finding fails the check, so the code stays free of them. A finding that
# is wrong is suppressed with a `NOLINT` comment, as `CODING_RULES.md` says. The
# check also fails if it cannot check every file: a missing tool, a broken
# configuration, a file that is not in the compile database, or a file that
# clang-tidy cannot parse.
#
# Usage: check-tidy.sh [--emscripten] <build-dir> <folder>...
#
# <build-dir> is a configured CMake build folder with a compile database; it need
# not be built. With `--emscripten`, it was configured with Emscripten, and
# `EMSDK` names the emsdk folder. `CLANG_TIDY` names another binary than
# `clang-tidy-22`, and `JOBS` another number of processes.
set -euo pipefail

fail() {
	echo "::error::$1"
	exit 1
}

usage() {
	echo "Usage: $0 [--emscripten] <build-dir> <folder>..." >&2
	exit 2
}

emscripten=false
if [[ ${1:-} == --emscripten ]]; then
	emscripten=true
	shift
fi
(($# >= 2)) || usage
clang_tidy=${CLANG_TIDY:-clang-tidy-22}
jobs=${JOBS:-$(nproc)}

command -v "$clang_tidy" >/dev/null || fail "Not found: $clang_tidy"
build_dir=$(cd "$1" && pwd) || fail "No build folder: $1"
shift
cd "$(git rev-parse --show-toplevel)"
root=$(pwd)
database=$build_dir/compile_commands.json
[[ -f $database ]] || fail "No compile database: $database"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# `--verify-config` succeeds even if it cannot read the file, so its output
# counts. It also finds names of checks and options that do not exist.
"$clang_tidy" --verify-config --config-file=.clang-tidy >"$work/config" 2>&1 || true
if ! grep -qF 'No config errors detected.' "$work/config"; then
	cat "$work/config"
	fail "The clang-tidy configuration has errors."
fi

# `tests/consumers` holds projects of their own, which this build does not have.
git ls-files -z -- "$@" >"$work/tracked"
files=()
while IFS= read -r -d '' path; do
	if [[ $path == *.cpp && $path != tests/consumers/* ]]; then
		files+=("$path")
	fi
done <"$work/tracked"
((${#files[@]} > 0)) || fail "No C++ source files in: $*"

# clang-tidy succeeds for a file that is not in the database, and guesses how to
# compile it. The paths are matched as CMake writes them.
for path in "${files[@]}"; do
	grep -qF "\"file\": \"$root/$path\"" "$database" || fail "Not in the compile database: $path"
done

arguments=()
if [[ $emscripten == true ]]; then
	sysroot=${EMSDK:?EMSDK must name the emsdk folder}/upstream/emscripten/cache/sysroot
	[[ -d $sysroot ]] || fail "No Emscripten sysroot, which a build creates: $sysroot"
	# What `em++` would add. clang-tidy does not know the `-s` settings of
	# `em++`, so a copy of the database goes without them.
	arguments=(
		--extra-arg-before=--target=wasm32-unknown-emscripten
		"--extra-arg=--sysroot=$sysroot"
		--extra-arg=-iwithsysroot/include/compat)
	sed -E 's/ -s[A-Z0-9_]+=[^ "]*//g' "$database" >"$work/compile_commands.json"
	build_dir=$work
fi

echo "Checking ${#files[@]} file(s) with $("$clang_tidy" --version | grep -m1 -i version | sed 's/^ *//')."

# Each process writes its own files, so parallel output cannot interleave. Its
# exit status is recorded, so that no failure is lost.
mkdir "$work/results"
for index in "${!files[@]}"; do
	printf '%05d\0%s\0' "$index" "${files[index]}"
done >"$work/queue"
# shellcheck disable=SC2016 # The inner shell expands its own arguments.
xargs -0 -n 2 -P "$jobs" bash -c '
	results=$1 tidy=$2 database=$3
	shift 3
	# The last two arguments come from the queue; the rest go to clang-tidy.
	options=("${@:1:$#-2}")
	index=${*: -2:1} path=${*: -1}
	status=0
	"$tidy" --quiet -p "$database" ${options[@]+"${options[@]}"} "$path" \
		>"$results/$index.out" 2>"$results/$index.err" || status=$?
	echo "$status" >"$results/$index.status"
' check-tidy "$work/results" "$clang_tidy" "$build_dir" ${arguments[@]+"${arguments[@]}"} <"$work/queue" \
	|| fail "Could not run every clang-tidy process."

failed=0
for index in "${!files[@]}"; do
	result=$work/results/$(printf '%05d' "$index")
	if [[ ! -f $result.status ]] || [[ $(<"$result.status") != 0 ]]; then
		echo "::error::clang-tidy failed on ${files[index]}."
		cat "$result.out" "$result.err" 2>/dev/null || true
		failed=$((failed + 1))
	fi
done
((failed == 0)) || fail "clang-tidy failed on $failed of ${#files[@]} file(s)."

cat "$work"/results/*.out >"$work/output"
# A header is reported once for each file that includes it, so each finding is
# counted once, by place and check.
{ grep -E '^.+:[0-9]+:[0-9]+: warning: .+ \[[^]]+\]$' "$work/output" || true; } |
	sed -E "s#^$root/##" |
	sed -E 's#^(.+:[0-9]+:[0-9]+): warning: .+ \[([^],]+)[^]]*\]$#\2 \1#' |
	sort -u >"$work/findings"
total=$(wc -l <"$work/findings")
cut -d ' ' -f 1 "$work/findings" | sort | uniq -c | sort -k1,1nr -k2 >"$work/per-check"

if ((total == 0)); then
	summary="No findings in ${#files[@]} source file(s) under: $*."
	echo "$summary"
else
	summary="$total finding(s) in ${#files[@]} source file(s) under: $*."
	cat "$work/output"
	echo
	echo "$summary"
	cat "$work/per-check"
fi

if [[ -n ${GITHUB_STEP_SUMMARY:-} ]]; then
	{
		echo "### clang-tidy"
		echo
		echo "$summary"
		if ((total > 0)); then
			echo
			echo "| Findings | Check |"
			echo "|---:|---|"
			awk '{ printf "| %s | `%s` |\n", $1, $2 }' "$work/per-check"
		fi
	} >>"$GITHUB_STEP_SUMMARY"
fi

((total == 0)) || fail "clang-tidy found $total finding(s). Fix them, or suppress a wrong one with a NOLINT comment that says why."
