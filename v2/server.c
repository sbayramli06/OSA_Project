#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <pthread.h>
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

typedef struct FifoNode {
    int job_id;
    struct FifoNode *next;
} FifoNode;

typedef struct {
    FifoNode *head;
    FifoNode *tail;
} FifoQueue;

static pthread_mutex_t spool_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t job_available = PTHREAD_COND_INITIALIZER;

static PrintJob *jobs = NULL;
static size_t num_jobs = 0;
static size_t cap_jobs = 0;
static int next_id = 1;
static FifoQueue waiting_fifo = { NULL, NULL };

static int delay_sec = 1;
static int shutting_down = 0;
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

static int fifo_push(FifoQueue *q, int job_id) {
    FifoNode *node = malloc(sizeof(FifoNode));
    if (node == NULL) {
        return -1;
    }
    node->job_id = job_id;
    node->next = NULL;
    if (q->tail == NULL) {
        q->head = node;
        q->tail = node;
    } else {
        q->tail->next = node;
        q->tail = node;
    }
    return 0;
}

static int fifo_pop(FifoQueue *q) {
    if (q->head == NULL) {
        return -1;
    }
    FifoNode *node = q->head;
    int job_id = node->job_id;
    q->head = node->next;
    if (q->head == NULL) {
        q->tail = NULL;
    }
    free(node);
    return job_id;
}

static void fifo_clear(FifoQueue *q) {
    while (q->head != NULL) {
        fifo_pop(q);
    }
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

static int copy_file_line_by_line(int job_id, const char *src_path, int per_line_delay) {
    char out_path[64];
    snprintf(out_path, sizeof(out_path), "output/job_%d.txt", job_id);

    FILE *src = fopen(src_path, "r");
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

    char *line = NULL;
    size_t cap = 0;
    ssize_t nread;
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
        sleep_seconds(per_line_delay);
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
    return 0;
}

static void *printer_worker(void *arg) {
    char name = *(char *)arg;

    while (1) {
        pthread_mutex_lock(&spool_mutex);
        while (waiting_fifo.head == NULL && !shutting_down) {
            pthread_cond_wait(&job_available, &spool_mutex);
        }
        if (waiting_fifo.head == NULL && shutting_down) {
            pthread_mutex_unlock(&spool_mutex);
            break;
        }

        int job_id = fifo_pop(&waiting_fifo);
        PrintJob *job = &jobs[job_id - 1];
        job->state = PRINTING;

        char local_path[MAX_PATH_LEN];
        snprintf(local_path, sizeof(local_path), "%s", job->path);
        pthread_mutex_unlock(&spool_mutex);

        printf("%c: PRINTING %d\n", name, job_id);
        fflush(stdout);

        int rc = copy_file_line_by_line(job_id, local_path, delay_sec);
        if (rc == 0) {
            pthread_mutex_lock(&spool_mutex);
            jobs[job_id - 1].state = DONE;
            pthread_mutex_unlock(&spool_mutex);

            printf("%c: DONE %d\n", name, job_id);
            fflush(stdout);
        }
    }

    return NULL;
}

int main(int argc, char *argv[]) {
    delay_sec = parse_delay_seconds(argc, argv);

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

    char name_a = 'A';
    char name_b = 'B';
    pthread_t printers[2];
    if (pthread_create(&printers[0], NULL, printer_worker, &name_a) != 0 ||
        pthread_create(&printers[1], NULL, printer_worker, &name_b) != 0) {
        perror("pthread_create");
        msgctl(msqid, IPC_RMID, NULL);
        return EXIT_FAILURE;
    }

    printf("READY pid=%d\n", (int)getpid());
    fflush(stdout);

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

        pthread_mutex_lock(&spool_mutex);
        if (num_jobs == cap_jobs) {
            size_t new_cap = (cap_jobs == 0) ? 16 : cap_jobs * 2;
            PrintJob *tmp = realloc(jobs, new_cap * sizeof(PrintJob));
            if (tmp == NULL) {
                pthread_mutex_unlock(&spool_mutex);
                perror("realloc");
                send_reply(msqid, req.client_pid, "REJECTED");
                continue;
            }
            jobs = tmp;
            cap_jobs = new_cap;
        }

        int assigned_id = next_id++;
        PrintJob *job = &jobs[num_jobs++];
        job->id = assigned_id;
        snprintf(job->path, sizeof(job->path), "%s", req.path);
        job->state = QUEUED;

        if (fifo_push(&waiting_fifo, assigned_id) != 0) {
            num_jobs--;
            next_id--;
            pthread_mutex_unlock(&spool_mutex);
            send_reply(msqid, req.client_pid, "REJECTED");
            continue;
        }

        pthread_cond_signal(&job_available);
        pthread_mutex_unlock(&spool_mutex);

        char reply_buf[MAX_REPLY_LEN];
        snprintf(reply_buf, sizeof(reply_buf), "ACCEPTED %d", assigned_id);
        send_reply(msqid, req.client_pid, reply_buf);
    }

    pthread_mutex_lock(&spool_mutex);
    shutting_down = 1;
    pthread_cond_broadcast(&job_available);
    pthread_mutex_unlock(&spool_mutex);

    pthread_join(printers[0], NULL);
    pthread_join(printers[1], NULL);

    msgctl(msqid, IPC_RMID, NULL);
    fifo_clear(&waiting_fifo);
    free(jobs);
    pthread_cond_destroy(&job_available);
    pthread_mutex_destroy(&spool_mutex);
    return EXIT_SUCCESS;
}
