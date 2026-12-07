#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ipc.h>
#include <sys/msg.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "common.h"

typedef enum { QUEUED, PRINTING, DONE, CANCELLED } JobState;

typedef struct {
    int id;
    char path[128];
    JobState state;
} PrintJob;

static volatile sig_atomic_t stop_requested = 0;

static void handle_stop(int sig) {
    (void)sig;
    stop_requested = 1;
}

static int parse_delay_seconds(int argc, char *argv[]) {
    int delay = 1;
    const char *env = getenv("SPOOLER_DELAY");
    if (env != NULL && env[0] != '\0') {
        char *end = NULL;
        long val = strtol(env, &end, 10);
        if (end != env && *end == '\0' && val >= 0) {
            delay = (int)val;
        }
    }
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--no-delay") == 0 || strcmp(argv[i], "-n") == 0) {
            delay = 0;
        } else if ((strcmp(argv[i], "--delay") == 0 || strcmp(argv[i], "-d") == 0) && i + 1 < argc) {
            char *end = NULL;
            long val = strtol(argv[++i], &end, 10);
            if (end != argv[i] && *end == '\0' && val >= 0) {
                delay = (int)val;
            } else {
                fprintf(stderr, "Invalid delay value: %s\n", argv[i]);
                exit(EXIT_FAILURE);
            }
        } else {
            char *end = NULL;
            long val = strtol(argv[i], &end, 10);
            if (end != argv[i] && *end == '\0' && val >= 0) {
                delay = (int)val;
            } else {
                fprintf(stderr, "Usage: %s [--no-delay | --delay <seconds>]\n", argv[0]);
                exit(EXIT_FAILURE);
            }
        }
    }
    return delay;
}

static void sleep_seconds(int seconds) {
    if (seconds <= 0) {
        return;
    }
    struct timespec req = { .tv_sec = seconds, .tv_nsec = 0 };
    struct timespec rem = { 0, 0 };
    while (nanosleep(&req, &rem) == -1 && errno == EINTR) {
        if (stop_requested) {
            break;
        }
        req = rem;
    }
}

static int ensure_output_dir(void) {
    struct stat st;
    if (stat("output", &st) == 0) {
        return S_ISDIR(st.st_mode) ? 0 : -1;
    }
    if (mkdir("output", 0755) == -1 && errno != EEXIST) {
        return -1;
    }
    return 0;
}

static int is_readable_regular_file(const char *path) {
    if (path == NULL || path[0] == '\0') {
        return 0;
    }
    if (strnlen(path, MAX_PATH_LEN) >= MAX_PATH_LEN) {
        return 0;
    }
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
        return 0;
    }
    if (access(path, R_OK) != 0) {
        return 0;
    }
    FILE *fp = fopen(path, "r");
    if (fp == NULL) {
        return 0;
    }
    fclose(fp);
    return 1;
}

static void send_reply(int msqid, pid_t client_pid, const char *text) {
    SpoolReply rep;
    memset(&rep, 0, sizeof(rep));
    rep.mtype = MTYPE_REPLY_OFFSET + (long)client_pid;
    snprintf(rep.text, sizeof(rep.text), "%s", text);

    while (msgsnd(msqid, &rep, REP_PAYLOAD_SIZE, 0) == -1) {
        if (errno == EINTR && !stop_requested) {
            continue;
        }
        perror("msgsnd reply");
        break;
    }
}

