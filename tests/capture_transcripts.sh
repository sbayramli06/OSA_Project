#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
mkdir -p "$ROOT_DIR/transcripts"

# ---------------------------------------------------------------------------
# Capture Version 1 Transcript
# ---------------------------------------------------------------------------
(
    cd "$ROOT_DIR/v1"
    rm -rf output notes.txt v1_srv.log v1_cli.log
    cp ../samples/notes.txt notes.txt

    ./server > v1_srv.log 2>&1 &
    SPID=$!
    for _ in $(seq 1 50); do
        grep -q "^READY pid=" v1_srv.log 2>/dev/null && break
        sleep 0.1
    done

    {
        echo "$ ./client submit notes.txt"
        ./client submit notes.txt
        for _ in $(seq 1 60); do
            grep -q "^DONE 1$" v1_srv.log && break
            sleep 0.2
        done
        echo "$ cmp notes.txt output/job_1.txt && echo MATCH"
        cmp notes.txt output/job_1.txt && echo MATCH
        echo "$ ./client submit missing.txt"
        ./client submit missing.txt
    } > v1_cli.log 2>&1

    kill -INT "$SPID"
    wait "$SPID" || true

    {
        echo "=== Version 1 Transcript (1s per line) ==="
        echo ""
        echo "--- Terminal 1 | Server ($ ./server) ---"
        cat v1_srv.log
        echo ""
        echo "--- Terminal 2 | Client and shell ---"
        cat v1_cli.log
    } > "$ROOT_DIR/transcripts/v1_transcript.txt"

    rm -rf output notes.txt v1_srv.log v1_cli.log
)

# ---------------------------------------------------------------------------
# Capture Version 2 Transcript
# ---------------------------------------------------------------------------
(
    cd "$ROOT_DIR/v2"
    rm -rf output long.txt short.txt v2_srv.log v2_cli.log
    cp ../samples/long.txt long.txt
    cp ../samples/short.txt short.txt

    ./server > v2_srv.log 2>&1 &
    SPID=$!
    for _ in $(seq 1 50); do
        grep -q "^READY pid=" v2_srv.log 2>/dev/null && break
        sleep 0.1
    done

    {
        echo "# Part 1: 30-line job followed by 1-line job"
        echo "$ ./client submit long.txt"
        ./client submit long.txt
        echo "$ ./client submit short.txt"
        ./client submit short.txt

        for _ in $(seq 1 100); do
            grep -q "DONE 2$" v2_srv.log && break
            sleep 0.2
        done
        echo "# After DONE 2:"
        echo "$ cmp short.txt output/job_2.txt && echo MATCH"
        cmp short.txt output/job_2.txt && echo MATCH

        for _ in $(seq 1 250); do
            grep -q "DONE 1$" v2_srv.log && break
            sleep 0.2
        done
        echo "# After DONE 1:"
        echo "$ cmp long.txt output/job_1.txt && echo MATCH"
        cmp long.txt output/job_1.txt && echo MATCH

        echo ""
        echo "# Part 2: Ten more jobs"
        echo "$ for i in \$(seq 1 10); do ./client submit short.txt; done"
        for i in $(seq 1 10); do
            ./client submit short.txt
        done

        for _ in $(seq 1 150); do
            DONE_CNT=$(grep -c "DONE " v2_srv.log || true)
            [[ "$DONE_CNT" -eq 12 ]] && break
            sleep 0.2
        done

        echo "$ for id in \$(seq 3 12); do cmp short.txt \"output/job_\$id.txt\" || break; echo \"MATCH \$id\"; done"
        for id in $(seq 3 12); do
            cmp short.txt "output/job_$id.txt" || break
            echo "MATCH $id"
        done
    } > v2_cli.log 2>&1

    kill -INT "$SPID"
    wait "$SPID" || true

    {
        echo "=== Version 2 Transcript (1s per line) ==="
        echo ""
        echo "--- Terminal 1 | Server ($ ./server) ---"
        cat v2_srv.log
        echo ""
        echo "--- Terminal 2 | Client and shell ---"
        cat v2_cli.log
    } > "$ROOT_DIR/transcripts/v2_transcript.txt"

    rm -rf output long.txt short.txt v2_srv.log v2_cli.log
)

# ---------------------------------------------------------------------------
# Capture Version 3 Transcript
# ---------------------------------------------------------------------------
(
    cd "$ROOT_DIR/v3"
    rm -rf output long.txt draft.txt v3_srv.log v3_cli.log
    cp ../samples/long.txt long.txt
    cp ../samples/draft.txt draft.txt

    ./server > v3_srv.log 2>&1 &
    SPID=$!
    for _ in $(seq 1 50); do
        grep -q "^READY pid=" v3_srv.log 2>/dev/null && break
        sleep 0.1
    done
    RPID=$(sed -n 's/^READY pid=\([0-9]*\)$/\1/p' v3_srv.log | head -n1)

    {
        echo "$ ./client submit long.txt"
        ./client submit long.txt
        echo "$ ./client submit long.txt"
        ./client submit long.txt
        echo "$ ./client submit draft.txt"
        ./client submit draft.txt

        # Ensure printers have claimed jobs 1 and 2
        sleep 0.2

        echo "$ ./client status 3"
        ./client status 3
        echo "$ ./client cancel $RPID 3"
        ./client cancel "$RPID" 3
        echo "$ ./client cancel $RPID 1"
        ./client cancel "$RPID" 1
        echo "$ ./client status 3"
        ./client status 3

        for _ in $(seq 1 250); do
            grep -q "DONE 1$" v3_srv.log && grep -q "DONE 2$" v3_srv.log && break
            sleep 0.2
        done

        echo "$ cmp long.txt output/job_1.txt && echo MATCH"
        cmp long.txt output/job_1.txt && echo MATCH
        echo "$ cmp long.txt output/job_2.txt && echo MATCH"
        cmp long.txt output/job_2.txt && echo MATCH
        echo "$ test ! -e output/job_3.txt && echo \"No printed copy\""
        test ! -e output/job_3.txt && echo "No printed copy"
    } > v3_cli.log 2>&1

    kill -INT "$SPID"
    wait "$SPID" || true

    {
        echo "=== Version 3 Transcript (1s per line) ==="
        echo ""
        echo "--- Terminal 1 | Server ($ ./server) ---"
        cat v3_srv.log
        echo ""
        echo "--- Terminal 2 | Client and shell ---"
        cat v3_cli.log
    } > "$ROOT_DIR/transcripts/v3_transcript.txt"

    rm -rf output long.txt draft.txt v3_srv.log v3_cli.log
)

echo "All transcripts captured."
