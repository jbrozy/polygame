# Zauberwerk: Spell-Crafting am Altar

Stand: 2026-12-21, SIM_VERSION 37. Code: `src/sim/spellcraft.c`, `src/sim/altar.c`,
`src/sim/sim_spells.c` (Effekte), `src/ui/altar_ui.c`, `src/render/altar_render.c`.

## Idee

Jeder der fünf Zauber im Loadout hat einen eigenen **Zauberkreis**. Zauberrunen
droppen von Monstern (grün, blau, violett, mit zufälliger Stärke) und werden an
**Altären** in der Welt in einen Zauber geschnitzt. Das kostet Gold, die Rune
wird dabei verbraucht, und jeder Umbau am selben Zauber wird teurer. So wird
ein Zauber über den Run zu einem Build, den man nicht jede Minute umwirft.

Die bisherigen Charakter-Runen (Ember, Bone, Witch ...) bleiben unverändert:
Sie wirken auf den ganzen Charakter. Zauberrunen wirken nur auf ihren Zauber.

## Der Zauberkreis (Puzzle)

Seit SIM_VERSION 34 hat jeder Zauber keinen Slot-Streifen mehr, sondern einen
**Zauberkreis**: Kreise in Kreisen, die anfangs leer sind und wie ein Puzzle
zusammengesetzt werden. Code: `circle_*` in `src/sim/spellcraft.c`,
Altar-Oberfläche `src/ui/altar_ui.c`, Vorschau `src/ui/spell_preview.c`.

| Teil | Felder | Form | offen ab |
| --- | --- | --- | --- |
| Kern | 1 | Mitte, nimmt nur Sigille (Element) | Start |
| Ring I | 3 | 120°-Segmente, Mitte bei 0°, 120°, 240° | Start |
| Ring II | 3 | 120°-Segmente, um 60° versetzt: jedes überbrückt zwei Ring-I-Teile | 6 gelebte Jahre |
| Ring III | 6 | 60°-Segmente, je zwei auf einem Ring-II-Teil | 15 gelebte Jahre |

### Kanten

Jedes Teil hat zwei **Innenkanten** (links, rechts) und zwei **Außenkanten**.
Ein Teil passt nur, wenn

1. es für diesen Ring geschnitten ist (jede Rune hat eine Ringmaske),
2. jede seiner Innenkanten zur Außenkante des Teils darunter passt
   (Dorn, Bogen, Zahn, Welle; **Stern** passt zu allem),
3. darunter überhaupt schon etwas liegt und die Teile darüber weiter passen,
4. die Rune in diesem Zauber noch nicht liegt (Brückensteine ausgenommen).

Der Kern gibt je nach Element drei Kanten nach außen (eine pro Ring-I-Teil):
Physisch Zahn/Bogen/Dorn, Nekrotisch Bogen/Welle/Bogen, Blitz Dorn/Dorn/Welle,
Feuer Dorn/Zahn/Zahn, Frost Welle/Bogen/Zahn. Die Sigille legt also fest,
welche Runen sich danach anlegen lassen.

Teile lassen sich **umdrehen** (rechte Maustaste, Mausrad oder R), das tauscht
links und rechts. Blaue Runen haben eine Stern-Innenkante, violette zwei:
höhere Seltenheit ist auch leichter einzupassen.

### Was der Kreis bewirkt

- Nur **getragene** Teile wirken: Ein Teil wirkt, wenn alles darunter bis zum
  Kern liegt.
- **Resonanz**: Gehören alle Teile direkt darunter derselben Gruppe an wie das
  Teil selbst, wirkt es mit 125 %.
- **Geschlossener Ring**: Ring I +15 % mehr Schaden, Ring II +15 %
  Wirkgeschwindigkeit, Ring III +10 % Kritchance.
- **Brückensteine** (ohne Gruppe, beliebig oft, jeder Ring): Kraftstein
  (8 % mehr Schaden), Fokusstein (+3 % Krit), Flussstein (6 % mehr
  Wirkgeschwindigkeit). Sie schließen Lücken, wenn keine Gruppenrune passt.

Ein Teil lässt sich nur entfernen, wenn nichts darauf liegt. Entfernte oder
ersetzte Teile gehen zurück in den Beutel (ist er voll, wird nicht umgebaut).

