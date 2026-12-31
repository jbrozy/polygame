#!/bin/sh
# Laeuft auf dem Server, gestartet von upload.cmd. Installiert oder aktualisiert Spielserver und
# Webseite und startet beide:  sh upload_remote.sh SERVER-PAKET WEB-PAKET WEB-PORT
set -eu

game=$1 web=$2 port=$3
cd "$(dirname "$0")"
fail() { echo "FEHLER: $*" >&2; exit 1; }
as_root() { if [ "$(id -u)" = 0 ]; then "$@"; else sudo "$@"; fi; }
has() { command -v "$1" >/dev/null 2>&1; }
answers() { if has curl; then curl -fsS -o /dev/null "$1"; else wget -S --max-redirect=0 -O /dev/null "$1" 2>&1 | grep -q 'HTTP/'; fi; }

case $port in ''|*[!0-9]*) fail "Das ist kein Port: $port" ;; esac

echo
echo "== Spielserver ($game)"
tar xzf "$game"
game_dir=${game%.tar.gz}
if has docker && as_root docker ps -q --filter label=com.docker.compose.service=polygame | grep -q .; then
    as_root docker compose -f "$game_dir/docker/compose.yaml" up -d --build
    tries=0
    until "$game_dir/polygame_net_cli" --quests "$game_dir/quests.txt" 127.0.0.1 ping; do
        tries=$((tries + 1))
        [ $tries -lt 10 ] || fail "Der Spielserver antwortet nicht."
        sleep 1
    done
else
    as_root sh "$game_dir/install.sh"
fi

echo
echo "== Webseite ($web)"
if has unzip; then unzip -qo "$web"
elif has python3; then python3 -m zipfile -e "$web" .
else fail "Zum Auspacken fehlt unzip: apt install unzip"
fi
web_dir=$PWD/${web%.zip}
chmod -R a+rX "$web_dir"

container=
if has docker; then
    container=$(as_root docker ps -aq --filter label=com.docker.compose.project=polygame-web | head -n 1)
fi
port_taken() { as_root ss -ltnH "sport = :$port" | grep -q .; }
need_free_port() {
    if port_taken; then fail "Port $port ist schon belegt. Die Webseite wurde nicht gestartet, der Spielserver laeuft."; fi
}
caddyfile=/etc/caddy/Caddyfile
site_block() { sed -n "s/^spiel\.example\.de {/:$port {/; /^:$port {/,/^}/p" "$web_dir/Caddyfile"; }
only_ours() {   # von einer frueheren Fassung dieses Skripts, mit anderem Port
    head -n 1 "$caddyfile" 2>/dev/null | grep -q '^# Caddy: liefert das Spiel aus' && [ "$(grep -c '^[^# 	}].*{' "$caddyfile")" = 1 ]
}

# config.js der letzten Installation gilt weiter.
if [ -n "$container" ] || { [ ! -d /var/www/polygame ] && has docker && as_root docker compose version >/dev/null 2>&1; }; then
    if [ -n "$container" ]; then
        old=$(as_root docker inspect -f '{{index .Config.Labels "com.docker.compose.project.working_dir"}}' "$container")
        if [ "$old" != "$web_dir" ] && as_root test -f "$old/polygame/config.js"; then
            as_root cp "$old/polygame/config.js" "$web_dir/polygame/config.js"
        fi
        as_root docker rm -f "$container" >/dev/null
    fi
    need_free_port
    echo "SITE=:$port" | as_root tee "$web_dir/.env" >/dev/null
    (cd "$web_dir" && as_root docker compose up -d --force-recreate)
else
    if [ -f /var/www/polygame/config.js ]; then as_root cp /var/www/polygame/config.js "$web_dir/polygame/"; fi
    as_root mkdir -p /var/www/polygame
    as_root cp -r "$web_dir/polygame/." /var/www/polygame/
    if ! grep -q "^:$port {" "$caddyfile" 2>/dev/null; then
        need_free_port
        if only_ours; then
            site_block | as_root tee "$caddyfile" >/dev/null
        elif [ ! -e "$caddyfile" ]; then
            has apt-get || fail "Weder Docker noch apt gefunden, siehe $web_dir/LIESMICH.md. Der Spielserver laeuft."
            as_root apt-get update
            as_root env DEBIAN_FRONTEND=noninteractive apt-get install -y caddy
            site_block | as_root tee "$caddyfile" >/dev/null
        else
            # Caddy bedient hier schon etwas: Polygame kommt dazu, der Rest bleibt.
            as_root cp "$caddyfile" "$caddyfile.vor-polygame"
            { echo; site_block; } | as_root tee -a "$caddyfile" >/dev/null
        fi
        as_root systemctl enable caddy
        as_root systemctl restart caddy
    fi
fi

tries=0
until answers "http://127.0.0.1:$port/" 2>/dev/null; do
    tries=$((tries + 1))
    [ $tries -lt 20 ] || fail "Die Webseite antwortet nicht. Der Spielserver laeuft."
    sleep 1
done

echo
echo "Beides laeuft. Von aussen muessen die Ports 7777 und $port (TCP) offen sein."
if has ufw && as_root ufw status | grep -q '^Status: active'; then
    echo "Die Firewall ufw ist an. Falls noch nicht geschehen:  ufw allow 7777,$port/tcp"
fi
