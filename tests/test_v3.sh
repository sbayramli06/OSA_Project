#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR/v3"

rm -rf output tmp_v3_five.txt tmp_v3_c1.out tmp_v3_c2.out v3_server.log
cleanup() {
    if [[ -n "${SERVER_PID:-}" ]] && kill -0 "$SERVER_PID" 2>/dev/null; then
        kill -INT "$SERVER_PID" 2>/dev/null || true
        wait "$SERVER_PID" 2>/dev/null || true
    fi
    rm -rf output tmp_v3_five.txt tmp_v3_c1.out tmp_v3_c2.out v3_server.log
}
trap cleanup EXIT

seq 1 5 > tmp_v3_five.txt
./server --delay 1 > v3_server.log 2>&1 &
SERVER_PID=$!

for _ in $(seq 1 50); do
    if grep -q "^READY pid=" v3_server.log 2>/dev/null; then
        break
    fi
    sleep 0.1
done
READY_PID="$(sed -n 's/^READY pid=\([0-9]*\)$/\1/p' v3_server.log | head -n1)"
[[ "$READY_PID" == "$SERVER_PID" ]]

# Part A: Occupy both printers with 5-line jobs, queue job 3, test status & cancel
[[ "$(./client submit tmp_v3_five.txt)" == "ACCEPTED 1" ]]
[[ "$(./client submit tmp_v3_five.txt)" == "ACCEPTED 2" ]]
[[ "$(./client submit ../samples/draft.txt)" == "ACCEPTED 3" ]]

# Give printers a moment to claim jobs 1 and 2
sleep 0.2

[[ "$(./client status 3)" == "QUEUED" ]]
[[ "$(./client cancel "$READY_PID" 3)" == "CANCELLED" ]]
[[ "$(./client cancel "$READY_PID" 3)" == "ALREADY_CANCELLED" ]]
[[ "$(./client cancel "$READY_PID" 1)" == "TOO_LATE" ]]
[[ "$(./client cancel "$READY_PID" 999)" == "NOT_FOUND" ]]
[[ "$(./client status 3)" == "CANCELLED" ]]
[[ "$(./client status 999)" == "NOT_FOUND" ]]

for _ in $(seq 1 100); do
    if grep -q "DONE 1$" v3_server.log && grep -q "DONE 2$" v3_server.log; then
        break
    fi
    sleep 0.2
done

cmp tmp_v3_five.txt output/job_1.txt
cmp tmp_v3_five.txt output/job_2.txt
test ! -e output/job_3.txt
[[ "$(./client status 1)" == "DONE" ]]
[[ "$(./client cancel "$READY_PID" 1)" == "TOO_LATE" ]]

# Part B: Concurrent cancellations (signal merging test)
[[ "$(./client submit tmp_v3_five.txt)" == "ACCEPTED 4" ]]
[[ "$(./client submit tmp_v3_five.txt)" == "ACCEPTED 5" ]]
[[ "$(./client submit ../samples/draft.txt)" == "ACCEPTED 6" ]]
[[ "$(./client submit ../samples/draft.txt)" == "ACCEPTED 7" ]]

sleep 0.2
./client cancel "$READY_PID" 6 > tmp_v3_c1.out &
P1=$!
./client cancel "$READY_PID" 7 > tmp_v3_c2.out &
P2=$!
wait "$P1" "$P2"

[[ "$(cat tmp_v3_c1.out)" == "CANCELLED" ]]
[[ "$(cat tmp_v3_c2.out)" == "CANCELLED" ]]

for _ in $(seq 1 100); do
    if grep -q "DONE 4$" v3_server.log && grep -q "DONE 5$" v3_server.log; then
        break
    fi
    sleep 0.2
done

test ! -e output/job_6.txt
test ! -e output/job_7.txt
[[ "$(./client status 6)" == "CANCELLED" ]]
[[ "$(./client status 7)" == "CANCELLED" ]]

kill -INT "$SERVER_PID"
wait "$SERVER_PID"
SERVER_PID=""
echo "PASS: Version 3 tests passed."
