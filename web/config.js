/* Zu welchem Spielserver diese Seite gehoert. Spieler koennen im Spiel eine andere Adresse eintragen.
 *
 * Leer lassen, wenn Seite und Spielserver auf demselben Rechner liegen:
 *   Seite ueber https://  ->  wss://DIESE-ADRESSE/ws   (der Webserver reicht /ws an Port 7777 weiter)
 *   Seite ueber http://   ->  ws://DIESE-ADRESSE:7777
 *
 * Sonst die ganze Adresse, zum Beispiel "wss://spiel.example.de/ws". */
window.POLYGAME_SERVER = "";
