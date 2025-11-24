#define _GNU_SOURCE
#include "common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/stat.h>
#include <errno.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>

#include <signal.h>

#define REG_FIFO "/tmp/chat_reg_fifo"
#define SERVER_PORT 9000

/* prototypes from utils.c */
ssize_t write_all(int fd, const void *buf, size_t count);
ssize_t read_all(int fd, void *buf, size_t count);
int send_packet_fd(int fd, const packet_t *pkt);
int recv_packet_fd(int fd, packet_t *pkt);

static volatile int running = 1;

void handle_sigint(int _) {
    running = 0;
}

void *reader_thread_fn(void *arg) {
    int fd = *(int*)arg;
    packet_t pkt;
    while (running) {
        int ok = recv_packet_fd(fd, &pkt);
        if (ok < 0) {
            usleep(100000);
            continue;
        }
        if (pkt.type == PKT_MESSAGE || pkt.type == PKT_DM || pkt.type == PKT_LOGIN_ACK) {
            char buf[1024];
            int n = snprintf(buf, sizeof(buf), "[%s] %.*s\n", pkt.username, pkt.body_len, pkt.body);
            write(STDOUT_FILENO, buf, n);
        } else if (pkt.type == PKT_ERROR) {
            char buf[1024];
            int n = snprintf(buf, sizeof(buf), "[ERROR] %.*s\n", pkt.body_len, pkt.body);
            write(STDOUT_FILENO, buf, n);
            // For login errors we may want to stop; client caller handles that.
        } else {
            char buf[1024];
            int n = snprintf(buf, sizeof(buf), "[pkt %d] %.*s\n", pkt.type, pkt.body_len, pkt.body);
            write(STDOUT_FILENO, buf, n);
        }
    }
    return NULL;
}

void usage(const char *prog) {
    fprintf(stderr, "Usage: %s --local | --remote <IP> | --auto [--remote <IP>]\n", prog);
}

/* Wait for login ACK or ERROR on fd; returns 0 on ACK, -1 on ERROR or timeout */
int wait_for_login_response(int fd, int timeout_seconds) {
    fd_set rs;
    struct timeval tv;
    time_t start = time(NULL);
    packet_t pkt;
    while (1) {
        FD_ZERO(&rs);
        FD_SET(fd, &rs);
        tv.tv_sec = 1;
        tv.tv_usec = 0;
        int r = select(fd+1, &rs, NULL, NULL, &tv);
        if (r > 0 && FD_ISSET(fd, &rs)) {
            int ok = recv_packet_fd(fd, &pkt);
            if (ok < 0) return -1;
            if (pkt.type == PKT_LOGIN_ACK) return 0;
            if (pkt.type == PKT_ERROR) return -1;
            // ignore others
        }
        if (timeout_seconds > 0 && (time(NULL) - start) > timeout_seconds) return -1;
    }
}

