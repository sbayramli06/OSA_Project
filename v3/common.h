#ifndef COMMON_H
#define COMMON_H

#include <sys/types.h>

#define SPOOLER_KEY_PATH "."
#define SPOOLER_KEY_ID 'S'

#define MTYPE_NORMAL 1L
#define MTYPE_CANCEL 2L
#define MTYPE_REPLY_OFFSET 1000L

#define MAX_PATH_LEN 128
#define MAX_REPLY_LEN 64

typedef enum {
    REQ_SUBMIT = 1,
    REQ_STATUS = 2,
    REQ_CANCEL = 3
} RequestOp;

typedef struct {
    long mtype;
    pid_t client_pid;
    int op;
    int job_id;
    char path[MAX_PATH_LEN];
} SpoolRequest;

typedef struct {
    long mtype;
    char text[MAX_REPLY_LEN];
} SpoolReply;

#define REQ_PAYLOAD_SIZE (sizeof(SpoolRequest) - sizeof(long))
#define REP_PAYLOAD_SIZE (sizeof(SpoolReply) - sizeof(long))

#endif
