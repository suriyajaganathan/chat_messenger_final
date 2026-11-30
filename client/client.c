#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <time.h>
#include "../shared/protocol.h"

#define GREEN "\033[1;32m"
#define CYAN "\033[1;36m"
#define YELLOW "\033[1;33m"
#define RED "\033[1;31m"
#define RESET "\033[0m"
#define CLEAR "\033[2J\033[H"

static int sock = -1;
static char username[64];

static void read_line(char *out, size_t size, const char *prompt) {
    printf("%s", prompt); fflush(stdout);
    if (!fgets(out, size, stdin)) { out[0] = '\0'; return; }
    out[strcspn(out, "\r\n")] = '\0';
}

static int send_command(const char *command) {
    char line[BUFFER_SIZE];
    snprintf(line, sizeof(line), "%s\n", command);
    return send(sock, line, strlen(line), 0) >= 0;
}

static int receive_line(char *out, size_t size) {
    size_t used = 0;
    while (used + 1 < size) {
        char ch;
        ssize_t n = recv(sock, &ch, 1, 0);
        if (n <= 0) return 0;
        if (ch == '\n') break;
        if (ch != '\r') out[used++] = ch;
    }
    out[used] = '\0';
    return 1;
}

static void wait_enter(void) {
    char temp[8];
    read_line(temp, sizeof(temp), "\nPress Enter to continue...");
}

static void print_header(const char *title) {
    printf(CLEAR CYAN "============================================\n");
    printf("             C CHAT MESSENGER\n");
    printf("============================================\n" RESET);
    printf(YELLOW "%s\n\n" RESET, title);
}

static int connect_server(void) {
    char ip[64], port_text[16];
    read_line(ip, sizeof(ip), "Server IP [127.0.0.1]: ");
    if (!*ip) strcpy(ip, "127.0.0.1");
    read_line(port_text, sizeof(port_text), "Port [5050]: ");
    int port = *port_text ? atoi(port_text) : SERVER_PORT;
    sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) return 0;
    struct sockaddr_in server;
    memset(&server, 0, sizeof(server));
    server.sin_family = AF_INET;
    server.sin_port = htons((unsigned short)port);
    if (inet_pton(AF_INET, ip, &server.sin_addr) != 1 ||
        connect(sock, (struct sockaddr *)&server, sizeof(server)) < 0) {
        perror("Connection failed"); close(sock); sock = -1; return 0;
    }
    return 1;
}

static void show_simple_response(const char *command) {
    char reply[BUFFER_SIZE];
    send_command(command);
    if (receive_line(reply, sizeof(reply))) {
        if (strncmp(reply, "OK", 2) == 0) printf(GREEN "%s\n" RESET, reply);
        else printf(RED "%s\n" RESET, reply);
    }
}

static int login_screen(void) {
    char u[64], pw[128], command[BUFFER_SIZE], reply[BUFFER_SIZE];
    print_header("LOGIN");
    read_line(u, sizeof(u), "Username: ");
    read_line(pw, sizeof(pw), "Password: ");
    snprintf(command, sizeof(command), "LOGIN %s %s", u, pw);
    send_command(command);
    if (!receive_line(reply, sizeof(reply))) return 0;
    if (strncmp(reply, "OK", 2) == 0) {
        strcpy(username, u);
        printf(GREEN "\n%s\n" RESET, reply);
        return 1;
    }
    printf(RED "\n%s\n" RESET, reply);
    wait_enter();
    return 0;
}

static void register_screen(void) {
    char u[64], phone[40], pw[128], confirm[128], command[BUFFER_SIZE];
    print_header("CREATE ACCOUNT");
    read_line(u, sizeof(u), "Username (letters, numbers, _ or -): ");
    read_line(phone, sizeof(phone), "Mobile number: ");
    read_line(pw, sizeof(pw), "Password (minimum 4 characters): ");
    read_line(confirm, sizeof(confirm), "Confirm password: ");
    if (strcmp(pw, confirm) != 0) { printf(RED "\nPasswords do not match.\n" RESET); wait_enter(); return; }
    snprintf(command, sizeof(command), "REGISTER %s %s %s", u, phone, pw);
    show_simple_response(command);
    wait_enter();
}

static void show_users(void) {
    char reply[BUFFER_SIZE];
    print_header("REGISTERED USERS");
    send_command("LIST");
    while (receive_line(reply, sizeof(reply)) && strcmp(reply, "END") != 0) {
        if (strncmp(reply, "USER ", 5) == 0) {
            char *u = reply + 5, *status = strchr(u, ' ');
            if (status) {
                *status++ = '\0';
                printf("  %-20s %s%s%s\n", u,
                    strcmp(status, "ONLINE") == 0 ? GREEN : YELLOW, status, RESET);
            }
        }
    }
    wait_enter();
}

