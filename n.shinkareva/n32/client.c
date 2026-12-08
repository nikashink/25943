#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/time.h>

// отправляем все байты текста
static int send_all(int fd, const char *text, size_t length)
{
    size_t sent = 0;
    ssize_t n;

    while (sent < length) {
        n = write(fd, text + sent, length - sent);

        if (n == -1 && errno == EINTR)
            continue;

        if (n <= 0)
            return -1;

        sent += (size_t)n;
    }

    return 0;
}

int main(int argc, char *argv[])
{
    int fd, lines, i, len;
    struct sockaddr_un address;
    struct timeval start, finish;
    char text[128], reply;
    size_t total = 0;
    ssize_t received;
    double seconds;

    // получаем адрес, номер клиента и количество строк
    if (argc != 4 ||
        (lines = atoi(argv[3])) < 1 ||
        lines > 100000) {
        fprintf(stderr,
                "Usage: %s socket_path client_id line_count\n",
                argv[0]);
        return 1;
    }

    if (strlen(argv[1]) >= sizeof(address.sun_path)) {
        fprintf(stderr, "Socket path is too long\n");
        return 1;
    }

    signal(SIGPIPE, SIG_IGN);

    memset(&address, 0, sizeof(address));
    address.sun_family = AF_UNIX;
    strcpy(address.sun_path, argv[1]);

    // начинаем измерять время
    gettimeofday(&start, NULL);

    // создаем сокет и подключаемся к серверу
    fd = socket(AF_UNIX, SOCK_STREAM, 0);

    if (fd == -1 ||
        connect(fd, (struct sockaddr *)&address,
                sizeof(address)) == -1) {
        perror("socket/connect");

        if (fd != -1)
            close(fd);

        return 1;
    }

    // отправляем текст со строчными и заглавными буквами
    for (i = 0; i < lines; i++) {
        len = snprintf(text, sizeof(text),
                       "client %s: HeLLo SoLaRiS %06d!\n",
                       argv[2], i);

        if (len < 0 ||
            (size_t)len >= sizeof(text) ||
            send_all(fd, text, (size_t)len) == -1) {
            perror("write");
            close(fd);
            return 1;
        }

        total += (size_t)len;
    }

    // сообщаем серверу, что передача закончена
    if (shutdown(fd, SHUT_WR) == -1) {
        perror("shutdown");
        close(fd);
        return 1;
    }

    // ждем подтверждения, что сервер обработал текст
    do {
        received = read(fd, &reply, 1);
    } while (received == -1 && errno == EINTR);

    if (received != 1 || reply != 'K') {
        fprintf(stderr, "Server did not confirm delivery\n");
        close(fd);
        return 1;
    }

    // заканчиваем измерять время
    gettimeofday(&finish, NULL);
    close(fd);

    seconds = (finish.tv_sec - start.tv_sec) +
              (finish.tv_usec - start.tv_usec) / 1000000.0;

    if (seconds <= 0)
        seconds = 0.000001;

    // выводим время, скорость и объем передачи
    printf("CLIENT %s %.6f %.2f %lu\n",
           argv[2], seconds,
           total / 1024.0 / seconds,
           (unsigned long)total);

    return 0;
}