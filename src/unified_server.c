#define _GNU_SOURCE
#include "common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <errno.h>
#include <sys/stat.h>
#include <arpa/inet.h>

#include <time.h>

#include "common.h"
/* prototypes from utils.c */
ssize_t write_all(int fd, const void *buf, size_t count);
ssize_t read_all(int fd, void *buf, size_t count);
int send_packet_fd(int fd, const packet_t *pkt);
int recv_packet_fd(int fd, packet_t *pkt);

#define SERVER_PORT 9000
#define MAX_CLIENTS 128
#define REG_FIFO "/tmp/chat_reg_fifo"

typedef enum {
    TRANSPORT_SOCKET = 1,
    TRANSPORT_FIFO = 2
} transport_t;

typedef struct {
    int active;
    transport_t transport;
    int fd_read;   // fd to read from (socket fd or client's to_fifo)
    int fd_write;  // fd to write to (socket fd or client's from_fifo)
    char username[MAX_USERNAME];
    int logged_in; // 0 = not yet logged, 1 = logged
} client_t;

client_t clients[MAX_CLIENTS];

void init_clients() {
    for (int i = 0; i < MAX_CLIENTS; ++i) {
        clients[i].active = 0;
        clients[i].fd_read = -1;
        clients[i].fd_write = -1;
        clients[i].logged_in = 0;
        clients[i].username[0] = '\0';
    }
}

int add_client_socket(int sockfd) {
    for (int i = 0; i < MAX_CLIENTS; ++i) {
        if (!clients[i].active) {
            clients[i].active = 1;
            clients[i].transport = TRANSPORT_SOCKET;
            clients[i].fd_read = sockfd;
            clients[i].fd_write = sockfd;
            clients[i].username[0] = '\0';
            clients[i].logged_in = 0;
            return i;
        }
    }
    return -1;
}

int add_client_fifo(int fd_read, int fd_write, const char *username) {
    for (int i = 0; i < MAX_CLIENTS; ++i) {
        if (!clients[i].active) {
            clients[i].active = 1;
            clients[i].transport = TRANSPORT_FIFO;
            clients[i].fd_read = fd_read;
            clients[i].fd_write = fd_write;
            strncpy(clients[i].username, username, MAX_USERNAME-1);
            clients[i].username[MAX_USERNAME-1] = '\0';
            clients[i].logged_in = 1; // FIFO registration implies login attempt; we'll verify duplicates before adding
            return i;
        }
    }
    return -1;
}

int find_client_by_username(const char *username) {
    if (!username || username[0] == '\0') return -1;
    for (int i=0;i<MAX_CLIENTS;i++) {
        if (clients[i].active && clients[i].logged_in && strlen(clients[i].username)>0 && strcmp(clients[i].username, username)==0) return i;
    }
    return -1;
}

void remove_client(int idx) {
    if (idx < 0 || idx >= MAX_CLIENTS) return;
    if (!clients[idx].active) return;
    if (clients[idx].fd_read >= 0) close(clients[idx].fd_read);
    if (clients[idx].fd_write >= 0 && clients[idx].fd_write != clients[idx].fd_read) close(clients[idx].fd_write);
    clients[idx].active = 0;
    clients[idx].logged_in = 0;
    clients[idx].fd_read = -1;
    clients[idx].fd_write = -1;
    clients[idx].username[0] = '\0';
}

void send_error_to_fd(int fd, const char *errmsg) {
    packet_t pkt;
    memset(&pkt,0,sizeof(pkt));
    pkt.type = PKT_ERROR;
    strncpy(pkt.username, "SERVER", MAX_USERNAME-1);
    pkt.body_len = (uint16_t)snprintf(pkt.body, MAX_MSG_LEN, "%s", errmsg);
    send_packet_fd(fd, &pkt);
}

void send_ack_to_fd(int fd, const char *msg) {
    packet_t pkt;
    memset(&pkt,0,sizeof(pkt));
    pkt.type = PKT_LOGIN_ACK;
    strncpy(pkt.username, "SERVER", MAX_USERNAME-1);
    pkt.body_len = (uint16_t)snprintf(pkt.body, MAX_MSG_LEN, "%s", msg);
    send_packet_fd(fd, &pkt);
}

void broadcast_system(const char *msg) {
    packet_t pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.type = PKT_MESSAGE;
    strncpy(pkt.username, "SERVER", MAX_USERNAME-1);
    pkt.body_len = (uint16_t)snprintf(pkt.body, MAX_MSG_LEN, "[SYSTEM] %s", msg);
    for (int i=0;i<MAX_CLIENTS;i++) {
        if (!clients[i].active || !clients[i].logged_in) continue;
        send_packet_fd(clients[i].fd_write, &pkt);
    }
}

