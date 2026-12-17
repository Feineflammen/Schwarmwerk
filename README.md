<p align="center"><img src="docs/logo.png" alt="Schwarmwerk" width="420"></p>

# Schwarmwerk

Ein Synthesizer als VST3-Plug-in für Windows x64. Schwarmwerk lässt bis zu 1024 Oszillatoren in vier Gruppen gleichzeitig klingen. Mit dem Modulationsrad gleitet jede gespielte Taste stufenlos vom Dur-Akkord über den Grundton bis zum Moll-Akkord.

- Bis zu 1024 Oszillatoren, 16 Stimmen polyphon
- Sweep Dur ↔ Grundton ↔ Moll über Modulationsrad, Pitchbend-Rad oder Automation
- Vier Gruppen mit Wellenform, Tune, Detune, Wanderung, Tempo, Pegel und Stereobreite
- Hüllkurve mit Attack, Decay, Sustain und Release, Tiefpassfilter mit eigener Hüllkurve und Anschlagdynamik
- Neun Werksklänge, eigene Presets als Datei
- MIDI-Learn für alle Regler, Sustain-Pedal, Channel- und Poly-Aftertouch
- LED-Matrix, die jeden Oszillator zeigt, und eine MIDI-Anzeige

![Oberfläche von Schwarmwerk](docs/oberflaeche.png)

Die ausführliche Anleitung steht in [LIESMICH.txt](LIESMICH.txt).

## Installation

1. Unter [Releases](../../releases/latest) die Datei `Schwarmwerk-Windows-x64.zip` laden und entpacken.
2. Den ganzen Ordner `Schwarmwerk.vst3` nach `C:\Program Files\Common Files\VST3` kopieren.
3. In der 64-Bit-DAW die Plug-ins neu einlesen und Schwarmwerk als Instrument auf einer MIDI-Spur laden.

## Selbst bauen

Mit Visual Studio 2022 (Desktopentwicklung mit C++) und CMake ab 3.20 im Hauptordner:

```
cmake -S source -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

Das fertige Plug-in liegt danach in `build\Release\Schwarmwerk.vst3`. Die nötigen Header aus dem Steinberg VST 3 SDK (v3.8.0) liegen in `source/Steinberg` bei. Weitere Bibliotheken braucht es nicht.

## Lizenz und Entstehung

Schwarmwerk ist freie Software unter der [GNU General Public License, Version 3](https://www.gnu.org/licenses/gpl-3.0.de.html). Jeder darf es kostenlos benutzen, weitergeben und verändern. Wer eine veränderte Fassung weitergibt, muss sie ebenfalls unter der GPLv3 und mit Quellcode weitergeben. Der vollständige Lizenztext steht in [LICENSE](LICENSE).

Idee, Vorgaben und Tests kommen von Feine Flammen. Alle Klänge entstehen per Synthese, es stecken keine Aufnahmen darin.

Schwarmwerk ist ein Hobbyprojekt ohne Gewähr. Es enthält Schnittstellen aus dem Steinberg VST 3 SDK (MIT-Lizenz, siehe `source/Steinberg/LICENSE.txt`). VST ist eine Marke der Steinberg Media Technologies GmbH; Schwarmwerk ist kein Produkt von Steinberg.

[Impressum](https://feineflammen.de/impressum/) · [feineflammen.de](https://feineflammen.de)
