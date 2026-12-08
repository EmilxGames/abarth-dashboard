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

## 8. Manutenzione

Controlli dei liquidi (olio motore, liquido refrigerante, liquido freni):
promemoria, scheda del controllo e registro (`main/config/maint_log.*`).

| Voce | Predefinito | Note |
|---|---|---|
| Prossimi controlli | | per ogni liquido: "tra N giorni / km", "scaduto da…", "mai registrato"; tocco = pagina del liquido |
| + Registra un controllo | | scelta del liquido, poi la scheda del controllo |
| Gomme | | Pressione, Battistrada (scadenze o avvisi), Montate; tocco = pagina Gomme |
| + Registra controllo gomme | | apre la scheda del controllo gomme |
| Registro liquidi | | ultime 3 voci + "Tutto il registro" (fino a 120 a schermo; tutte nel CSV) |
| Avviso a veicolo fermo | sì | popup quando un liquido o le gomme sono da controllare (un solo popup per tutti) |
| Ripeti dopo | 1 giorno | tempo dopo cui "Più tardi" ripropone il popup; da 1 ora a 7 giorni |
| Cancella tutto il registro | | con conferma |

**Pagina Gomme** (`main/config/tyre_log.*`): ultimo controllo (data, le 4
ruote con pressione e battistrada, scadenze), **+ Aggiungi controllo**, gomme
montate (tipo, misura, da quando), pressione consigliata anteriori/posteriori
(da 1,0 a 4,0 bar, "non impostata" finché non la metti: senza, niente avvisi
di gomma sgonfia), promemoria (Pressione ogni: 1 mese; Battistrada ogni: 3
mesi oppure 5.000 km; Basso sotto: 3,0 mm estive e 4 stagioni, 4,0 mm
invernali), registro gomme e cancellazione.

**Scheda del controllo gomme**: giorno, ora, km del cruscotto; cosa hai
misurato (Tutto / Pressione / Battistrada); pressione delle 4 ruote (passi di
0,1 bar, "Tutte insieme" sposta tutte) e battistrada (passi di 0,5 mm);
interventi (Gonfiate, Rotazione, Cambio stagione, Riparata, Nuove: anche più
di uno); gomme montate; danni (Tagli o bolle, Usura irregolare, Chiodo) e
nota. Le pressioni partono dalla consigliata. Con "Gonfiate" le pressioni
scritte sono quelle trovate e non fanno scattare avvisi.

Avvisi gomme: una ruota 0,3 bar sotto la consigliata = pressione bassa;
0,5 bar sotto, oppure battistrada a 1,6 mm (minimo di legge) = urgente,
popup rosso a ogni accensione finché non si registra un nuovo controllo.

**Pagina del liquido**: ultimo controllo (data, livello, colore, prossimo),
**+ Aggiungi controllo**, promemoria (Attivo; Ogni: da 1 settimana a 1 anno
o "solo a km"; Oppure ogni: da 300 a 15.000 km o "solo a tempo"; vale la
scadenza che arriva prima), statistiche (ml aggiunti in 12 mesi; per l'olio
il consumo stimato in L ogni 1.000 km, dopo almeno 500 km tra i controlli) e
registro del liquido.

| Liquido | Promemoria predefinito |
|---|---|
| Olio motore | ogni mese oppure ogni 1.000 km |
| Liquido refrigerante | ogni mese |
| Liquido freni | ogni 3 mesi |

**Scheda del controllo** (nuovo o modifica di una voce): giorno e ora
(predefiniti: adesso; ±1 giorno, ±15 min, mai nel futuro), km del cruscotto
(stimati dall'ultimo inserito + km fatti da allora, modificabili con la
tastiera), livello prima del rabbocco (olio, sull'asta: sotto il MIN, MIN,
1/4, 2/4, 3/4, MAX, sopra il MAX; refrigerante e freni, tra le tacche del
serbatoio: sotto il MIN, al MIN, sopra il MIN, a metà, vicino al MAX, al MAX,
sopra il MAX), rabbocco ("Niente, a livello" oppure "Rabboccato" con i ml:
passi da 50 ml, 10 ml per i freni), colore (olio: chiaro, ambra, scuro, nero,
lattiginoso; freni: chiaro, ambra, scuro), nota libera. Dopo il salvataggio
un messaggio avvisa nei casi da non ignorare (olio lattiginoso, livello sotto
il minimo non rabboccato, liquido freni calato o scuro, olio nero).