### Altar-Oberfläche

Links Zauber und Runenbeutel, Mitte der Kreis, rechts der **Spähspiegel**: eine
prozedurale Vorschau des Zaubers, wie er gerade läge (mit dem Teil in der Hand).
Sie zeigt Element, Form, Ketten, Explosionen, Splitter, Echo, Zustände und
Auslöser als Animation, dazu Treffer, DPS und ob der Kreis hält. Passende Felder
leuchten grün, nur umgedreht passende bernsteinfarben; über einem Feld zeigt der
Text, welche Kante nicht passt. Grafiken: `tools/gen_spellcircle_assets.lua`
(Aseprite, Ausgabe nach `assets/ui/circle_*` und `scry_*`).

![Altar](altar_full.png) ![Spiegel](spell_mirror.gif)

### Kanten und Ringe der Runen

| Rune | Ringe | innen L/R | außen L/R |
| --- | --- | --- | --- |
| Sigille | Kern | – | je Element, s. o. |
| Chain | I, II | Dorn/Welle | Dorn/Bogen |
| Splinter | I | Welle/Welle | Zahn/Dorn |
| Ambush | I, II, III | Dorn/Bogen | Bogen/Zahn |
| Detonate | II, III | Zahn/Dorn | Zahn/Welle |
| Umbral Haste | II, III | Bogen/Zahn | Dorn/Welle |
| Deep Freeze | II, III | Welle/Bogen | Bogen/Dorn |
| Stormcall | III | Dorn/Dorn | – |
| Raise the Fallen | III | Bogen/Bogen | – |
| Pyre | III | Zahn/Zahn | – |
| Shadowstep | III | Welle/Welle | – |
| Kraftstein | alle | Zahn/Zahn | Dorn/Dorn |
| Fokusstein | alle | Bogen/Dorn | Welle/Zahn |
| Flussstein | alle | Welle/Welle | Bogen/Bogen |

## Runenarten

- **Element**: wandelt den Schaden des Zaubers in ein Element und hängt dessen
  Zustand an jeden Treffer.
- **Form**: ändert, wie der Zauber wirkt (springt, platzt, teilt sich, hallt nach).
- **Auslöser**: löst etwas bei einem Ereignis aus (Tod, Dash, Wirken).

Neue Schadensarten: **Feuer** und **Frost** (zu Physisch, Nekrotisch, Blitz).

## Die 14 Zauberrunen (Werte bei Stärke 100 %)

Jede Rune kostet zusätzlich Wirkgeschwindigkeit (Spalte „Tempo“), damit ein voller
Kreis nicht gratis ist.

| Gruppe | Rune | Art | Wirkung | Tempo |
| --- | --- | --- | --- | --- |
| Sturm | Storm Sigil | Element | Schaden wird Blitz. Treffer schocken: Ziel nimmt 2 s lang 15 % mehr Schaden | -5 % |
| Sturm | Chain | Form | Treffer springt auf bis zu 2 weitere Gegner (6 m) mit 60 % Schaden | -10 % |
| Sturm | Stormcall | Auslöser | Tötet der Zauber, schlägt ein Blitz in den nächsten Gegner (8 m) mit 80 % | -5 % |
| Nekromantie | Grave Sigil | Element | Schaden wird nekrotisch. 5 % des Schadens heilen dich | -5 % |
| Nekromantie | Raise the Fallen | Auslöser | Tötet der Zauber, steht mit 30 % ein Skelett auf (zählt zum Limit von Raise Skeleton) | -5 % |
| Glut | Ember Sigil | Element | Schaden wird Feuer. Treffer entzünden: 40 % des Treffers als Brand über 2 s | -5 % |
| Glut | Detonate | Form | Treffer explodieren: 50 % Schaden an anderen Gegnern in 2 m | -10 % |
| Glut | Pyre | Auslöser | Tötet der Zauber, entzündet der Gefallene alle Gegner in 3 m (60 % des Treffers über 2 s) | -5 % |
| Frost | Rime Sigil | Element | Schaden wird Frost. Treffer verlangsamen 2 s lang um 30 % | -5 % |
| Frost | Splinter | Form | 2 zusätzliche Geschosse (±12°) bzw. Einschläge (2,5 m daneben) mit 60 % Schaden. Nur Grave Bolt und Lightning Strike | -15 % |
| Frost | Deep Freeze | Auslöser | Treffer auf verlangsamte Gegner frieren sie 0,6 s ein (verbraucht die Verlangsamung) | -5 % |
| Schatten | Shadowstep | Auslöser | Dash wirkt den Zauber gratis in Blickrichtung, wenn er bereit ist | -5 % |
| Schatten | Umbral Haste | Form | Wirken gibt 1,5 s lang 20 % mehr Laufgeschwindigkeit | -5 % |
| Schatten | Ambush | Form | 50 % mehr Schaden gegen Gegner mit voller Gesundheit | -5 % |

