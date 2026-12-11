# wifi_csi – WLAN-Bewegungserkennung für ESPHome

Externe ESPHome-Komponente, die per WLAN **Channel State Information (CSI)** Bewegung im Raum erkennt – ohne zusätzlichen Sensor. Ein einzelner ESP32 und der vorhandene Router genügen.

## Funktionsweise

1. Der ESP32 pingt in kurzem Abstand (Standard: 30 ms) das Gateway. Jede Antwort ist ein empfangenes WLAN-Paket.
2. Für jedes Paket liefert die WLAN-Hardware die CSI, also die Amplitude je OFDM-Subträger.
3. Pro Paket wird die **Turbulenz** berechnet: Standardabweichung geteilt durch Mittelwert der Amplituden. Dadurch spielt die absolute Signalstärke keine Rolle.
4. Über ein gleitendes Fenster (Standard: 100 Pakete) wird die Streuung der Turbulenz bestimmt. Das Ergebnis ist der **Score**.
5. Ein Schwellwert mit Hysterese und Haltezeit macht daraus den Binary Sensor `motion`.

Bewegt sich jemand zwischen ESP32 und Router (oder in deren Umgebung), ändert sich die Mehrwegeausbreitung, und der Score steigt.

## Anforderungen

| Anforderung | Details |
|---|---|
| Chip | ESP32, ESP32-S2, ESP32-S3, ESP32-C3. ESP32-C5/C6 sind im Code vorgesehen, aber ungetestet. **Nicht** ESP8266. |
| Framework | **ESP-IDF** (`esp32: framework: type: esp-idf`). Mit Arduino ist CSI nicht verfügbar. |
| ESPHome | Konfiguration validiert mit ESPHome 2026.11.3. |
| WLAN | 2,4 GHz, ESP32 im Station-Modus verbunden. |
| Router | Muss ICMP-Echo (Ping) beantworten. Alternativ ein anderes Gerät per `ping_target` angeben, das zuverlässig antwortet. |
| Energiesparen | `wifi: power_save_mode: none` ist Pflicht, sonst kommen zu wenige Pakete an. |
| Stromversorgung | Dauerbetrieb am Netzteil (die Komponente erzeugt ständig WLAN-Verkehr). Batteriebetrieb ist nicht sinnvoll. |
| Ressourcen | Kein PSRAM nötig. Der Ringpuffer belegt nur wenige hundert Bytes. |

`CONFIG_ESP_WIFI_CSI_ENABLED` wird von der Komponente automatisch in die sdkconfig geschrieben.

## Installation

Ordnerstruktur neben deiner YAML:

```
wifi-presence.yaml
components/
  wifi_csi/
    __init__.py
    wifi_csi.h
    wifi_csi.cpp
```

Aus einem Git-Repository:

```yaml
external_components:
  - source: github://embinotec/embinotec-esphome-ec.git)
    components: [wifi-csi]
    refresh: always
```

## Minimalbeispiel

```yaml
esphome:
  name: wifi-presence

esp32:
  board: esp32dev
  framework:
    type: esp-idf

wifi:
  ssid: !secret wifi_ssid
  password: !secret wifi_password
  power_save_mode: none

logger:
  level: DEBUG

api:
ota:
  - platform: esphome

external_components:
  - source:
      type: local
      path: components

wifi-csi:
  motion:
    name: "WLAN Bewegung"
    id: wifi_move
  score:
    name: "WLAN Bewegungs-Score"
    id: wifi_move_id
  threshold_on: 4.0
  threshold_off: 2.4
```

## Konfigurationsoptionen

| Option | Standard | Beschreibung |
|---|---|---|
| `motion` | – | Binary Sensor (Device Class `motion`). Alle üblichen Binary-Sensor-Optionen möglich. |
| `score` | – | Sensor mit dem Bewegungs-Score (dimensionslos). Dient vor allem zum Einstellen der Schwellwerte. |
| `window_size` | `100` | Anzahl Pakete im gleitenden Fenster (20–500). Größer = ruhiger, aber träger. |
| `update_interval` | `1s` | Wie oft der Score berechnet und der Zustand aktualisiert wird. |
| `threshold_on` | `2.0` | Score ab dem `motion` auf **ON** geht. |
| `threshold_off` | `1.2` | Score, unter den er fallen muss, damit die Haltezeit ablaufen kann. Muss ≤ `threshold_on` sein. |
| `off_delay` | `30s` | Haltezeit: So lange bleibt `motion` nach der letzten Bewegung auf ON. |
| `ping_interval` | `30ms` | Abstand der Pings. Kleiner = mehr Pakete pro Sekunde, mehr Last auf Router und ESP. |
| `ping_target` | Gateway | IPv4-Adresse des Ping-Ziels. Standard ist das per DHCP erhaltene Gateway. |

