# Architettura del firmware

Questo documento spiega come funziona il firmware al suo interno e le regole
da rispettare quando lo si modifica. Riferimenti: ESP32-P4 rev 1.3,
ESP-IDF 5.4.5 con la patch in `tools/`, LVGL 9.6.0~1 ed esp-nimble-cpp 2.5.0.

## Avvio (`main/main.cpp`)

1. **NVS.** Se va cancellata (pagine piene o versione nuova), prima viene
   copiata negli ultimi 64 KB della partizione `storage`
   (`backup_nvs_before_erase`). Poi si stampa nel log quanto è occupata
   (`log_nvs_usage`), con un avviso dall'80% in su.
2. **Pannello.** Il pannello resta in reset nei primi istanti, per evitare
   lampi. Poi partono il touch e il port LVGL.
3. **MicroSD.** Se c'è `update.bin`, l'immagine viene verificata, installata
   e il file rinominato. Poi partono le impostazioni, l'RTC e la luminosità
   automatica.
4. **Collegamento** all'auto (BLE, Wi-Fi o CAN) secondo la modalità scelta, poi il
   computer di bordo, il registro rifornimenti, le notifiche e la telemetria.
5. **UI.** Lo stile salvato decide quale parte: Moderno (`ui_v2`) o Classica
   (`ui`).
6. **Conferma dell'avvio.** Quando l'avvio va a buon fine, l'app viene
   segnata come valida per il rollback OTA e la UI v2 come "confermata stabile".
   Alla fine una riga `DIAG` riporta la RAM interna (libera, blocco più
   grande, minimo storico) e la PSRAM libera.

### Protezione dagli avvii falliti

Il contatore degli avvii falliti e il flag "UI v2 in prova" stanno in **RAM
RTC** (`RTC_NOINIT_ATTR`, con magic `0xB007CA75`), non più in NVS. Restano
validi dopo un crash o un reset del watchdog e si azzerano quando si toglie
corrente. Dopo **2 avvii falliti di fila** il firmware riparte con la UI
Classica, scrivendo `ui_style=0`.

## Task principali

| Task | Cosa fa |
|---|---|
| LVGL (port display) | disegno e touch. L'unico task che tocca la UI |
| `v2_worker` / `ui_worker` | lavoro lento fuori dal task LVGL (scansioni, SD, rete); il risultato torna alla UI in modo asincrono |
| OBD (`obd_manager`) | unico proprietario dello stream e dell'ELM327, con una coda di comandi; polling dei PID, multi-PID e ISO-TP |
| `wifi_rx` | ricezione dal socket del dongle Wi-Fi |
| CAN (`can_manager`) | TWAI0 (C-CAN) e TWAI1 (B-CAN), di norma in ascolto passivo |
| `trip` | computer di bordo a 4 Hz e guida a risparmio |
| `rifornimenti` | rileva i pieni dal livello e decide quando salvare |
| `notifiche` | I/O del centro notifiche |
| `telemetry` | CSV su SD |
| `luminosita` | luminosità automatica |
| `sfondo` | disegno degli sfondi in PSRAM |
| `beat` | battito di vita nel log (livello DEBUG) |

I dati passano dal **data store** (`main/data/data_store.*`): un valore per
ogni `Metric`, con timestamp e flag "supportato". La UI legge i valori
freschi; un dato più vecchio di qualche secondo diventa `—`.

## Lettura dati

- **BLE OBD.** NimBLE cerca il vLinker (nome o servizio `0xFFF0`), si collega,
  si iscrive a `0xFFF1` e scrive su `0xFFF2`. Inizializzazione ELM327
  `ATZ/ATE0/ATL0/ATS0/ATH0/ATSP0/ATAT1/ATST96`. Il `7F` di errore viene
  riconosciuto solo come primo byte, e la risposta deve avere il SID atteso.
- **PID** (`main/obd/pids.cpp`): Mode 01 standard con le formule SAE J1979
  (0123, 0159 e 015D corretti), più una tabella Mode 22 Abarth. La centralina
  della 595 su cui è montato **risponde** al 5E (portata carburante), mentre **non
  risponde** a MAF 10, lambda 24, rail, EGT e boost Mode 22.
