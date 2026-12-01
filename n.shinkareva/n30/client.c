#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <termios.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/un.h>

#define SOCKET_PATH "/tmp/n30_shinkareva.sock"
#define BUFFER_SIZE 256

static struct termios old_settings;
static int terminal_changed = 0;
static volatile sig_atomic_t stop_requested = 0;

// восстанавливаем настройки терминала
static void restore_terminal(void)
{
    if (terminal_changed) {
        tcsetattr(STDIN_FILENO, TCSANOW, &old_settings);
        terminal_changed = 0;
    }
}

// обрабатываем завершение программы по сигналу
static void handle_signal(int signal_number)
{
    (void)signal_number;
    stop_requested = 1;
}

// отправляем все байты строки серверу
static int send_text(int fd, const char *text, size_t length)
{
    size_t sent = 0;
    ssize_t count;

    while (sent < length) {
        count = write(fd, text + sent, length - sent);

        if (count == -1) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }

        if (count == 0) {
            return -1;
        }

        sent += (size_t)count;
    }

    return 0;
}

int main(void)
{
    int client_fd;
    int result = 0;
    int escape_state = 0;
    struct sockaddr_un address;
    struct termios settings;
    struct sigaction action;
    char text[BUFFER_SIZE];
    size_t length = 0;
    unsigned char ch;
    ssize_t count;

    // создаем сокет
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

    // проверяем, что ввод идет из терминала
    if (tcgetattr(STDIN_FILENO, &old_settings) == -1) {
        perror("tcgetattr");
        close(client_fd);
        return 1;
    }

    // отключаем стандартный вывод и построчный ввод
    settings = old_settings;
    settings.c_lflag &= ~(ICANON | ECHO);
    settings.c_cc[VMIN] = 1;
    settings.c_cc[VTIME] = 0;

    // настраиваем безопасное завершение по сигналам
    memset(&action, 0, sizeof(action));
    action.sa_handler = handle_signal;
    sigemptyset(&action.sa_mask);

    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
    signal(SIGPIPE, SIG_IGN);

    if (tcsetattr(STDIN_FILENO, TCSANOW, &settings) == -1) {
        perror("tcsetattr");
        close(client_fd);
        return 1;
    }

    terminal_changed = 1;

    printf("Connected. Enter text (Ctrl+D to exit):\n");
    fflush(stdout);

    // читаем символы по одному
    while (!stop_requested) {
        count = read(STDIN_FILENO, &ch, 1);

        if (count == -1) {
            if (errno == EINTR) {
                continue;
            }

            perror("read");
            result = 1;
            break;
        }

        if (count == 0) {
            break;
        }

        // пропускаем последовательности клавиш со стрелками
        if (escape_state == 1) {
            escape_state = (ch == '[' || ch == 'O') ? 2 : 0;
            continue;
        }

        if (escape_state == 2) {
            if (ch >= 0x40 && ch <= 0x7e) {
                escape_state = 0;
            }
            continue;
        }

        // начало управляющей последовательности
        if (ch == 27) {
            escape_state = 1;
            continue;
        }

        // ctrl+d завершает ввод на пустой строке
        if (ch == 4) {
            if (length == 0) {
                break;
            }
            continue;
        }

        // backspace удаляет последний символ
        if (ch == 127 || ch == 8) {
            if (length > 0) {
                length--;
                write(STDOUT_FILENO, "\b \b", 3);
            }
            continue;
        }

        // enter отправляет строку серверу
        if (ch == '\n' || ch == '\r') {
            if (send_text(client_fd, text, length) == -1 ||
                send_text(client_fd, "\n", 1) == -1) {
                perror("write");
                result = 1;
                break;
            }

            length = 0;
            write(STDOUT_FILENO, "\n", 1);
            continue;
        }

        // добавляем только обычные печатные символы
        if (ch >= 32 && ch <= 126 &&
            length < BUFFER_SIZE - 1) {
            text[length++] = (char)ch;
            write(STDOUT_FILENO, &ch, 1);
        }
    }

    // возвращаем терминалу первоначальные настройки
    restore_terminal();

    // закрываем соединение с сервером
    close(client_fd);

    return result;
}
