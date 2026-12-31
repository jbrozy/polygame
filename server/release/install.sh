#!/bin/sh
# Installs or updates the server as a systemd service: sudo ./install.sh
set -eu
cd "$(dirname "$0")"
[ "$(id -u)" = 0 ] || { echo "Bitte mit sudo starten: sudo ./install.sh" >&2; exit 1; }
[ "$(uname -m)" = x86_64 ] || { echo "Dieses Paket ist fuer x86_64, hier laeuft $(uname -m)." >&2; exit 1; }
command -v systemctl >/dev/null || { echo "Kein systemd gefunden, siehe LIESMICH.md: Docker oder von Hand." >&2; exit 1; }

install -d /usr/local/bin /usr/local/share/polygame
install -m 755 polygame_server polygame_net_cli /usr/local/bin/
install -m 644 quests.txt /usr/local/share/polygame/
install -m 644 polygame-server.service /etc/systemd/system/
systemctl daemon-reload
systemctl enable polygame-server
systemctl restart polygame-server

for _ in 1 2 3 4 5 6 7 8 9 10; do
    sleep 1
    if polygame_net_cli 127.0.0.1 ping; then
        echo "Der Server laeuft. Von aussen muss noch TCP-Port 7777 offen sein."
        exit 0
    fi
done
echo "Der Server antwortet nicht. Meldungen: journalctl -u polygame-server -e" >&2
exit 1