Sigille passen nur in den Kern, also hat jeder Zauber genau ein Element.

## Die sechs neuen Zauber (SIM_VERSION 37)

Neue Formen: Blink, Nova, Zone, Strahl, Aura. Alle laufen über den normalen
Cast-Weg, tragen den Slot an ihren Treffern und nehmen darum die Runen des
Kreises mit (Kette, Splitter, Echo, Brand, Kälte, Leech, Raise ...).

| Zauber | Form | Element | Werte (Basis) | Spielstil |
|---|---|---|---|---|
| Umbral Rift | Blink | physisch | 30 Schaden in 2,5 m am Ziel, Reichweite 9 m, 2,5 s | Nahkampf-Magier: rein, Treffer, raus |
| Rime Nova | Nova | Kälte | 26 Schaden in 4,5 m um den Magier, 40 % Chill, Frost 0,8 s, 1,5 s | Kontrolle im Gedränge |
| Hollow Maw | Zone (Schlund) | nekrotisch | 14 je Puls alle 0,5 s, zieht Feinde in 4 m an, 2,5 s Leben, Kollaps 250 %, 5 s | Feinde bündeln für Flächen-Builds |
| Soul Siphon | Strahl | nekrotisch | 7 je Tick (gehalten) auf einer Linie von 11 m, 6 % Leech | Dauerkanal, Überleben durch Leech |
| Ember Mantle | Aura | Feuer | 10 je Puls in 3 m, 6 s, +20 % mehr Schaden solange aktiv, 10 s | Buff und Nahkampf-Brennen |
| Storm Totem | Zone (Totem) | Blitz | 20 je Blitz alle 0,6 s in 8 m, 8 s, höchstens 2 | Stellungsspiel, Beschwörer-Builds |

Splitter erzeugen bei Zonen zusätzliche Schlünde oder Totems, das Totem-Limit
wirft das älteste weg. Der Mantel ist ein Buff über `SOURCE_BUFF_SPELL_BASE`
und erscheint im Charakterbogen.

### Zauberseiten und Zauberbuch

- Zu Beginn kennt der Magier nur Grave Bolt und Hex Slam (`known_spells`).
- Elite, Bosse außer der Reihe und 20 % der Trolle (`TUNE_TROLL_PAGE_PERCENT`)
  lassen Seitenfetzen fallen, ein Leiterboss an der Reihe eine ganze Seite.
  Genug Fetzen binden eine Seite (2, 7, 12, 20, 30, 42, 56, 72, 90).
- Eine Seite bietet drei Zauber zur Wahl (Tasten 7/8/9, `CMD_CHOOSE_SPELL`,
  `src/sim/spell_pages.c`). Der gewählte liegt danach im ersten leeren Slot
  (Event `SPELL_LEARNED`). Seit SIM_VERSION 66.
- Am Altar öffnet der Knopf "Spells" das Zauberbuch: alle bekannten Zauber,
  unbekannte als "? ? ?". Ein Klick schickt `CMD_ALTAR_LEARN` (Arg: SpellId)
  und legt den Zauber in den gezeigten Slot. Steckt er schon in einem anderen
  Slot, tauschen beide samt Kreis, Umbauten und Abklingzeit; sonst startet er
  mit voller Abklingzeit.
- Debug-Läufe kennen alle Zauber.
- Offen: ob Zauber stattdessen an Alters-Meilensteinen frei werden sollen.

