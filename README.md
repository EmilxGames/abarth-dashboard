# Abarth Dashboard

Cruscotto digitale aggiuntivo per **Abarth 595 (1.4 T-Jet)** su display touch
da 7" **Guition JC1060P470C** (ESP32-P4 + ESP32-C6). Legge i dati della
centralina tramite dongle **OBD Bluetooth LE** (vLinker FD), **OBD Wi-Fi** o
**CAN diretto** e li mostra con un'interfaccia LVGL 9 a 60 FPS: giri, turbo,
temperature, pressioni, tensione, consumi, autonomia, computer di bordo,
guida a risparmio, allarmi e codici errore.

> Firmware nativo **ESP-IDF 5.4.5** (cartella `main/`). La vecchia versione
> PlatformIO/Arduino (`src/`, `platformio.ini`) è rimasta solo come archivio
> storico e **non** viene più compilata.

Stato attuale (8 dicembre 2026): firmware flashato sul display e provato al
banco, avvio pulito nella UI Moderno, NVS al 20%, ~200 KB di RAM interna
libera a regime. Lo storico completo delle modifiche è in
[CHANGELOG.md](CHANGELOG.md).

## Documentazione

| File | Contenuto |
|---|---|
| [README.md](README.md) | questa pagina: cosa fa, hardware, compilare, flashare, ripristinare |
| [docs/IMPOSTAZIONI.md](docs/IMPOSTAZIONI.md) | tutte le voci del menu Impostazioni e le chiavi salvate in memoria |
| [docs/ARCHITETTURA.md](docs/ARCHITETTURA.md) | come funziona dentro: task, dati, consumi, salvataggi, memoria, limiti noti |
| [CHANGELOG.md](CHANGELOG.md) | storico delle versioni e dei lavori fatti |
| [README_MIGRATION.md](README_MIGRATION.md) | note storiche sul passaggio da PlatformIO a ESP-IDF |

## Funzioni principali

- **Due interfacce**, scelte in Impostazioni > Display (si applicano al riavvio):
  - **Moderno** (UI v2, consigliata): pagine a schede scorrevoli GUIDA,
    TEMPERATURE, PRESSIONI, ELETTRICO, PERSONALE, CONSUMI più IMPOSTAZIONI.
    L'ordine e la visibilità delle pagine si possono cambiare. Ci sono 4
    colori d'accento, gli sfondi, il banner allarmi, il centro notifiche
    (campanella), il tasto Home e l'ingranaggio rapido.
  - **Classica** (UI v1): l'interfaccia originale a manometri, usata anche
    come ripiego automatico se la Moderno non riesce ad avviarsi.
- **Collegamento all'auto**: dongle BLE OBD (predefinito, vLinker FD in modalità
  iPhone/BLE), dongle Wi-Fi OBD (socket TCP) oppure CAN diretto su due reti
  (C-CAN motore 500 kbps e B-CAN carrozzeria 50 kbps) tramite moduli WeAct
  ISOCANFD. Il C-CAN parte sempre in **solo ascolto**.
- **Computer di bordo** con 4 contatori: *Viaggio*, che si azzera da solo
  dopo 4 h di sosta, *Parziale*, *Dal rifornimento* e *Totale*. Ognuno ha
  km, litri, media, tempo e velocità media.
- **Consumi**: la portata carburante viene dal PID 5E. In alternativa usa il
  MAF (PID 10) o, come ultima scelta, una stima speed-density (giri, MAP, IAT,
  lambda). La taratura si corregge da sola a ogni rifornimento.
- **Rifornimenti**: vengono rilevati in automatico dal livello del serbatoio.
  Lo storico è su SD; mostra autonomia e statistiche.
- **Guida a risparmio**: confronta il ritmo attuale con la media. Indica
  litri, € e km risparmiati, la velocità ideale imparata, un eco score
  da 0 a 100 e i record.
