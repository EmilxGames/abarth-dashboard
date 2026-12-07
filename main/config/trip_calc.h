#pragma once
/**
 * @file trip_calc.h
 * @brief Calcoli del computer di bordo indipendenti dall'hardware (testati
 *        sul computer in test/host): portata carburante dalla fonte migliore,
 *        contatori km/litri/costo, consumo recente a finestre da 1 km.
 *
 * Fonti della portata, in ordine di preferenza:
 *  1. PID 015E (portata carburante L/h, se la centralina lo fornisce);
 *  2. PID 0110 (MAF g/s) / rapporto aria-benzina;
 *  3. stima "speed density" da giri, MAP e temperatura aria aspirata
 *     (1.4 T-Jet: 1368 cc), corretta con la lambda misurata se c'e'.
 * Il risultato si moltiplica per un coefficiente di calibrazione che si
 * corregge a ogni rifornimento (litri scesi nel serbatoio / litri stimati).
 */
#include <cstdint>

namespace abarth::trip {

enum class Source : uint8_t { None = 0, EcuRate, Maf, SpeedDensity };

constexpr float kDisplacementL = 1.368f;  ///< 1.4 T-Jet
constexpr float kVe            = 0.85f;   ///< rendimento volumetrico medio
constexpr float kStoichAfr     = 14.7f;
constexpr float kFuelGPerL     = 745.0f;  ///< densita' benzina E5/E10
constexpr float kCalMin = 0.5f, kCalMax = 2.0f;

/// Ingressi del calcolo; *_ok = dato presente e fresco
struct Inputs {
    bool rpm_ok = false;   float rpm = 0;
    bool map_ok = false;   float map_kpa = 0;
    bool iat_ok = false;   float iat_c = 0;
    bool afr_ok = false;   float afr = 0;
    bool thr_ok = false;   float throttle = 0;
    bool spd_ok = false;   float speed_kmh = 0;
    bool rate_ok = false;  float rate_lh = 0;   ///< PID 5E
    bool maf_ok = false;   float maf_gs = 0;    ///< PID 10
};

struct Flow {
    Source src = Source::None;
    float  lh = 0;          ///< litri/ora (gia' calibrati)
    bool   engine_on = false;
    bool   fuel_cut = false;
};

/// Portata carburante istantanea (cal = coefficiente di calibrazione)
Flow estimateFlow(const Inputs& in, float cal);

/// Contatore: km, litri, euro, tempo di guida
struct Counter {
    double   km = 0;
    double   liters = 0;
    double   eur = 0;
    uint32_t drive_s = 0;      ///< secondi a motore acceso
    uint32_t start_epoch = 0;  ///< quando e' stato azzerato (0 = sconosciuto)
    uint32_t reserved = 0;

    void add(double dkm, double dl, double deur) { km += dkm; liters += dl; eur += deur; }
    /// L/100 km (< 0 se troppo pochi km)
    float l100(double min_km = 0.5) const { return km >= min_km && liters > 0 ? static_cast<float>(liters / km * 100.0) : -1.0f; }
    /// velocita' media km/h sul tempo a motore acceso (< 0 se n.d.)
    float avgKmh() const { return drive_s >= 60 && km > 0 ? static_cast<float>(km / (drive_s / 3600.0)) : -1.0f; }
};

/// Consumo recente: ultimi kBuckets km a finestre da 1 km
struct Recent {
    static constexpr int kBuckets = 50;
    float   km[kBuckets] = {};
    float   l[kBuckets] = {};
    uint8_t head = 0, count = 0, pad[2] = {};
    float   cur_km = 0, cur_l = 0;   ///< km in corso

    void add(float dkm, float dl);
    /// L/100 km sugli ultimi km (< 0 se meno di min_km)
    float l100(float min_km = 5.0f) const;
    float totalKm() const;
};

/// Nuovo coefficiente dopo un rifornimento: litri scesi nel serbatoio
/// (dal livello) contro litri stimati nello stesso tratto. Ritorna cal
/// invariato se i dati non sono affidabili.
float recalibrate(float cal, float level_used_l, float estimated_l, float km);

/// Autonomia km (< 0 se n.d.)
float rangeKm(float tank_l, float l100);

}  // namespace abarth::trip