static void show_profile(void) {
    char reply[BUFFER_SIZE], command[128];
    snprintf(command, sizeof(command), "PROFILE");
    print_header("MY PROFILE");
    send_command(command);
    if (receive_line(reply, sizeof(reply))) {
        char u[64], phone[40], account[32], connection[32];
        if (sscanf(reply, "PROFILE %63s %39s %31s %31s", u, phone, account, connection) == 4) {
            printf("Username       : %s\n", u);
            printf("Mobile Number  : %s\n", phone);
            printf("Account Status : %s\n", account);
            printf("Connection     : %s\n", connection);
        } else printf("%s\n", reply);
    }
    wait_enter();
}

static void print_messages(const char *command) {
    char reply[BUFFER_SIZE];
    send_command(command);
    while (receive_line(reply, sizeof(reply)) && strcmp(reply, "END") != 0) {
        if (strncmp(reply, "MSG ", 4) == 0) {
            char *stamp = reply + 4;
            char *sender = strchr(stamp, ' ');
            if (!sender) continue;
            *sender++ = '\0';
            char *message = strchr(sender, ' ');
            if (!message) continue;
            *message++ = '\0';
            printf(YELLOW "[%s] " RESET "%s: %s\n", stamp,
                   strcmp(sender, username) == 0 ? "You" : sender, message);
        } else {
            printf("%s\n", reply);
        }
    }
}


static void live_chat_loop(const char *mode, const char *target) {
    char input[1500], command[BUFFER_SIZE], incoming[BUFFER_SIZE];
    printf(CYAN "\nLive chat is open. Type /back to return.\n" RESET);
    while (1) {
        fd_set read_set;
        FD_ZERO(&read_set);
        FD_SET(STDIN_FILENO, &read_set);
        FD_SET(sock, &read_set);
        int max_fd = sock > STDIN_FILENO ? sock : STDIN_FILENO;
        int ready = select(max_fd + 1, &read_set, NULL, NULL, NULL);
        if (ready < 0) continue;

        if (FD_ISSET(sock, &read_set)) {
            if (!receive_line(incoming, sizeof(incoming))) {
                printf(RED "\nDisconnected from server.\n" RESET);
                return;
            }
            if (strncmp(incoming, "PUSH ", 5) == 0) {
                char *stamp = incoming + 5;
                char *sender = strchr(stamp, ' ');
                if (sender) {
                    *sender++ = '\0';
                    char *message = strchr(sender, ' ');
                    if (message) {
                        *message++ = '\0';
                        printf("\n" YELLOW "[%s] " RESET "%s: %s\n",
                               stamp, sender, message);
                        printf(CYAN "Message: " RESET);
                        fflush(stdout);
                    }
                }
            } else if (strncmp(incoming, "ERR ", 4) == 0) {
                printf(RED "\n%s\n" RESET, incoming);
                printf(CYAN "Message: " RESET);
                fflush(stdout);
            }
        }

        if (FD_ISSET(STDIN_FILENO, &read_set)) {
            if (!fgets(input, sizeof(input), stdin)) return;
            input[strcspn(input, "\r\n")] = '\0';
            if (strcmp(input, "/back") == 0) return;
            if (!*input) {
                printf(CYAN "Message: " RESET);
                fflush(stdout);
                continue;
            }
            if (strcmp(mode, "PRIVATE") == 0)
                snprintf(command, sizeof(command), "SEND %s %s", target, input);
            else
                snprintf(command, sizeof(command), "GSEND %s %s", target, input);
            send_command(command);
            printf(GREEN "[You] %s\n" RESET, input);
            printf(CYAN "Message: " RESET);
            fflush(stdout);
        }
    }
}

static void private_chat(void) {
    char phone[40], command[BUFFER_SIZE], reply[BUFFER_SIZE], other[64];
    print_header("FIND USER / PRIVATE CHAT");
    read_line(phone, sizeof(phone), "Enter mobile number: ");
    snprintf(command, sizeof(command), "FIND %s", phone);
    send_command(command);
    if (!receive_line(reply, sizeof(reply))) return;
    if (strncmp(reply, "FOUND ", 6) != 0) { printf(RED "%s\n" RESET, reply); wait_enter(); return; }
    char status[20];
    if (sscanf(reply, "FOUND %63s %19s", other, status) != 2) return;
    printf(GREEN "\nUser found: %s (%s)\n" RESET, other, status);
    printf("\nPrevious conversation:\n");
    snprintf(command, sizeof(command), "HISTORY %s", other);
    print_messages(command);
    live_chat_loop("PRIVATE", other);
}

static int fetch_groups(char groups[][64], int max_groups) {
    char reply[BUFFER_SIZE];
    int count = 0;
    send_command("GROUPS");
    while (receive_line(reply, sizeof(reply)) && strcmp(reply, "END") != 0) {
        if (strncmp(reply, "GROUP ", 6) == 0 && count < max_groups) {
            snprintf(groups[count], 64, "%s", reply + 6);
            count++;
        }
    }
    return count;
}

