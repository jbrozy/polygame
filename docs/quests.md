# Quests und Rätsel hinzufügen

Stand: 2026-12-29, SIM_VERSION 56. Die Datei: `assets/quests/quests.txt`.

Quests und Rätselfragen sind Text, kein Code. Zum Hinzufügen reicht ein
Texteditor:

1. `quests.txt` öffnen und einen Block anhängen (Beispiel unten).
2. Speichern und im Spiel **F2** drücken. Jeder neue Lauf liest die Datei neu.
3. Stimmt etwas nicht, steht oben links in Rot, welche Zeile falsch ist und
   warum. Gespielt wird dann mit den alten Quests weiter.

Es gibt die Datei zweimal: `F:\Polygame\assets\quests\quests.txt` ist die
echte, neben der exe (`build\Release\assets\quests\`) liegt die Kopie, die das
Spiel liest. Jeder Build kopiert die echte darüber. Zum schnellen Ausprobieren
die Kopie ändern, danach in die echte übernehmen.

Prüfen, ohne zu spielen: `polygame --check-quests assets\quests\quests.txt`

## Eine Quest

```
quest wolfsnacht
  title  Wolfsnacht
  from   Bruder Anselm
  text   Seit drei Nächten heult es am Fluss.
  text   Heute sind es mehr als gestern.
  start  after alte_steine
  start  age 18
  goal   kill wolf 5 : Erlege Wölfe
  goal   visit altar 1 : Bring das Blut zu einem Altar
  reward gold 80
  reward item blue
  done   Der Fluss ist wieder leiser als du.
```

`quest <kurzname>` beginnt den Block. Den Kurznamen sieht der Spieler nie, er
dient zum Verweisen (`start after wolfsnacht`). Einrückung, Leerzeilen und
Groß-/Kleinschreibung der Schlüsselwörter sind egal, `#` am Zeilenanfang ist
ein Kommentar.

| Wort | Bedeutung | Pflicht |
| --- | --- | --- |
| `title` | Name der Quest | ja |
| `from` | wer sie gibt, steht vor dem Text | nein |
| `text` | was am Anfang erzählt wird, mehrere Zeilen werden verbunden | nein |
| `start` | wann sie beginnt, mehrere Zeilen müssen alle zutreffen | nein, sonst sofort |
| `goal` | ein Schritt, bis zu 8, der Reihe nach | mindestens einer |
| `reward` | Belohnung, mehrere Zeilen möglich | nein |
| `done` | was am Ende erzählt wird | nein |

### start: wann beginnt sie?

| Zeile | Beginnt |
| --- | --- |
| `start after <quest>` | wenn diese Quest geschafft ist (bis zu drei solche Zeilen) |
| `start age 20` | wenn der Magier 20 ist |
| `start stage 2` | wenn zwei Bosse der Boss-Leiter gefallen sind |
| `start near chant` | wenn der Magier vor so einem Rätsel steht (`any`: vor irgendeinem) |
| `start npc` | wenn der Spieler sie bei Bruder Anselm im Lager annimmt |
| `start villager priest` | wenn der Spieler sie am Anschlagbrett eines Ortes annimmt, in dem jemand mit diesem Beruf lebt (siehe unten) |

Anselm bietet immer die erste `start npc`-Quest der Datei an, die noch offen
ist und deren andere `start`-Zeilen zutreffen.

### goal: was ist zu tun?

`goal <was> <wen oder wo> <wie oft> : <Text für den Spieler>`. Fehlt die Zahl,
gilt 1. Den Zähler (3/8) schreibt das Spiel selbst dazu.

| Ziel | Möglich |
| --- | --- |
| `kill` | `any`, `elite`, `boss` oder ein Monster: `ghoul`, `wolf`, `will_o_wisp`, `boar`, `troll`, `skeleton`, `grave_guard`, `barrow_wight`, `crypt_lord`, `hollow_king`, `drowned_wyrm`, `grave_hound`, `storm_wisp`, `barrow_troll`, `rot_mother`, `storm_crone`, `elder_troll` |
| `solve` | `any`, `braziers`, `chant`, `mirrors`, `seals`, `riddle` |
| `visit` | `ruin`, `castle`, `crypt`, `dungeon`, `village`, `town`, `altar`, `camp`, `moor`, `grove`, `woodland`, `thicket`, `blight`, `hex` |
| `clear` | `any`, `pack`, `elite` (Jagdgründe) |
| `craft` | `spell` (Zauber schmieden), `rune` (Rune einsetzen) |
| `earn` | `gold` |
| `reach` | `age`, `stage` (die Zahl ist das Alter oder die Stufe) |
| `talk` | `any`, `eldest` (der oder die Älteste im Ort) oder ein Beruf: `farmer`, `carpenter`, `woodcutter`, `herbalist`, `watch`, `priest`, `washer`, `retired`, `smith`, `innkeeper`, `librarian`, `merchant`, `weaver` |

`talk` heißt seit Version 57: am Anschlagbrett eines Ortes den Zettel einer
solchen Person lesen. Die Bewohner sprechen nicht mit dem Magier. Direkt unter
einer `goal talk`-Zeile darf eine oder mehrere `say`-Zeilen stehen: das steht
auf dem Zettel, wenn der Schritt dadurch geschafft ist.

### Quests von Dorfbewohnern

`start villager <beruf>` (oder `eldest`) heißt: Am Anschlagbrett hängt die
Quest als Zettel dieser Person, wenn die anderen `start`-Zeilen zutreffen.
Von allein beginnt sie nie. Beispiel:

```
quest schmiedemarke
  title  Die Schmiedemarke
  start  villager librarian
  text   In der Chronik steht ein Zeichen, das ich nicht lesen kann.
  goal   talk smith : Zeig es einem Schmied
  say    Das ist die Marke meines Großvaters.
  goal   kill hollow_king 1 : Bring den hohlen König zu Fall
```

Neue Monster aus `src/sim/mobs.c` gehen sofort, der Name ist der aus der
Tabelle. Bei `visit ruin 3` zählen drei verschiedene Ruinen. Für `solve`,
`visit` und `clear` zeigt ein Pfeil in der Quest-Leiste zum nächsten passenden
Ort. Es zählt nur, was passiert, während der Schritt an der Reihe ist.

### reward: was gibt es?

`gold 120`, `item green|blue|violet [Anzahl]` (mindestens so selten),
`rune [Anzahl]`, `relic [Anzahl]`.

## Eine Rätselfrage

Eine Antwort, genau drei falsche. Mehr braucht es nicht, das Spiel verteilt sie
auf die Steine und mischt sie:

```
riddle
  text   Je mehr du von mir nimmst, desto größer werde ich.
  answer Ein Loch
  wrong  Der Hunger
  wrong  Ein Feuer
  wrong  Eine Schuld
```

Die Pixelschrift kennt ASCII, äöüÄÖÜß und die Zeichen – … ·. Andere Zeichen,
auch die Anführungszeichen „ “, zeigt sie nicht.

## Die fünf Rätselarten

Sie stehen auf Lichtungen, Rätselsteine neben Ruinen und Siedlungen. Ungelöste
haben eine goldene Lichtsäule, auf der Karte (M) sind die Lichtungen hell
markiert. Jeder Stein reagiert auf Zauber oder auf **F** aus der Nähe.

| Art | Regel |
| --- | --- |
| Feuerkreis (`braziers`) | Ein Treffer wendet eine Schale und beide Nachbarn. Alle müssen brennen. |
| Lied der Steine (`chant`) | Vier Steine singen eine Folge, der Magier schlägt sie nach. Drei Runden, jede einen Ton länger. |
| Weg des Lichts (`mirrors`) | Jeder Treffer dreht einen Spiegel um 45°. Der Strahl muss in den Kristall. |
| Drei Siegel (`seals`) | Jedes hört nur auf eine Schadensart und erlischt nach 15 Sekunden. Alle drei zugleich. |
| Der Stein fragt (`riddle`) | Eine Frage aus `quests.txt`, vier Steine mit Antworten. |

Falsche Töne und Antworten rufen zwei Ghule, danach gibt es eine neue Aufgabe.
Während in der Nähe gekämpft wird, schweigen die Steine. Gelöst gibt es Gold
(mehr mit dem Alter), ein mindestens blaues Item und eine Rune. Jedes
gesetzte Rätsel ist lösbar, das prüfen die Tests.

## Für Programmierer

| Datei | Aufgabe |
| --- | --- |
| `src/sim/quest_book.c` | liest den Text, meldet Fehler mit Zeile. Neue Wörter kommen in die Tabellen oben. |
| `src/sim/sim_quests.c` | bringt Quests voran: aus den Events des Ticks, und zweimal pro Sekunde nach Ort und Alter |
| `src/sim/puzzle.c` | wo Rätsel stehen und wie sie liegen, reine Funktionen des Seeds |
| `src/sim/sim_puzzles.c` | die Regeln der fünf Arten, Belohnung, Strafe |
| `src/game/quest_file.c` | Datei lesen |
| `src/render/puzzle_render.c`, `src/ui/quest_ui.c` | Modelle, Quest-Leiste, Banner, Tagebuch |
| `tools/gen_puzzle_assets.py` | baut `assets/puzzles` |
| `tests/test_quests.c` | prüft auch die mitgelieferte `quests.txt` |

Ein eigener NPC kann eine Quest direkt geben:
`sim_quest_start(sim, quest_book_find("wolfsnacht"))`, aus der Simulation
heraus, also über einen SimCommand.

Ein neues Ziel: ein Verb in `QuestVerb`, eine Zeile in `VERBS`, und in
`event_worth` steht, welches Event wie viel zählt.

**Replays:** Ein Replay merkt sich einen Hash aller Quest-Regeln (Start,
Ziele, Belohnungen, Zahl der Rätselfragen). Wer Regeln ändert, kann alte
Replays nicht mehr ansehen, das Spiel sagt dann warum. Texte ändern ist immer
erlaubt. `SIM_VERSION` muss für neue Quests nicht steigen.
