#include "common.h"
#include <stdio.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/types.h>
#include <sys/socket.h>

void debug_print(const char *msg) {
    fprintf(stderr, "[DEBUG] %s\n", msg);
}

/* write all bytes */
ssize_t write_all(int fd, const void *buf, size_t count) {
    const uint8_t *p = (const uint8_t*)buf;
    size_t left = count;
    while (left > 0) {
        ssize_t w = write(fd, p, left);
        if (w < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        left -= (size_t)w;
        p += w;
    }
    return (ssize_t)count;
}

/* read exactly count bytes */
ssize_t read_all(int fd, void *buf, size_t count) {
    uint8_t *p = (uint8_t*)buf;
    size_t left = count;
    while (left > 0) {
        ssize_t r = read(fd, p, left);
        if (r == 0) return (ssize_t)(count - left); // EOF
        if (r < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        left -= (size_t)r;
        p += r;
    }
    return (ssize_t)count;
}

/* send packet over fd (socket or fifo) */
int send_packet_fd(int fd, const packet_t *pkt) {
    size_t pkt_size = sizeof(packet_t);
    if (write_all(fd, pkt, pkt_size) != (ssize_t)pkt_size) return -1;
    return 0;
}

/* recv packet from fd (socket or fifo) */
int recv_packet_fd(int fd, packet_t *pkt) {
    size_t pkt_size = sizeof(packet_t);
    ssize_t r = read_all(fd, pkt, pkt_size);
    if (r <= 0) return -1;
    return 0;
}
