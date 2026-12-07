# Campus Print Spooler — Technical Report

**Course:** UFAZ – L3 | Operating Systems Architecture (2026–2027)  
**Lecturers:** Dr. Salah El Falou, Dr. Shamil Shukurov

---

## 1. Architecture Overview

The project progresses across three independently runnable C versions on Linux, sharing a common System V message-queue protocol and `PrintJob` record:

```c
typedef enum { QUEUED, PRINTING, DONE, CANCELLED } JobState;
typedef struct {
    int id;
    char path[128];
    JobState state;
} PrintJob;
```

### IPC Message Layout (`common.h`)
A single System V message queue (`ftok(".", 'S')`) carries both requests and targeted replies without message-type collisions:
- **`MTYPE_NORMAL` (`1L`)**: Used by `SUBMIT` (V1–V3) and `STATUS` (V3) requests.
- **`MTYPE_CANCEL` (`2L`)**: Dedicated type used exclusively by `CANCEL` requests (V3).
- **`MTYPE_REPLY_OFFSET + client_pid` (`1000L + pid`)**: Ensures server replies are always strictly greater than `2L` and delivered only to the requesting client process via `msgrcv(..., MTYPE_REPLY_OFFSET + getpid(), 0)`.

### Input Validation & Exact Line-by-Line Printing
- On `submit`, the server verifies that the path fits within `128` bytes, refers to a regular file (`S_ISREG`), and is readable (`access(..., R_OK)` and `fopen(..., "r")`). Unreadable files or directories return `REJECTED` without incrementing the job ID counter.
- Accepted jobs are copied line-by-line using POSIX `getline()` and `fwrite()`, preserving all bytes and line breaks (including files without a trailing newline and empty files).
- `DONE` is recorded and printed only after `fclose()` succeeds on `output/job_<id>.txt`.

---

## 2. Version 1 — Single Client and Simulated Printer

- `v1/server.c` operates as a single-process, single-threaded System V message queue server.
- Upon receiving `REQ_SUBMIT`, the server validates the input, assigns a sequential positive ID (`1, 2, ...`), sends `ACCEPTED <id>` immediately as a receipt, and then transitions the job `QUEUED -> PRINTING -> DONE` while copying the file line-by-line.
- **Limitation:** Because printing runs synchronously in the main loop, a 1-line job submitted behind a 30-line job must wait ~30 seconds before printing begins.

---

## 3. Version 2 — Two Concurrent Printers

- `v2/server.c` separates request ingestion (main thread) from job execution (`printer_worker` threads `A` and `B` created via `pthread_create()`).
- Incoming valid jobs are pushed onto an internal FIFO linked list (`waiting_fifo`) as `QUEUED`, and the main thread immediately replies `ACCEPTED <id>`.

### What Wakes a Printer
Idle printer threads block inside `pthread_cond_wait(&job_available, &spool_mutex)` in a `while (waiting_fifo.head == NULL && !shutting_down)` loop—consuming zero CPU without polling. When the request thread appends a job to `waiting_fifo`, it calls `pthread_cond_signal(&job_available)` under `spool_mutex`, waking one sleeping printer (or `pthread_cond_broadcast(&job_available)` on shutdown so both threads exit and can be joined with `pthread_join()`).

### What the Mutex Protects
`spool_mutex` protects all shared spooler state:
1. The `waiting_fifo` linked list (pushing new waiting jobs and popping the oldest waiting job).
2. The `jobs` dynamic array (reallocation when growing and reading/updating each `PrintJob`'s `state` across `QUEUED`, `PRINTING`, and `DONE`).
3. The `shutting_down` flag.

Crucially, each printer claims a job and copies `job->path` into a local stack buffer **under `spool_mutex`**, then **unlocks `spool_mutex`** before performing file I/O and the per-line sleep. Thus printers `A` and `B` copy concurrently, allowing a short job (`short.txt`, job 2) to finish before an earlier long job (`long.txt`, job 1), while guaranteeing every job is claimed at most once.

---

## 4. Version 3 — Cancellation with `SIGUSR1` and `sigsuspend()`

`v3/server.c` adds non-blocking job cancellation (`./client cancel <server-pid> <job-id>`) and status inspection (`./client status <job-id>`) without stopping active printers.

### Thread & Signal Architecture
1. **Before `pthread_create()`**, `main` blocks `SIGUSR1` (along with `SIGINT` and `SIGTERM` for clean shutdown) via `sigprocmask(SIG_BLOCK, &block_set, &old_mask)` and registers a `sigaction()` handler whose only action is setting `volatile sig_atomic_t usr1_flag = 1;`.
2. **Thread inheritance**: `normal_request_worker` (handling `MTYPE_NORMAL` for `SUBMIT`/`STATUS`) and printer threads `A` and `B` inherit this blocked mask, so `SIGUSR1` is never delivered to worker threads.
3. **Atomic sleep & wake**: `main` prepares `suspend_mask = old_mask` minus `SIGUSR1` (and `SIGINT`/`SIGTERM`), prints `READY pid=<pid>`, and waits inside `while (!usr1_flag && !stop_flag) sigsuspend(&suspend_mask);`. On return, the blocked mask is automatically restored.
4. **Safe lock-protected decision**: Outside the signal handler, `main` clears `usr1_flag = 0` and drains all `MTYPE_CANCEL` messages using `msgrcv(..., MTYPE_CANCEL, IPC_NOWAIT)` until `ENOMSG`. Under `spool_mutex`:
   - `QUEUED` → removed from `waiting_fifo`, marked `CANCELLED`, replies `CANCELLED` (no output file created).
   - `PRINTING` or `DONE` → unchanged, replies `TOO_LATE`.
   - `CANCELLED` → unchanged, replies `ALREADY_CANCELLED`.
   - Unknown ID → replies `NOT_FOUND`.

### Why Two Clients Can Both Get Replies Even If the Server Wakes Only Once
Standard UNIX signals such as `SIGUSR1` are **not queued**: if two clients both invoke `kill(server_pid, SIGUSR1)` before `main` runs its handler, the kernel records only one pending `SIGUSR1` bit, so `sigsuspend()` wakes `main` **once** (signal coalescing/merging). However, each client wrote its cancellation payload (`job_id` and `client_pid`) into the **System V message queue** (`MTYPE_CANCEL`) *before* calling `kill()`. Because the message queue stores every message independently without merging, and `main` loops with `msgrcv(..., MTYPE_CANCEL, IPC_NOWAIT)` until `errno == ENOMSG`, that single wakeup drains **both** cancellation records and sends an individual reply (`MTYPE_REPLY_OFFSET + client_pid`) to **both** clients.

---

## 5. Verification Summary

All three versions were compiled on Linux (`gcc 13.3.0`, `-Wall -Wextra -Werror -std=c11 -O2`) and verified using:
- Automated test scripts (`tests/test_v1.sh`, `tests/test_v2.sh`, `tests/test_v3.sh`) covering valid/invalid paths, empty and no-trailing-newline files, concurrent job overtaking, 10-job batch uniqueness, `status` checks, `CANCELLED`/`TOO_LATE`/`ALREADY_CANCELLED`/`NOT_FOUND` transitions, and simultaneous `SIGUSR1` merging.
- Captured real 1-second-per-line terminal transcripts in `transcripts/v1_transcript.txt`, `transcripts/v2_transcript.txt`, and `transcripts/v3_transcript.txt`.
