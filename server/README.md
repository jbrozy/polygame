# Polygame-Server

Ein Programm für Linux, ohne Raylib und ohne Grafikkarte. Es kann:

- **Lobbys und Koop-Takt:** Lobbys mit sechsstelligem Code, 1 bis 4 Spieler. Der Server
  gibt 60 Ticks pro Sekunde vor und schickt allen dieselben Eingaben in derselben Reihenfolge.
  Wer die Verbindung verliert, kann wieder einsteigen.
- **Bestenliste pro Seed:** Runs werden als Eingaben eingereicht, und der Server spielt sie
  selbst nach. Nur wenn am Ende derselbe Zustand herauskommt, zählt der Run.
- **Tages-Seed:** jeden Tag (UTC) derselbe Seed für alle, vorher nicht bekannt.

## Mitspielen

Im Hauptmenü **Play Together**: Serveradresse (`adresse` oder `adresse:port`, ohne Port gilt 7777)
und Namen eintragen, **Connect**. Dann eine offene Lobby anklicken, den Code eines Freundes
eingeben oder mit **Open Lobby** eine eigene öffnen. Alle drücken **Ready**, der Host **Start**.

- Zu zweit bis viert teilen sich alle Welt, Quests, Kill-Gold und Boss-Fortschritt. Beute
  bekommt, wer sie aufhebt. Mit jedem weiteren Magier halten Monster mehr aus.
- Wer fällt, steht wieder auf, wenn ein Mitspieler drei Sekunden neben ihm bleibt. Der Run
  endet erst, wenn alle gefallen sind.
- Treppen warten bis zu acht Sekunden auf die anderen und nehmen dann alle mit.
- Menüs halten das Spiel nicht an.
- Bricht die Verbindung ab, wählt sich das Spiel selbst wieder ein. Nach einem Absturz tritt
  man derselben Lobby mit demselben Code noch einmal bei, der letzte ist schon eingetragen.
- Runs auf einem Server werden nicht als Replay gespeichert und nicht für die Bestenliste gewertet.

Direkt ohne Menü: `polygame --join ADRESSE CODE --name NAME` und `polygame --host ADRESSE SPIELER`.

## Hosten

Gebraucht wird Debian 12, Ubuntu 22.04 oder neuer. Eine CPU und 1 GB RAM reichen für den Anfang.

### Am einfachsten: fertiges Paket

`sh server/release/make.sh` (Linux oder WSL, braucht `cmake`, `make` und `musl-tools`) baut und testet
`build/release/polygame-server-VERSION-linux-x86_64.tar.gz`. Darin sind fertige Programme, die auf jedem
x86_64-Linux laufen, `install.sh` für systemd, Docker-Dateien und eine Anleitung. Auf dem Server:

```
tar xzf polygame-server-*.tar.gz && cd polygame-server-*/ && sudo ./install.sh
```

Wer lieber auf dem Server selbst baut, folgt den Schritten 1 und 2.

### 1. Quellcode auf den Server bringen

In PowerShell in `F:\Polygame`:

```
tar czf polygame-server.tgz CMakeLists.txt src server tests assets/quests
scp polygame-server.tgz DU@DEIN-SERVER:
```

Auf dem Server:

```
mkdir -p polygame && tar xzf polygame-server.tgz -C polygame && cd polygame
```

### 2a. Mit Docker

```
cd server/deploy
docker compose up -d --build
docker compose logs -f
```

### 2b. Oder mit systemd

```
sudo apt install gcc cmake make
cmake -S . -B build-server -DPOLYGAME_BUILD_GAME=OFF -DPOLYGAME_BUILD_SERVER=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build-server -j
sudo cmake --install build-server --prefix /usr/local
sudo cp server/deploy/polygame-server.service /etc/systemd/system/
sudo systemctl daemon-reload
sudo systemctl enable --now polygame-server
journalctl -u polygame-server -f
```

In beiden Fällen meldet er sich mit `listening on port 7777, ...`.

### 3. Port öffnen

TCP 7777, zum Beispiel `sudo ufw allow 7777/tcp`. Bei vielen Anbietern gibt es zusätzlich
eine Firewall in der Weboberfläche. Docker veröffentlicht den Port an `ufw` vorbei.

### 4. Testen

```
polygame_net_cli DEIN-SERVER ping
polygame_net_cli DEIN-SERVER daily
polygame_net_cli DEIN-SERVER lobbytest 4 10
polygame_net_cli DEIN-SERVER --name jo submit run.pgr
polygame_net_cli DEIN-SERVER top SEED
```

`lobbytest` spielt mit vier erfundenen Spielern und prüft, dass alle dieselben Ticks bekommen.
Mit Docker: `docker compose exec polygame polygame_net_cli localhost ping`.
Unter Windows baut dieselbe CMake-Option (`-DPOLYGAME_BUILD_SERVER=ON`) nur das Testprogramm.

