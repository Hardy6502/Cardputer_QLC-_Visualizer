# QLC+ Live DMX Visualizer & Remote für M5Stack Cardputer-Adv

Dieses Projekt verwandelt deinen **M5Stack Cardputer-Adv** (ESP32-S3) in einen mobilen, kabellosen **2D-DMX-Visualizer, Live-Diagnosemonitor und Mini-Controller** für **QLC+ (Q Light Controller Plus)**.

Der Cardputer empfängt die Live-DMX-Daten deiner *Virtual Console* per **Art-Net über WLAN** (entweder über einen bestehenden Router oder über einen eigenen integrierten **DMX-Hotspot**) und stellt Moving Heads sowie statische Scheinwerfer/PARs in Echtzeit auf dem 240 × 135 Pixel Farbdisplay dar. Alle Show-Konfigurationen werden über ein Python-Skript aus deinen `.qxw`-Projektdateien extrahiert und bequem über die **microSD-Karte** geladen.

---

## Inhaltsverzeichnis
1. [Funktionen & Highlights](#1-funktionen--highlights)
2. [Systemarchitektur](#2-systemarchitektur)
3. [Voraussetzungen](#3-voraussetzungen)
4. [Installation der Firmware (PlatformIO)](#4-installation-der-firmware-platformio)
5. [QLC+ Shows für die SD-Karte aufbereiten (Python)](#5-qlc-shows-für-die-sd-karte-aufbereiten-python)
6. [QLC+ für Art-Net (Empfang & Rückkanal) konfigurieren](#6-qlc-für-art-net-empfang--rückkanal-konfigurieren)
7. [Start-Ablauf & Bedienung am Cardputer-Adv](#7-start-ablauf--bedienung-am-cardputer-adv)
8. [Fehlerbehebung (Troubleshooting)](#8-fehlerbehebung-troubleshooting)

---

## 1. Funktionen & Highlights

* **Interaktive Netzwerk-Auswahl beim Start:** Wähle direkt auf dem Display zwischen **WLAN-Client** (Verbindung mit bestehendem Router) und **DMX-Hotspot / AP-Mode** (eigenes WLAN vom Cardputer). Auf einer eigenen Infoseite werden SSID, Passwort, IP-Adresse und verbundene Clients angezeigt, damit du dein Notebook bequem einrichten kannst.
* **Automatischer `.qxw`- & `.qxf`-Parser:** Ein Python-Skript liest deine QLC+-Projektdateien aus, erkennt gepatchte Fixtures, analysiert die zugehörigen `.qxf`-Kanaldefinitionen (16-Bit Pan/Tilt, Dimmer, RGBW, Farbrad-Segmente, Gobos, Shutter/Strobe) und markiert Scheinwerfer, die in deiner *Virtual Console* gesteuert werden.
* **Realistische Effekt-Visualisierung:**
  * **16-Bit Pan/Tilt-Präzision:** Verrechnet *Coarse*- und *Fine*-Kanäle für ruckelfreie Langsamfahrten.
  * **Strobe- & Shutter-Animation:** Lässt den Lichtkegel bei aktivem Strobe-Kanal im entsprechenden Takt blinken.
  * **Farbrad- & Gobo-Auswertung:** Zeigt auch bei Moving Heads ohne RGB-Mischung die echte Farbe des Farbrads sowie das aktive Gobo als Textlabel an.
* **Live-Diagnose & Ergonomie:**
  * **DMX-Kanal-Balkenmonitor (Taste `D`):** Zeigt alle Einzelkanäle (1–16) eines Fixtures als Live-Balken inkl. Hex-Werten.
  * **512-Kanal-Universum-Heatmap (Taste `U`):** Echtzeit-Matrix über alle 512 DMX-Kanäle für Universum 1–4.
  * **Signal-Hold, Akku-Anzeige & Dimmer:** Friert bei kurzem WLAN-Paketverlust den letzten Zustand ein (gelbe Status-LED), zeigt den Akkustand in Prozent an und erlaubt das Abdunkeln des Displays (`+` / `-`).
* **Bidirektionale QLC+-Remote:** Sendet per Art-Net-Rückkanal Befehle für **Blackout**, **Next Cue**, **Previous Cue** und **Fog/Smoke** direkt an QLC+ zurück.

---

## 2. Systemarchitektur

```text
+-----------------------+   Art-Net RX (Uni 1..4, UDP 6454)   +-----------------------------+

|  PC / Mac mit QLC+    |  =================================> |  M5Stack Cardputer-Adv      |
|  (Virtual Console)    |  <--------------------------------- |  (ESP32-S3 + 240x135 TFT)   |
+-----------------------+   Art-Net TX Remote (Uni 4, Ch 1-4) +-----------------------------+
           |                                                                 ^

           | .qxw Projektdatei                                               | liest beim Start
           v                                                                 |
+-----------------------+            kopieren auf FAT32              +-----------------------------+

|  batch_parse_qxw.py   |  ---------------------------------> |  microSD-Karte              |
|  (Python-Konverter)   |                                     |  /wifi.json & /qlc_shows/   |
+-----------------------+                                     +-----------------------------+
```

---

## 3. Voraussetzungen

### Hardware
* **M5Stack Cardputer-Adv** (ESP32-S3FN8)
* **microSD-Karte** (formatiert als **FAT32**, empfohlen ≤ 32 GB)
* Notebook mit QLC+ (Verbindung wahlweise über Router oder direkt über den DMX-Hotspot des Cardputers)

### Software
* **VS Code** mit der Erweiterung **PlatformIO IDE**
* **Python 3.7+** (keine externen `pip`-Pakete erforderlich – nutzt nur die Python-Standardbibliothek)
* **QLC+ (v4.x)**

---

## 4. Installation der Firmware (PlatformIO)

1. Erstelle in VS Code über **PIO Home → New Project** ein neues Projekt:
   * **Board:** `M5Stack StampS3` (oder `Espressif ESP32-S3-DevKitC-1`)
   * **Framework:** `Arduino`
2. Passe deine `platformio.ini` im Projektverzeichnis an:

```ini
[env:m5stack-cardputer-adv]
platform = espressif32
board = m5stack-stamps3
framework = arduino
monitor_speed = 115200

build_flags =
    -DARDUINO_USB_CDC_ON_BOOT=1
    -DARDUINO_USB_MODE=1

lib_deps =
    m5stack/M5Cardputer@^1.1.1
    m5stack/M5Unified@^0.2.5
    m5stack/M5GFX@^0.2.6
    rstephan/ArtnetWifi@^1.6.1
    bblanchon/ArduinoJson@^7.2.0
```

3. Kopiere den C++-Quellcode in die Datei `src/main.cpp`.
4. Verbinde den Cardputer-Adv per USB-C-Kabel mit deinem Rechner und klicke unten in der VS-Code-Statusleiste auf **Upload (`→`)**.
   * *Hinweis:* Falls der serielle Port beim allerersten Upload nicht erkannt wird, halte beim Einstecken des USB-Kabels die kleine Taste **G0** am Stamp-Modul gedrückt.
   ## 5. QLC+ Shows für die SD-Karte aufbereiten (Python)

1. Lege deine QLC+-Projektdateien (`.qxw`) in einen Ordner (z. B. `./meine_shows`).
   * *Tipp:* Wenn du eigene Fixture-Definitionen (`.qxf`) verwendest, lege diese ebenfalls in denselben Ordner oder ins Arbeitsverzeichnis des Skripts, damit Kanäle, Farbräder und Gobos exakt ausgelesen werden.
2. Führe das Python-Skript im Terminal aus:

```bash
# Einen ganzen Ordner mit mehreren .qxw-Dateien konvertieren:
python batch_parse_qxw.py ./meine_shows

# Oder einzelne Dateien angeben:
python batch_parse_qxw.py club_setup.qxw theater.qxw
```

3. Das Skript erzeugt einen Ordner **`sd_export/`** mit folgender Struktur:

```text
sd_export/
 ├── wifi.json                  <-- Zentrale WLAN- & Hotspot-Konfiguration
 └── qlc_shows/
      ├── club_setup.json       <-- Konvertierte Show 1
      └── theater.json          <-- Konvertierte Show 2
```

4. Öffne `sd_export/wifi.json` mit einem Texteditor und passe deine Daten an (das Hotspot-Passwort muss mindestens 8 Zeichen lang sein):

```json
{
  "ssid": "DEIN_ROUTER_WLAN",
  "pass": "DEIN_ROUTER_PASSWORT",
  "ap_ssid": "Cardputer-DMX",
  "ap_pass": "12345678",
  "remote_universe": 3
}
```

5. Kopiere den gesamten **Inhalt** von `sd_export/` (`wifi.json` und den Ordner `qlc_shows`) direkt in das Hauptverzeichnis deiner FAT32-formatierten microSD-Karte und stecke sie in den Cardputer-Adv.

---

## 6. QLC+ für Art-Net (Empfang & Rückkanal) konfigurieren

### A) DMX-Ausgabe an den Cardputer senden (Visualizer)
1. Verbinde dein Notebook entweder mit demselben Router wie den Cardputer oder direkt mit dem WLAN **`Cardputer-DMX`** (Passwort: `12345678`).
2. Öffne dein Projekt in **QLC+** und wechsle unten auf den Tab **Inputs/Outputs**.
3. Wähle links **Universe 1** aus und setze rechts einen Haken bei **Output** neben **ArtNet** für deine WLAN-Schnittstelle (im Hotspot-Modus erkennbar an der IP `192.168.4.x`).
4. Klicke unten auf das **Werkzeug-Symbol (Konfiguration)** des Art-Net-Plugins und stelle den **Transmission Mode** auf **Full**, damit Bewegungen flüssig übertragen werden.

### B) Optional: QLC+ vom Cardputer aus fernsteuern (Remote-Rückkanal)
Der Cardputer sendet Tastenbefehle als Art-Net-DMX auf **Universum 4** (`remote_universe: 3`, 0-basiert):
* **Kanal 1:** Blackout Toggle (`B` oder `Space`)
* **Kanal 2:** Next Cue Impuls (`N`)
* **Kanal 3:** Previous Cue Impuls (`P`)
* **Kanal 4:** Fog / Smoke Toggle (`F`)

So richtest du den Rückkanal in QLC+ ein:
1. Gehe in QLC+ auf **Inputs/Outputs → Universe 4** und setze einen Haken bei **Input** neben **ArtNet** (für deine WLAN-Schnittstelle).
2. Wechsle in deine **Virtual Console** (im Entwurfsmodus), öffne die Eigenschaften eines Buttons oder einer Cuelist (z. B. *Next Cue* oder *Blackout*) und wähle unter **External Input → Auto Detect** aus.
## 7. Start-Ablauf & Bedienung am Cardputer-Adv

### Schritt 1: Netzwerk-Auswahl (`NETZWERK-MODUS WAEHLEN`)
Direkt nach dem Einschalten zeigt der Cardputer beide Verbindungsarten inklusive der konfigurierten Zugangsdaten an:

| Taste | Funktion |
| :--- | :--- |
| **`;` / `.`** | Zwischen Option `[1]` (WLAN-Client) und Option `[2]` (DMX-Hotspot) wechseln |
| **`1`** | Direkt mit konfiguriertem Router-WLAN verbinden |
| **`2`** | Direkt den eigenen DMX-Hotspot (AP-Mode) starten |
| **`Enter`** | Markierte Option starten |

### Schritt 2: Verbindungs-Infoseite
Nach dem Start des Netzwerks zeigt das Display übersichtlich **SSID, Passwort, IP-Adresse des Cardputers** sowie die Anzahl verbundener Clients an. Sobald dein Notebook verbunden ist, drückst du **`Enter`**, um zur Show-Auswahl zu gelangen.

### Schritt 3: Show-Auswahlmenü

| Taste | Funktion |
| :--- | :--- |
| **`;` / `.`** | Show in der Liste auswählen |
| **`Enter`** | Ausgewählte Show laden & Live-Visualizer starten |
| **`W`** | Zurück zur Netzwerk-Auswahl (Wechsel zwischen WLAN & Hotspot) |
| **`R`** | SD-Karte neu einlesen (nach Kartenwechsel) |

### Schritt 4: Live-Visualizer & Diagnose
* **Status-LED oben links:**
  * **Grün:** Live-DMX-Pakete treffen aktiv ein.
  * **Gelb:** Signalverlust (letzte Positionen/Farben bleiben eingefroren).
  * **Rot:** Noch keine Daten empfangen.

| Taste | Bereich | Funktion |
| :--- | :--- | :--- |
| **`,` / `/`** | Navigation | Zwischen **Gesamtübersicht** und **Einzel-Fixture-Detailansicht** blättern |
| **`D`** | Diagnose | **DMX-Kanal-Balkenmonitor** (Ch 1–16 mit Hex-Werten) ein-/ausschalten |
| **`U`** | Diagnose | **512-Kanal-Universum-Heatmap** öffnen (`1`–`4` wechselt das Universum) |
| **`B` / `Space`** | Remote | **Blackout** umschalten (sendet Ch 1 auf Remote-Universum) |
| **`N` / `P`** | Remote | **Next Cue** (Ch 2) / **Previous Cue** (Ch 3) in QLC+ auslösen |
| **`F`** | Remote | **Fog / Smoke** (Ch 4) ein-/ausschalten |
| **`+` / `-`** | System | Display-Helligkeit erhöhen oder abdunkeln |
| **`M`** | System | Zurück ins Show-Auswahlmenü wechseln |

---

## 8. Fehlerbehebung (Troubleshooting)

* **`FEHLER: Keine SD-Karte!`**
  * Prüfe, ob die microSD-Karte vollständig eingerastet und als **FAT32** (nicht exFAT oder NTFS) formatiert ist.
* **`Ordner /qlc_shows fehlt!`**
  * Kopiere den *Inhalt* von `sd_export/` (`wifi.json` und den Ordner `qlc_shows`) direkt ins Hauptverzeichnis der SD-Karte – nicht den übergeordneten Ordner `sd_export`.
* **Status-LED bleibt rot (keine DMX-Daten):**
  * Prüfe in QLC+ unter *Inputs/Outputs*, ob der Haken bei **Output** neben der richtigen WLAN-Karte gesetzt ist. Im Hotspot-Modus muss die Netzwerkkarte eine IP aus dem Bereich `192.168.4.x` haben.
  * Deaktiviere testweise die Firewall für QLC+, falls UDP-Pakete auf Port `6454` blockiert werden.
* **Moving Head wird nur als runder Spot angezeigt:**
  * Lege die `.qxf`-Datei des Fixtures neben `batch_parse_qxw.py` ab und führe das Skript erneut aus, damit Pan- und Tilt-Kanäle erkannt werden.
  