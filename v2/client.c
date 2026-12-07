#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ipc.h>
#include <sys/msg.h>
#include <unistd.h>

#include "common.h"

int main(int argc, char *argv[]) {
    if (argc != 3 || strcmp(argv[1], "submit") != 0) {
        fprintf(stderr, "Usage: %s submit <file-path>\n", argv[0]);
        return EXIT_FAILURE;
    }

    const char *path = argv[2];
    if (strlen(path) >= MAX_PATH_LEN) {
        printf("REJECTED\n");
        return EXIT_SUCCESS;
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

    SpoolRequest req;
    memset(&req, 0, sizeof(req));
    req.mtype = MTYPE_NORMAL;
    req.client_pid = getpid();
    req.op = REQ_SUBMIT;
    req.job_id = 0;
    snprintf(req.path, sizeof(req.path), "%s", path);

    while (msgsnd(msqid, &req, REQ_PAYLOAD_SIZE, 0) == -1) {
        if (errno == EINTR) {
            continue;
        }
        perror("msgsnd");
        return EXIT_FAILURE;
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