/* Handle FIFO registration request line; check duplicates and send ACK/ERROR on the from_fifo */
void handle_registration_line(char *line) {
    // Expected: REGISTER:<username>:<to_fifo_path>:<from_fifo_path>\n
    if (!line) return;
    if (strncmp(line, "REGISTER:", 9) != 0) return;
    char *p = line + 9;
    char *username = strsep(&p, ":");
    char *to_fifo = strsep(&p, ":");
    char *from_fifo = strsep(&p, ":\n");
    if (!username || !to_fifo || !from_fifo) {
        fprintf(stderr, "Malformed registration: %s\n", line);
        return;
    }

    // If username already exists, open client's from_fifo and send error then close
    if (find_client_by_username(username) != -1) {
        int fd_from = open(from_fifo, O_WRONLY | O_NONBLOCK);
        if (fd_from < 0) {
            fd_from = open(from_fifo, O_WRONLY);
        }
        if (fd_from >= 0) {
            send_error_to_fd(fd_from, "username taken");
            close(fd_from);
        } else {
            fprintf(stderr, "Could not open client's from_fifo to send error: %s\n", from_fifo);
        }
        return;
    }

    // open client's to_fifo (server reads) and from_fifo (server writes)
    int fd_to = open(to_fifo, O_RDONLY | O_NONBLOCK);
    if (fd_to < 0) {
        // try blocking open
        fd_to = open(to_fifo, O_RDONLY);
        if (fd_to < 0) {
            fprintf(stderr, "Failed open client to_fifo %s: %s\n", to_fifo, strerror(errno));
            return;
        }
    }
    int fd_from = open(from_fifo, O_WRONLY | O_NONBLOCK);
    if (fd_from < 0) {
        fd_from = open(from_fifo, O_WRONLY);
        if (fd_from < 0) {
            fprintf(stderr, "Failed open client from_fifo %s: %s\n", from_fifo, strerror(errno));
            close(fd_to);
            return;
        }
    }

    int idx = add_client_fifo(fd_to, fd_from, username);
    if (idx < 0) {
        fprintf(stderr, "Too many clients\n");
        close(fd_to); close(fd_from);
        return;
    }

    // send ACK to client
    send_ack_to_fd(fd_from, "Welcome (FIFO)");
    char buf[128];
    snprintf(buf, sizeof(buf), "%s joined (FIFO)", username);
    broadcast_system(buf);
    fprintf(stderr, "Registered FIFO client %s (idx=%d)\n", username, idx);
}

