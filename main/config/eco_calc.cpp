#include "config/eco_calc.h"

#include <algorithm>
#include <cmath>

namespace abarth::trip::eco {

int Bands::band(float kmh) {
    if (!(kmh >= 0)) return 0;
    return std::min(kBands - 1, static_cast<int>(kmh / 10.0f));
}

void Bands::add(float kmh, float dkm, float dl) {
    if (dkm <= 0 || dl < 0) return;
    const int b = band(kmh);
    km[b] += dkm;
    l[b] += dl;
    if (km[b] > kMaxKm) {
        // memoria che si rinnova: i dati vecchi perdono peso
        const float f = kMaxKm / km[b];
        km[b] *= f;
        l[b] *= f;
    }
}

float Bands::l100(int b) const {
    if (b < 0 || b >= kBands || km[b] < kMinKm || l[b] <= 0) return -1.0f;
    return l[b] / km[b] * 100.0f;
}

Tip idealSpeed(const Bands& bs, float kmh) {
    Tip t;
    if (kmh < 80) return t;
    const int b = Bands::band(kmh);
    const float cur = bs.l100(b);
    if (cur < 0) return t;
    for (int d = 1; d <= 3; ++d) {
        const int c = b - d;
        if (Bands::center(c) < 70) break;
        const float v = bs.l100(c);
        // la fascia piu' lenta deve far risparmiare almeno 0.4 L/100; a parita'
        // si preferisce la velocita' piu' alta (meno tempo perso)
        if (v > 0 && cur - v >= 0.4f && cur - v > t.save_l100 + 0.2f) {
            t.ok = true;
            t.to_kmh = Bands::center(c);
            t.save_l100 = cur - v;
        }
    }
    if (t.ok) {
        t.from_kmh = static_cast<int>(std::lround(kmh / 5.0f)) * 5;
        if (t.to_kmh >= t.from_kmh) t.ok = false;
    }
    return t;
}

void Window::push(float kmh, float dkm, float dl, bool fuel_cut) {
    spd[head] = kmh;
    km[head] = dkm;
    l[head] = dl;
    cut[head] = fuel_cut ? 1 : 0;
    head = static_cast<uint8_t>((head + 1) % N);
    if (count < N) ++count;
}

float Window::meanKmh(int secs) const {
    const int n = std::min<int>(secs, count);
    if (n <= 0) return 0;
    float s = 0;
    for (int i = 0; i < n; ++i) s += spd[(head + N - 1 - i) % N];
    return s / n;
}

bool Window::steady(int secs, float tol_kmh, float min_kmh) const {
    if (count < secs || secs <= 0) return false;
    const float m = meanKmh(secs);
    if (m < min_kmh) return false;
    int cuts = 0;
    for (int i = 0; i < secs; ++i) {
        const int k = (head + N - 1 - i) % N;
        if (std::fabs(spd[k] - m) > tol_kmh) return false;
        cuts += cut[k];
    }
    return cuts <= secs * 15 / 100;
}

float Window::l100(int secs) const {
    const int n = std::min<int>(secs, count);
    float sk = 0, sl = 0;
    for (int i = 0; i < n; ++i) {
        const int k = (head + N - 1 - i) % N;
        sk += km[k];
        sl += l[k];
    }
    return sk >= 0.2f && sl > 0 ? sl / sk * 100.0f : -1.0f;
}

Advice advise(float pace, float ref, float usable_l, float price, float horizon_km) {
    Advice a;
    if (pace <= 0.5f || ref <= 0.5f) return a;
    a.ok = true;
    a.pace_l100 = pace;
    a.ref_l100 = ref;
    if (usable_l > 0) {
        a.range_pace = usable_l / pace * 100.0f;
        a.range_ref = usable_l / ref * 100.0f;
        // non si promette piu' di quanto c'e' nel serbatoio
        horizon_km = std::min(horizon_km, a.range_pace);
    }
    a.horizon_km = horizon_km;
    a.save_l = (ref - pace) * horizon_km / 100.0f;
    a.save_eur = price > 0 ? a.save_l * price : 0;
    a.save_km = a.save_l / pace * 100.0f;
    return a;
}

int score(float trip_l100, float ref_l100, float trip_km, const ScoreAcc& a) {
    if (trip_km < 3.0f || trip_l100 <= 0 || ref_l100 <= 0 || a.drive_s < 120) return -1;
    // consumo: alla media = 60, 20% meglio = 100, 20% peggio = 20
    const float eff = std::clamp(60.0f + (ref_l100 / trip_l100 - 1.0f) * 200.0f, 0.0f, 100.0f);
    // fluidita': 10% del tempo con manovre brusche = 0
    const float smooth = std::clamp(100.0f * (1.0f - a.harsh_s / a.drive_s * 10.0f), 0.0f, 100.0f);
    // minimo: un terzo del tempo fermi a motore acceso = 0
    const float idle = std::clamp(100.0f * (1.0f - a.idle_s / a.drive_s * 3.0f), 0.0f, 100.0f);
    return static_cast<int>(std::lround(0.60f * eff + 0.25f * smooth + 0.15f * idle));
}

}  // namespace abarth::trip::eco
