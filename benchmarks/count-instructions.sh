#!/usr/bin/env bash
# Counts the instructions of a fixed set of benchmarks with Valgrind's
# Cachegrind, and compares two such counts. CI compares a pull request with its
# target branch this way; see `docs/benchmarks.md`.
#
# Unlike a time, an instruction count does not depend on the machine or its
# load: the same build gives the same count, to a few millionths. It does not
# see cache misses or memory stalls.
#
# Usage:
#   count-instructions.sh count [--allow-missing] <glirps_benchmarks> <output>
#     Writes one line per benchmark: its name and its instructions per
#     iteration. Each benchmark runs twice, with one iteration and with many, and
#     the difference leaves out the work of starting the program. A benchmark
#     that the executable does not have is an error, or with --allow-missing,
#     left out: an older version may not have every benchmark.
#   count-instructions.sh compare <base> <head> <threshold-percent>
#     Prints a Markdown table of both counts and their change. Exits with 3 if
#     a benchmark of both needs more instructions in <head> than <threshold>
#     percent above <base>.
set -euo pipefail

usage() {
	sed -n '/^# Usage:/,/^set /p' "$0" | sed '$d' | sed 's/^# \{0,1\}//' >&2
	exit 2
}

# The benchmarks and their iteration counts. The engine benchmarks render one
# sub-block per iteration, the others do much less. Each part of the render has
# a benchmark of its own, so that a change of one part does not hide behind the
# decimator in the engine benchmarks.
benchmarks=(
	'Engine/pulse/playing:1/slots:1/rate:48000/os:16/stage:c64 200'
	'Engine/saturation/playing:1/slots:1/rate:48000/os:16/stage:c64 200'
	'Engine/four_voices/playing:1/slots:1/rate:48000/os:16/stage:c64 200'
	'Engine/four_voices/playing:1/slots:1/rate:48000/os:4/stage:c64 200'
	'Engine/four_voices/playing:0/slots:64/rate:48000/os:16/stage:c64 200'
	'Component/Decimator/output_frame/os:16 10000'
	'Component/Decimator/output_frame/os:4 10000'
	'Component/VoiceStep/pulse 10000'
	'Component/Envelope/advance 10000'
	'Component/Envelope/setRatesInSeconds 10000'
	'Component/Filter/process 10000'
	'Component/Filter/process/saturated 10000'
	'Component/Filter/setParameters 10000'
	'EvaluateTick/four_voices 10000'
	'ApplyBlock/four_voices 10000'
	'StartRelease/four_voices 10000'
	'UpdateControlParams/four_voices 10000'
)

# The instructions of one run of a benchmark with the given iterations, or
# nothing if the executable has no such benchmark.
instructions() {
	local executable=$1 name=$2 iterations=$3 output
	# The name is a regular expression to Google Benchmark. Every character in
	# the names above that has a meaning there is escaped.
	output=$(valgrind --tool=cachegrind --cache-sim=no --cachegrind-out-file=/dev/null \
		"$executable" "--benchmark_filter=^${name//./\\.}\$" "--benchmark_min_time=${iterations}x" 2>&1) || {
		echo "$output" >&2
		echo "Running $name failed." >&2
		exit 1
	}
	grep -q "^${name}[[:space:]]" <<<"$output" || return 0
	sed -n 's/^==[0-9]*== I *refs: *//p' <<<"$output" | tr -d ,
}

count() {
	local allow_missing=$1 executable=$2 output=$3 entry name iterations one many
	command -v valgrind >/dev/null || { echo "valgrind is not installed." >&2; exit 1; }
	: >"$output"
	for entry in "${benchmarks[@]}"; do
		read -r name iterations <<<"$entry"
		one=$(instructions "$executable" "$name" 1)
		if [[ -z $one ]]; then
			if [[ $allow_missing == true ]]; then
				echo "$name: not in this executable, left out." >&2
				continue
			fi
			echo "No benchmark is named $name." >&2
			exit 1
		fi
		many=$(instructions "$executable" "$name" "$iterations")
		awk -v name="$name" -v one="$one" -v many="$many" -v iterations="$iterations" \
			'BEGIN { printf "%s %.1f\n", name, (many - one) / (iterations - 1) }' | tee -a "$output"
	done
}

compare() {
	local base=$1 head=$2 threshold=$3
	[[ $threshold =~ ^[0-9]+(\.[0-9]+)?$ ]] || usage
	awk -v threshold="$threshold" '
		NR == FNR { base[$1] = $2; next }
		FNR == 1 {
			print "| Benchmark | Base | Head | Change |"
			print "| --- | ---: | ---: | ---: |"
		}
		{
			name = $1
			seen[name] = 1
			if (!(name in base)) {
				printf "| `%s` | | %.1f | new |\n", name, $2
				next
			}
			change = base[name] == 0 ? 0 : ($2 - base[name]) * 100 / base[name]
			mark = ""
			if (change > threshold) { mark = " **slower**"; slower = 1 }
			printf "| `%s` | %.1f | %.1f | %+.2f%%%s |\n", name, base[name], $2, change, mark
		}
		END {
			for (name in base) if (!(name in seen)) printf "| `%s` | %.1f | | removed |\n", name, base[name]
			exit slower ? 3 : 0
		}' "$base" "$head"
}

case ${1:-} in
	count)
		if [[ ${2:-} == --allow-missing ]]; then
			(($# == 4)) || usage
			count true "$3" "$4"
		else
			(($# == 3)) || usage
			count false "$2" "$3"
		fi
		;;
	compare) (($# == 4)) || usage; compare "$2" "$3" "$4" ;;
	*) usage ;;
esac
