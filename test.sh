#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
export BUILD_DIR=${BUILD_DIR:-build}
for sched in FIFO RR MLFQ; do
  for vm in FIFO RANDOM LRU NRU CLOCK; do
    result=$(bash run.sh --cores 2 --sched "$sched" --vm "$vm" --pframes 3 --threshold 1 --scen cenarios/rapido.csv --scen cenarios/rapido.csv)
    folder=$(sed -n 's/^Logs: //p' <<< "$result")
    [[ $(grep -c 'finished at time' "$folder"/app-*.log | awk -F: '{s+=$2} END{print s}') == 2 ]]
    [[ $(grep -c ' DONE PID=' "$folder/ossim.log") == 4 ]]
    [[ $(grep -c ' BLOCK_DONE' "$folder/ossim.log") == 2 ]]
    grep -q 'CORE=0 started' "$folder/ossim.log"
    grep -q 'CORE=1 started' "$folder/ossim.log"
    grep -q ' EVICT ' "$folder/ossim.log"
    grep -q 'Shutdown complete' "$folder/ossim.log"
    echo "PASS $sched / $vm ($folder)"
  done
done
for sched in FIFO RR MLFQ; do
  result=$(bash run.sh --cores 1 --sched "$sched" --vm FIFO --pframes 3 --threshold 1 --scen cenarios/cpu_longo.csv --scen cenarios/interativo.csv)
  folder=$(sed -n 's/^Logs: //p' <<< "$result")
  case "$sched" in
    FIFO) if grep -q PREEMPT "$folder/ossim.log"; then exit 1; fi;;
    RR) grep -q 'PREEMPT .*remaining=800' "$folder/ossim.log";;
    MLFQ) grep -q 'PREEMPT .*new_level=1' "$folder/ossim.log"; grep -q 'PREEMPT .*new_level=2' "$folder/ossim.log";;
  esac
  echo "PASS escalonamento $sched ($folder)"
done
for vm in FIFO LRU NRU CLOCK RANDOM; do
  scen=cenarios/memoria.csv
  [[ "$vm" != NRU ]] || scen=cenarios/nru.csv
  result=$(bash run.sh --cores 1 --sched FIFO --vm "$vm" --pframes 3 --threshold 1 --scen "$scen")
  folder=$(sed -n 's/^Logs: //p' <<< "$result")
  first=$(grep -m1 ' EVICT ' "$folder/ossim.log")
  case "$vm" in
    FIFO|CLOCK) [[ "$first" == *'VPN=1 '* ]];;
    LRU|NRU) [[ "$first" == *'VPN=2 '* ]];;
    RANDOM) [[ "$first" =~ VPN=[123]\  ]];;
  esac
  echo "PASS vitima $vm ($folder)"
done
for cores in 1 2; do
  result=$(bash run.sh --cores "$cores" --sched FIFO --vm FIFO --scen cenarios/paralelo.csv --scen cenarios/paralelo.csv)
  folder=$(sed -n 's/^Logs: //p' <<< "$result")
  # Com 2 cores o segundo DISPATCH tem de ocorrer antes do primeiro DONE.
  awk -v cores="$cores" '/ DISPATCH /{d++; if(d==2) second=NR} / DONE PID=/{if(!first) first=NR} END{exit !(d==2 && first && (cores==2 ? second<first : second>first))}' "$folder/ossim.log"
  echo "PASS paralelo $cores CORE(s) ($folder)"
  grep -E ' DISPATCH | DONE PID=' "$folder/ossim.log"
done
