# Pet Temp Logger

Native Flipper-Zero-App fuer Hund/Katze mit FDX-B-Chipzuordnung, explizit gespeicherten ASK-Temperaturmessungen und lokalem Verlauf. Fertige Builds gibt es fuer die offizielle Firmware **1.4.3** (API 87.1) und **1.5.1** (API 88.2); kein Firmwarefork und kein eigener RF-Decoder.

## Installation

Benoetigt werden ein Flipper Zero mit microSD-Karte, ein USB-Kabel und [qFlipper](https://docs.flipper.net/zero/qflipper).

1. Flipper per USB anschliessen, qFlipper oeffnen und unter **Device information** die Firmware-Version ablesen.
2. Beim [neuesten Release](https://github.com/AlxBiermann/flipper-pet-temp-logger/releases/latest) das ZIP zur Firmware laden und entpacken:

   | Firmware | Datei |
   |---|---|
   | 1.5.1 | `pet_temp_logger-1.1-firmware-1.5.1.zip` |
   | 1.4.3 | `pet_temp_logger-1.1-firmware-1.4.3.zip` |

3. In qFlipper **File manager** -> **SD Card** -> `apps` -> `Tools` oeffnen und `pet_temp_logger.fap` hineinziehen. Fehlt der Ordner `Tools`, vorher anlegen.
4. Auf dem Flipper **Apps** -> **Tools** -> **Pet Temp Logger** starten, den Hinweis lesen und mit `Verstanden` bestaetigen.
5. `Neue Messung` waehlen und die Rueckseite des Flippers nah an den Chip halten, bei Katzen und Hunden meist zwischen den Schulterblaettern oder links am Hals. Beim ersten Mal `Anlegen` waehlen und Name und Tierart eingeben.

Den Dateinamen `pet_temp_logger.fap` nicht aendern: Der Flipper leitet daraus den Datenordner ab, unter einem anderen Namen fehlen die gespeicherten Tiere. Fuer ein Update die Datei ueberschreiben; Tiere und Messungen bleiben erhalten.

Meldet der Flipper beim Start eine unpassende API- oder Firmware-Version, ist es das falsche ZIP. Fuer andere Versionen oder Custom-Firmware die App selbst bauen, siehe [Bauen](#bauen).

## Grenzen

Chiptemperaturen ersetzen kein diagnostisches Thermometer. Die Anzeige `Niedrig`, `Im Richtbereich`, `Erhoeht` vergleicht gerundete Zehntelgrade mit **rektalen** Richtwerten erwachsener Tiere: Hund 37,5–39,2 C, Katze 38,1–39,2 C. Das sind keine validierten subkutanen Grenzwerte und keine Fieberdiagnose. Beschwerden tierarztlich abklaeren. ID-only-Chips liefern keine Temperatur; die App schaetzt keine Werte.

Der Hinweis wird erst mit `Verstanden` dauerhaft akzeptiert. Neue/geloeschte App-Daten erfordern erneute Zustimmung; ein FAP-Update bei erhaltenen Daten nicht.

## Bauen

Im Projektverzeichnis:

```sh
python3 -m venv .venv
.venv/bin/python -m pip install ufbt==0.2.6
UFBT_HOME="$PWD/.ufbt" .venv/bin/ufbt update --branch=1.4.3
UFBT_HOME="$PWD/.ufbt" .venv/bin/ufbt
```

Fuer eine andere Firmware deren Version bei `--branch` angeben, zum Beispiel `--branch=1.5.1`.

Offizieller SDK-Fallback:

```sh
UFBT_HOME="$PWD/.ufbt" .venv/bin/ufbt update --url=https://update.flipperzero.one/builds/firmware/1.4.3/flipper-z-f7-sdk-1.4.3.zip
```

Host-Verhaltenstests:

```sh
mkdir -p build
clang -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -I. pet_fdxb.c pet_temperature.c pet_history.c pet_signal.c tests/test_pet_core.c -o build/test_pet_core
./build/test_pet_core
clang -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -Itests/store_adapter -I. pet_store.c pet_history.c tests/store_adapter/store_adapter.c tests/test_pet_store.c -o build/test_pet_store
./build/test_pet_store
clang -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -Itests/reader_adapter -I. pet_reader.c pet_signal.c tests/test_pet_reader.c -o build/test_pet_reader
./build/test_pet_reader
```

Installation ohne Firmwarewechsel: `UFBT_HOME="$PWD/.ufbt" .venv/bin/ufbt launch`, oder die gebaute FAP per qFlipper nach `/ext/apps/Tools/pet_temp_logger.fap` kopieren.

Buildausgabe: `dist/pet_temp_logger.fap`. qFlipper muss die serielle Verbindung freigeben, bevor `ufbt launch` zugreifen kann. Ausgefuehrte Nachweise und offene Geraeteabnahme stehen in [VERIFICATION.md](VERIFICATION.md).

## Daten und Bedienung

Daten liegen unter `/ext/apps_data/pet_temp_logger/`: `settings.ff` und pro Chip `pets/<chip-id>/profile.ff` plus `history.csv`. Namen werden nie als Pfade verwendet. CSV: `timestamp_local,temperature_c`, lokale RTC-Zeit als uint32 und Celsius mit Dezimalpunkt/zwei Stellen; UI zeigt eine Dezimalstelle. Der Siebentagezeitraum ist inklusive `[jetzt-604800, jetzt]`, nicht eine Kalenderwoche. Zukuenftige Eintraege bleiben sichtbar, zaehlen aber nicht zum Mittelwert.

`Neue Messung` im Hauptmenue scannt ohne vorherige Tierauswahl: Die Chip-ID ordnet die Messung dem Tier zu. Ein Scan erzeugt maximal eine ausstehende Messung. Erst `Speichern` schreibt sie; `Verwerfen`/Zurueck nicht. Bei unbekanntem Chip bietet die App `Anlegen` an; danach wird dieselbe Messung ohne zweiten Scan zum Speichern angezeigt. `Bearbeiten` erlaubt Name/Art und bestaetigtes Loeschen aller Messungen dieses Tieres, keinen Chipwechsel.

Waehrend `Chip suchen` zeigen Text, LED und ein leiser kurzer Ton die Signalqualitaet: `Kein Signal` / **Cyan** / still, `Signal 1/5` bis `4/5` / **Gelb** / Piepen von einmal pro Sekunde bis etwa dreimal, `Signal 5/5` / **Gruen** / fuenfmal pro Sekunde. Ein fertig gelesener Chip piept einmal. Der Ton ist der leiseste, den der Lautsprecher spielen kann; die Lautstaerke 0 und der Lautlosmodus des Flippers schalten ihn ab.

Die Stufe misst, wie genau die Signalflanken im 128-us-Raster eines FDX-B-Chips liegen. Sie steigt mit besserem Empfang, ist aber keine Entfernung und kein RSSI; das bietet die Hardware nicht. Auch andere ASK-Transponder koennen eine Stufe ausloesen, gelesen wird nur FDX-B.

Metadaten nutzen validierte Temp-/Backup-Dateien; Neuanlagen ein `.new`-Stagingverzeichnis, Loeschungen einen `delete.ff`-Tombstone. Das ist Wiederherstellung, **keine garantierte FAT-Atomaritaet bei Stromverlust**. Bei `Speicherstatus unklar` den Verlauf kontrollieren; dieselbe ausstehende Messung wird nicht erneut angehaengt. Vor Tests eigene Daten sichern; keine fremden App-Daten loeschen.

## Nachweisgrenzen

Hosttests und der digitale Smoke pruefen dekodierte Dictionarydaten, CSV und Fachlogik, nicht Funk, Furi-Dateisystem oder Pixel auf dem Display. Physische Abnahme braucht einen kompatiblen Flipper, beschreibbare microSD, unterstuetzten Thermochip und eine zweite Chip-ID. Gegenprobe: integriertes `125 kHz RFID -> Extra Actions -> Read ASK`. Tiere niemals fuer Grenztemperaturtests erwaermen/abkuehlen.

Quellen: [Flipper Animal Microchips](https://docs.flipper.net/zero/rfid/animal-microchips), [Merck rektale Referenzen](https://www.merckvetmanual.com/multimedia/table/normal-rectal-temperature-ranges), [FDX-B Firmware 1.4.3](https://github.com/flipperdevices/flipperzero-firmware/blob/1.4.3/lib/lfrfid/protocols/protocol_fdx_b.c).
