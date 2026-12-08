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

static int print_upper(char *text, ssize_t count)
{
    ssize_t i, sent = 0, n;

    // переводим полученные буквы в верхний регистр
    for (i = 0; i < count; i++)
        text[i] = (char)toupper((unsigned char)text[i]);

    // выводим весь обработанный текст
    while (sent < count) {
        n = write(STDOUT_FILENO, text + sent,
                  (size_t)(count - sent));

        if (n == -1 && errno == EINTR)
            continue;

        if (n <= 0)
            return -1;

        sent += n;
    }

    return 0;
}

int main(int argc, char *argv[])
{
    int server_fd, clients[MAX_CLIENTS];
    int expected, finished = 0;
    int i, max_fd, slot, fd, ready, result = 0;
    fd_set read_set;
    struct sockaddr_un address;
    char buffer[BUFFER_SIZE];
    ssize_t count;

    // проверяем адрес сокета и количество клиентов
    if (argc != 3 ||
        (expected = atoi(argv[2])) < 1 ||
        expected > MAX_CLIENTS) {
        fprintf(stderr,
                "Usage: %s socket_path client_count (1-16)\n",
                argv[0]);
        return 1;
    }

    if (strlen(argv[1]) >= sizeof(address.sun_path)) {
        fprintf(stderr, "Socket path is too long\n");
        return 1;
    }

    // отмечаем свободные места для клиентов
    for (i = 0; i < MAX_CLIENTS; i++)
        clients[i] = -1;

    signal(SIGPIPE, SIG_IGN);

    // создаем и настраиваем серверный сокет
    server_fd = socket(AF_UNIX, SOCK_STREAM, 0);

    if (server_fd == -1) {
        perror("socket");
        return 1;
    }

    memset(&address, 0, sizeof(address));
    address.sun_family = AF_UNIX;
    strcpy(address.sun_path, argv[1]);

    unlink(argv[1]);

    if (bind(server_fd, (struct sockaddr *)&address,
             sizeof(address)) == -1 ||
        listen(server_fd, MAX_CLIENTS) == -1) {
        perror("bind/listen");
        close(server_fd);
        unlink(argv[1]);
        return 1;
    }

    // ожидаем завершения нужного числа клиентов
    while (finished < expected) {
        FD_ZERO(&read_set);
        FD_SET(server_fd, &read_set);
        max_fd = server_fd;

        // добавляем подключенных клиентов в набор
        for (i = 0; i < MAX_CLIENTS; i++) {
            if (clients[i] != -1) {
                FD_SET(clients[i], &read_set);

                if (clients[i] > max_fd)
                    max_fd = clients[i];
            }
        }

        // ждем готовности хотя бы одного сокета
        ready = select(max_fd + 1, &read_set,
                       NULL, NULL, NULL);

        if (ready == -1) {
            if (errno == EINTR)
                continue;

            perror("select");
            result = 1;
            break;
        }

        // принимаем новое подключение
        if (FD_ISSET(server_fd, &read_set)) {
            fd = accept(server_fd, NULL, NULL);

            if (fd != -1) {
                for (slot = 0; slot < MAX_CLIENTS; slot++)
                    if (clients[slot] == -1)
                        break;

                if (slot < MAX_CLIENTS && fd < FD_SETSIZE)
                    clients[slot] = fd;
                else
                    close(fd);
            } else if (errno != EINTR) {
                perror("accept");
                result = 1;
                break;
            }
        }

        // читаем данные всех готовых клиентов
        for (i = 0; i < MAX_CLIENTS; i++) {
            if (clients[i] == -1 ||
                !FD_ISSET(clients[i], &read_set))
                continue;

            count = read(clients[i], buffer, sizeof(buffer));

            if (count > 0) {
                if (print_upper(buffer, count) == -1) {
                    perror("write stdout");
                    result = 1;
                    break;
                }
            } else if (count == 0) {
                // подтверждаем обработку данных клиенту
                if (write(clients[i], "K", 1) != 1)
                    perror("write ack");

                close(clients[i]);
                clients[i] = -1;
                finished++;
            } else if (errno != EINTR) {
                perror("read");
                close(clients[i]);
                clients[i] = -1;
                result = 1;
                break;
            }
        }

        if (result != 0)
            break;
    }

    // закрываем сокеты и удаляем их адрес
    for (i = 0; i < MAX_CLIENTS; i++)
        if (clients[i] != -1)
            close(clients[i]);

    close(server_fd);
    unlink(argv[1]);

    fprintf(stderr, "Server select: %d clients finished\n",
            finished);

    return result;
}