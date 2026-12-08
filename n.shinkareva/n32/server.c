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

// обработчик сигнала нужен для пробуждения программы
static void on_sigio(int signal_number)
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

static int print_upper(char *text, ssize_t count)
{
    ssize_t i, sent = 0, n;

    // преобразуем все полученные символы
    for (i = 0; i < count; i++)
        text[i] = (char)toupper((unsigned char)text[i]);

    // выводим обработанный текст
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
    int i, slot, fd, result = 0;
    struct sockaddr_un address;
    struct sigaction action;
    sigset_t blocked, previous;
    char buffer[BUFFER_SIZE];
    ssize_t count;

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

    for (i = 0; i < MAX_CLIENTS; i++)
        clients[i] = -1;

    signal(SIGPIPE, SIG_IGN);

    // блокируем SIGIO на время обработки данных
    sigemptyset(&blocked);
    sigaddset(&blocked, SIGIO);

    if (sigprocmask(SIG_BLOCK, &blocked, &previous) == -1) {
        perror("sigprocmask");
        return 1;
    }

    // устанавливаем обработчик SIGIO
    memset(&action, 0, sizeof(action));
    action.sa_handler = on_sigio;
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

    if (bind(server_fd, (struct sockaddr *)&address,
             sizeof(address)) == -1 ||
        listen(server_fd, MAX_CLIENTS) == -1 ||
        set_async(server_fd) == -1) {
        perror("bind/listen/async");
        close(server_fd);
        unlink(argv[1]);
        return 1;
    }

    while (finished < expected) {
        // принимаем ожидающие подключения
        for (;;) {
            fd = accept(server_fd, NULL, NULL);

            if (fd == -1) {
                if (errno == EINTR)
                    continue;

                if (errno == EAGAIN || errno == EWOULDBLOCK)
                    break;

                perror("accept");
                result = 1;
                break;
            }

            for (slot = 0; slot < MAX_CLIENTS; slot++)
                if (clients[slot] == -1)
                    break;

            if (slot >= MAX_CLIENTS || set_async(fd) == -1) {
                close(fd);

                if (slot < MAX_CLIENTS)
                    perror("set_async");
            } else {
                clients[slot] = fd;
            }
        }

        if (result != 0)
            break;

        // читаем данные из всех доступных сокетов
        for (i = 0; i < MAX_CLIENTS; i++) {
            if (clients[i] == -1)
                continue;

            for (;;) {
                count = read(clients[i], buffer, sizeof(buffer));

                if (count > 0) {
                    if (print_upper(buffer, count) == -1) {
                        perror("write stdout");
                        result = 1;
                        break;
                    }
                } else if (count == 0) {
                    // подтверждаем получение всего текста
                    if (write(clients[i], "K", 1) != 1)
                        perror("write ack");

                    close(clients[i]);
                    clients[i] = -1;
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

        // ожидаем сигнал вместо select или poll
        if (finished < expected)
            sigsuspend(&previous);
    }

    // закрываем соединения и удаляем сокет
    for (i = 0; i < MAX_CLIENTS; i++)
        if (clients[i] != -1)
            close(clients[i]);

    close(server_fd);
    unlink(argv[1]);

    sigprocmask(SIG_SETMASK, &previous, NULL);

    fprintf(stderr, "Server SIGIO: %d clients finished\n",
            finished);

    return result;
}