### Spiegel-Vorschau

`src/ui/spell_preview.c` spielt jede Form im Spiegel: Blink springt in die
Gruppe, Nova friert die Nahen ein, der Schlund zieht die äußeren Feinde zu
sich, der Strahl läuft durch alle drei, der Mantel brennt beim Hineingehen,
das Totem blitzt nacheinander.

## Synergiegruppen

Zwei Runen derselben Gruppe in einem Zauber geben einen **Bonus**, drei (alle
Runen der Gruppe) den **Meilenstein**. Gemischte Zauber sind erlaubt, bekommen
aber keinen Bonus.

| Gruppe | Bonus (2) | Meilenstein (3) |
| --- | --- | --- |
| Sturm | +5 % kritische Trefferchance | Chain springt auf 2 weitere Gegner mehr und verliert keinen Schaden |
| Nekromantie | +3 % Lebensraub | Skelette stehen immer auf (schon mit zwei Runen, mehr hat die Gruppe nicht) |
| Glut | Brand +25 % des Treffers | Detonate-Radius +50 %, Pyre brennt doppelt so heiß |
| Frost | Verlangsamung +15 % | Einfrieren dauert doppelt so lang, eingefrorene Gegner nehmen 50 % mehr Schaden |
| Schatten | 15 % mehr Wirkgeschwindigkeit | Shadowstep wirkt auch, wenn der Zauber noch abklingt |

## Zauberrunen als Beute

- Jedes Monster hat eine Runen-Dropchance (Ghul 6 %, Wolf 4 %, Irrlicht 8 %,
  Keiler 8 %, Troll 40 %, Grabwächter 15 %, Hügelgrabgeist 30 %, Gruftherr
  immer; verseuchte Monster +5 %).
- Seltenheit wie bei Ausrüstung (grün 70, blau 25, violett 5, Item Rarity
  verschiebt Richtung blau und violett).
- Stärke: grün 80–100 %, blau 100–125 %, violett 125–160 %, plus 3 % pro
  gelebtem Jahr ohne Obergrenze. Endlose Progression: spätere Runen sind stärker.
- Runenbeutel mit 16 Plätzen. Ist er voll, bleibt die Rune liegen.

## Gold

Monster lassen Gold fallen (Ghul 3, Wolf 2, Irrlicht 4, Keiler 5, Troll 20,
+15 % pro gelebtem Jahr, verseucht +50 %). Gold wird beim Tod direkt
gutgeschrieben.

## Altäre

- Alte Steinaltäre mit glimmender Rune und schwachem Lichtstrahl, damit man sie
  im dunklen Wald findet. Einer steht am Rand der Startlichtung.
- Danach einer pro 160-m-Feld der Welt, an einer aus dem Seed gewürfelten,
  baumfreien Stelle. Reine Funktion von (Seed, Feld), wie der Wald, nie
  gespeichert.
- **F** öffnet den Altar, wenn man weniger als 3 m entfernt ist. Die Welt läuft
  weiter (wie im Charakterfenster).

## Kosten eines Umbaus

Jede Änderung an einem Zauber (Rune einsetzen, ersetzen oder entfernen) ist ein
Umbau. Kosten in Gold, n = bisherige Umbauten an diesem Zauber:

```
gold(n) = 50 * (1 + n*(n+1)/2)      50, 100, 200, 350, 550, 800, ...
```

Die eingesetzte Rune wird aus dem Beutel genommen, eine ersetzte oder
entfernte Rune kommt zurück in den Beutel.

## Determinismus

- Zauberrunen, Gold, Umbauzähler, Beutel und alle neuen Zustände (Brand,
  Verlangsamung, Einfrieren, Schock, Echo, Eile) liegen in `SimState` und im
  `sim_hash`.
- Umbauen läuft über zwei aufgezeichnete Befehle: `CMD_ALTAR_SPELL` (wählt den
  Zauber) und `CMD_ALTAR_INSCRIBE` / `CMD_ALTAR_INSCRIBE_FLIPPED` (Kreisfeld und
  Beutelplatz) sowie `CMD_ALTAR_REMOVE` (Kreisfeld). Die Simulation prüft
  selbst, ob ein Altar in Reichweite ist und das Gold reicht, also kann auch
  ein manipulierter Client nicht aus der Ferne umbauen.
