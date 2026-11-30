#!/usr/bin/env bash
# Reports C++ files that differ from `.clang-format`. Checks only the files that
# changed since the merge base with a base revision, each as a whole, and never
# modifies one.
#
# Findings do not fail the check. It fails only if it cannot check, for example
# because a tool is missing or the base is not a commit.
#
# Usage: check-format.sh <base>
#
# Compares <base> with `HEAD`, and checks the files as they are in the working
# tree. `CLANG_FORMAT` names another binary than `clang-format-22`.
set -euo pipefail

fail() {
	echo "::error::$1"
	exit 1
}

if (($# != 1)) || [[ -z $1 ]]; then
	echo "Usage: $0 <base>" >&2
	exit 2
fi
base=$1
clang_format=${CLANG_FORMAT:-clang-format-22}

command -v "$clang_format" >/dev/null || fail "Not found: $clang_format"
cd "$(git rev-parse --show-toplevel)"
git rev-parse --quiet --verify "$base^{commit}" >/dev/null || fail "Not a commit in this clone: $base"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# Three dots compare with the merge base, so commits that reached the base after
# the branch forked are not counted. Deleted files are left out. The listing goes
# through a file because the shell would not notice a failing command inside a
# process substitution.
git diff --name-only --no-renames --diff-filter=d -z "$base...HEAD" -- '*.cpp' '*.hpp' '*.h' >"$work/changed"
files=()
while IFS= read -r -d '' path; do
	if [[ -f $path ]]; then
		# The prefix keeps a name that starts with a dash from being an option.
		files+=("./$path")
	fi
done <"$work/changed"

# Without file arguments, `clang-format` would read standard input.
if ((${#files[@]} == 0)); then
	echo "No added or modified C++ files: nothing to check."
	exit 0
fi

echo "Checking ${#files[@]} file(s) with $("$clang_format" --version)."
# Without `--Werror`, findings go to standard error and the exit status stays 0.
if ! "$clang_format" --style=file --dry-run "${files[@]}" 2>"$work/findings"; then
	cat "$work/findings" >&2
	fail "$clang_format failed."
fi

# A finding is a warning that names `-Wclang-format-violations`. Anything else on
# standard error means that the files were not checked as configured.
finding='^\./(.+):[0-9]+:[0-9]+: warning: .*\[-Wclang-format-violations\]$'
if [[ ! -s $work/findings ]]; then
	echo "No formatting findings."
	summary="No formatting findings in ${#files[@]} changed file(s)."
else
	if ! grep -qE "$finding" "$work/findings"; then
		cat "$work/findings" >&2
		fail "Unexpected output of $clang_format."
	fi
	echo "Formatting findings (not fatal):"
	cat "$work/findings"
	sed -nE "s#$finding#\1#p" "$work/findings" | sort | uniq -c >"$work/per-file"
	summary="Formatting findings (not fatal) in $(wc -l <"$work/per-file") of ${#files[@]} changed file(s)."
	echo "$summary"
	if [[ ${GITHUB_ACTIONS:-} == true ]]; then
		echo "::warning title=clang-format::$summary"
	fi
fi

if [[ -n ${GITHUB_STEP_SUMMARY:-} ]]; then
	{
		echo "### clang-format"
		echo
		echo "$summary"
		if [[ -s $work/findings ]]; then
			echo
			echo "| Findings | File |"
			echo "|---:|---|"
			awk '{ count = $1; sub(/^ *[0-9]+ /, ""); printf "| %s | `%s` |\n", count, $0 }' "$work/per-file"
		fi
	} >>"$GITHUB_STEP_SUMMARY"
fi
