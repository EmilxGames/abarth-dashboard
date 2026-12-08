#pragma once
/**
 * @file trip_computer.h
 * @brief Computer di bordo: integra 4 volte al secondo portata carburante e
 *        velocita' in quattro contatori persistenti (Viaggio, Parziale, Dal
 *        rifornimento, Totale), calcola consumo istantaneo, litri nel
 *        serbatoio e autonomia sul consumo recente. Pubblica i valori anche
 *        nel data store (pagina PERSONALE). Stato separato per la simulazione,
 *        come il registro rifornimenti.
 *
 * Salvataggio: microSD ogni 30 s (se cambiato), NVS a motore spento e ogni
 * 10 minuti (le scritture in flash si limitano al minimo).
 */
#include <cstdint>
#include "config/eco_calc.h"
#include "config/trip_calc.h"

namespace abarth::trip {

enum CounterId : uint8_t { Journey = 0, TripA, SinceRefuel, Total, kCounters };

struct CounterView {
    float    km = 0, liters = 0, eur = 0;
    float    l100 = -1;      ///< < 0 = non ancora disponibile
    float    km_per_l = -1;
    float    avg_kmh = -1;
    uint32_t drive_s = 0;
    uint32_t start_epoch = 0;
};

/// Guida a risparmio
struct EcoView {
    float ref_l100 = -1;        ///< media di riferimento (Totale, o tra i pieni)
    bool  steady = false;       ///< andatura stabile: consiglio valido
    float pace_l100 = -1;       ///< consumo degli ultimi 45 s
    float speed_kmh = 0;        ///< velocita' media degli ultimi 45 s
    eco::Advice advice;         ///< valido se steady
    eco::Tip    tip;            ///< velocita' ideale (se steady e conviene)
    int   score = -1;           ///< eco score del Viaggio in corso
    int   best = -1, last = -1; ///< record e ultimo viaggio concluso
    float saved_l[3] = {};      ///< risparmio rispetto alla media: viaggio, mese, sempre
    float saved_eur[3] = {};
};

struct Snapshot {
    Source src = Source::None;
    bool   engine_on = false;
    bool   moving = false;
    bool   fuel_cut = false;
    float  flow_lh = -1;      ///< portata attuale (< 0 = n.d.)
    float  inst_l100 = -1;    ///< consumo istantaneo in marcia (< 0 = fermo / n.d.)
    float  level_pct = -1;
    float  tank_l = -1;       ///< litri nel serbatoio
    float  recent_l100 = -1;  ///< consumo degli ultimi ~50 km
    float  range_km = -1;     ///< autonomia
    float  cal = 1.0f;
    bool   auto_cal = true;
    float  price_eur = 0;     ///< prezzo al litro in uso (0 = non inserito)
    CounterView c[kCounters];
    EcoView eco;
};

/// Consumo per fascia di velocita' (L/100 < 0 = pochi dati)
struct BandsView {
    float km[eco::Bands::kBands] = {};
    float l100[eco::Bands::kBands] = {};
};

/// Avvia il task (dopo settings, SD e registro rifornimenti)
void start();
Snapshot snapshot();
/// Km del contatore Totale dei dati reali (anche con la simulazione attiva); 0 = non caricato
double realTotalKm();
/// Azzera un contatore (Totale compreso, dalle Impostazioni)
void reset(CounterId id);
/// Chiamato dal registro rifornimenti: level_used_l = litri scesi nel
/// serbatoio dal pieno precedente (< 0 se non noto). Ricalibra e azzera
/// "Dal rifornimento".
void onRefuel(float level_used_l);
void setCalibration(float cal);
void setAutoCalibration(bool on);
BandsView ecoBands();
/// Azzera statistiche di risparmio, record e fasce di velocita'
void resetEco();
const char* sourceName(Source s);
const char* counterName(CounterId id);

}  // namespace abarth::trip
