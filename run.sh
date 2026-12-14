#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
BUILD_DIR=${BUILD_DIR:-build}
args=(); scenarios=(); pids=()
while (($#)); do
  case "$1" in
    --scen) scenarios+=("${2:?Falta CSV}"); shift 2;;
    --help|-h) echo 'Uso: bash run.sh --cores 2 --sched RR --vm CLOCK --scen cenarios/cpu_longo.csv --scen cenarios/interativo.csv'; exit 0;;
    *) args+=("$1"); shift;;
  esac
done
((${#scenarios[@]})) || { echo 'Indique --scen FICHEIRO'; exit 1; }
for s in "${scenarios[@]}"; do [[ -f "$s" ]] || { echo "CSV inexistente: $s"; exit 1; }; done
[[ -x "$BUILD_DIR/ossim" && -x "$BUILD_DIR/application" ]] || { echo 'Compile primeiro com CMake'; exit 1; }
[[ ! -S /tmp/scheduler.sock ]] || { echo 'Socket existente: termine outro ossim ou remova socket obsoleto'; exit 1; }
mkdir -p logs
folder=$(mktemp -d "logs/$(date +%Y%m%d-%H%M%S)-XXXXXX")
"$BUILD_DIR/ossim" "${args[@]}" > "$folder/ossim.log" 2>&1 &
server=$!
cleanup() { kill -TERM "$server" 2>/dev/null || true; wait "$server" 2>/dev/null || true; }
trap cleanup EXIT
for ((i=0;i<100;i++)); do
  [[ -S /tmp/scheduler.sock ]] && break
  kill -0 "$server" 2>/dev/null || { cat "$folder/ossim.log"; exit 1; }
  sleep .02
done
[[ -S /tmp/scheduler.sock ]] || { echo 'Timeout socket'; exit 1; }
i=0
for s in "${scenarios[@]}"; do
  i=$((i+1)); "$BUILD_DIR/application" "$s" > "$folder/app-$i.log" 2>&1 & pids+=("$!")
done
rc=0
for pid in "${pids[@]}"; do wait "$pid" || rc=1; done
sleep .05
cleanup; trap - EXIT
cat "$folder"/app-*.log | grep 'finished at time' || true
grep 'stats:' "$folder/ossim.log" || true
echo "Logs: $folder"
exit "$rc"