int setup_listen_socket(int port) {
    int listenfd = socket(AF_INET, SOCK_STREAM, 0);
    if (listenfd < 0) {
        perror("socket");
        return -1;
    }
    int opt = 1;
    setsockopt(listenfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    struct sockaddr_in addr;
    memset(&addr,0,sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(port);
    if (bind(listenfd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        perror("bind");
        close(listenfd);
        return -1;
    }
    if (listen(listenfd, 10) < 0) {
        perror("listen");
        close(listenfd);
        return -1;
    }
    return listenfd;
}

int main() {
    printf("Unified Server Starting (port %d)\n", SERVER_PORT);

    init_clients();

    // Create registration FIFO
    unlink(REG_FIFO);
    if (mkfifo(REG_FIFO, 0666) < 0) {
        if (errno != EEXIST) {
            perror("mkfifo reg");
        }
    }

    int reg_fd = open(REG_FIFO, O_RDONLY | O_NONBLOCK);
    if (reg_fd < 0) {
        perror("open reg fifo");
    } else {
        fprintf(stderr, "Registration FIFO opened: %s\n", REG_FIFO);
    }

    int listenfd = setup_listen_socket(SERVER_PORT);
    if (listenfd < 0) {
        fprintf(stderr, "Failed to set up listening socket\n");
    } else {
        fprintf(stderr, "Listening on port %d\n", SERVER_PORT);
    }

    fd_set readset;
    int maxfd = listenfd > reg_fd ? listenfd : reg_fd;

    char reg_buffer[4096];
    ssize_t reg_buf_used = 0;

    while (1) {
        FD_ZERO(&readset);
        maxfd = (listenfd > reg_fd ? listenfd : reg_fd);
        if (listenfd >= 0) FD_SET(listenfd, &readset);
        if (reg_fd >= 0) FD_SET(reg_fd, &readset);

        for (int i=0;i<MAX_CLIENTS;i++) {
            if (!clients[i].active) continue;
            if (clients[i].fd_read >= 0) {
                FD_SET(clients[i].fd_read, &readset);
                if (clients[i].fd_read > maxfd) maxfd = clients[i].fd_read;
            }
        }

        int ret = select(maxfd+1, &readset, NULL, NULL, NULL);
        if (ret < 0) {
            if (errno == EINTR) continue;
            perror("select");
            break;
        }

        // new TCP connection
        if (listenfd >= 0 && FD_ISSET(listenfd, &readset)) {
            struct sockaddr_in cliaddr;
            socklen_t clilen = sizeof(cliaddr);
            int connfd = accept(listenfd, (struct sockaddr*)&cliaddr, &clilen);
            if (connfd >= 0) {
                fcntl(connfd, F_SETFL, O_NONBLOCK);
                int idx = add_client_socket(connfd);
                if (idx < 0) {
                    fprintf(stderr, "Too many clients - rejecting\n");
                    close(connfd);
                } else {
                    fprintf(stderr, "Accepted socket client idx=%d fd=%d from %s:%d\n",
                        idx, connfd, inet_ntoa(cliaddr.sin_addr), ntohs(cliaddr.sin_port));
                }
            }
        }

        // registration FIFO readable
        if (reg_fd >= 0 && FD_ISSET(reg_fd, &readset)) {
            // read available bytes
            ssize_t r = read(reg_fd, reg_buffer + reg_buf_used, sizeof(reg_buffer) - reg_buf_used - 1);
            if (r > 0) {
                reg_buf_used += r;
                reg_buffer[reg_buf_used] = '\0';
                // process lines
                char *line;
                char *saveptr = NULL;
                char *start = reg_buffer;
                while ((line = strtok_r(start, "\n", &saveptr)) != NULL) {
                    handle_registration_line(line);
                    start = NULL;
                }
                // clear buffer
                reg_buf_used = 0;
            } else {
                // reopen reg fifo on writer close
                close(reg_fd);
                reg_fd = open(REG_FIFO, O_RDONLY | O_NONBLOCK);
                if (reg_fd < 0) {
                    perror("reopen reg fifo");
                }
            }
        }

        // client data
        for (int i=0;i<MAX_CLIENTS;i++) {
            if (!clients[i].active) continue;
            int fd = clients[i].fd_read;
            if (fd >= 0 && FD_ISSET(fd, &readset)) {
                packet_t pkt;
                int ok = recv_packet_fd(fd, &pkt);
                if (ok < 0) {
                    // likely client disconnected; notify and remove
                    char bufmsg[128];
                    if (strlen(clients[i].username) > 0) {
                        snprintf(bufmsg, sizeof(bufmsg), "%s disconnected", clients[i].username);
                    } else {
                        snprintf(bufmsg, sizeof(bufmsg), "a client disconnected");
                    }
                    broadcast_system(bufmsg);
                    remove_client(i);
                } else {
                    // handle packet
                    if (pkt.type == PKT_LOGIN) {
                        // For socket clients: check duplicates, send ACK or ERROR
                        if (clients[i].transport == TRANSPORT_SOCKET) {
                            if (find_client_by_username(pkt.username) != -1) {
                                send_error_to_fd(clients[i].fd_write, "username taken");
                                // close client
                                remove_client(i);
                            } else {
                                strncpy(clients[i].username, pkt.username, MAX_USERNAME-1);
                                clients[i].username[MAX_USERNAME-1] = '\0';
                                clients[i].logged_in = 1;
                                char bufmsg[128];
                                snprintf(bufmsg, sizeof(bufmsg), "%s joined (socket)", clients[i].username);
                                broadcast_system(bufmsg);
                                send_ack_to_fd(clients[i].fd_write, "Welcome (socket)");
                            }
                        }
                    } else if (pkt.type == PKT_MESSAGE) {
                        // ensure sender logged in
                        if (!clients[i].logged_in || strlen(clients[i].username) == 0) {
                            send_error_to_fd(clients[i].fd_write, "not logged in");
                        } else {
                            // broadcast message to all logged in clients
                            for (int j=0;j<MAX_CLIENTS;j++) {
                                if (!clients[j].active || !clients[j].logged_in) continue;
                                send_packet_fd(clients[j].fd_write, &pkt);
                            }
                        }
                    } else if (pkt.type == PKT_EXIT) {
                        char bufmsg[128];
                        if (strlen(clients[i].username) > 0) {
                            snprintf(bufmsg, sizeof(bufmsg), "%s left", clients[i].username);
                        } else {
                            snprintf(bufmsg, sizeof(bufmsg), "a client left");
                        }
                        broadcast_system(bufmsg);
                        remove_client(i);
                    } else {
                        // other packets: if not logged in, reject
                        if (!clients[i].logged_in) {
                            send_error_to_fd(clients[i].fd_write, "not logged in");
                        } else {
                            // echo to all logged in clients for now
                            for (int j=0;j<MAX_CLIENTS;j++) {
                                if (!clients[j].active || !clients[j].logged_in) continue;
                                send_packet_fd(clients[j].fd_write, &pkt);
                            }
                        }
                    }
                }
            }
        }
    } // while

    // cleanup
    if (reg_fd >= 0) close(reg_fd);
    if (listenfd >= 0) close(listenfd);
    unlink(REG_FIFO);
    for (int i=0;i<MAX_CLIENTS;i++) if (clients[i].active) remove_client(i);
    return 0;
}