- **Riscaldamento olio**: temperatura olio stimata, countdown di riscaldamento
  e avviso giri a freddo.
- **Allarmi** standard (acqua, olio, turbo, batteria, giri a freddo) e fino
  a 10 personalizzati, con soglia, durata e ripetizione.
- **Diagnostica ECU**: lettura codici errore (Mode 03). La cancellazione
  (Mode 04) funziona solo a motore spento e auto ferma, con doppia conferma.
- **Luminosità automatica** in base ad alba e tramonto (da latitudine e
  longitudine) o a orari fissi.
- **MicroSD**: registrazione della telemetria in CSV, file dei contatori e
  del registro rifornimenti, aggiornamento firmware da `update.bin`.
- **Web server** (avviato a mano, si spegne dopo 10 min): scarica e cancella
  la telemetria e carica un firmware nuovo via browser (OTA).
- **Orologio RTC** con sincronizzazione via Wi-Fi.
- **Modalità simulazione** con dati sintetici realistici, per provare
  tutto senza auto. In auto va **disattivata**.

## Hardware

| Componente | Note |
|---|---|
| Display Guition **JC1060P470C** (7", 1024×600, MIPI-DSI, touch GT911) | ESP32-P4 rev 1.3, 32 MB PSRAM, 16 MB flash, MicroSD |
| ESP32-C6 a bordo | Wi-Fi e Bluetooth via `esp_hosted` (SDIO). Firmware del C6 **lasciato com'è** (vedi Limiti noti) |
| Dongle **vLinker FD** BLE | modalità iPhone/BLE, servizio GATT `0xFFF0` (RX `0xFFF1`, TX `0xFFF2`) |
| Opzionale: 2× **WeAct ISOCANFD V1** | CAN diretto. C-CAN su GPIO 20/21, B-CAN su GPIO 32/33. Servono sia 5 V sia 3,3 V. Il jumper 120 Ω resta aperto. Lo schema è nel display: Impostazioni > Schema collegamenti |
| Alimentazione | USB sotto chiave (si spegne col quadro) |

Pin del pannello: reset LCD GPIO5, touch I2C SDA/SCL GPIO7/8, retroilluminazione
PWM GPIO23 (`main/display/board.cpp`).

## Struttura del codice

```
abarth-dashboard/
├── CMakeLists.txt, sdkconfig, sdkconfig.defaults, partitions.csv
├── dependencies.lock          # versioni esatte dei componenti (LVGL 9.6.0~1, NimBLE 2.5.0, ...)
├── main/
│   ├── main.cpp               # avvio: NVS, display, SD, impostazioni, task, UI
│   ├── can/                   # CAN diretto (TWAI0/TWAI1), politica di trasmissione sicura
│   ├── config/                # impostazioni (NVS), allarmi, luminosità, riscaldamento olio,
│   │                          # computer di bordo, consumi, rifornimenti, eco, notifiche
│   ├── data/                  # data store thread-safe dei valori (Metric + timestamp)
│   ├── display/               # pannello MIPI-DSI, touch, porting LVGL (rotazione PPA)
│   ├── obd/                   # BLE/Wi-Fi stream, client ELM327, tabelle PID, task OBD
│   ├── storage/               # SD, salvataggi atomici, telemetria, RTC, OTA, web server
│   ├── ui/                    # UI Classica (v1) + splash
│   └── ui_v2/                 # UI Moderno: pagine, widget, Impostazioni, sfondi, font
├── test/host/                 # test sul computer della logica pura (./run.sh)
├── tools/                     # patch ESP-IDF, generatori font/icone, decoder screenshot
├── src/, platformio.ini       # vecchia versione Arduino (solo archivio)
└── docs/                      # documentazione
```

## Compilare

### 1. ESP-IDF 5.4.5 con le patch per ESP32-P4

```bash
mkdir -p ~/esp && cd ~/esp
git clone -b v5.4.5 --recursive https://github.com/espressif/esp-idf.git
cd esp-idf
./install.sh esp32p4
git apply --3way /percorso/abarth-dashboard/tools/esp-idf-v5.4.5-p4.patch
```

La patch `tools/esp-idf-v5.4.5-p4.patch` è **necessaria**. Fa due cose:

- `esp_memory_utils.h`: la memoria TCM (0x30000000–0x30200000) conta come
  RAM interna;
- `heap_idf.c`: sul P4 il controllo del TCB di FreeRTOS usa solo
  `esp_ptr_internal`, e il controllo dello stack è disattivato.

Senza la patch le task create in TCM fanno fallire gli assert all'avvio.

Se `export.sh` si lamenta di `tree_sitter` o di `gdb`/`openocd` mancanti:

```bash
~/.espressif/python_env/idf5.4_py3.9_env/bin/pip install tree_sitter tree_sitter_c
```

```bash
/usr/bin/python3 ~/esp/esp-idf/tools/idf_tools.py install --targets esp32p4
```

Se sul Mac è installato un Python più nuovo (per esempio 3.15), `export.sh`
non trova il venv. Mettere `/usr/bin` davanti nel PATH, come qui sotto.

### 2. Build

```bash
cd abarth-dashboard
export PATH=/usr/bin:$PATH && source ~/esp/esp-idf/export.sh && idf.py build
```

I componenti esterni (`managed_components/`) si scaricano da soli secondo
`dependencies.lock`.

Opzioni di build utili:

- `-DABARTH_FLASH_TRACE=1` attiva il tracciamento delle scritture in flash
  (`main/flash_trace.c`). Serve a cercare la causa dei lampi del display;
  è spento di norma.
- `CONFIG_ABARTH_SCROLL_BENCH` attiva il benchmark FPS con scroll automatico.

### 3. Test della logica (sul computer)

```bash
sh test/host/run.sh
```

Prova layout PERSONALE, ordine pagine, calcoli dei consumi e guida a risparmio.

## Flashare

Porta seriale USB del display: di solito `/dev/cu.usbmodem11201` su Mac.
L'app va scritta su **entrambi gli slot OTA**, perché il rollback è attivo e
il bootloader può avviare l'uno o l'altro:

```bash
~/.espressif/python_env/idf5.4_py3.9_env/bin/python -m esptool --chip esp32p4 -p /dev/cu.usbmodem11201 -b 921600 write_flash 0x2000 build/bootloader/bootloader.bin 0x8000 build/partition_table/partition-table.bin 0x20000 build/abarth-dashboard.bin 0x420000 build/abarth-dashboard.bin
```

In alternativa ci sono due strade senza cavo:

- copiare il file come `update.bin` nella radice della MicroSD e riavviare,
  oppure usare Impostazioni > MicroSD e log > Aggiorna da MicroSD;
- caricarlo dalla pagina del web server (Impostazioni > Web Server).

In tutti e due i casi l'immagine viene verificata prima dell'installazione.

### Mappa della flash (`partitions.csv`, 16 MB)

| Partizione | Offset | Dimensione | Uso |
|---|---|---|---|
| nvs | 0x9000 | 24 KB | impostazioni (~20% usato) |
| otadata | 0xF000 | 8 KB | slot OTA attivo |
| phy_init | 0x11000 | 4 KB | taratura radio |
| ota_0 | 0x20000 | 4 MB | firmware |
| ota_1 | 0x420000 | 4 MB | firmware (copia / aggiornamento) |
| storage | 0x820000 | 7,75 MB | dati; gli ultimi 64 KB tengono la copia dell'NVS prima di un'eventuale cancellazione |
| coredump | 0xFE0000 | 128 KB | core dump dopo un crash (`idf.py coredump-info`) |

## Backup e ripristino

Prima di ogni lavoro importante viene fatto un backup in
`../backups/<data>-<nome>/` (fuori dal repository, perché contiene anche
l'NVS con le password Wi-Fi). Il backup più completo è
`backups/20261207-pre-migliorie/`, con il dump della flash intera da 16 MB
(`flash_full.bin`), l'NVS, i bin, l'elf, lo sdkconfig e uno zip dei sorgenti.

Ripristino totale dal dump (riporta il display esattamente a quel momento):

```bash
~/.espressif/python_env/idf5.4_py3.9_env/bin/python -m esptool --chip esp32p4 -p /dev/cu.usbmodem11201 -b 921600 write_flash 0x0 flash_full.bin
```

Per fare un nuovo dump completo:

```bash
~/.espressif/python_env/idf5.4_py3.9_env/bin/python -m esptool --chip esp32p4 -p /dev/cu.usbmodem11201 -b 921600 read_flash 0x0 0x1000000 flash_full.bin
```

Il codice è anche su GitHub: `main` contiene sempre l'ultima versione
funzionante.

## Risoluzione problemi

- **Dopo 2 avvii falliti si apre la UI Classica.** È il ripiego
  automatico (contatore in RAM RTC, si azzera allo spegnimento). Rimettere
  *Moderno* in Impostazioni > Display e riavviare.
- **Riavvii continui subito all'accensione** (`assert ... esp_startup_start_app`
  o `vApplicationGetIdleTaskMemory`). Prima che parta lo scheduler, l'heap
  interno è solo la SRAM bassa (~100 KB). Ogni KB in più di variabili globali
  lo riduce. Il margine si legge come `_heap_start_low` in
  `build/*.map`: oggi è 0x4FF1FC80, e il problema compariva sopra circa
  0x4FF21500. I buffer grandi vanno allocati al primo uso, in PSRAM se
  possibile. `DRAM_ATTR` non aiuta. Vedi [docs/ARCHITETTURA.md](docs/ARCHITETTURA.md).
- **Lampi blu del display.** Ogni scrittura in flash ferma per un attimo la
  cache. Per questo i contatori vanno in NVS solo a motore spento o al
  massimo ogni 10 minuti; la SD invece si scrive ogni 30 s.
- **Il dongle non viene trovato.** Il vLinker va messo in modalità
  iPhone/BLE: il C6 non supporta il Bluetooth Classic.
- **Valori finti o contatori strani in auto.** Controllare che la
  simulazione sia spenta (Impostazioni > Sistema > Simulazione dati; per
  attivarla serve prima la Modalità debug).
- **`—` su alcuni valori.** La centralina non risponde a quel PID
  (`NO DATA`). Quella della 595 su cui è montato non risponde a MAF, lambda 0x24,
  rail, EGT e boost Mode 22; risponde invece al 5E (portata carburante).
- **Avviso "Version mismatch ... Upgrade co-proc" nel log.** È normale, vedi
  sotto.

## Limiti noti

- Il firmware del C6 (esp_hosted slave) è la 2.1.0, mentre il P4 usa la
  2.12.0: nel log compare un avviso di versione. Wi-Fi e Bluetooth
  funzionano, quindi si è **scelto di non aggiornarlo**: il display è un
  pezzo unico e un aggiornamento fallito del C6 richiederebbe di aprirlo.
- Il frame B-CAN 0x420 "odometro" non è verificato. I km vengono dalla
  velocità integrata nel tempo.
- Avvisi già presenti e innocui nel log: `rpc_rsp` di esp_hosted, GT911 all'avvio.

## Sicurezza

Con OBD il firmware legge e basta (Mode 01/03/22). La cancellazione dei
codici (Mode 04) richiede motore spento, auto ferma e doppia conferma. Sul
C-CAN il display resta in ascolto passivo, salvo che lo si cambi a mano.
Le password Wi-Fi stanno solo nella memoria NVS del display, mai nel
repository. Il display va montato in modo che non distragga e non copra la
visuale.

## Licenza

MIT, vedi [LICENSE](LICENSE).
