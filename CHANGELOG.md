# Changelog

Storico dei lavori sul firmware, dal più recente. Il dettaglio di ogni
modifica è nei messaggi dei commit (`git log`).

## 8 dicembre 2026: promemoria e registro delle gomme

Compilato; da provare sul display.

- **Impostazioni > Manutenzione > Gomme**: pressione delle 4 ruote (passi di
  0,1 bar) e battistrada (passi di 0,5 mm), con "Tutte insieme" e la scelta
  "Tutto / Pressione / Battistrada"; interventi (gonfiate, rotazione, cambio
  stagione, riparata, nuove, anche più di uno), danni (tagli o bolle, usura
  irregolare, chiodo), nota, data, ora e km.
- Gomme montate (estive, invernali, 4 stagioni), misura, da quando sono
  montate; pressione consigliata davanti e dietro impostata dall'utente.
- Promemoria: pressione ogni mese, battistrada ogni 3 mesi o 5.000 km
  (modificabili). Avvisi: 0,3 bar sotto la consigliata = bassa, 0,5 bar o
  battistrada a 1,6 mm = urgente (popup rosso a ogni accensione); battistrada
  basso sotto 3 mm (estive) / 4 mm (invernali), modificabile.
- **Registro** su microSD (`gomme.bin` + `gomme.csv` per Excel).
- **Popup unico** per liquidi e gomme: stesso "Più tardi" e stesso
  interruttore "Avviso a veicolo fermo"; mostra le pressioni dell'ultimo
  controllo ruota per ruota.
- Nuovo mattone `sp::rowSegmentMulti` (pulsanti con più scelte accese).

## 8 dicembre 2026: promemoria e registro dei liquidi

Compilato; da provare sul display.

- **Impostazioni > Manutenzione**: promemoria per olio motore, liquido
  refrigerante e liquido freni, ogni tot giorni e/o ogni tot km (vale il
  primo), modificabili per ciascun liquido.
- **Scheda del controllo**: data e ora (anche nel passato), km del
  cruscotto stimati, livello sull'asta (sotto MIN, 1/4…3/4, MAX, sopra MAX),
  rabbocco in ml, colore (olio anche "lattiginoso"), nota. Avvisi dopo il
  salvataggio nei casi da non ignorare.
- **Registro** su microSD (`manutenzione.bin` + `manutenzione.csv` per
  Excel), modificabile e cancellabile voce per voce; ml aggiunti in 12 mesi
  e consumo d'olio stimato ogni 1.000 km.
- **Avvisi di livello basso**: livello al MIN o sotto senza rabbocco =
  notifica critica e popup rosso "Rabbocco urgente" a ogni accensione finché
  non si registra il rabbocco; "Olio da usare" impostabile.
- **Popup "Controllo liquidi"** nella UI Moderno, solo a veicolo fermo e una
  volta per accensione, con "Più tardi" e "Registra controllo"; voce anche
  nel centro notifiche.
- Nuovo mattone `sp::rowSegment` per le scelte a pulsanti nelle Impostazioni.

## 8 dicembre 2026: controllo generale e migliorie

Flashato sul display e provato al banco.

- **ESP-IDF 5.4.0 → 5.4.5.** Le due patch locali per il P4 (memoria TCM e
  controlli dello stack) sono salvate in `tools/esp-idf-v5.4.5-p4.patch`.
  Nuova toolchain esp-14.2.0_20260121.
- **Meno scritture in flash, quindi meno lampi.**
  - Il registro rifornimenti salva in NVS solo a motore spento o al massimo
    ogni 10 min. Prima salvava ogni 60 s e ogni 5 min.
  - Il contatore degli avvii falliti e il flag della UI v2 passano dall'NVS
    alla RAM RTC.
- **Salvataggi su SD atomici** (`storage/safe_file`): `trip.bin`, `eco.bin`,
  rifornimenti e notifiche. In questo modo un taglio di corrente non lascia
  file a metà.
- **Impostazioni più robuste.** I valori enumerati letti dall'NVS vengono
  controllati, e quelli fuori intervallo tornano al predefinito.
