# C Chat Messenger

A beginner-friendly multi-client terminal chat messenger written in C.

## Features

- Register with a unique username and mobile number
- Login using username and password
- Mobile number is private and visible in the owner's profile
- View registered users and online/offline status
- Find a private-chat recipient using their mobile number
- Private chat history stored in files
- Live private messages while both users are connected
- Create groups and add members using mobile numbers
- Show the matched username and online status before confirming group addition
- Display your existing groups and select one when opening a group chat
- Group history stored in files
- Live group messages for connected group members
- ANSI terminal formatting (no ncurses)
- File-based storage (no SQLite)

## Requirements

Linux, GCC, Make and POSIX threads. No ncurses or OpenSSL is required.

## Build

From the project root:

```bash
make clean
make
```

## Start server

Terminal 1, from the project root:

```bash
./server/server 5050
```

Keep the server running.

## Start clients

Terminal 2:

```bash
./client/client
```

Enter `127.0.0.1` and port `5050` for a same-machine test.

Open more terminals and run `./client/client` again for Alice and Bob. For another computer on the same trusted local network, enter the server machine's LAN IP.

## Quick test

1. Start the server.
2. Client 1: register and log in as `rokith` with a test mobile number.
3. Client 2: register and log in as `alice` with a different test mobile number.
4. From Rokith's client, choose Find User / Private Chat and enter Alice's mobile number.
5. Keep Alice's client in her private chat with Rokith. Send a message from either side; the other side should see it immediately.
6. From Rokith, create a group named `developers`.
7. Add Alice using her registered mobile number.
8. Open `developers` from both clients and exchange messages. Connected members should see messages immediately.
9. Exit and reopen the conversations to load saved history.

## Data files

The server stores data in `data/`:

- `users.txt` — username, mobile number, password
- `messages.txt` — private and group message history
- `group_members.txt` — group memberships; the first member recorded for a group is its creator/owner

Start the server from the project root so the relative `data/` path is correct.

## Limitations and safety

This is a simple learning project, not production-ready software.

- Passwords are stored as plain text, as requested for this simplified version. Use fake test credentials only.
- Network traffic is not encrypted. Test only on a trusted local network.
- Live incoming messages are displayed while the recipient is inside an active private or group chat. Messages sent while a user is offline are saved and can be viewed later by opening chat history.
- Group creator is the only user allowed to add members.
- No attachments, read receipts, typing indicators, message editing/deletion, OTP, or account deletion.
- Do not expose the server directly to the public internet.
