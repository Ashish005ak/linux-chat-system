#ifndef COMMON_H
#define COMMON_H

#include <stdint.h>

#define MAX_USERNAME 32
#define MAX_ROOMNAME 32
#define MAX_MSG_LEN 512

typedef enum {
    PKT_LOGIN = 1,
    PKT_LOGIN_ACK,
    PKT_MESSAGE,
    PKT_DM,
    PKT_JOIN_ROOM,
    PKT_TYPING,
    PKT_USERS_REQ,
    PKT_USERS_RES,
    PKT_ROOMS_REQ,
    PKT_ROOMS_RES,
    PKT_HISTORY,
    PKT_EXIT,
    PKT_ERROR
} pkt_type_t;

typedef struct __attribute__((packed)) {
    uint8_t type;
    char username[MAX_USERNAME];
    char room[MAX_ROOMNAME];
    uint16_t body_len;
    char body[MAX_MSG_LEN];
} packet_t;

void debug_print(const char *msg);

#endif /* COMMON_H */
