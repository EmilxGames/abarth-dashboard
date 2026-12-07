#pragma once
/**
 * @file eco_calc.h
 * @brief Calcoli "guida a risparmio" indipendenti dall'hardware (testati sul
 *        computer in test/host):
 *  - andatura stabile: campioni da 1 s degli ultimi 60 s; il consiglio
 *    compare solo se la velocita' e' costante, non si e' in rilascio
 *    (discesa) e il consumo del tratto e' plausibile;
 *  - confronto con la media: litri, euro e km guadagnati/persi se si
 *    mantiene il ritmo attuale, autonomia "a questo ritmo";
 *  - consumo per fascia di velocita' imparato dall'auto (10 km/h per fascia,
 *    memoria che si rinnova) e velocita' ideale;
 *  - eco score del viaggio (0-100).
 */
#include <cstdint>

namespace abarth::trip::eco {

/// Consumo per fascia di velocita' (0-9, 10-19, ... 150+ km/h), solo in
/// andatura stabile. Oltre kMaxKm per fascia i vecchi dati pesano sempre meno.
struct Bands {
    static constexpr int   kBands = 16;
    static constexpr float kMaxKm = 300.0f;
    static constexpr float kMinKm = 5.0f;   ///< km minimi per fidarsi della fascia
    float km[kBands] = {};
    float l[kBands] = {};

    static int band(float kmh);
    static int center(int b) { return b * 10 + 5; }
    void add(float kmh, float dkm, float dl);
    /// L/100 della fascia (< 0 se pochi dati)
    float l100(int b) const;
};

/// Velocita' ideale: a che velocita' (piu' bassa) si risparmia rispetto a ora
struct Tip {
    bool  ok = false;
    int   from_kmh = 0, to_kmh = 0;
    float save_l100 = 0;   ///< litri risparmiati ogni 100 km
};
/// Solo da 80 km/h in su, fasce 1-3 piu' in basso (mai sotto 70 km/h)
Tip idealSpeed(const Bands& b, float kmh);

/// Ultimi 60 s a campioni da 1 s
struct Window {
    static constexpr int N = 60;
    float   spd[N] = {};
    float   km[N] = {};
    float   l[N] = {};
    uint8_t cut[N] = {};
    uint8_t head = 0, count = 0;

    void push(float kmh, float dkm, float dl, bool fuel_cut);
    void clear() { head = count = 0; }
    /// velocita' costante (+-tol km/h dalla media, media >= min_kmh) negli
    /// ultimi secs secondi, rilascio per al massimo il 15% del tempo
    bool steady(int secs, float tol_kmh, float min_kmh) const;
    float meanKmh(int secs) const;
    /// L/100 sugli ultimi secs secondi (< 0 se < 0.2 km)
    float l100(int secs) const;
};

/// Ritmo attuale contro la media
struct Advice {
    bool  ok = false;
    float pace_l100 = -1, ref_l100 = -1;
    float horizon_km = 0;  ///< tratto su cui si proietta (50 km o l'autonomia)
    float save_l = 0;      ///< litri risparmiati sul tratto (< 0 = in piu')
    float save_eur = 0;
    float save_km = 0;     ///< km in piu' che valgono i litri risparmiati
    float range_pace = -1; ///< autonomia a questo ritmo
    float range_ref = -1;  ///< autonomia alla media
};
Advice advise(float pace_l100, float ref_l100, float usable_l, float price_eur, float horizon_km = 50.0f);

/// Accumulatori dell'eco score (secondi)
struct ScoreAcc {
    float drive_s = 0;   ///< motore acceso
    float idle_s = 0;    ///< fermo a motore acceso
    float harsh_s = 0;   ///< accelerazioni/frenate brusche o pedale a fondo
};
/// 0-100 (< 0 se viaggio troppo corto o media di riferimento assente):
/// 60% consumo rispetto alla media, 25% guida fluida, 15% minimo
int score(float trip_l100, float ref_l100, float trip_km, const ScoreAcc& a);

}  // namespace abarth::trip::eco