- Die Effekte eines Zaubers werden aus seinen Runen berechnet
  (`spellcraft_resolve`), reine Ganzzahl-Rechnung. Der Altar und der Tooltip
  zeigen dieselben Zahlen, die die Simulation benutzt.
- SIM_VERSION 33 -> 34 mit dem Zauberkreis, alte Replays werden abgelehnt.
- SIM_VERSION 36 -> 37 mit sechs neuen Zaubern, Zauberseiten und dem Zauberbuch.

## Debug-Läufe (alle Kombinationen testen)

Start mit `polygame.exe --debug-all` (auch mit `--seed N`), oder im Lauf
**Shift+F12** (gilt dann auch für F2/F3-Neustarts; noch einmal drücken: der
nächste Lauf ist wieder normal). Code: `sim_enable_debug` in `src/sim/sim_craft.c`.

- Alle fünf Grundzauber im Loadout, alle drei Ringe und alle sechs
  Runensockel offen, unendlich Gold und Essenz.
- F öffnet den Altar überall (auch im Dungeon), Umbauen kostet nichts.
- Der Beutel ist endlos: eine eingesetzte Rune bleibt im Beutel, eine
  ersetzte oder entfernte verschwindet.
- Sechs Knöpfe unter dem Beutel (`CMD_DEBUG`): Seltenheit (grün/blau/violett),
  Seite (Sigille und Gruppenrunen / Brückensteine), Stärke (100/125/160/250 %),
  **Fill** (füllt alle leeren Felder, Gruppe der Kern-Sigille zuerst),
  **Random** (zufällige passende Runen), **Clear** (Kreis leeren). Fill nimmt
  die gewählte Seltenheit, sonst blau, sonst violett, also schließt der Kreis immer.
- Ein Debug-Lauf wird nie als Replay gespeichert (`REPLAY_ERR_DEBUG_RUN`),
  zählt nicht für Profil, Titel, Legacy Book und Kampagnenfortschritt und trägt
  oben das Banner „DEBUG RUN“. Das Flag liegt in `SimState.debug_unlocks` und
  geht nur in den Hash ein, wenn es gesetzt ist: normale Läufe und alte Replays
  bleiben gültig, SIM_VERSION bleibt 36.

## Später

- Mana als zweite Kostenart pro Rune, sobald es Mana gibt.
- Altäre in Ruinen und Dungeons (wenn die Welt sie hat), seltene Altäre mit
  Rabatt oder einem vierten Ring.
- Runen zerlegen zu Runenstaub, Staub senkt Umbaukosten.
- Weitere Runen pro Gruppe, damit der Meilenstein eine Wahl wird.

## Klang

Alle Klänge kommen aus `tools/gen_audio.py` (Abschnitt „magic“), angebunden in
`src/audio/audio.c`. Der Altar-Panel ist Immediate Mode und reicht seine Klänge
über `ui_altar_take_sound()` an `main.c` weiter (`AltarSound` in `audio.h`):

- Altar öffnen/schließen: Steinschleifen, Glasharmonika und Chor / absteigende Glocken.
- Rune aufnehmen, umdrehen, zurücklegen, wegwerfen: Steinklick mit Glas und Funkeln.
- Über einem passenden Feld: leiser Glaston (umgedreht passend: tieferer Ton).
- Teil setzt sich: Klick, kurzes Ritzen und ein Akkord der Gruppe (Sturm hell,
  Nekromantie Chor, Glut warme Glocken, Frost Glas, Schatten Es-Dur-Schatten, Brückenstein schlicht).
- Passt nicht / kein Gold: dumpfer Schlag mit schiefer Sekunde.
- Ring schließt: Arpeggio mit Chor, Ring III am größten.
- Jeder Zauber trägt beim Wirken eine Elementschicht (Element aus der Sigille im
  Kern), Treffer ein kurzes Element-Glitzern.
- Altäre summen in der Nähe (Loop `loop_altar.wav`, nach Entfernung und Richtung).

Hörprobe: `docs/audio/magic_sound_demo.wav`.
