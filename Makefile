CC = gcc
CFLAGS = -Wall -Wextra -Iinclude -g

SRC_DIR = src
BIN_DIR = bin

SERVER_SRC = $(SRC_DIR)/unified_server.c $(SRC_DIR)/utils.c
CLIENT_SRC = $(SRC_DIR)/client.c $(SRC_DIR)/utils.c

SERVER_BIN = $(BIN_DIR)/unified_server
CLIENT_BIN = $(BIN_DIR)/client

all: dirs $(SERVER_BIN) $(CLIENT_BIN)

dirs:
	@mkdir -p $(BIN_DIR)

$(SERVER_BIN): $(SERVER_SRC)
	$(CC) $(CFLAGS) $^ -o $@ -pthread

$(CLIENT_BIN): $(CLIENT_SRC)
	$(CC) $(CFLAGS) $^ -o $@ -pthread

clean:
	rm -rf $(BIN_DIR)

run_server:
	./bin/unified_server

run_client:
	./bin/client --auto
