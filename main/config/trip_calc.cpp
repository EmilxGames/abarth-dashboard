#include "config/trip_calc.h"

#include <algorithm>

namespace abarth::trip {

Flow estimateFlow(const Inputs& in, float cal) {
    Flow f;
    cal = std::clamp(cal, kCalMin, kCalMax);
    if (!in.rpm_ok) return f;                 // senza giri non si sa nulla
    f.engine_on = in.rpm >= 300.0f;
    if (!f.engine_on) { f.src = Source::SpeedDensity; return f; }

    // Rapporto aria/benzina: dalla lambda se plausibile, altrimenti stechiometrico.
    // Lambda molto magra = taglio dell'iniezione in rilascio.
    float afr = kStoichAfr;
    if (in.afr_ok) {
        if (in.afr > 22.0f) f.fuel_cut = true;
        else if (in.afr >= 10.0f && in.afr <= 16.5f) afr = in.afr;
    }
    // Pedale rilasciato, giri alti, in movimento: taglio in rilascio
    if (in.thr_ok && in.throttle < 1.0f && in.rpm > 1500.0f && in.spd_ok && in.speed_kmh > 10.0f) f.fuel_cut = true;

    float lh = 0;
    if (in.rate_ok && in.rate_lh >= 0 && in.rate_lh < 60.0f) {
        f.src = Source::EcuRate;
        lh = in.rate_lh;                      // la centralina conosce gia' il taglio
        f.fuel_cut = false;
    } else if (in.maf_ok && in.maf_gs > 0 && in.maf_gs < 400.0f) {
        f.src = Source::Maf;
        lh = in.maf_gs / afr * 3600.0f / kFuelGPerL;
    } else if (in.map_ok && in.map_kpa > 5.0f && in.map_kpa < 400.0f) {
        f.src = Source::SpeedDensity;
        const float iat_k = (in.iat_ok ? std::clamp(in.iat_c, -40.0f, 120.0f) : 30.0f) + 273.15f;
        const float rho = in.map_kpa * 1000.0f / (287.05f * iat_k);          // kg/m3
        const float air_gs = in.rpm / 120.0f * (kDisplacementL / 1000.0f) * kVe * rho * 1000.0f;
        lh = air_gs / afr * 3600.0f / kFuelGPerL;
    } else {
        return f;                             // nessuna fonte
    }
    if (f.fuel_cut) lh = 0;
    f.lh = lh * cal;
    return f;
}

void Recent::add(float dkm, float dl) {
    cur_km += dkm;
    cur_l += dl;
    while (cur_km >= 1.0f) {
        // chiude la finestra da 1 km (in proporzione se il passo l'ha superata)
        const float frac = 1.0f / cur_km;
        km[head] = 1.0f;
        l[head] = cur_l * frac;
        cur_l -= l[head];
        cur_km -= 1.0f;
        head = static_cast<uint8_t>((head + 1) % kBuckets);
        if (count < kBuckets) ++count;
    }
}

float Recent::totalKm() const {
    float s = cur_km;
    for (int i = 0; i < count; ++i) s += km[(head + kBuckets - 1 - i) % kBuckets];
    return s;
}

float Recent::l100(float min_km) const {
    float sk = cur_km, sl = cur_l;
    for (int i = 0; i < count; ++i) {
        const int k = (head + kBuckets - 1 - i) % kBuckets;
        sk += km[k];
        sl += l[k];
    }
    return sk >= min_km && sl > 0 ? sl / sk * 100.0f : -1.0f;
}

float recalibrate(float cal, float level_used_l, float estimated_l, float km) {
    if (level_used_l <= 0 || estimated_l < 8.0f || km < 50.0f) return cal;
    const float ratio = level_used_l / estimated_l;
    if (ratio < 0.6f || ratio > 1.6f) return cal;        // dati incoerenti (display spento, galleggiante...)
    // correzione parziale: il livello del serbatoio e' impreciso, si converge in qualche pieno
    return std::clamp(cal * (1.0f + 0.4f * (ratio - 1.0f)), kCalMin, kCalMax);
}

float rangeKm(float tank_l, float l100) {
    if (tank_l < 0 || l100 <= 0.5f) return -1.0f;
    return tank_l / l100 * 100.0f;
}

}  // namespace abarth::trip
