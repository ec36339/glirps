#!/usr/bin/env bash
# Runs the benchmarks as `docs/benchmarks.md` describes: pinned to one core,
# with repetitions, and writes the results as JSON that is safe to share.
#
# Runs on Linux, and on Windows in Git Bash. The benchmark pins itself, with
# `--pin_core`.
#
# The JSON leaves out the host name and the path of the executable, and records
# the commit, the CPU, the power plan or CPU governor, and the core.
#
# Usage: run.sh [options] <output.json>
#   -c <core>      The logical core to pin to. Required: cores can differ in
#                  speed, see `docs/benchmarks.md`.
#   -b <build-dir> The build folder. Default: out/build/release on Windows,
#                  out/build/linux-release on Linux.
#   -f <regex>     Selects benchmarks, as `--benchmark_filter`. Default: all.
#   -r <count>     Repetitions. Default: 5.
#   -t <seconds>   The minimum time of each repetition. Default: 0.5.
set -euo pipefail

usage() {
	sed -n '/^# Usage:/,/^set /{/^set /d;s/^# \{0,1\}//;p}' "$0" >&2
	exit 2
}

fail() {
	echo "run.sh: $1" >&2
	exit 1
}

core=
build_dir=
filter=.
repetitions=5
min_time=0.5
while getopts c:b:f:r:t: option; do
	case $option in
	c) core=$OPTARG ;;
	b) build_dir=$OPTARG ;;
	f) filter=$OPTARG ;;
	r) repetitions=$OPTARG ;;
	t) min_time=$OPTARG ;;
	*) usage ;;
	esac
done
shift $((OPTIND - 1))
(($# == 1)) || usage
output=$1
[[ $core =~ ^[0-9]+$ ]] || usage

case $(uname -s) in
MINGW* | MSYS* | CYGWIN*) windows=true ;;
*) windows=false ;;
esac

if $windows; then
	build_dir=${build_dir:-out/build/release}
	executable=$build_dir/benchmarks/glirps_benchmarks.exe
	cpu=$(reg query 'HKLM\HARDWARE\DESCRIPTION\System\CentralProcessor\0' //v ProcessorNameString |
		sed -n 's/.*REG_SZ *//p' | sed 's/[[:space:]]*$//')
	power=$(powercfg //getactivescheme | sed -n 's/.*(\(.*\)).*/\1/p')
else
	build_dir=${build_dir:-out/build/linux-release}
	executable=$build_dir/benchmarks/glirps_benchmarks
	cpu=$(sed -n 's/^model name[[:space:]]*: //p' /proc/cpuinfo | head -n 1)
	governor_file=/sys/devices/system/cpu/cpu$core/cpufreq/scaling_governor
	power=$(cat "$governor_file" 2>/dev/null || echo unknown)
fi
[[ -x $executable ]] || fail "Not found: $executable. Build the glirps_benchmarks target first."

if commit=$(git rev-parse --short HEAD 2>/dev/null); then
	[[ -z $(git status --porcelain) ]] || commit+=+dirty
else
	commit=unknown
fi

mkdir -p "$(dirname "$output")"
raw=$output.raw

# `--benchmark_context` separates its pairs with commas.
context() { # key value
	printf '%s=%s' "$1" "${2//,/;}"
}

arguments=(
	"--benchmark_filter=$filter"
	"--benchmark_repetitions=$repetitions"
	"--benchmark_min_time=${min_time}s"
	--benchmark_report_aggregates_only=true
	--benchmark_out_format=json
	"--benchmark_context=$(context commit "$commit"),$(context cpu "$cpu"),$(context power "$power")"
	"--pin_core=$core"
	"--benchmark_out=$raw")

"$executable" "${arguments[@]}"

# Google Benchmark writes each of these on a line of its own.
sed -e '/^ *"host_name": /d' -e '/^ *"executable": /d' "$raw" >"$output"
rm "$raw"
echo "Wrote $output"
