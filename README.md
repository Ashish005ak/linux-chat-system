# 🖧 Unified Linux Chat System  
### FIFO + TCP Sockets | Local & Remote Chat | Linux Programming Lab Project  

This project implements a **unified chat system** that supports both:

- **Local clients** via Linux **FIFOs (Named Pipes)**  
- **Remote clients** over **TCP sockets (LAN/WiFi)**  

All clients — FIFO or socket — connect to the **same unified server**, and all messages are broadcast to everyone.

This demonstrates key Linux programming concepts:

- Inter-Process Communication (IPC)
- FIFOs (mkfifo, non-blocking I/O)
- Sockets (TCP)
- `select()`-based multiplexing
- Multi-client architecture
- Threaded client-side reader
- Packet-based protocol
- Server-side connection management

The system currently supports **unique username login**, **local + remote** communication, and **real-time chat** between any number of clients.

---

# 🚀 Features Implemented (Phase 1–3)

### ✅ **1. Unified Server**
Single server binary that handles both:
- **FIFO clients** inside the same machine  
- **TCP clients** from other machines on the same network  

The server uses `select()` to monitor:
- Registration FIFO  
- All FIFO client pipes  
- TCP listening socket  
- All connected TCP clients  

### ✅ **2. Unified Client**
One client binary supports:
- `--local` → Connect via FIFOs  
- `--remote <IP>` → Connect via TCP socket  
- `--auto` → Prefer local FIFO; fallback to remote  

### ✔ Uniform behavior across both transports.

---

### ✅ **3. LOGIN Handshake**
Before joining the chat, each client must log in with a unique username.

- Server validates **duplicate usernames**
- On success → sends `PKT_LOGIN_ACK`
- On failure → sends `PKT_ERROR` (“username taken”)  
- Clients **cannot chat** until login succeeds

### FIFO Login Flow:
```
client → REG_FIFO → server  
server → from_fifo → client (ACK/ERROR)
```

### Socket Login Flow:
```
client → PKT_LOGIN → server  
server → PKT_LOGIN_ACK / PKT_ERROR → client
```

---

### ✅ **4. Message Broadcast**
Any client (local or remote) can send messages:
- Server receives packet
- Server broadcasts to **all logged-in clients**  

Messages show as:
```
[alice] hello everyone!
```

---

### ✅ **5. Proper Join/Leave Notifications**
When a user joins:
```
[SYSTEM] ashish joined (socket)
```

When a user leaves:
```
[SYSTEM] neha left
```

---

# 🏗 Internal Architecture

```
                           ┌─────────────────────┐
                           │  Unified Server     │
                           │  (select() loop)    │
                           └─────────┬───────────┘
                                     │
                  ┌──────────────────┼───────────────────┐
                  │                  │                   │
        ┌─────────▼─────────┐    ┌──▼───────────┐   ┌───▼───────────┐
        │ Registration FIFO  │    │ TCP Listener │   │ Client Table  │
        │   (/tmp/chat_*)    │    │   (9000)     │   │ 128 clients   │
        └─────────┬─────────┘    └─────┬────────┘   └──────┬────────┘
                  │                    │                    │
       ┌──────────▼──────┐      ┌──────▼────────┐     ┌────▼──────────┐
       │ Local FIFO Client│      │ Remote Client │ ... │ Remote Client │
       │    (--local)     │      │ (--remote)    │     │   (WiFi)      │
       └──────────────────┘      └───────────────┘     └───────────────┘
```

---

# 📦 Folder Structure

```
linux-chat-system/
│
├── src/
│   ├── unified_server.c
│   ├── client.c
│   └── utils.c
│
├── include/
│   └── common.h
│
├── bin/
│   ├── unified_server
│   └── client
│
└── Makefile
```

---

# 🔧 Build Instructions

### 1️⃣ Install build tools (Ubuntu/WSL/Linux)
```bash
sudo apt update
sudo apt install build-essential
```

### 2️⃣ Build the project
From inside the project folder:

```bash
make
```

---

# 🏃 Running the Server

### Start server (WSL or native Linux):
```
make run_server
```

You will see:
```
Unified Server Starting (port 9000)
Registration FIFO opened: /tmp/chat_reg_fifo
Listening on port 9000
```

---

# 💻 Running the Client

