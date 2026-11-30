#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <time.h>
#include <sys/stat.h>
#include "../shared/protocol.h"

typedef struct {
    int socket_fd;
    char username[64];
    int logged_in;
    pthread_mutex_t send_lock;
} Client;

static Client *clients[100];
static int client_count = 0;
static pthread_mutex_t data_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t clients_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t socket_write_lock = PTHREAD_MUTEX_INITIALIZER;

static void send_line(int fd, const char *text) {
    char line[BUFFER_SIZE];
    snprintf(line, sizeof(line), "%s\n", text);
    pthread_mutex_lock(&socket_write_lock);
    send(fd, line, strlen(line), 0);
    pthread_mutex_unlock(&socket_write_lock);
}

static void clean_field(char *s) {
    for (; *s; ++s) {
        if (*s == '|' || *s == '\n' || *s == '\r') *s = ' ';
    }
}

static int valid_name(const char *s) {
    if (!*s || strlen(s) >= 60) return 0;
    for (; *s; ++s)
        if (!( (*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') ||
               (*s >= '0' && *s <= '9') || *s == '_' || *s == '-')) return 0;
    return 1;
}

static int user_exists(const char *username) {
    FILE *f = fopen(USER_FILE, "r");
    char line[512], u[64];
    if (!f) return 0;
    while (fgets(line, sizeof(line), f)) {
        if (sscanf(line, "%63[^|]", u) == 1 && strcmp(u, username) == 0) {
            fclose(f); return 1;
        }
    }
    fclose(f); return 0;
}

static int phone_exists(const char *phone) {
    FILE *f = fopen(USER_FILE, "r");
    char line[512], u[64], p[40];
    if (!f) return 0;
    while (fgets(line, sizeof(line), f)) {
        if (sscanf(line, "%63[^|]|%39[^|]", u, p) == 2 && strcmp(p, phone) == 0) {
            fclose(f); return 1;
        }
    }
    fclose(f); return 0;
}


static int group_exists(const char *group) {
    FILE *f = fopen(MEMBER_FILE, "r");
    char row[256], g[64], u[64];
    int found = 0;
    if (!f) return 0;
    while (fgets(row, sizeof(row), f))
        if (sscanf(row, "%63[^|]|%63[^\n]", g, u) == 2 && strcmp(g, group) == 0) {
            found = 1; break;
        }
    fclose(f);
    return found;
}

static int is_group_member(const char *group, const char *user) {
    FILE *f = fopen(MEMBER_FILE, "r");
    char row[256], g[64], u[64];
    int found = 0;
    if (!f) return 0;
    while (fgets(row, sizeof(row), f))
        if (sscanf(row, "%63[^|]|%63[^\n]", g, u) == 2 &&
            strcmp(g, group) == 0 && strcmp(u, user) == 0) { found = 1; break; }
    fclose(f);
    return found;
}

static int is_group_owner(const char *group, const char *user) {
    FILE *f = fopen(MEMBER_FILE, "r");
    char row[256], g[64], u[64];
    int found = 0;
    if (!f) return 0;
    while (fgets(row, sizeof(row), f))
        if (sscanf(row, "%63[^|]|%63[^\n]", g, u) == 2 && strcmp(g, group) == 0) {
            found = strcmp(u, user) == 0;
            break;
        }
    fclose(f);
    return found;
}

static void push_private(const char *recipient, const char *stamp,
                         const char *sender, const char *message) {
    char push[BUFFER_SIZE];
    snprintf(push, sizeof(push), "PUSH %s %s %s", stamp, sender, message);
    pthread_mutex_lock(&clients_lock);
    for (int i = 0; i < client_count; ++i)
        if (clients[i] && clients[i]->logged_in &&
            strcmp(clients[i]->username, recipient) == 0)
            send_line(clients[i]->socket_fd, push);
    pthread_mutex_unlock(&clients_lock);
}

static void push_group(const char *group, const char *stamp,
                       const char *sender, const char *message) {
    char push[BUFFER_SIZE];
    snprintf(push, sizeof(push), "PUSH %s %s %s", stamp, sender, message);
    pthread_mutex_lock(&clients_lock);
    for (int i = 0; i < client_count; ++i)
        if (clients[i] && clients[i]->logged_in &&
            strcmp(clients[i]->username, sender) != 0 &&
            is_group_member(group, clients[i]->username))
            send_line(clients[i]->socket_fd, push);
    pthread_mutex_unlock(&clients_lock);
}

static int check_login(const char *username, const char *password) {
    FILE *f = fopen(USER_FILE, "r");
    char line[512], u[64], p[40], pass[128];
    if (!f) return 0;
    while (fgets(line, sizeof(line), f)) {
        if (sscanf(line, "%63[^|]|%39[^|]|%127[^\n]", u, p, pass) == 3 &&
            strcmp(u, username) == 0 && strcmp(pass, password) == 0) {
            fclose(f); return 1;
        }
    }
    fclose(f); return 0;
}

static int find_username_by_phone(const char *phone, char *username) {
    FILE *f = fopen(USER_FILE, "r");
    char line[512], u[64], p[40], pass[128];
    if (!f) return 0;
    while (fgets(line, sizeof(line), f)) {
        if (sscanf(line, "%63[^|]|%39[^|]|%127[^\n]", u, p, pass) == 3 &&
            strcmp(p, phone) == 0) {
            strcpy(username, u); fclose(f); return 1;
        }
    }
    fclose(f); return 0;
}

static int is_online(const char *username) {
    int found = 0;
    pthread_mutex_lock(&clients_lock);
    for (int i = 0; i < client_count; ++i)
        if (clients[i] && clients[i]->logged_in &&
            strcmp(clients[i]->username, username) == 0) found = 1;
    pthread_mutex_unlock(&clients_lock);
    return found;
}

static void timestamp(char *out, size_t size) {
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    strftime(out, size, "%Y-%m-%d_%H:%M:%S", t);
}

static void save_message(const char *kind, const char *room,
                         const char *sender, const char *message) {
    char safe[BUFFER_SIZE], stamp[40];
    snprintf(safe, sizeof(safe), "%s", message);
    clean_field(safe);
    timestamp(stamp, sizeof(stamp));
    FILE *f = fopen(MESSAGE_FILE, "a");
    if (f) {
        fprintf(f, "%s|%s|%s|%s|%s\n", kind, room, sender, stamp, safe);
        fclose(f);
    }
}

static void handle_request(Client *c, char *line) {
    char *cmd = strtok(line, " ");
    if (!cmd) return;

    if (strcmp(cmd, "REGISTER") == 0) {
        char *u = strtok(NULL, " "), *phone = strtok(NULL, " "), *pw = strtok(NULL, " ");
        if (!u || !phone || !pw || !valid_name(u) || strlen(phone) < 7 || strlen(phone) > 19 ||
            strlen(pw) < 4) { send_line(c->socket_fd, "ERR Invalid details. Username/password/phone format check."); return; }
        pthread_mutex_lock(&data_lock);
        if (user_exists(u)) send_line(c->socket_fd, "ERR Username already exists.");
        else if (phone_exists(phone)) send_line(c->socket_fd, "ERR Mobile number already registered.");
        else {
            FILE *f = fopen(USER_FILE, "a");
            if (f) {
                fprintf(f, "%s|%s|%s\n", u, phone, pw);
                fclose(f);
                send_line(c->socket_fd, "OK Account created. You can login.");
            } else {
                send_line(c->socket_fd, "ERR Could not save account.");
            }
        }
        pthread_mutex_unlock(&data_lock);
    } else if (strcmp(cmd, "LOGIN") == 0) {
        char *u = strtok(NULL, " "), *pw = strtok(NULL, " ");
        if (!u || !pw) { send_line(c->socket_fd, "ERR Usage: LOGIN username password"); return; }
        pthread_mutex_lock(&data_lock);
        int ok = check_login(u, pw);
        pthread_mutex_unlock(&data_lock);
        if (!ok) { send_line(c->socket_fd, "ERR Incorrect username or password."); return; }
        if (is_online(u)) { send_line(c->socket_fd, "ERR This account is already logged in."); return; }
        strcpy(c->username, u); c->logged_in = 1;
        send_line(c->socket_fd, "OK Login successful.");
    } else if (!c->logged_in) {
        send_line(c->socket_fd, "ERR Please login first.");
    } else if (strcmp(cmd, "PROFILE") == 0) {
        FILE *f = fopen(USER_FILE, "r");
        char row[512], u[64], phone[40], pw[128], reply[256];
        int found = 0;
        if (f) {
            while (fgets(row, sizeof(row), f))
                if (sscanf(row, "%63[^|]|%39[^|]|%127[^\n]", u, phone, pw) == 3 &&
                    strcmp(u, c->username) == 0) {
                    snprintf(reply, sizeof(reply), "PROFILE %s %s Active Online", u, phone);
                    send_line(c->socket_fd, reply); found = 1; break;
                }
            fclose(f);
        }
        if (!found) send_line(c->socket_fd, "ERR Profile unavailable.");
    } else if (strcmp(cmd, "LIST") == 0) {
        FILE *f = fopen(USER_FILE, "r");
        char row[512], u[64], phone[40], pw[128], reply[256];
        if (f) {
            while (fgets(row, sizeof(row), f))
                if (sscanf(row, "%63[^|]|%39[^|]|%127[^\n]", u, phone, pw) == 3) {
                    snprintf(reply, sizeof(reply), "USER %s %s", u, is_online(u) ? "ONLINE" : "OFFLINE");
                    send_line(c->socket_fd, reply);
                }
            fclose(f);
        }
        send_line(c->socket_fd, "END");
    } else if (strcmp(cmd, "FIND") == 0) {
        char *phone = strtok(NULL, " "), u[64], reply[128];
        if (phone && find_username_by_phone(phone, u)) {
            snprintf(reply, sizeof(reply), "FOUND %s %s", u, is_online(u) ? "ONLINE" : "OFFLINE");
            send_line(c->socket_fd, reply);
        } else send_line(c->socket_fd, "ERR User not found.");
    } else if (strcmp(cmd, "HISTORY") == 0) {
        char *other = strtok(NULL, " ");
        FILE *f = fopen(MESSAGE_FILE, "r");
        char row[BUFFER_SIZE], kind[16], room[128], sender[64], stamp[40], msg[1800], reply[BUFFER_SIZE];
        if (f && other) {
            while (fgets(row, sizeof(row), f)) {
                if (sscanf(row, "%15[^|]|%127[^|]|%63[^|]|%39[^|]|%1799[^\n]", kind, room, sender, stamp, msg) == 5 &&
                    strcmp(kind, "PRIVATE") == 0 &&
                    ((strcmp(room, c->username) == 0 && strcmp(sender, other) == 0) ||
                     (strcmp(room, other) == 0 && strcmp(sender, c->username) == 0))) {
                    snprintf(reply, sizeof(reply), "MSG %s %s %s", stamp, sender, msg);
                    send_line(c->socket_fd, reply);
                }
            }
            fclose(f);
        }
        send_line(c->socket_fd, "END");
    } else if (strcmp(cmd, "SEND") == 0) {
        char *other = strtok(NULL, " ");
        char *msg = strtok(NULL, "");
        if (!other || !msg || !*msg) { send_line(c->socket_fd, "ERR Message cannot be empty."); return; }
        if (!user_exists(other)) { send_line(c->socket_fd, "ERR Recipient not found."); return; }
        save_message("PRIVATE", other, c->username, msg);
        char stamp[40], safe[1500], push[BUFFER_SIZE];
        timestamp(stamp, sizeof(stamp)); snprintf(safe, sizeof(safe), "%s", msg); clean_field(safe);
        snprintf(push, sizeof(push), "PUSH %s %s %s", stamp, c->username, safe);
        push_private(other, stamp, c->username, safe);
        send_line(c->socket_fd, "OK Message sent.");
        (void)push;
    } else if (strcmp(cmd, "GROUPS") == 0) {
        FILE *f = fopen(MEMBER_FILE, "r");
        char row[256], group[64], user[64], reply[128];
        if (f) {
            while (fgets(row, sizeof(row), f))
                if (sscanf(row, "%63[^|]|%63[^\n]", group, user) == 2 &&
                    strcmp(user, c->username) == 0) {
                    snprintf(reply, sizeof(reply), "GROUP %s", group); send_line(c->socket_fd, reply);
                }
            fclose(f);
        }
        send_line(c->socket_fd, "END");
    } else if (strcmp(cmd, "CREATE") == 0) {
        char *g = strtok(NULL, " ");
        if (!g || !valid_name(g)) { send_line(c->socket_fd, "ERR Invalid group name."); return; }
        pthread_mutex_lock(&data_lock);
        if (group_exists(g)) { send_line(c->socket_fd, "ERR Group name already exists."); }
        else {
        FILE *f = fopen(MEMBER_FILE, "a");
        if (f) { fprintf(f, "%s|%s\n", g, c->username); fclose(f); send_line(c->socket_fd, "OK Group created. You are the group owner."); }
        else send_line(c->socket_fd, "ERR Could not create group.");
        }
        pthread_mutex_unlock(&data_lock);
    } else if (strcmp(cmd, "ADD") == 0) {
        char *g = strtok(NULL, " "), *u = strtok(NULL, " ");
        if (!g || !u || !user_exists(u)) { send_line(c->socket_fd, "ERR Group or user not found."); return; }
        pthread_mutex_lock(&data_lock);
        if (!group_exists(g)) send_line(c->socket_fd, "ERR Group does not exist.");
        else if (!is_group_owner(g, c->username)) send_line(c->socket_fd, "ERR Only the group creator can add members.");
        else if (is_group_member(g, u)) send_line(c->socket_fd, "ERR User is already a group member.");
        else {
            FILE *f = fopen(MEMBER_FILE, "a");
            if (f) { fprintf(f, "%s|%s\n", g, u); fclose(f); send_line(c->socket_fd, "OK Member added."); }
            else send_line(c->socket_fd, "ERR Could not add member.");
        }
        pthread_mutex_unlock(&data_lock);
    } else if (strcmp(cmd, "GHISTORY") == 0) {
        char *g = strtok(NULL, " ");
        FILE *f = fopen(MESSAGE_FILE, "r");
        char row[BUFFER_SIZE], kind[16], room[128], sender[64], stamp[40], msg[1800], reply[BUFFER_SIZE];
        if (f && g && is_group_member(g, c->username)) {
            while (fgets(row, sizeof(row), f))
                if (sscanf(row, "%15[^|]|%127[^|]|%63[^|]|%39[^|]|%1799[^\n]", kind, room, sender, stamp, msg) == 5 &&
                    strcmp(kind, "GROUP") == 0 && strcmp(room, g) == 0) {
                    snprintf(reply, sizeof(reply), "MSG %s %s %s", stamp, sender, msg);
                    send_line(c->socket_fd, reply);
                }
            fclose(f);
        }
        send_line(c->socket_fd, "END");
    } else if (strcmp(cmd, "GSEND") == 0) {
        char *g = strtok(NULL, " "), *msg = strtok(NULL, "");
        if (!g || !msg || !*msg) { send_line(c->socket_fd, "ERR Message cannot be empty."); return; }
        if (!is_group_member(g, c->username)) { send_line(c->socket_fd, "ERR You are not a member of this group."); return; }
        save_message("GROUP", g, c->username, msg);
        char stamp[40], safe[BUFFER_SIZE];
        timestamp(stamp, sizeof(stamp)); snprintf(safe, sizeof(safe), "%s", msg); clean_field(safe);
        push_group(g, stamp, c->username, safe);
        send_line(c->socket_fd, "OK Group message sent.");
    } else if (strcmp(cmd, "QUIT") == 0) {
        send_line(c->socket_fd, "OK Bye.");
    } else {
        send_line(c->socket_fd, "ERR Unknown command.");
    }
}

static void *client_thread(void *arg) {
    Client *c = arg;
    char buffer[BUFFER_SIZE], line[BUFFER_SIZE];
    size_t used = 0;
    while (1) {
        char ch;
        ssize_t n = recv(c->socket_fd, &ch, 1, 0);
        if (n <= 0) break;
        if (ch == '\n') {
            line[used] = '\0';
            handle_request(c, line);
            used = 0;
        } else if (used < sizeof(line) - 1 && ch != '\r') line[used++] = ch;
    }
    (void)buffer;
    close(c->socket_fd);
    pthread_mutex_lock(&clients_lock);
    c->logged_in = 0;
    for (int i = 0; i < client_count; ++i)
        if (clients[i] == c) clients[i] = NULL;
    pthread_mutex_unlock(&clients_lock);
    free(c);
    return NULL;
}

int main(int argc, char **argv) {
    int port = argc > 1 ? atoi(argv[1]) : SERVER_PORT;
    mkdir("data", 0755);
    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd < 0) { perror("socket"); return 1; }
    int yes = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    struct sockaddr_in address;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    address.sin_port = htons((unsigned short)port);
    if (bind(server_fd, (struct sockaddr *)&address, sizeof(address)) < 0 ||
        listen(server_fd, 20) < 0) { perror("bind/listen"); close(server_fd); return 1; }
    printf("====================================\n");
    printf("       C CHAT MESSENGER SERVER\n");
    printf("====================================\n");
    printf("Listening on port %d...\n", port);
    while (1) {
        int fd = accept(server_fd, NULL, NULL);
        if (fd < 0) continue;
        Client *c = calloc(1, sizeof(Client));
        if (!c) { close(fd); continue; }
        c->socket_fd = fd;
        pthread_mutex_init(&c->send_lock, NULL);
        pthread_mutex_lock(&clients_lock);
        int slot = -1;
        for (int i = 0; i < 100; ++i) if (!clients[i]) { slot = i; break; }
        if (slot >= 0) { clients[slot] = c; if (slot >= client_count) client_count = slot + 1; }
        pthread_mutex_unlock(&clients_lock);
        if (slot < 0) { send_line(fd, "ERR Server is full."); close(fd); free(c); continue; }
        pthread_t tid;
        pthread_create(&tid, NULL, client_thread, c);
        pthread_detach(tid);
    }
    close(server_fd);
    return 0;
}