### Aktualisieren

Spiel und Server müssen aus **demselben Stand** gebaut sein. Nach jeder Änderung an `src/sim`,
`src/world`, `src/core` oder `assets/quests/quests.txt` also Schritt 1 und 2 wiederholen. Beim Verbinden vergleichen beide
`SIM_VERSION` und einen Fingerabdruck der Regeln und lehnen sich sonst mit einer klaren Meldung
ab. Jede `SIM_VERSION` hat eigene Bestenlisten.

### Daten und Sicherung

Alles liegt im Datenordner (`/var/lib/polygame` oder das Docker-Volume `polygame-data`):
`board.tsv` ist die Bestenliste, `runs/` enthält die Eingaben der platzierten Runs,
`daily_secret` bestimmt die Tages-Seeds. Diese drei sichern; `spool/` ist nur Zwischenablage.

### Einstellungen

`polygame_server --help` zeigt alle. Die wichtigsten:

| Option | Standard | |
|---|---|---|
| `--port` | 7777 | |
| `--max-clients` | 128 | Verbindungen insgesamt |
| `--max-per-address` | 16 | Verbindungen pro IP-Adresse |
| `--verify-jobs` | 1 | Runs, die gleichzeitig geprüft werden, je ein CPU-Kern |
| `--runs-per-hour` | 20 | eingereichte Runs pro IP-Adresse |
| `--max-run-minutes` | 120 | längster Run für die Bestenliste |
| `--history-mb` | 256 | Speicher für laufende Koop-Spiele |

### Was man wissen sollte

- Die Verbindung ist **nicht verschlüsselt**. Es gibt keine Passwörter. Ein Name gehört dem
  zufälligen Schlüssel (`player.key`), der zuerst einen Run damit platziert hat. Wer den
  Datenverkehr mitliest, könnte diesen Schlüssel kopieren.
- Die Prüfung beweist, dass ein Run nach den Regeln möglich ist. Ob ein Mensch oder ein Bot
  die Eingaben gemacht hat, kann sie nicht erkennen.
- Einen Run von einer Stunde zu prüfen dauert je nach CPU einige zehn Sekunden. Das läuft in
  einem eigenen Prozess und bremst laufende Spiele nicht, solange ein zweiter Kern frei ist.
- Die eigene Figur reagiert erst, wenn die Eingabe beim Server war und zurück ist. Die Kamera
  dreht sofort. Ein Server in der Nähe lohnt sich also.

### Browser

Auf Port 7777 versteht der Server neben dem Desktop-Spiel auch WebSockets, erkannt an den ersten
Bytes. Die Browser-Version baut `sh web/release.sh`, Hosting steht in `web/LIESMICH.md`. Für HTTPS
steht ein Webserver davor (Caddy, nginx). Läuft er auf demselben Rechner, glaubt ihm der Server die
Adresse in `X-Forwarded-For`, damit die Grenzen pro IP-Adresse weiter für jeden Spieler einzeln gelten.

## Was noch fehlt

1. **Bestenliste im Spiel:** nach einem Run die Eingaben aus dem `Replay` senden (`do_submit` in
   `server/tools/net_cli.c` ist die Vorlage), dazu ein Menü für Rangliste und Tages-Seed.
2. **Vorhersage:** die eigene Bewegung sofort auf einer Kopie von `SimState` zeigen und
   korrigieren, wenn der Server-Tick kommt.
3. **Spielstand beim Wiedereinstieg:** nach einem Neustart spielt das Spiel den Run ab Tick 0 nach.

## Aufbau

```
src/net/net_protocol   Nachrichten, ohne Sockets; jede Nachricht ist dort beschrieben
src/net/net_client     Verbindung für Windows und Linux, blockiert nicht
src/game/coop          das Spiel als Client: Lobby, Takt, Wiedereinstieg
src/net/sim_fingerprint  Vergleich der Spielregeln zwischen Spiel und Server
server/common          findet die Quest-Datei, die Runs mitbestimmt
server/src/server.c    Verbindungen, Hauptschleife, Grenzen
server/src/lobby.c     Lobbys und Takt, ohne Netzwerk
server/src/websocket.c  dieselben Nachrichten für Browser: Handshake und Rahmen, ohne Sockets
server/src/verify.c    Runs nachspielen, jeder in einem eigenen, begrenzten Prozess
server/src/board.c     Bestenliste, Textdatei, an die nur angehängt wird
server/release         baut das fertige Paket
server/tests           ctest, Namen "server" und "coop" (zwei Spieler gegen einen echten Server)
```

Rangfolge: gewonnene Runs vor allen anderen, schnellster zuerst. Danach Weltstufe, Kills, Zeit.
Debug-Runs werden abgelehnt, weil sie ohne Debug-Modus anders ausgehen.
