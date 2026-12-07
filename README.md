# Campus Print Spooler (UFAZ – L3 | Operating Systems Architecture)

Three separately runnable C implementations of a Linux print spooler service using System V message queues, POSIX threads, mutexes/condition variables, and POSIX signals (`SIGUSR1` + `sigsuspend`).

## Directory Structure

```text
Campus_Print_Spooler/
├── Makefile                  # Top-level build, clean, and test runner
├── README.md                 # Build and usage instructions
├── REPORT.md                 # Technical report & required design explanations
├── samples/                  # Sample text inputs (notes.txt, short.txt, long.txt, draft.txt)
├── v1/                       # Version 1: Single client/server & 1 simulated printer
├── v2/                       # Version 2: Two printer threads sharing a FIFO queue
├── v3/                       # Version 3: Job status & cancellation via SIGUSR1
├── tests/                    # Automated test scripts (test_v1.sh, test_v2.sh, test_v3.sh)
└── transcripts/              # Captured Linux terminal transcripts for V1, V2, and V3
```

## Build Instructions (Linux / WSL)

Build all three versions from the project root:

```bash
make all
```

Or build each version independently inside its own directory:

```bash
cd v1 && make
cd v2 && make
cd v3 && make
```

Compiler flags used: `gcc -Wall -Wextra -Werror -std=c11 -O2` (plus `-pthread` for `v2` and `v3`).

## Running Each Version

Start the server in Terminal 1 and run client commands in Terminal 2 **from the same version directory** (e.g., `v1/`, `v2/`, or `v3/`), because `ftok(".", 'S')` derives the System V IPC key from the current working directory.

By default, `./server` pauses **1 second per line** (for live demonstrations). For automated testing with zero delay, pass `--no-delay` (or `--delay 0`, or set `SPOOLER_DELAY=0`).

### Version 1 (`v1/`)
Terminal 1:
```bash
./server
```
Terminal 2:
```bash
./client submit ../samples/notes.txt
cmp ../samples/notes.txt output/job_1.txt && echo MATCH
./client submit missing.txt
```

### Version 2 (`v2/`)
Terminal 1:
```bash
./server
```
Terminal 2:
```bash
./client submit ../samples/long.txt
./client submit ../samples/short.txt
# Observe job 2 finishing before job 1:
cmp ../samples/short.txt output/job_2.txt && echo MATCH
cmp ../samples/long.txt output/job_1.txt && echo MATCH
```

### Version 3 (`v3/`)
Terminal 1:
```bash
./server
# Note the printed PID, e.g.: READY pid=4100
```
Terminal 2:
```bash
./client submit ../samples/long.txt
./client submit ../samples/long.txt
./client submit ../samples/draft.txt
./client status 3
./client cancel <server-pid> 3
./client cancel <server-pid> 1
./client status 3
```

Stop any server cleanly with `Ctrl+C` (`SIGINT`) or `SIGTERM`; it removes the System V message queue (`IPC_RMID`) and joins worker threads (in V2/V3).

## Automated Tests

Run the full verification suite across all three versions:

```bash
make test
```