- **CAN diretto.** Ascolto passivo sul C-CAN. Una politica di trasmissione
  sicura blocca le scritture se la modalità solo ascolto è attiva. Il frame
  B-CAN 0x420 "odometro" è solo un abbozzo mai verificato.

## Computer di bordo e consumi

- `config/trip_calc.*`: calcoli puri, coperti dai test sul computer.
- `config/trip_computer.*`: task a 4 Hz con 4 contatori.
  - *Viaggio*: si azzera dopo 4 h di sosta.
  - *Parziale*, *Dal rifornimento* e *Totale*.
  - Lo stato reale e quello della simulazione sono separati.
- **Portata carburante**, in ordine di preferenza:
  1. PID 5E;
  2. MAF (PID 10);
  3. stima speed-density: giri, MAP, IAT, lambda; 1368 cc, VE 0,85. In
     auto coincide col 5E entro circa il 5%.
- **Taratura.** Un coefficiente si corregge a ogni rifornimento rilevato:
  litri scesi dal livello diviso litri stimati.
- `config/fuel_log.*`: rileva il pieno quando il livello sale almeno della
  soglia impostata (+8%). Tiene lo storico, le statistiche e il prezzo.
- `config/eco_calc.*` + `EcoState`: logica della guida a risparmio.
  - Finestra di 60 s, campioni da 1 s.
  - L'andatura è stabile se resta per 45 s entro ±6 km/h, a ≥30 km/h,
    con acceleratore ≤15%, motore caldo (≥70 °C) e ritmo ≥1,5 L/100.
  - La media di riferimento è il *Totale* (dopo 100 km) oppure la media
    tra i pieni.
  - La velocità ideale si impara a fasce di 10 km/h, solo da 80 km/h in su.
  - Eco score: 60% consumo rispetto alla media, 25% fluidità, 15% minimo.
    Record solo sui viaggi di almeno 10 km.
  - Tutto lo stato sta in PSRAM.

## Manutenzione (controlli dei liquidi)

- `config/maint_log.*`: registro dei controlli (fino a 400 voci, ordinate per
  data, in PSRAM), regole dei promemoria per liquido (giorni e/o km) e
  "Più tardi". Un solo file `/sdcard/manutenzione.bin` più la copia
  `manutenzione.csv`, salvati da un task creato al primo salvataggio (non
  all'avvio). Senza microSD: regole e ultimi 20 controlli in NVS
  (`abarth_mnt`). Si scrive solo dopo un tocco dell'utente.
- Scadenza: giorni dall'ultimo controllo vero (le voci "non controllato" non
  contano) oppure km del Totale reale (`trip::realTotalKm()`).
- `ui_v2/maint_popup.*`: popup su `lv_layer_top()`, sfondo opaco, controllato
  una volta al secondo dal timer della UI. Solo a veicolo fermo, una volta per
  accensione. La UI Classica non lo mostra.
- `ui_v2/settings_pages.cpp` (sezione MANUTENZIONE) e `sp::rowSegment`
  (pulsanti di scelta affiancati, nuovo mattone di `sp_kit`).
- `config/tyre_log.*`: gomme, stessa struttura di `maint_log` (300 voci in
  PSRAM, `/sdcard/gomme.bin` + `gomme.csv`, NVS `abarth_tyre` solo senza SD).
  Pressioni in centesimi di bar, battistrada in decimi di mm (0 = non
  misurato). Due scadenze separate (pressione, battistrada) dall'ultimo
  controllo con quella misura. Il popup, l'interruttore e il "Più tardi" sono
  quelli di `maint_log` (`maint::snoozeActive()`, `maint::shownThisBoot()`):
  `maint_popup` mostra liquidi e gomme insieme. `sp::rowSegmentMulti` per gli
  interventi e i danni.

## Salvataggi e flash

**Regola d'oro: scrivere in flash il meno possibile.** Ogni scrittura in
flash (NVS o partizioni) ferma la cache per qualche ms e può far
lampeggiare di blu il display.

