#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ipc.h>
#include <sys/msg.h>
#include <unistd.h>

#include "common.h"

static int parse_int_arg(const char *s, int *out) {
    if (s == NULL || s[0] == '\0') {
        return -1;
    }
    char *end = NULL;
    errno = 0;
    long val = strtol(s, &end, 10);
    if (errno != 0 || end == s || *end != '\0' || val < INT_MIN || val > INT_MAX) {
        return -1;
    }
    *out = (int)val;
    return 0;
}

static void print_usage(const char *prog) {
    fprintf(stderr, "Usage:\n");
    fprintf(stderr, "  %s submit <file-path>\n", prog);
    fprintf(stderr, "  %s status <job-id>\n", prog);
    fprintf(stderr, "  %s cancel <server-pid> <job-id>\n", prog);
}

int main(int argc, char *argv[]) {
    if (argc < 2) {
        print_usage(argv[0]);
        return EXIT_FAILURE;
    }

    SpoolRequest req;
    memset(&req, 0, sizeof(req));
    req.client_pid = getpid();

    pid_t server_pid = 0;
    int is_cancel = 0;

    if (strcmp(argv[1], "submit") == 0) {
        if (argc != 3) {
            print_usage(argv[0]);
            return EXIT_FAILURE;
        }
        if (strlen(argv[2]) >= MAX_PATH_LEN) {
            printf("REJECTED\n");
            return EXIT_SUCCESS;
        }
        req.mtype = MTYPE_NORMAL;
        req.op = REQ_SUBMIT;
        snprintf(req.path, sizeof(req.path), "%s", argv[2]);
    } else if (strcmp(argv[1], "status") == 0) {
        if (argc != 3 || parse_int_arg(argv[2], &req.job_id) != 0) {
            print_usage(argv[0]);
            return EXIT_FAILURE;
        }
        req.mtype = MTYPE_NORMAL;
        req.op = REQ_STATUS;
    } else if (strcmp(argv[1], "cancel") == 0) {
        int pid_val = 0;
        if (argc != 4 ||
            parse_int_arg(argv[2], &pid_val) != 0 || pid_val <= 0 ||
            parse_int_arg(argv[3], &req.job_id) != 0) {
            print_usage(argv[0]);
            return EXIT_FAILURE;
        }
        server_pid = (pid_t)pid_val;
        req.mtype = MTYPE_CANCEL;
        req.op = REQ_CANCEL;
        is_cancel = 1;
    } else {
        print_usage(argv[0]);
        return EXIT_FAILURE;
    }

    key_t key = ftok(SPOOLER_KEY_PATH, SPOOLER_KEY_ID);
    if (key == -1) {
        perror("ftok");
        return EXIT_FAILURE;
    }

    int msqid = msgget(key, 0666);
    if (msqid == -1) {
        perror("msgget (is ./server running in this directory?)");
        return EXIT_FAILURE;
    }

    while (msgsnd(msqid, &req, REQ_PAYLOAD_SIZE, 0) == -1) {
        if (errno == EINTR) {
            continue;
        }
        perror("msgsnd");
        return EXIT_FAILURE;
    }

    if (is_cancel) {
        if (kill(server_pid, SIGUSR1) == -1) {
            perror("kill(SIGUSR1)");
            return EXIT_FAILURE;
        }
    }

    SpoolReply rep;
    memset(&rep, 0, sizeof(rep));
    long reply_type = MTYPE_REPLY_OFFSET + (long)req.client_pid;
    while (msgrcv(msqid, &rep, REP_PAYLOAD_SIZE, reply_type, 0) == -1) {
        if (errno == EINTR) {
            continue;
        }
        perror("msgrcv");
        return EXIT_FAILURE;
    }

    printf("%s\n", rep.text);
    return EXIT_SUCCESS;
}