int main(int argc, char **argv) {
    signal(SIGINT, handle_sigint);
    if (argc < 2) { usage(argv[0]); return 1; }
    int mode_local = 0, mode_remote = 0;
    char server_ip[64] = {0};
    if (strcmp(argv[1], "--local") == 0) mode_local = 1;
    else if (strcmp(argv[1], "--remote") == 0) {
        if (argc < 3) { usage(argv[0]); return 1; }
        mode_remote = 1;
        strncpy(server_ip, argv[2], sizeof(server_ip)-1);
    } else if (strcmp(argv[1], "--auto") == 0) {
        mode_local = 1; // default try local first
        if (argc >= 3 && strcmp(argv[2], "--remote") == 0 && argc >= 4) {
            strncpy(server_ip, argv[3], sizeof(server_ip)-1);
            mode_remote = 1;
        }
    } else {
        usage(argv[0]); return 1;
    }

    char username[MAX_USERNAME] = {0};
    printf("Enter username: ");
    fflush(stdout);
    if (fgets(username, sizeof(username), stdin) == NULL) return 1;
    char *nl = strchr(username, '\n'); if (nl) *nl = '\0';

    if (mode_local) {
        // create two FIFOs
        char to_fifo[128], from_fifo[128];
        snprintf(to_fifo, sizeof(to_fifo), "/tmp/%s_to_server.fifo", username);
        snprintf(from_fifo, sizeof(from_fifo), "/tmp/%s_from_server.fifo", username);
        unlink(to_fifo); unlink(from_fifo);
        if (mkfifo(to_fifo, 0666) < 0) { if (errno != EEXIST) perror("mkfifo to"); }
        if (mkfifo(from_fifo, 0666) < 0) { if (errno != EEXIST) perror("mkfifo from"); }

        // open both in read/write mode
        int fd_to = open(to_fifo, O_RDWR);
        if (fd_to < 0) { perror("open to_fifo"); return 1; }
        int fd_from = open(from_fifo, O_RDWR);
        if (fd_from < 0) { perror("open from_fifo"); close(fd_to); return 1; }

        // send registration line to reg fifo
        int regfd = open(REG_FIFO, O_WRONLY | O_NONBLOCK);
        if (regfd < 0) {
            regfd = open(REG_FIFO, O_WRONLY);
            if (regfd < 0) {
                perror("open reg fifo");
            }
        }
        if (regfd >= 0) {
            char regline[512];
            snprintf(regline, sizeof(regline), "REGISTER:%s:%s:%s\n", username, to_fifo, from_fifo);
            write_all(regfd, regline, strlen(regline));
            close(regfd);
        } else {
            fprintf(stderr, "Warning: registration fifo not available\n");
        }

        // Wait for LOGIN_ACK or ERROR on fd_from before proceeding
        if (wait_for_login_response(fd_from, 5) != 0) {
            fprintf(stderr, "Login failed or timed out (FIFO)\n");
            close(fd_to); close(fd_from);
            unlink(to_fifo); unlink(from_fifo);
            return 1;
        }

        // start reader thread reading from fd_from
        pthread_t reader;
        int *argfd = malloc(sizeof(int));
        *argfd = fd_from;
        pthread_create(&reader, NULL, reader_thread_fn, argfd);

        // main loop: read stdin, send as PKT_MESSAGE to server via fd_to
        char line[512];
        while (running) {
            if (fgets(line, sizeof(line), stdin) == NULL) {
                running = 0; break;
            }
            char *nl = strchr(line, '\n'); if (nl) *nl = '\0';
            if (strcmp(line, "/exit") == 0) {
                packet_t pkt; memset(&pkt,0,sizeof(pkt));
                pkt.type = PKT_EXIT;
                strncpy(pkt.username, username, MAX_USERNAME-1);
                pkt.body_len = snprintf(pkt.body, MAX_MSG_LEN, "%s exiting", username);
                send_packet_fd(fd_to, &pkt);
                break;
            }
            packet_t pkt; memset(&pkt,0,sizeof(pkt));
            pkt.type = PKT_MESSAGE;
            strncpy(pkt.username, username, MAX_USERNAME-1);
            pkt.body_len = (uint16_t)snprintf(pkt.body, MAX_MSG_LEN, "%s", line);
            send_packet_fd(fd_to, &pkt);
        }

        // cleanup
        pthread_cancel(reader);
        close(fd_to);
        close(fd_from);
        unlink(to_fifo);
        unlink(from_fifo);
        return 0;
    } // mode_local

    if (mode_remote) {
        int sock = socket(AF_INET, SOCK_STREAM, 0);
        if (sock < 0) { perror("socket"); return 1; }
        struct sockaddr_in serv;
        memset(&serv,0,sizeof(serv));
        serv.sin_family = AF_INET;
        serv.sin_port = htons(SERVER_PORT);
        if (inet_pton(AF_INET, server_ip, &serv.sin_addr) <= 0) {
            fprintf(stderr, "Invalid IP: %s\n", server_ip);
            close(sock); return 1;
        }
        if (connect(sock, (struct sockaddr*)&serv, sizeof(serv)) < 0) {
            perror("connect");
            close(sock); return 1;
        }

        // send LOGIN packet
        packet_t login; memset(&login,0,sizeof(login));
        login.type = PKT_LOGIN;
        strncpy(login.username, username, MAX_USERNAME-1);
        login.body_len = 0;
        send_packet_fd(sock, &login);

        // wait for ACK/ERROR before proceeding
        if (wait_for_login_response(sock, 5) != 0) {
            fprintf(stderr, "Login failed or timed out (socket)\n");
            close(sock);
            return 1;
        }

        // start reader thread to read from socket
        pthread_t reader;
        int *argfd = malloc(sizeof(int));
        *argfd = sock;
        pthread_create(&reader, NULL, reader_thread_fn, argfd);

        char line[512];
        while (running) {
            if (fgets(line, sizeof(line), stdin) == NULL) { running = 0; break; }
            char *nl = strchr(line, '\n'); if (nl) *nl = '\0';
            if (strcmp(line, "/exit") == 0) {
                packet_t pkt; memset(&pkt,0,sizeof(pkt));
                pkt.type = PKT_EXIT;
                strncpy(pkt.username, username, MAX_USERNAME-1);
                pkt.body_len = snprintf(pkt.body, MAX_MSG_LEN, "%s exiting", username);
                send_packet_fd(sock, &pkt);
                break;
            }
            packet_t pkt; memset(&pkt,0,sizeof(pkt));
            pkt.type = PKT_MESSAGE;
            strncpy(pkt.username, username, MAX_USERNAME-1);
            pkt.body_len = (uint16_t)snprintf(pkt.body, MAX_MSG_LEN, "%s", line);
            send_packet_fd(sock, &pkt);
        }

        pthread_cancel(reader);
        close(sock);
        return 0;
    }

    fprintf(stderr, "No valid mode selected\n");
    return 1;
}
