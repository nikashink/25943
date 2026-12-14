#ifdef __sun
#define __EXTENSIONS__ 1
#else
#define _GNU_SOURCE
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <unistd.h>
#include <signal.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/un.h>

#define MAX_CLIENTS 16
#define BUFFER_SIZE 512
#define LINE_SIZE 128

struct Client {
    int fd;
    char line[LINE_SIZE];
    size_t length;
};

// обработчик сигнала о готовности сокетов
static void handle_sigio(int signal_number)
{
    (void)signal_number;
}

// включаем неблокирующий режим и уведомления SIGIO
static int set_async(int fd)
{
    int flags = fcntl(fd, F_GETFL);

    if (flags == -1 ||
        fcntl(fd, F_SETOWN, (int)getpid()) == -1 ||
        fcntl(fd, F_SETFL,
              flags | O_NONBLOCK | FASYNC) == -1)
        return -1;

    return 0;
}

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

// переводим символы и собираем строки клиента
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

        // выводим только законченный блок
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
    struct sigaction action;
    sigset_t blocked, previous;
    char buffer[BUFFER_SIZE];

    int server_fd, fd, expected;
    int accepted = 0, finished = 0;
    int i, slot, result = 0;
    ssize_t count;

    // проверяем параметры запуска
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

    // подготавливаем места для клиентов
    for (i = 0; i < MAX_CLIENTS; i++) {
        clients[i].fd = -1;
        clients[i].length = 0;
    }

    signal(SIGPIPE, SIG_IGN);

    // блокируем SIGIO во время обработки данных
    sigemptyset(&blocked);
    sigaddset(&blocked, SIGIO);

    if (sigprocmask(SIG_BLOCK, &blocked, &previous) == -1) {
        perror("sigprocmask");
        return 1;
    }

    // устанавливаем обработчик SIGIO
    memset(&action, 0, sizeof(action));
    action.sa_handler = handle_sigio;
    sigemptyset(&action.sa_mask);

    if (sigaction(SIGIO, &action, NULL) == -1) {
        perror("sigaction");
        return 1;
    }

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

    // привязываем сокет и включаем уведомления
    if (bind(server_fd, (struct sockaddr *)&address,
             sizeof(address)) == -1 ||
        listen(server_fd, MAX_CLIENTS) == -1 ||
        set_async(server_fd) == -1) {
        perror("bind/listen/async");
        close(server_fd);
        unlink(argv[1]);
        return 1;
    }

    // обрабатываем события ввода-вывода
    while (finished < expected) {
        // принимаем ожидающие подключения
        if (accepted < expected) {
            for (;;) {
                fd = accept(server_fd, NULL, NULL);

                if (fd == -1) {
                    if (errno == EINTR)
                        continue;

                    if (errno == EAGAIN ||
                        errno == EWOULDBLOCK)
                        break;

                    perror("accept");
                    result = 1;
                    break;
                }

                for (slot = 0; slot < MAX_CLIENTS; slot++)
                    if (clients[slot].fd == -1)
                        break;

                if (slot >= MAX_CLIENTS ||
                    set_async(fd) == -1) {
                    close(fd);
                    fprintf(stderr, "Cannot add client\n");
                    result = 1;
                    break;
                }

                clients[slot].fd = fd;
                clients[slot].length = 0;
                accepted++;

                if (accepted == expected)
                    break;
            }
        }

        if (result != 0)
            break;

        // читаем все доступные данные клиентов
        for (i = 0; i < MAX_CLIENTS; i++) {
            if (clients[i].fd == -1)
                continue;

            for (;;) {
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
                    // клиент закрыл свою сторону соединения
                    if (finish_client(&clients[i]) == -1) {
                        perror("finish_client");
                        result = 1;
                        break;
                    }

                    finished++;
                    break;
                } else if (errno == EINTR) {
                    continue;
                } else if (errno == EAGAIN ||
                           errno == EWOULDBLOCK) {
                    break;
                } else {
                    perror("read");
                    result = 1;
                    break;
                }
            }

            if (result != 0)
                break;
        }

        if (result != 0)
            break;

        // ожидаем SIGIO, а не select или poll
        if (finished < expected)
            sigsuspend(&previous);
    }

    // закрываем соединения и удаляем сокет
    for (i = 0; i < MAX_CLIENTS; i++)
        if (clients[i].fd != -1)
            close(clients[i].fd);

    close(server_fd);
    unlink(argv[1]);

    sigprocmask(SIG_SETMASK, &previous, NULL);

    fprintf(stderr, "Server SIGIO: %d clients finished\n",
            finished);

    return result;
}