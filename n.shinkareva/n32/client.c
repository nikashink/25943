#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/time.h>

// передаем все данные по сокету
static int send_all(int fd, const char *text, size_t length)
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

int main(int argc, char *argv[])
{
    int fd, blocks, delay_ms, i, j;
    char letter, small_letter;
    char text[80], reply;
    size_t length, total = 0;
    ssize_t received;
    struct sockaddr_un address;
    struct timeval start, finish;
    struct timespec pause_time;
    double seconds;

    // получаем параметры клиента
    if (argc != 5) {
        fprintf(stderr,
                "Usage: %s socket_path A|B blocks delay_ms\n",
                argv[0]);
        return 1;
    }

    letter = argv[2][0];
    blocks = atoi(argv[3]);
    delay_ms = atoi(argv[4]);

    if (strlen(argv[2]) != 1 ||
        (letter != 'A' && letter != 'B') ||
        blocks < 1 || blocks > 100000 ||
        delay_ms < 0 || delay_ms > 1000) {
        fprintf(stderr, "Invalid arguments\n");
        return 1;
    }

    if (strlen(argv[1]) >= sizeof(address.sun_path)) {
        fprintf(stderr, "Socket path is too long\n");
        return 1;
    }

    small_letter = letter == 'A' ? 'a' : 'b';

    signal(SIGPIPE, SIG_IGN);

    // создаем сокет
    fd = socket(AF_UNIX, SOCK_STREAM, 0);

    if (fd == -1) {
        perror("socket");
        return 1;
    }

    memset(&address, 0, sizeof(address));
    address.sun_family = AF_UNIX;
    strcpy(address.sun_path, argv[1]);

    // начинаем измерение времени
    gettimeofday(&start, NULL);

    // подключаемся к серверу
    if (connect(fd, (struct sockaddr *)&address,
                sizeof(address)) == -1) {
        perror("connect");
        close(fd);
        return 1;
    }

    // передаем блоки разной длины
    for (i = 0; i < blocks; i++) {
        length = 3 + (size_t)((i * 17 +
                  (letter == 'B' ? 9 : 0)) % 58);

        // чередуем строчные и заглавные буквы
        for (j = 0; j < (int)length; j++) {
            text[j] = j % 2 == 0 ? small_letter : letter;
        }

        // каждый блок заканчиваем новой строкой
        text[length] = '\n';

        if (send_all(fd, text, length + 1) == -1) {
            perror("write");
            close(fd);
            return 1;
        }

        total += length + 1;

        // пауза делает чередование клиентов заметнее
        if (delay_ms > 0) {
            pause_time.tv_sec = delay_ms / 1000;
            pause_time.tv_nsec =
                (delay_ms % 1000) * 1000000L;

            while (nanosleep(&pause_time, &pause_time) == -1 &&
                   errno == EINTR) {
            }
        }
    }

    // завершаем отправку данных
    if (shutdown(fd, SHUT_WR) == -1) {
        perror("shutdown");
        close(fd);
        return 1;
    }

    // ждем подтверждения от сервера
    do {
        received = read(fd, &reply, 1);
    } while (received == -1 && errno == EINTR);

    if (received != 1 || reply != 'K') {
        fprintf(stderr, "No server confirmation\n");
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
    printf("CLIENT %c %.6f %.2f %lu\n",
           letter, seconds,
           total / 1024.0 / seconds,
           (unsigned long)total);

    return 0;
}