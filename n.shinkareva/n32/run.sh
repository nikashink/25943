set -eu

cd "$(dirname "$0")"

TASK=${PWD##*/}
SOCKET="/tmp/${TASK}_shinkareva.sock"
LINES=${1:-5000}

# компилируем сервер и клиент
make

# запускаем сервер в фоне и сохраняем его pid
./server "$SOCKET" 3 > server.log 2>&1 &
server_pid=$!

# при ошибке не оставляем сервер работающим
trap 'kill "$server_pid" 2>/dev/null || true' EXIT

sleep 1

if ! kill -0 "$server_pid" 2>/dev/null; then
    echo "Сервер не запустился"
    cat server.log
    exit 1
fi

# одновременно запускаем трех клиентов
./client "$SOCKET" 1 "$LINES" > client1.log &
p1=$!

./client "$SOCKET" 2 "$LINES" > client2.log &
p2=$!

./client "$SOCKET" 3 "$LINES" > client3.log &
p3=$!

# ожидаем завершения всех процессов
wait "$p1"
wait "$p2"
wait "$p3"
wait "$server_pid"

trap - EXIT

# выводим скорость и определяем самого быстрого клиента
awk '
$1 == "CLIENT" {
    printf "Клиент %s: %.3f с, %.2f КиБ/с, %s байт\n",
           $2, $3, $4, $5

    if (winner == "" || $3 + 0 < best) {
        winner = $2
        best = $3 + 0
    }

    sum_speed += $4
    total_clients++
}

END {
    if (winner != "") {
        printf "Быстрее всех завершил клиент %s (%.3f с)\n",
               winner, best
        printf "Средняя скорость: %.2f КиБ/с\n",
               sum_speed / total_clients
    }
}' client1.log client2.log client3.log

printf '\nПример вывода сервера:\n'
head -n 5 server.log