## **1. Local Client (FIFO)**
Used when server + client are on the **same machine**.

```
./bin/client --local
```

Enter username:
```
Enter username: ashish
```

Output example:
```
[SYSTEM] ashish joined (FIFO)
```

---

# 🌐 Remote Access From Another Laptop (WSL Users)

If your server runs **inside WSL (Ubuntu on Windows)**, other laptops on Wi-Fi **cannot directly connect** to it.  
This is because WSL uses a **virtual NAT network** (172.x.x.x) that is not visible to other devices.

To enable LAN access, you must:

1. Get your **WSL IP**
2. Get your **Windows Wi-Fi IP**
3. Configure **Windows → WSL port forwarding**
4. Allow the port through the **Windows Firewall**

Follow these steps carefully.

---

## ✅ Step 1 — Get Your WSL IP (connectaddress)

Run inside **WSL (Ubuntu)**:
```bash
ip addr show
```

Find the section:
```
2: eth0: ...
    inet 172.25.234.96/20
```

The `inet` field is your WSL IP.

Example:
```
WSL IP = 172.25.234.96
```

You will use this in the portproxy command:
```
connectaddress=<WSL_IP>
```

---

## ✅ Step 2 — Get Your Windows Wi-Fi IPv4 (SERVER_IP for clients)

Run inside **Windows Command Prompt** (Win + R → `cmd`):
```
ipconfig
```

Look for the section:
```
Wireless LAN adapter Wi-Fi:
   IPv4 Address. . . . . . . . : 192.168.1.2
```

This is your Windows Wi-Fi IP.

Example:
```
Windows Wi-Fi IP = 192.168.1.2
```

Clients must connect using this IP:
```bash
./bin/client --remote 192.168.1.2
```

---

## ✅ Step 3 — Add the Port Forwarding Rule (Windows → WSL)

Open **Windows PowerShell as Administrator**:

1. Press **Start**
2. Type **PowerShell**
3. Right-click → **Run as administrator**

Then run:
```powershell
netsh interface portproxy add v4tov4 listenport=9000 listenaddress=0.0.0.0 connectport=9000 connectaddress=
```

Example (using your actual WSL IP):
```powershell
netsh interface portproxy add v4tov4 listenport=9000 listenaddress=0.0.0.0 connectport=9000 connectaddress=172.25.234.96
```

Verify it:
```powershell
netsh interface portproxy show all
```

Expected output:
```
0.0.0.0:9000    172.25.234.96:9000
```

---

## ✅ Step 4 — Allow Port 9000 Through Windows Firewall

Still in **Admin PowerShell**, run:
```powershell
netsh advfirewall firewall add rule name="WSLChat9000" dir=in action=allow protocol=TCP localport=9000
```

---

## ✅ Step 5 — Start the Server in WSL

Run in WSL:
```bash
cd ~/linux-chat-system
make run_server
```

You should see:
```
Unified Server Starting (port 9000)
Listening on port 9000
```

---

## ✅ Step 6 — Connect From Another Laptop (Client)

On another Linux laptop:
```bash
./bin/client --remote 
```

Example:
```bash
./bin/client --remote 192.168.1.2
```

You should see:
```
Enter username:
```

And the server will show:
```
Accepted socket client idx=...
```

# ✨ Features (Next Phases — To Be Implemented)

These are coming next:

### 🔹 **Phase 4 — Direct Messages (DM)**
- `/dm <user> <text>`
- Only target user receives the message  
- Works across FIFO + TCP clients

### 🔹 **Phase 5 — Typing Indicators**
- Client sends `PKT_TYPING` when user starts typing  
- Server relays typing status to recipients  
- Example:
  ```
  * ashish is typing...
  ```

### 🔹 **Phase 6 — /users Command**
- Lists all currently logged-in usernames  
- Server replies with `PKT_USERS_RES`

### 🔹 **Phase 7 — Message History**
- Server stores last N messages
- Sent to new client after login

### 🔹 **Phase 8 — UI Polish**
- Colored usernames  
- Timestamp formatting  
- Cleaner output  

---

# 👥 Authors
- Ashish & Team  
- B.Tech CSE, 4th Semester  
- Linux Programming Lab Project  

---

# 📜 License
This project is for academic purposes.  
Feel free to modify and extend.