**Livello basso.** Se l'ultimo controllo di un liquido dice "al MIN" o
"sotto il MIN" senza rabbocco, l'avviso è **urgente**: notifica critica nel
centro notifiche e popup rosso "Rabbocco urgente" a ogni accensione (a
veicolo fermo), anche con l'avviso spento o in pausa, finché non si registra
un controllo a livello o un rabbocco. "Appena sopra il MIN" (1/4 per l'olio)
dà un avviso normale "Livello basso". Nella pagina dell'olio si può scrivere
**Olio da usare** (testo libero, es. gradazione e specifica del libretto),
che compare negli avvisi; per refrigerante e freni gli avvisi dicono di usare
lo stesso liquido già presente / il tipo scritto sul tappo.

Il **popup** compare nella UI Moderno solo a veicolo fermo (velocità ≤2 km/h
da 5 s, oppure né velocità né giri: auto spenta o non collegata), almeno
15 s dopo l'avvio e una sola volta per accensione. Se si parte (≥6 km/h)
sparisce da solo. "Più tardi" lo zittisce per il tempo scelto; "Registra
controllo" apre la scheda del primo liquido scaduto. Quando compare aggiunge
anche una voce al centro notifiche.

I km sono quelli del contatore **Totale reale** del computer di bordo (anche
con la simulazione attiva). Se il Totale viene azzerato, i km del promemoria
ripartono da zero. Il registro è unico: la simulazione non lo tocca.

## 9. Diagnostica ECU

- **Leggi errori (DTC)**: Mode 03, con il risultato a schermo.
- **Cancella errori e spia motore**: Mode 04. Si può fare solo a motore spento e auto
  ferma, e chiede una doppia conferma.

## 10. Data e ora

Ora e data attuali; regolazione di ore, minuti, giorno, mese e anno;
azzeramento dei secondi; sincronizzazione via Wi-Fi (NTP); ripristino della
data del firmware.

## 11. MicroSD e log

Stato della scheda, Monta/rimonta, Test velocità, Nuova sessione di log, Svuota
vecchi log, **Aggiorna da MicroSD** (`/sdcard/update.bin` o `firmware.bin`).

## 12. Web Server

Stato, indirizzo, Avvia/arresta (si spegne da solo dopo 10 min) e
collegamento a una rete. Le pagine del server sono:

- `/`
- `/telemetry/download`
- `/telemetry/delete` (in POST)
- `/update` (OTA)

## 13. Sistema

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
| namespace `abarth_mnt` | solo senza microSD: regole dei promemoria (`cfg`) e ultimi 20 controlli (`log`), scritti solo dopo un tocco |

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
| `/sdcard/manutenzione.bin` | registro controlli liquidi, regole dei promemoria, "Più tardi" | atomica, solo dopo un tocco dell'utente |
| `/sdcard/manutenzione.csv` | lo stesso registro leggibile (Excel: separatore `;`) | atomica, insieme al `.bin` |
| `/sdcard/gomme.bin` | registro controlli gomme e impostazioni gomme | atomica, solo dopo un tocco dell'utente |
| `/sdcard/gomme.csv` | lo stesso registro leggibile (Excel: separatore `;`) | atomica, insieme al `.bin` |
| `*_sim.bin` | gli stessi file per la modalità simulazione, tenuti separati | atomica |
| `/sdcard/logs/*.csv` | telemetria, una sessione per avvio, fflush+fsync ogni 5 s | continua |
| `/sdcard/update.bin`, `/sdcard/firmware.bin` | firmware da installare | dopo l'installazione viene rinominato, così non si riapplica |
| `/sdcard/icons/`, `/sdcard/splash.png`, `/sdcard/boot.png` | immagini facoltative (logo, splash) | sola lettura |
