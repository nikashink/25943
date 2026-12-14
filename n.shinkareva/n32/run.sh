set -eu

cd "$(dirname "$0")"

TASK=${PWD##*/}
SOCKET="/tmp/${TASK}_shinkareva.sock"
BLOCKS=${1:-40}
DELAY=${2:-3}

# компилируем программы
make

# запускаем сервер в фоне
./server "$SOCKET" 2 > server.log 2>&1 &
server_pid=$!

# при ошибке останавливаем сервер
trap 'kill "$server_pid" 2>/dev/null || true' EXIT

sleep 1

if ! kill -0 "$server_pid" 2>/dev/null; then
    echo "Server failed to start"
    cat server.log
    exit 1
fi

# одновременно запускаем двух клиентов
./client "$SOCKET" A "$BLOCKS" "$DELAY" > clientA.log &
p1=$!

./client "$SOCKET" B "$BLOCKS" "$DELAY" > clientB.log &
p2=$!

# ожидаем завершения клиентов и сервера
wait "$p1"
wait "$p2"
wait "$server_pid"

trap - EXIT

# сравниваем результаты клиентов
nawk '
$1 == "CLIENT" {
    printf "Клиент %s: %.6f с, %.2f КиБ/с, %s байт\n",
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
        printf "Быстрее всех завершил клиент %s (%.6f с)\n",
               winner, best
        printf "Средняя скорость: %.2f КиБ/с\n",
               sum_speed / total_clients
    }
}' clientA.log clientB.log

printf '\nЧередование блоков клиентов:\n'
head -n 30 server.log