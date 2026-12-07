// Test host dei calcoli del computer di bordo (config/trip_calc)
#include <cassert>
#include <cmath>
#include <cstdio>
#include "config/trip_calc.h"
using namespace abarth::trip;

static bool near(float a, float b, float tol) { return std::fabs(a - b) <= tol; }

int main() {
    // niente giri: nessuna fonte
    Inputs in;
    Flow f = estimateFlow(in, 1.0f);
    assert(f.src == Source::None && f.lh == 0);
    // motore spento
    in.rpm_ok = true; in.rpm = 0;
    f = estimateFlow(in, 1.0f);
    assert(!f.engine_on && f.lh == 0);
    // minimo: ~1 L/h
    in.rpm = 850; in.map_ok = true; in.map_kpa = 35; in.iat_ok = true; in.iat_c = 30;
    f = estimateFlow(in, 1.0f);
    std::printf("minimo %.2f L/h\n", f.lh);
    assert(f.src == Source::SpeedDensity && near(f.lh, 1.09f, 0.1f));
    // 100 km/h: ~5.4 L/h
    in.rpm = 2700; in.map_kpa = 55; in.spd_ok = true; in.speed_kmh = 100;
    f = estimateFlow(in, 1.0f);
    std::printf("100 km/h %.2f L/h\n", f.lh);
    assert(near(f.lh, 5.44f, 0.3f));
    // calibrazione
    assert(near(estimateFlow(in, 1.1f).lh, f.lh * 1.1f, 0.01f));
    // lambda ricca: piu' benzina; lambda magrissima: taglio
    in.afr_ok = true; in.afr = 11.76f;
    assert(estimateFlow(in, 1.0f).lh > f.lh * 1.2f);
    in.afr = 30;
    f = estimateFlow(in, 1.0f);
    assert(f.fuel_cut && f.lh == 0);
    in.afr_ok = false;
    // pedale a zero in rilascio
    in.thr_ok = true; in.throttle = 0;
    assert(estimateFlow(in, 1.0f).fuel_cut);
    in.thr_ok = false;
    // MAF ha precedenza sulla stima, PID 5E su tutto
    in.maf_ok = true; in.maf_gs = 14.7f;
    f = estimateFlow(in, 1.0f);
    assert(f.src == Source::Maf && near(f.lh, 3600.0f / 745.0f, 0.01f));
    in.rate_ok = true; in.rate_lh = 7.5f;
    f = estimateFlow(in, 1.0f);
    assert(f.src == Source::EcuRate && near(f.lh, 7.5f, 0.001f));

    // contatore
    Counter c;
    assert(c.l100() < 0 && c.avgKmh() < 0);
    c.add(100, 6.5, 12); c.drive_s = 3600;
    assert(near(c.l100(), 6.5f, 0.001f) && near(c.avgKmh(), 100, 0.01f));

    // consumo recente: 60 km a 5 L/100 poi 30 km a 10 L/100 in passi da 0.03 km
    Recent r;
    assert(r.l100() < 0);
    for (int i = 0; i < 2000; ++i) r.add(0.03f, 0.0015f);
    assert(near(r.l100(), 5.0f, 0.05f));
    for (int i = 0; i < 1000; ++i) r.add(0.03f, 0.003f);
    // finestra di 50 km + parziale: ~30 km a 10 e ~20 a 5 -> ~8
    std::printf("recente %.2f L/100 su %.1f km\n", r.l100(), r.totalKm());
    assert(r.count == Recent::kBuckets && near(r.l100(), 8.0f, 0.3f));

    // ricalibrazione
    assert(recalibrate(1.0f, 30, 25, 400) > 1.0f && recalibrate(1.0f, 30, 25, 400) < 1.2f);
    assert(recalibrate(1.0f, 30, 5, 400) == 1.0f);     // pochi litri
    assert(recalibrate(1.0f, 30, 10, 400) == 1.0f);    // rapporto assurdo
    assert(near(rangeKm(20, 5), 400, 0.01f) && rangeKm(-1, 5) < 0);
    std::puts("trip_calc OK");
    return 0;
}
