#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <unistd.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/select.h>

#define MAX_CLIENTS 16
#define BUFFER_SIZE 512
#define LINE_SIZE 128

struct Client {
    int fd;
    char line[LINE_SIZE];
    size_t length;
};

// отправляем все байты
static int write_all(int fd, const char *text, size_t length)
{
    size_t sent = 0;
    ssize_t count;

    while (sent < length) {
        count = write(fd, text + sent, length - sent);

        if (count == -1 && errno == EINTR)
            continue;

        if (count <= 0)
            return -1;

        sent += (size_t)count;
    }

    return 0;
}

// преобразуем буквы и собираем строки клиента
static int process_text(struct Client *client,
                        const char *buffer, ssize_t count)
{
    ssize_t i;
    unsigned char ch;

    for (i = 0; i < count; i++) {
        ch = (unsigned char)buffer[i];

        if (client->length >= LINE_SIZE - 1)
            return -1;

        client->line[client->length++] =
            (char)toupper(ch);

        // выводим только законченную строку
        if (ch == '\n') {
            if (write_all(STDOUT_FILENO, client->line,
                          client->length) == -1)
                return -1;

            client->length = 0;
        }
    }

    return 0;
}

// завершаем передачу клиента
static int finish_client(struct Client *client)
{
    // выводим оставшийся текст
    if (client->length > 0) {
        client->line[client->length++] = '\n';

        if (write_all(STDOUT_FILENO, client->line,
                      client->length) == -1)
            return -1;
    }

    // подтверждаем обработку данных
    if (write_all(client->fd, "K", 1) == -1)
        return -1;

    close(client->fd);
    client->fd = -1;
    client->length = 0;

    return 0;
}

int main(int argc, char *argv[])
{
    struct Client clients[MAX_CLIENTS];
    struct sockaddr_un address;
    fd_set read_set;
    char buffer[BUFFER_SIZE];

    int server_fd, fd, expected;
    int accepted = 0, finished = 0;
    int i, slot, max_fd, result = 0;
    ssize_t count;

    // проверяем аргументы
    if (argc != 3 ||
        (expected = atoi(argv[2])) < 1 ||
        expected > MAX_CLIENTS) {
        fprintf(stderr,
                "Usage: %s socket_path client_count\n",
                argv[0]);
        return 1;
    }

    if (strlen(argv[1]) >= sizeof(address.sun_path)) {
        fprintf(stderr, "Socket path is too long\n");
        return 1;
    }

    // подготавливаем места для подключений
    for (i = 0; i < MAX_CLIENTS; i++) {
        clients[i].fd = -1;
        clients[i].length = 0;
    }

    signal(SIGPIPE, SIG_IGN);

    // создаем серверный сокет
    server_fd = socket(AF_UNIX, SOCK_STREAM, 0);

    if (server_fd == -1) {
        perror("socket");
        return 1;
    }

    memset(&address, 0, sizeof(address));
    address.sun_family = AF_UNIX;
    strcpy(address.sun_path, argv[1]);

    unlink(argv[1]);

    // привязываем сокет и начинаем прослушивание
    if (bind(server_fd, (struct sockaddr *)&address,
             sizeof(address)) == -1 ||
        listen(server_fd, MAX_CLIENTS) == -1) {
        perror("bind/listen");
        close(server_fd);
        unlink(argv[1]);
        return 1;
    }

    if (server_fd >= FD_SETSIZE) {
        fprintf(stderr, "Too many descriptors\n");
        close(server_fd);
        unlink(argv[1]);
        return 1;
    }

    // обслуживаем клиентов через select
    while (finished < expected) {
        FD_ZERO(&read_set);
        max_fd = -1;

        // следим за новыми подключениями
        if (accepted < expected) {
            FD_SET(server_fd, &read_set);
            max_fd = server_fd;
        }

        // добавляем сокеты подключенных клиентов
        for (i = 0; i < MAX_CLIENTS; i++) {
            if (clients[i].fd != -1) {
                FD_SET(clients[i].fd, &read_set);

                if (clients[i].fd > max_fd)
                    max_fd = clients[i].fd;
            }
        }

        // ожидаем готовности хотя бы одного сокета
        if (select(max_fd + 1, &read_set,
                   NULL, NULL, NULL) == -1) {
            if (errno == EINTR)
                continue;

            perror("select");
            result = 1;
            break;
        }

        // принимаем новое соединение
        if (accepted < expected &&
            FD_ISSET(server_fd, &read_set)) {
            fd = accept(server_fd, NULL, NULL);

            if (fd != -1) {
                for (slot = 0; slot < MAX_CLIENTS; slot++)
                    if (clients[slot].fd == -1)
                        break;

                if (slot < MAX_CLIENTS && fd < FD_SETSIZE) {
                    clients[slot].fd = fd;
                    clients[slot].length = 0;
                    accepted++;
                } else {
                    close(fd);
                }
            } else if (errno != EINTR) {
                perror("accept");
                result = 1;
                break;
            }
        }

        // читаем данные готовых клиентов
        for (i = 0; i < MAX_CLIENTS; i++) {
            if (clients[i].fd == -1 ||
                !FD_ISSET(clients[i].fd, &read_set))
                continue;

            count = read(clients[i].fd, buffer,
                         sizeof(buffer));

            if (count > 0) {
                if (process_text(&clients[i], buffer,
                                 count) == -1) {
                    fprintf(stderr, "Output error\n");
                    result = 1;
                    break;
                }
            } else if (count == 0) {
                // клиент закрыл передачу
                if (finish_client(&clients[i]) == -1) {
                    perror("finish_client");
                    result = 1;
                    break;
                }

                finished++;
            } else if (errno != EINTR) {
                perror("read");
                result = 1;
                break;
            }
        }

        if (result != 0)
            break;
    }

    // освобождаем ресурсы
    for (i = 0; i < MAX_CLIENTS; i++)
        if (clients[i].fd != -1)
            close(clients[i].fd);

    close(server_fd);
    unlink(argv[1]);

    fprintf(stderr, "Server select: %d clients finished\n",
            finished);

    return result;
}