## Schwellwerte einstellen (Kalibrierung)

Die Standardwerte sind nur Startpunkte. Wie stark der Score ausschlägt, hängt von Raum, Aufstellung und Router ab.

1. Logger auf `DEBUG` setzen und den Score-Sensor anlegen (z. B. in Home Assistant als Verlaufsgraph).
2. Raum verlassen bzw. ruhig halten und den Score einige Minuten beobachten. Das ist der **Ruhepegel**.
3. Im Raum bewegen (gehen, Arme bewegen) und den Score beobachten. Das ist der **Bewegungspegel**.
4. `threshold_off` knapp über den höchsten Ruhewert setzen, `threshold_on` deutlich darüber, aber unter die typischen Bewegungswerte.
5. `off_delay` nach Bedarf wählen (siehe Einschränkungen).
6. Logger-Level danach wieder auf `INFO` stellen.

## Aufstellung

- ESP32 so platzieren, dass der Bereich, den du überwachen willst, zwischen ESP32 und Router liegt oder in dessen Nähe.
- Feste Position, nicht direkt neben dem Router und nicht hinter großen Metallflächen.
- Nach dem Verschieben des ESP32 oder des Routers neu kalibrieren.
- Ein häufiger Kanalwechsel des Routers (Auto-Kanal) kann den Score kurzzeitig stören.

## Einschränkungen

- Es wird **Bewegung** erkannt, keine ruhende Anwesenheit. Eine Person, die still sitzt oder schläft, wird kaum erfasst. Eine längere `off_delay` (mehrere Minuten) überbrückt das teilweise, ersetzt aber keinen echten Präsenzsensor (z. B. mmWave).
- Haustiere, Lüfter, Vorhänge im Luftzug und Bewegung im Nachbarraum können Ausschläge verursachen.
- Starker WLAN-Verkehr oder ein überlasteter Router kann die Paketrate senken.
- Die Methode liefert keine Ortung und keine Personenzählung.
- Die Komponente erzeugt dauerhaft Ping-Verkehr (ca. 30 Pakete pro Sekunde mit Standardeinstellungen).

## Fehlersuche

| Symptom | Mögliche Ursache und Lösung |
|---|---|
| Log: `Too few CSI packets … is the router answering pings?` | Router blockiert Ping, oder `ping_target` ist falsch. Anderes Ziel setzen und prüfen, ob es antwortet. |
| Log: `esp_wifi_set_csi failed` | CSI nicht in der Firmware aktiv. Prüfen, ob ESP-IDF als Framework genutzt wird, und sauber neu bauen (Build-Ordner löschen). |
| Log: `No gateway address available yet` | Noch keine IP vom DHCP. Wird alle 5 s erneut versucht. Bei festem Problem `ping_target` setzen. |
| Score schwankt auch bei leerem Raum stark | `power_save_mode: none` prüfen, `window_size` erhöhen, ESP32 näher an den Router oder an eine andere Stelle setzen. |
| Score bleibt immer niedrig | Schwellwerte zu hoch, oder zu wenig Pakete. Mit `logger: level: VERBOSE` die Paketrate prüfen. |
| `motion` bleibt dauerhaft ON | `threshold_off` liegt unter dem Ruhepegel. Höher setzen. |
| Kompilierfehler wegen `wifi_csi_config_t` oder `ping_sock.h` | Chip oder ESP-IDF-Version abweichend. Fehlermeldung und Chip-Typ notieren. |

## Logging

- `DEBUG`: Score und Paketrate pro Update-Intervall.
- `VERBOSE`: zusätzlich Anzahl neuer Pakete und Fensterfüllung.