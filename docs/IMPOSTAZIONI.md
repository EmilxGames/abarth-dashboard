# Impostazioni

Elenco completo del menu **Impostazioni** della UI Moderno
(`main/ui_v2/settings_pages.cpp`) e di dove viene salvato ogni valore.

I valori si salvano nella memoria **NVS** del display (namespace delle
impostazioni, `main/config/settings.cpp`). Se si salva un valore uguale a
quello già presente, l'NVS non scrive nulla. I valori enumerati letti
dall'NVS vengono controllati: se un valore è fuori dall'intervallo valido,
si torna a quello predefinito (`load_enum`).

## 1. Collegamento

| Voce | Predefinito | Note | Chiave NVS |
|---|---|---|---|
| Modalità | Dongle BLE OBD | BLE OBD / Wi-Fi OBD / CAN diretto | `conn_mode` |
| Connessione automatica | sì | cerca e collega il dongle all'avvio | `autoconn` |
| Stato, Ultimo errore | | sola lettura | |
| Dongle Bluetooth salvati | | elenco "come su un telefono": usa / rimuovi, Cerca dispositivi | `dmac` + elenco in `saved_links` |
| Reti Wi-Fi salvate | | con il ruolo (dongle OBD o Internet), Cerca reti, Scollega | `wssid`, `wpass` + `saved_links` |

## 2. CAN diretto

| Voce | Predefinito | Chiave |
|---|---|---|
| C-CAN motore (CAN 1): Abilitato | sì | `can1_en` |
| C-CAN: velocità bus | 500 kbit/s | `can1_baud` |
| C-CAN: pin TX/RX | GPIO 20 / 21 | `can1_tx`, `can1_rx` |
| B-CAN carrozzeria (CAN 2): Abilitato | sì | `can2_en` |
| B-CAN: velocità bus | 50 kbit/s | `can2_baud` |
| B-CAN: pin TX/RX | GPIO 32 / 33 | `can2_tx`, `can2_rx` |
| Riavvia C-CAN / B-CAN | | azione |
| **Solo ascolto (listen-only)** | **sì** | `can_lo_v2`. La chiave è nuova: dopo l'aggiornamento il C-CAN riparte sempre in ascolto passivo |

## 3. Schema collegamenti

Pagina solo da leggere. Mostra la presa OBD-II vista di fronte e i
collegamenti display → modulo 1 → presa OBD e display → modulo 2 → presa OBD.
Promemoria: servono 5 V e 3,3 V, e il jumper 120 Ω resta aperto.

## 4. Display

| Voce | Predefinito | Chiave |
|---|---|---|
| Luminosità: Modalità | manuale | `br_mode` (0 manuale, 1 alba/tramonto, 2 orari fissi) |
| Luminosità (manuale) | | `bright` (min 10%) |
| Di giorno / Di notte | 90% / 35% | `br_day`, `br_night` |
| Giorno dalle / Notte dalle | 07:00 / 19:30 | `br_dfrom`, `br_nfrom` |
| Latitudine / Longitudine | 42,0° / 12,5° | `geo_lat`, `geo_lon` (×100) |
| Orientamento | Orizzontale | `scrno` (orizzontale, verticale, verticale capovolto) |
| Ordine pagine | GUIDA, TEMPERATURE, PRESSIONI, ELETTRICO, PERSONALE, CONSUMI | ordine e visibilità (`page_order` v2, con migrazione dalla v1) |
| Stile interfaccia | Classica (sul display in uso: **Moderno**) | `ui_style` (0 Classica, 1 Moderno). Si applica al riavvio |
| Sfondo | nessuno | `ui_bg` |
| Colore accento | bianco | `ui_accent` (bianco, rosso, azzurro, ambra) |
| Zona rossa giri | 6200 | `redline` |
| Sfondo (Classica) | Originale | `bgtexture` |
| Tema scuro | sì | `darkthm` |

## 5. Unità di misura

| Voce | Predefinito | Chiave |
|---|---|---|
| Temperatura | °C | `tunit` |
| Velocità | km/h | `sunit` |
| Pressione | bar | `punit` (kPa, bar, entrambi) |

## 6. Allarmi

| Voce | Predefinito | Chiave |
|---|---|---|
| Avvisi a schermo | sì (i critici compaiono sempre) | `al_screen` |
| Avvisi dentro le Impostazioni | no | `al_setup` |
| Allarmi standard: motore freddo su di giri, acqua alta, olio alto, turbo alto, batteria bassa | attivi | soglia, chiusura automatica (solo OK, 3, 5, 10, 15 s), Prova |
| Allarmi personalizzati (fino a 10) | | nome, grandezza, condizione (>, <, =), soglia, messaggio, chiusura automatica, Prova, Elimina |
| **Riscaldamento olio** | | |
| Protezione motore freddo | sì | `ow_en` |
| Acqua a regime | 75 °C | `ow_wtemp` |
| Tempo olio | 3:00 min (1–15 min, passi di 30 s) | `ow_time` |
| Giri max a freddo | 3000 | `ow_rpm` |
| Olio virtuale in plancia | sì | `ow_vdisp` |
| Prova allarme freddo, Prova olio in temperatura, Riavvia ciclo | | azioni |

