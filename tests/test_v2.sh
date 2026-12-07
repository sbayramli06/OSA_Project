#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR/v2"

rm -rf output tmp_v2_six.txt v2_server.log
cleanup() {
    if [[ -n "${SERVER_PID:-}" ]] && kill -0 "$SERVER_PID" 2>/dev/null; then
        kill -INT "$SERVER_PID" 2>/dev/null || true
        wait "$SERVER_PID" 2>/dev/null || true
    fi
    rm -rf output tmp_v2_six.txt v2_server.log
}
trap cleanup EXIT

# Part A: Concurrency test with 1-second delay (short job overtakes long job)
seq 1 6 > tmp_v2_six.txt
./server --delay 1 > v2_server.log 2>&1 &
SERVER_PID=$!

for _ in $(seq 1 50); do
    if grep -q "^READY pid=" v2_server.log 2>/dev/null; then
        break
    fi
    sleep 0.1
done
grep -q "^READY pid=" v2_server.log

R1="$(./client submit tmp_v2_six.txt)"
R2="$(./client submit ../samples/short.txt)"
echo "V2 concurrency: $R1, $R2"
[[ "$R1" == "ACCEPTED 1" ]]
[[ "$R2" == "ACCEPTED 2" ]]

for _ in $(seq 1 120); do
    if grep -q "DONE 1$" v2_server.log && grep -q "DONE 2$" v2_server.log; then
        break
    fi
    sleep 0.2
done

LINE_DONE_2="$(grep -n "DONE 2$" v2_server.log | head -n1 | cut -d: -f1)"
LINE_DONE_1="$(grep -n "DONE 1$" v2_server.log | head -n1 | cut -d: -f1)"
[[ -n "$LINE_DONE_2" && -n "$LINE_DONE_1" && "$LINE_DONE_2" -lt "$LINE_DONE_1" ]]
cmp tmp_v2_six.txt output/job_1.txt
cmp ../samples/short.txt output/job_2.txt

kill -INT "$SERVER_PID"
wait "$SERVER_PID"
SERVER_PID=""

# Part B: 10-job batch test with 0-second delay
rm -rf output v2_server.log
./server --no-delay > v2_server.log 2>&1 &
SERVER_PID=$!

for _ in $(seq 1 50); do
    if grep -q "^READY pid=" v2_server.log 2>/dev/null; then
        break
    fi
    sleep 0.1
done

for i in $(seq 1 10); do
    R="$(./client submit ../samples/short.txt)"
    [[ "$R" == "ACCEPTED $i" ]]
done

for _ in $(seq 1 50); do
    DONE_COUNT="$(grep -c "DONE " v2_server.log || true)"
    if [[ "$DONE_COUNT" -eq 10 ]]; then
        break
    fi
    sleep 0.1
done

for id in $(seq 1 10); do
    P_CNT="$(grep -c "PRINTING ${id}$" v2_server.log || true)"
    D_CNT="$(grep -c "DONE ${id}$" v2_server.log || true)"
    [[ "$P_CNT" -eq 1 ]]
    [[ "$D_CNT" -eq 1 ]]
    cmp ../samples/short.txt "output/job_${id}.txt"
done

kill -INT "$SERVER_PID"
wait "$SERVER_PID"
SERVER_PID=""
echo "PASS: Version 2 tests passed."
