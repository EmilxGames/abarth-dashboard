// Test host dei calcoli "guida a risparmio" (config/eco_calc)
#include <cassert>
#include <cmath>
#include <cstdio>
#include "config/eco_calc.h"
using namespace abarth::trip::eco;

static bool near(float a, float b, float tol) { return std::fabs(a - b) <= tol; }

/// n secondi a velocita' v con consumo l100
static void drive(Window& w, int n, float v, float l100, bool cut = false) {
    for (int i = 0; i < n; ++i) {
        const float dkm = v / 3600.0f;
        w.push(v, dkm, cut ? 0 : dkm * l100 / 100.0f, cut);
    }
}

int main() {
    // --- finestra: andatura stabile
    Window w;
    drive(w, 30, 100, 6.0f);
    assert(!w.steady(45, 6, 30));              // troppo pochi secondi
    drive(w, 30, 102, 6.0f);
    assert(w.steady(45, 6, 30));
    assert(near(w.l100(45), 6.0f, 0.01f));
    // un'accelerazione rompe la stabilita'
    drive(w, 3, 125, 15.0f);
    assert(!w.steady(45, 6, 30));
    // troppo lento
    w.clear();
    drive(w, 60, 20, 8.0f);
    assert(!w.steady(45, 6, 30));
    // discesa in rilascio: non e' un ritmo da consigliare
    w.clear();
    drive(w, 30, 90, 5.0f);
    drive(w, 30, 90, 0, true);
    assert(!w.steady(45, 6, 30));

    // --- consiglio: 5.8 contro media 7.6 su 50 km
    Advice a = advise(5.8f, 7.6f, 20.0f, 1.80f);
    std::printf("risparmio %.2f L %.2f EUR +%.0f km, autonomia %.0f vs %.0f\n", a.save_l, a.save_eur, a.save_km, a.range_pace, a.range_ref);
    assert(a.ok && near(a.save_l, 0.9f, 0.01f) && near(a.save_eur, 1.62f, 0.01f));
    assert(near(a.save_km, 15.5f, 0.2f));
    assert(near(a.range_pace, 344.8f, 0.5f) && near(a.range_ref, 263.2f, 0.5f));
    // ritmo peggiore della media: risparmio negativo
    a = advise(9.5f, 7.6f, 20.0f, 0);
    assert(a.ok && a.save_l < 0 && a.save_eur == 0);
    // poca benzina: il tratto si limita all'autonomia
    a = advise(6.0f, 7.0f, 1.2f, 0);
    assert(near(a.horizon_km, 20.0f, 0.01f));
    assert(!advise(-1, 7, 10, 0).ok && !advise(6, -1, 10, 0).ok);

    // --- fasce di velocita'
    Bands b;
    assert(Bands::band(0) == 0 && Bands::band(95) == 9 && Bands::band(250) == 15);
    b.add(130, 20, 20 * 0.078f);
    b.add(115, 20, 20 * 0.064f);
    b.add(95, 2, 2 * 0.05f);                   // troppi pochi km: ignorata
    assert(near(b.l100(13), 7.8f, 0.01f) && b.l100(9) < 0);
    Tip t = idealSpeed(b, 131);
    std::printf("tip %d -> %d, -%.1f L/100\n", t.from_kmh, t.to_kmh, t.save_l100);
    assert(t.ok && t.from_kmh == 130 && t.to_kmh == 115 && near(t.save_l100, 1.4f, 0.01f));
    assert(!idealSpeed(b, 60).ok);             // in citta' niente consiglio
    assert(!idealSpeed(b, 115).ok);            // gia' alla velocita' migliore nota
    // la memoria si rinnova: dopo tanti km a 7.0 la fascia tende a 7.0
    for (int i = 0; i < 100; ++i) b.add(135, 10, 0.7f);
    assert(near(b.l100(13), 7.0f, 0.05f) && b.km[13] <= Bands::kMaxKm + 0.01f);

    // --- eco score
    ScoreAcc acc{1800, 0, 0};
    assert(score(6.0f, 6.0f, 30, acc) == 76);  // alla media, guida perfetta: 36 + 25 + 15
    assert(score(4.8f, 6.0f, 30, acc) == 100);
    acc.harsh_s = 180;                          // 10% brusco
    acc.idle_s = 600;                           // un terzo al minimo
    assert(score(6.0f, 6.0f, 30, acc) == 36);
    assert(score(6.0f, 6.0f, 1, acc) < 0);     // viaggio troppo corto
    assert(score(6.0f, -1, 30, acc) < 0);

    std::printf("test_eco_calc OK\n");
    return 0;
}