Gli allarmi scattano solo con valori freschi e compaiono come banner, non
come finestra bloccante.

## 7. Consumi e rifornimenti

| Voce | Predefinito | Note |
|---|---|---|
| Carburante nel serbatoio, Autonomia | | sola lettura |
| Guida a risparmio | | apre la pagina eco: ritmo attuale, media, prossimi 50 km, autonomia al ritmo, velocità ideale, eco score (viaggio, ultimo, record), risparmio rispetto alla media, consumo per velocità, Azzera statistiche |
| Contatori Viaggio / Parziale / Dal rifornimento / Totale | | consumo medio, km/L, distanza, litri, costo, tempo, velocità media, dal; azzeramento |
| Riserva esclusa | 1 L | `fuel_res` (mezzi litri) |
| Prezzo benzina | | serve per costi e € risparmiati |
| Ultimo rifornimento, Storico | | litri, prezzo, totale, livello prima → dopo, km dal precedente, Elimina |
| Aggiungi rifornimento manuale | | |
| Statistiche | | consumo tra i pieni, costo per km, spesa del mese, km dall'ultimo |
| Capacità serbatoio | 35 L | `tank_l` |
| Soglia rilevamento | +8% | `rf_thr`: aumento minimo del livello che conta come rifornimento |
| Fonte del calcolo | | sola lettura: PID 5E / MAF / stima |
| Calibrazione automatica, Correzione | sì, 0% | coefficiente salvato insieme ai contatori |

## 8. Diagnostica ECU

- **Leggi errori (DTC)**: Mode 03, con il risultato a schermo.
- **Cancella errori e spia motore**: Mode 04. Si può fare solo a motore spento e auto
  ferma, e chiede una doppia conferma.

## 9. Data e ora

Ora e data attuali; regolazione di ore, minuti, giorno, mese e anno;
azzeramento dei secondi; sincronizzazione via Wi-Fi (NTP); ripristino della
data del firmware.

## 10. MicroSD e log

Stato della scheda, Monta/rimonta, Test velocità, Nuova sessione di log, Svuota
vecchi log, **Aggiorna da MicroSD** (`/sdcard/update.bin` o `firmware.bin`).

## 11. Web Server

Stato, indirizzo, Avvia/arresta (si spegne da solo dopo 10 min) e
collegamento a una rete. Le pagine del server sono:

- `/`
- `/telemetry/download`
- `/telemetry/delete` (in POST)
- `/update` (OTA)

## 12. Sistema

- **Informazioni**: revisione del chip, versione IDF, SRAM e PSRAM libere,
  partizione attiva, data del firmware, letture OBD e frame CAN.
- **Modalità debug** (`dbgmode`).
- **Simulazione dati** (`demomode`): si attiva solo con la modalità debug
  accesa. In auto deve restare **spenta**.
- **Licenza**.

## Altre chiavi NVS

| Chiave | Contenuto |
|---|---|
| `uitheme` | tema grafico (solo "Minimale funzionale") |
| `dismetr` | indicatori nascosti nella UI Classica (maschera di bit) |
| `ctab_en`, `ctab_msk` | scheda personalizzata della UI Classica |
| `ow_v2` | indica che i nuovi predefiniti del riscaldamento olio sono già stati applicati |
| layout PERSONALE | schede e dimensioni (1/4, 1/2, intera) della pagina PERSONALE |
| namespace `abarth_trip` | contatori, taratura e statistiche eco (`eco_real`, `eco_sim`); a motore spento / ogni 10 min |
| namespace `abarth_fuel` | copia del registro rifornimenti; a motore spento / ogni 10 min |
| namespace `abarth_ntf` | copia del centro notifiche |
| namespace `abarth_lk` | reti Wi-Fi e dongle salvati |

Non sono più in NVS:

- `boot_fail` e `ui_v2_pend`: dall'8/12/2026 stanno in RAM RTC;
- i vecchi `can_l_only`: sostituiti da `can_lo_v2`.

## File sulla MicroSD

| File | Contenuto | Scrittura |
|---|---|---|
| `/sdcard/trip.bin` | contatori del computer di bordo | ogni 30 s, atomica (`.tmp` → fsync → rename) |
| `/sdcard/eco.bin` | statistiche guida a risparmio | atomica |
| `/sdcard/rifornimenti.bin` | storico dei pieni | atomica |
| `/sdcard/notifiche.bin` | centro notifiche (campanella) | atomica |
| `*_sim.bin` | gli stessi file per la modalità simulazione, tenuti separati | atomica |
| `/sdcard/logs/*.csv` | telemetria, una sessione per avvio, fflush+fsync ogni 5 s | continua |
| `/sdcard/update.bin`, `/sdcard/firmware.bin` | firmware da installare | dopo l'installazione viene rinominato, così non si riapplica |
| `/sdcard/icons/`, `/sdcard/splash.png`, `/sdcard/boot.png` | immagini facoltative (logo, splash) | sola lettura |