- **Protezione NVS.** Prima di cancellarla, l'NVS viene copiata nella
  partizione `storage`; il log stampa quanto è occupata.
- **Core dump** in una partizione dedicata da 128 KB (`storage` ridotta a
  7,75 MB). ISR LCD DSI e DW-GDMA IRAM-safe.
- **Avvio più sicuro.**
  - Recuperati circa 4 KB di RAM interna all'avvio: strisce della UI Classica
    e buffer di rotazione ora allocati al primo uso.
  - Copie temporanee del caricamento contatori in PSRAM, perché la pila
    del task main traboccava.
  - Riga `DIAG` con lo stato della RAM a fine avvio.
- `flash_trace` compilato solo con `-DABARTH_FLASH_TRACE=1`.
- esp-nimble-cpp fissato a `~2.5.0`.
- Documentazione riscritta: README, `docs/IMPOSTAZIONI.md`,
  `docs/ARCHITETTURA.md`, questo changelog.
- Firmware del C6 **lasciato alla 2.1.0** per scelta: Wi-Fi e BT funzionano,
  e aggiornarlo è rischioso su una scheda che non si apre.

## 5–7 dicembre 2026: computer di bordo, consumi, guida a risparmio

- Computer di bordo con 4 contatori: Viaggio, Parziale, Dal rifornimento,
  Totale.
- Portata carburante dal PID 5E, con MAF e stima speed-density come
  ripiego. Taratura automatica ai rifornimenti.
- Pagina **CONSUMI** nella UI Moderno, con la scheda serbatoio e l'autonomia.
- **Guida a risparmio**: ritmo rispetto alla media, risparmio in litri, € e
  km, velocità ideale imparata, eco score e record.
- Ordine pagine v2, con migrazione automatica dalla v1.

## 11–15 novembre 2026: UI Moderno e revisione del codice

- **Nuova interfaccia Moderno (UI v2).**
  - Pagine a schede: GUIDA, TEMPERATURE, PRESSIONI, ELETTRICO, PERSONALE
    (modificabile), più le Impostazioni complete nello stesso stile.
  - Banner allarmi, centro notifiche, tasto Home e ingranaggio rapido.
  - Sfondi, colori d'accento e font Manrope.
  - Ordine e visibilità delle pagine; schema dei collegamenti CAN.
- **Funzioni nuove**: luminosità automatica (alba/tramonto o orari),
  rifornimenti, indicatore di riscaldamento olio, reti e dongle salvati
  come su un telefono.
- **Ripiego automatico** alla UI Classica dopo 2 avvii falliti, con
  watchdog.
- **Revisione del codice**, correzioni sigle C1–C5, A1–A9, M1–M10:
  - web server solo manuale;
  - C-CAN in ascolto passivo;
  - OTA validato, con rollback;
  - un solo task proprietario dell'OBD;
  - ISO-TP;
  - formule SAE corrette;
  - Mode 04 protetto;
  - data race corrette;
  - telemetria in un task dedicato;
  - allarmi solo su valori freschi.
- **Prestazioni**: rotazione hardware PPA, flush asincrono, LVGL con 2 unità
  di disegno, PPA per i riempimenti.
- **Correzioni varie**: lampi all'accensione, "olio 20 °C" senza dati,
  bootloop in Wi-Fi OBD senza rete, stack overflow LVGL, swipe interrotti.

## 18–21 ottobre 2026: LVGL 9

- Migrazione completa da LVGL 8.4 a LVGL 9, a 60 FPS.
- Trasposizione a tile in IRAM, buffer di disegno in PSRAM, touch a 66 Hz.
- Layout per il verticale 600×1024.
- Prima c'era il backup "LVGL 8.4 stabile" (OTA, web server, RTC, polling
  veloce).

## Prima di ottobre 2026: versione PlatformIO / Arduino

Prima versione su PlatformIO con pioarduino (cartella `src/`, PR #1–#21 su
GitHub). Poi il progetto è passato a ESP-IDF nativo: vedi
[README_MIGRATION.md](README_MIGRATION.md).