| Dato | SD | NVS |
|---|---|---|
| Contatori (`trip.bin`) | ogni 30 s | a motore spento (5 s dopo) e al massimo ogni 10 min |
| Eco (`eco.bin`) | sì | come sopra |
| Rifornimenti | sì | stato "soft": a motore spento o ogni 10 min. Prima c'erano un salvataggio ogni 60 s e uno ogni 5 min |
| Notifiche | sì | copia |
| Manutenzione e gomme | sì, solo dopo un tocco | solo senza SD (regole + ultimi 20) |
| Impostazioni | | solo quando cambiano. Se il valore è uguale non si scrive |

"Motore acceso" vuol dire un dato RPM più recente di 3 s e ≥300 giri.

**Scritture atomiche su SD** (`main/storage/safe_file.*`):

- `writeFileAtomic` scrive `file.tmp`, poi fa fflush, fsync e close, poi
  `unlink` del vecchio e `rename`. Un taglio di corrente lascia sempre
  almeno una copia intera.
- `readFileExact` recupera il `.tmp` se manca il file principale.

Per indagare i lampi: compilare con `-DABARTH_FLASH_TRACE=1`. In questo modo
`main/flash_trace.c` registra chi scrive in flash e quando.

## Memoria: le regole da non dimenticare

### RAM interna all'avvio (il problema dei riavvii continui)

Prima che parta lo scheduler, l'heap interno è **solo la SRAM bassa** (circa
100 KB, fino a 0x4FF3AFC0). La SRAM alta viene aggiunta solo dopo l'avvio
dello scheduler. Ogni KB in più di `.data`/`.bss` (variabili globali e
statiche) toglie spazio alla memoria in cui FreeRTOS crea le prime task. Se
lo spazio finisce, l'avvio fallisce in loop con:

```
assert failed: esp_startup_start_app app_startup.c:86
assert failed: vApplicationGetIdleTaskMemory
```

- **Come misurare il margine**: cercare `_heap_start_low` in
  `build/abarth-dashboard.map`. Oggi vale **0x4FF1FC80**; il problema compariva
  sopra circa **0x4FF21500**.
- **Cosa fare**: i buffer grandi vanno allocati **al primo uso**, in PSRAM
  quando possibile (`heap_caps_malloc(..., MALLOC_CAP_SPIRAM)`). Esempi già
  fatti:
  - le strisce della UI Classica (`strips_alloc` in `ui/ui.cpp`, 3840 B);
  - i buffer di rotazione (`tiles_ready()` in `display/lvgl_v8_port.cpp`,
    4 KB in RAM interna allineata).
- **Cosa non funziona**: `DRAM_ATTR`, perché finisce comunque nella SRAM bassa.
- A regime la RAM interna libera è di circa 200 KB (blocco più grande ~155 KB).

### Pila del task main

Il task main ha una pila piccola (3584 B). Il codice chiamato da `app_main`
non deve mettere strutture grandi sulla pila. Per questo `trip::load()` e
`load_eco()` usano copie temporanee in PSRAM.

### Interrupt

`CONFIG_FREERTOS_ISR_STACKSIZE=2096` (richiesto dal core dump). Le ISR di
LCD DSI e DW-GDMA sono IRAM-safe, così il display non si blocca durante le
scritture in flash.

## Aggiornamenti e sicurezza dell'app

- **Rollback OTA attivo.** Un firmware nuovo che non arriva a confermarsi
  viene scartato al riavvio successivo.
- **Stessa app su `ota_0` e `ota_1`** quando si flasha via cavo.
- **Core dump** nella partizione `coredump` (128 KB). Per leggerlo:

  ```bash
  idf.py coredump-info
  ```

- **Web server** solo manuale, con spegnimento automatico dopo 10 min e
  cancellazioni in POST.
- **Mode 04** (cancellazione codici) solo a motore spento e auto ferma.

## Strumenti

- `test/host/run.sh`: test della logica pura (layout PERSONALE, ordine
  pagine, trip_calc, eco_calc).
- `tools/esp-idf-v5.4.5-p4.patch`: patch obbligatoria di ESP-IDF.
- `tools/gen_fonts.sh`, `ttf2lvgl.swift`: font Manrope per LVGL.
- `tools/icons.swift`, `logo_masks.swift`: icone e maschere dei loghi.
- `tools/shot_decode.py`: decodifica le schermate inviate dal display sulla
  seriale (`ui_v2/debug_shot.cpp`). Serve circa 1 minuto per schermata.
