#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/un.h>

#define SOCKET_PATH "/tmp/n30_shinkareva.sock"

int main(void)
{
    int client_fd;
    struct sockaddr_un address;
    char text[256];
    size_t length, sent;
    ssize_t count;

    // создаем сокет для подключения к серверу
    client_fd = socket(AF_UNIX, SOCK_STREAM, 0);

    if (client_fd == -1) {
        perror("socket");
        return 1;
    }

    // указываем адрес сервера
    memset(&address, 0, sizeof(address));
    address.sun_family = AF_UNIX;
    strcpy(address.sun_path, SOCKET_PATH);

    // подключаемся к серверу
    if (connect(client_fd, (struct sockaddr *)&address,
                sizeof(address)) == -1) {
        perror("connect");
        close(client_fd);
        return 1;
    }

    printf("Connected. Enter text (Ctrl+D to exit):\n");

    // читаем строки с клавиатуры
    while (fgets(text, sizeof(text), stdin) != NULL) {
        length = strlen(text);
        sent = 0;

        // передаем всю строку серверу
        while (sent < length) {
            count = write(client_fd, text + sent, length - sent);

            if (count == -1) {
                if (errno == EINTR) {
                    continue;
                }

                perror("write");
                close(client_fd);
                return 1;
            }

            if (count == 0) {
                fprintf(stderr, "write failed\n");
                close(client_fd);
                return 1;
            }

            sent += (size_t)count;
        }
    }

    if (ferror(stdin)) {
        perror("input");
        close(client_fd);
        return 1;
    }

    // закрываем соединение после окончания ввода
    close(client_fd);

    return 0;
}