#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/un.h>

#define SOCKET_PATH "/tmp/n30_shinkareva.sock"

int main(void)
{
    int server_fd, client_fd;
    int result = 0;
    struct sockaddr_un address;
    char buffer[256];
    ssize_t count;
    ssize_t i;

    // создаем локальный сокет
    server_fd = socket(AF_UNIX, SOCK_STREAM, 0);

    if (server_fd == -1) {
        perror("socket");
        return 1;
    }

    // задаем адрес сокета
    memset(&address, 0, sizeof(address));
    address.sun_family = AF_UNIX;
    strcpy(address.sun_path, SOCKET_PATH);

    // удаляем оставшийся от прошлого запуска сокет
    unlink(SOCKET_PATH);

    // связываем сокет с адресом
    if (bind(server_fd, (struct sockaddr *)&address,
             sizeof(address)) == -1) {
        perror("bind");
        close(server_fd);
        return 1;
    }

    // начинаем прослушивать подключения
    if (listen(server_fd, 1) == -1) {
        perror("listen");
        close(server_fd);
        unlink(SOCKET_PATH);
        return 1;
    }

    printf("Waiting for client...\n");
    fflush(stdout);

    // ожидаем подключения клиента
    client_fd = accept(server_fd, NULL, NULL);

    if (client_fd == -1) {
        perror("accept");
        close(server_fd);
        unlink(SOCKET_PATH);
        return 1;
    }

    printf("Client connected.\n");
    fflush(stdout);

    // принимаем текст от клиента
    for (;;) {
        count = read(client_fd, buffer, sizeof(buffer));

        // клиент закрыл соединение
        if (count == 0) {
            break;
        }

        if (count == -1) {
            if (errno == EINTR) {
                continue;
            }

            perror("read");
            result = 1;
            break;
        }

        // переводим буквы в верхний регистр
        for (i = 0; i < count; i++) {
            buffer[i] = (char)toupper((unsigned char)buffer[i]);
        }

        // выводим полученный текст
        if (fwrite(buffer, 1, (size_t)count, stdout) !=
            (size_t)count || fflush(stdout) == EOF) {
            perror("output");
            result = 1;
            break;
        }
    }

    // закрываем соединение и удаляем сокет
    close(client_fd);
    close(server_fd);
    unlink(SOCKET_PATH);

    return result;
}