static int print_job_file(PrintJob *job, int delay_sec) {
    if (ensure_output_dir() != 0) {
        perror("mkdir output");
        return -1;
    }

    char out_path[64];
    snprintf(out_path, sizeof(out_path), "output/job_%d.txt", job->id);

    FILE *src = fopen(job->path, "r");
    if (src == NULL) {
        perror("fopen input");
        return -1;
    }

    FILE *dst = fopen(out_path, "w");
    if (dst == NULL) {
        perror("fopen output");
        fclose(src);
        return -1;
    }

    job->state = PRINTING;
    printf("PRINTING %d\n", job->id);
    fflush(stdout);

    char *line = NULL;
    size_t cap = 0;
    ssize_t nread;
    int line_num = 0;
    int failed = 0;

    while ((nread = getline(&line, &cap, src)) != -1) {
        if (fwrite(line, 1, (size_t)nread, dst) != (size_t)nread) {
            perror("fwrite output");
            failed = 1;
            break;
        }
        if (fflush(dst) != 0) {
            perror("fflush output");
            failed = 1;
            break;
        }
        line_num++;
        printf("  Copied line %d\n", line_num);
        fflush(stdout);
        sleep_seconds(delay_sec);
    }

    if (ferror(src)) {
        perror("getline input");
        failed = 1;
    }

    free(line);
    if (fclose(src) != 0) {
        failed = 1;
    }
    if (fclose(dst) != 0) {
        perror("fclose output");
        failed = 1;
    }

    if (failed) {
        remove(out_path);
        return -1;
    }

    job->state = DONE;
    printf("DONE %d\n", job->id);
    fflush(stdout);
    return 0;
}

int main(int argc, char *argv[]) {
    int delay_sec = parse_delay_seconds(argc, argv);

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_stop;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    if (sigaction(SIGINT, &sa, NULL) == -1 || sigaction(SIGTERM, &sa, NULL) == -1) {
        perror("sigaction");
        return EXIT_FAILURE;
    }

    key_t key = ftok(SPOOLER_KEY_PATH, SPOOLER_KEY_ID);
    if (key == -1) {
        perror("ftok");
        return EXIT_FAILURE;
    }

    int old_id = msgget(key, 0666);
    if (old_id != -1) {
        msgctl(old_id, IPC_RMID, NULL);
    }

    int msqid = msgget(key, 0666 | IPC_CREAT | IPC_EXCL);
    if (msqid == -1) {
        perror("msgget");
        return EXIT_FAILURE;
    }

    if (ensure_output_dir() != 0) {
        perror("mkdir output");
        msgctl(msqid, IPC_RMID, NULL);
        return EXIT_FAILURE;
    }

    printf("READY pid=%d\n", (int)getpid());
    fflush(stdout);

    PrintJob *jobs = NULL;
    size_t num_jobs = 0;
    size_t cap_jobs = 0;
    int next_id = 1;

    while (!stop_requested) {
        SpoolRequest req;
        memset(&req, 0, sizeof(req));
        ssize_t rcv = msgrcv(msqid, &req, REQ_PAYLOAD_SIZE, MTYPE_NORMAL, 0);
        if (rcv == -1) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == EIDRM || errno == EINVAL) {
                break;
            }
            perror("msgrcv");
            break;
        }

        if (req.op != REQ_SUBMIT) {
            send_reply(msqid, req.client_pid, "REJECTED");
            continue;
        }

        req.path[MAX_PATH_LEN - 1] = '\0';
        if (!is_readable_regular_file(req.path)) {
            send_reply(msqid, req.client_pid, "REJECTED");
            continue;
        }

        if (num_jobs == cap_jobs) {
            size_t new_cap = (cap_jobs == 0) ? 16 : cap_jobs * 2;
            PrintJob *tmp = realloc(jobs, new_cap * sizeof(PrintJob));
            if (tmp == NULL) {
                perror("realloc");
                send_reply(msqid, req.client_pid, "REJECTED");
                continue;
            }
            jobs = tmp;
            cap_jobs = new_cap;
        }

        PrintJob *job = &jobs[num_jobs++];
        job->id = next_id++;
        snprintf(job->path, sizeof(job->path), "%s", req.path);
        job->state = QUEUED;

        char reply_buf[MAX_REPLY_LEN];
        snprintf(reply_buf, sizeof(reply_buf), "ACCEPTED %d", job->id);
        send_reply(msqid, req.client_pid, reply_buf);

        print_job_file(job, delay_sec);
    }

    msgctl(msqid, IPC_RMID, NULL);
    free(jobs);
    return EXIT_SUCCESS;
}
