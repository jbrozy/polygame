# Polygame-Server

Fertig gebaut für Linux auf x86_64. Es muss nichts kompiliert oder dazu installiert werden.
Das Paket passt nur zu einem Spiel aus demselben Stand (siehe Aktualisieren).

## Installieren

Auf deinem PC, im Ordner mit dem Archiv:

```
scp polygame-server-*.tar.gz DU@DEIN-SERVER:
```

Auf dem Server:

```
tar xzf polygame-server-*.tar.gz
cd polygame-server-*/
sudo ./install.sh
```

Das Skript richtet den systemd-Dienst `polygame-server` ein, startet ihn und prüft, ob er antwortet.
Er startet nach einem Neustart des Servers von selbst.

Danach TCP-Port 7777 öffnen, zum Beispiel `sudo ufw allow 7777/tcp`. Viele Anbieter haben
zusätzlich eine Firewall in ihrer Weboberfläche.

Im Spiel: **Play Together**, Adresse deines Servers eintragen, **Connect**.

## Browser

Auf demselben Port nimmt der Server auch Browser an (WebSocket). Die Webseite dazu ist das Paket
`polygame-web-*.zip`, darin steht auch, wie man sie mit HTTPS davorschaltet.

## Stattdessen mit Docker

Im ausgepackten Ordner:

```
docker compose -f docker/compose.yaml up -d --build
```

## Stattdessen ohne Installation, zum Ausprobieren

Im ausgepackten Ordner, Ende mit Strg+C:

```
./polygame_server --data ./data
```

## Bedienen

```
systemctl status polygame-server
journalctl -u polygame-server -f
sudo systemctl restart polygame-server
polygame_net_cli DEIN-SERVER ping
```

`polygame_server --help` zeigt alle Einstellungen. Eigene Optionen trägst du mit
`sudo systemctl edit polygame-server` ein, dann bleiben sie beim Aktualisieren erhalten:

```
[Service]
ExecStart=
ExecStart=/usr/local/bin/polygame_server --port 7777 --data /var/lib/polygame --max-clients 64
```

## Aktualisieren

Ändern sich im Spiel Regeln, Welt oder Quests, braucht der Server ein neues Paket, sonst lehnt
er das Spiel mit einer Meldung ab. Neues Archiv auspacken und wieder `sudo ./install.sh`
ausführen. Laufende Spiele enden dabei, die Bestenliste bleibt.

## Daten

`/var/lib/polygame` (mit Docker das Volume `polygame-data`). Zum Sichern genügen `board.tsv`,
`runs/` und `daily_secret`.

## Entfernen

```
sudo systemctl disable --now polygame-server
sudo rm /etc/systemd/system/polygame-server.service /usr/local/bin/polygame_server /usr/local/bin/polygame_net_cli
sudo rm -r /usr/local/share/polygame
```

Die Bestenliste in `/var/lib/polygame` bleibt dabei liegen.

Die Verbindung zum Desktop-Spiel ist nicht verschlüsselt und es gibt keine Passwörter.
Browser sind verschlüsselt, wenn die Webseite über HTTPS läuft.