static void list_groups(void) {
    char groups[100][64];
    print_header("MY GROUPS");
    int count = fetch_groups(groups, 100);
    if (count == 0) {
        printf(YELLOW "You haven't joined any groups yet.\n" RESET);
    } else {
        for (int i = 0; i < count; ++i)
            printf("  %2d. %s\n", i + 1, groups[i]);
    }
    wait_enter();
}

static void create_group(void) {
    char group[64], command[BUFFER_SIZE];
    print_header("CREATE GROUP");
    read_line(group, sizeof(group), "Group name: ");
    snprintf(command, sizeof(command), "CREATE %s", group);
    show_simple_response(command);
    wait_enter();
}

static void add_member(void) {
    char group[64], phone[40], command[BUFFER_SIZE], reply[BUFFER_SIZE];
    char user[64], status[20];
    print_header("ADD GROUP MEMBER");
    read_line(group, sizeof(group), "Group name: ");
    read_line(phone, sizeof(phone), "Member mobile number: ");

    snprintf(command, sizeof(command), "FIND %s", phone);
    send_command(command);
    if (!receive_line(reply, sizeof(reply))) return;
    if (sscanf(reply, "FOUND %63s %19s", user, status) != 2) {
        printf(RED "%s\n" RESET, reply);
        wait_enter();
        return;
    }

    printf("\n" CYAN "USER DETAILS\n" RESET);
    printf("Username      : %s\n", user);
    printf("Connection    : %s\n", status);
    printf("Group         : %s\n", group);

    snprintf(command, sizeof(command), "ADD %s %s", group, user);
    send_command(command);
    if (receive_line(reply, sizeof(reply))) {
        if (strncmp(reply, "OK", 2) == 0)
            printf(GREEN "\n%s is added to group '%s' successfully.\n" RESET, user, group);
        else
            printf(RED "\n%s\n" RESET, reply);
    }
    wait_enter();
}

static void group_chat(void) {
    char groups[100][64], choice[16], command[BUFFER_SIZE];
    print_header("OPEN GROUP CHAT");
    int count = fetch_groups(groups, 100);
    if (count == 0) {
        printf(YELLOW "No groups available. Create a group or ask a group owner to add you.\n" RESET);
        wait_enter();
        return;
    }

    printf("Your groups:\n\n");
    for (int i = 0; i < count; ++i)
        printf("  %2d. %s\n", i + 1, groups[i]);

    read_line(choice, sizeof(choice), "\nSelect group number: ");
    int selected = atoi(choice);
    if (selected < 1 || selected > count) {
        printf(RED "Invalid group selection.\n" RESET);
        wait_enter();
        return;
    }

    const char *group = groups[selected - 1];
    printf(GREEN "\nOpening group: %s\n" RESET, group);
    printf("\nPrevious group messages:\n");
    snprintf(command, sizeof(command), "GHISTORY %s", group);
    print_messages(command);
    live_chat_loop("GROUP", group);
}

static void dashboard(void) {
    char choice[16];
    while (1) {
        print_header("MAIN DASHBOARD");
        printf("Logged in as: %s\n\n", username);
        printf("  1. Recent Chats (basic history access)\n");
        printf("  2. View All Users\n");
        printf("  3. Online Users (shown in user list)\n");
        printf("  4. Find User / Start Private Chat\n");
        printf("  5. View My Groups\n");
        printf("  6. Create New Group\n");
        printf("  7. Add Group Member\n");
        printf("  8. Open Group Chat\n");
        printf("  9. My Profile\n");
        printf(" 10. Logout\n\n");
        read_line(choice, sizeof(choice), "Enter choice: ");
        if (strcmp(choice, "1") == 0) private_chat();
        else if (strcmp(choice, "2") == 0 || strcmp(choice, "3") == 0) show_users();
        else if (strcmp(choice, "4") == 0) private_chat();
        else if (strcmp(choice, "5") == 0) list_groups();
        else if (strcmp(choice, "6") == 0) create_group();
        else if (strcmp(choice, "7") == 0) add_member();
        else if (strcmp(choice, "8") == 0) group_chat();
        else if (strcmp(choice, "9") == 0) show_profile();
        else if (strcmp(choice, "10") == 0) { send_command("QUIT"); break; }
    }
}

int main(void) {
    char choice[16];
    print_header("CONNECT TO SERVER");
    if (!connect_server()) {
        printf(RED "Could not connect. Start the server first.\n" RESET);
        return 1;
    }
    while (1) {
        print_header("WELCOME");
        printf("  1. Login\n");
        printf("  2. Create New Account\n");
        printf("  3. Exit\n\n");
        read_line(choice, sizeof(choice), "Enter choice: ");
        if (strcmp(choice, "1") == 0) {
            if (login_screen()) dashboard();
        } else if (strcmp(choice, "2") == 0) register_screen();
        else if (strcmp(choice, "3") == 0) break;
    }
    close(sock);
    printf(GREEN "\nThank you for using C Chat Messenger!\n" RESET);
    return 0;
}
