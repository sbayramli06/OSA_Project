#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR/v1"

rm -rf output tmp_v1_empty.txt tmp_v1_nonl.txt v1_server.log
cleanup() {
    if [[ -n "${SERVER_PID:-}" ]] && kill -0 "$SERVER_PID" 2>/dev/null; then
        kill -INT "$SERVER_PID" 2>/dev/null || true
        wait "$SERVER_PID" 2>/dev/null || true
    fi
    rm -rf output tmp_v1_empty.txt tmp_v1_nonl.txt v1_server.log
}
trap cleanup EXIT

./server --no-delay > v1_server.log 2>&1 &
SERVER_PID=$!

for _ in $(seq 1 50); do
    if grep -q "^READY pid=" v1_server.log 2>/dev/null; then
        break
    fi
    sleep 0.1
done
grep -q "^READY pid=" v1_server.log

# 1. Valid 3-line file
OUT1="$(./client submit ../samples/notes.txt)"
echo "V1 submit notes.txt -> $OUT1"
[[ "$OUT1" == "ACCEPTED 1" ]]

for _ in $(seq 1 50); do
    if grep -q "^DONE 1$" v1_server.log; then
        break
    fi
    sleep 0.1
done
grep -q "^DONE 1$" v1_server.log
cmp ../samples/notes.txt output/job_1.txt

# 2. Missing file (should not consume ID)
OUT_MISSING="$(./client submit missing_does_not_exist.txt)"
echo "V1 submit missing -> $OUT_MISSING"
[[ "$OUT_MISSING" == "REJECTED" ]]

# 3. Directory (should be rejected without consuming ID)
OUT_DIR="$(./client submit ../samples)"
echo "V1 submit directory -> $OUT_DIR"
[[ "$OUT_DIR" == "REJECTED" ]]

# 4. Empty file (should get ID 2)
: > tmp_v1_empty.txt
OUT2="$(./client submit tmp_v1_empty.txt)"
echo "V1 submit empty -> $OUT2"
[[ "$OUT2" == "ACCEPTED 2" ]]
for _ in $(seq 1 50); do
    if grep -q "^DONE 2$" v1_server.log; then
        break
    fi
    sleep 0.1
done
cmp tmp_v1_empty.txt output/job_2.txt

# 5. File without trailing newline (should preserve exact bytes)
printf 'alpha\nbeta' > tmp_v1_nonl.txt
OUT3="$(./client submit tmp_v1_nonl.txt)"
echo "V1 submit no-trailing-newline -> $OUT3"
[[ "$OUT3" == "ACCEPTED 3" ]]
for _ in $(seq 1 50); do
    if grep -q "^DONE 3$" v1_server.log; then
        break
    fi
    sleep 0.1
done
cmp tmp_v1_nonl.txt output/job_3.txt

kill -INT "$SERVER_PID"
wait "$SERVER_PID"
SERVER_PID=""
echo "PASS: Version 1 tests passed."
