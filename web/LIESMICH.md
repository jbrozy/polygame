# Polygame im Browser

Der Ordner `polygame` ist das ganze Spiel als Webseite, etwa 25 MB, beim Laden rund 14 MB.
Spieler brauchen einen aktuellen Browser mit WebGL 2 sowie Maus und Tastatur.

Der Spielserver muss aus **demselben Stand** sein und Browser verstehen, also mindestens das
Paket `polygame-server-47`. Installieren wie bisher: auspacken, `sudo ./install.sh`.
Desktop- und Browserspieler treffen sich dann in denselben Lobbys.

## Weg 1: mit Domain und HTTPS (empfohlen)

Die Domain (oder Subdomain) muss auf deinen Server zeigen. Auf deinem PC:

```
scp polygame-web-*.zip DU@DEIN-SERVER:
```

Auf dem Server (Debian/Ubuntu):

```
sudo apt install caddy unzip
unzip polygame-web-*.zip
cd polygame-web-*/
sudo mkdir -p /var/www
sudo cp -r polygame /var/www/
sudo cp Caddyfile /etc/caddy/Caddyfile
sudo nano /etc/caddy/Caddyfile
sudo systemctl reload caddy
sudo ufw allow 80,443/tcp
```

Im Editor `spiel.example.de` durch deine Domain ersetzen. Liegt in `/etc/caddy/Caddyfile` schon
eine andere Seite, den Block dort anhängen, statt die Datei zu überschreiben. Caddy holt das
Zertifikat selbst und reicht `/ws` an den Spielserver weiter. Manche Anbieter haben zusätzlich
eine Firewall in ihrer Weboberfläche: 80 und 443 dort auch öffnen.

Fertig: `https://DEINE-DOMAIN`. Wer nginx benutzt, findet den passenden Teil in `nginx.conf`.

## Weg 2: ohne Domain, nur mit IP-Adresse

Wie oben, aber `/etc/caddy/Caddyfile` besteht nur aus:

```
:80 {
	root * /var/www/polygame
	encode zstd gzip
	header Cache-Control no-cache
	file_server
}
```

Das Spiel liegt dann unter `http://DEINE-IP` und spricht direkt mit Port 7777, der von außen
offen sein muss. Die Verbindung ist dabei nicht verschlüsselt.

## Weg 3: mit Docker Compose

Im ausgepackten Ordner, auf demselben Linux-Rechner wie der Spielserver. Die Ports 80 und 443
müssen frei und in der Firewall offen sein. Die Domain muss auf den Rechner zeigen:

```
echo "SITE=spiel.example.de" > .env
docker compose up -d
```

Ohne Domain die erste Zeile weglassen, dann liegt das Spiel unter `http://DEINE-IP` und Port 7777
muss von außen offen sein. Meldungen: `docker compose logs -f`. Nach einem neuen Paket in dessen
Ordner wieder `docker compose up -d --force-recreate`, die `.env` mitnehmen.

## Die Seite liegt woanders als der Spielserver

Geht auch, zum Beispiel auf normalem Webspace: den Inhalt von `polygame` hochladen und in
`config.js` die Adresse des Spielservers eintragen, etwa `wss://spiel.example.de/ws`. Eine Seite mit
`https://` darf nur `wss://` öffnen, der Spielserver braucht dann also Weg 1 mit eigener Domain.

`index.html` direkt per Doppelklick zu öffnen funktioniert nicht, es muss ein Webserver sein.

## Aktualisieren

Nach Änderungen an Regeln, Welt oder Quests Webseite **und** Server neu bauen und beide austauschen:
`sh web/release.sh` und `sh server/release/make.sh`. Eine eigene `config.js` vorher sichern.

## Gut zu wissen

- Einstellungen, Grimoire, Replays und der Spielerschlüssel liegen im Browser des Spielers. Löscht er
  die Webseitendaten, sind sie weg.
- Esc gibt die Maus frei und pausiert. F11 schaltet auf Vollbild.
- Ein Tab im Hintergrund oder ein verdecktes Fenster spielt ohne Bild weiter: der Magier steht dort,
  die Verbindung bleibt. Mehrere Tabs auf einem PC gehen, am besten mit verschiedenen Namen.
- Läuft der Spielserver in Docker, sieht er alle Browser hinter Caddy als eine Adresse. Dann mit
  `--max-per-address 128` starten, sonst ist nach 16 Browsern Schluss. Beim systemd-Dienst ist nichts nötig.
