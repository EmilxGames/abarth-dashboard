#include "config/trip_computer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <mutex>
#include <new>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <nvs.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "config/fuel_log.h"
#include "config/settings.h"
#include "data/data_store.h"
#include "storage/safe_file.h"
#include "storage/sd_card_manager.h"

namespace abarth::trip {
namespace {
constexpr const char* TAG = "trip";
constexpr uint32_t kMagic = 0x54524950;   // "TRIP"
constexpr uint16_t kVersion = 1;
constexpr int64_t  kStepMs = 250;
constexpr int64_t  kSdEveryMs = 30000;
constexpr int64_t  kNvsEveryMs = 600000;
constexpr uint32_t kJourneyGapS = 4 * 3600;   ///< sosta oltre la quale inizia un nuovo Viaggio

struct State {
    uint32_t magic = kMagic;
    uint16_t version = kVersion;
    uint16_t size = sizeof(State);
    uint32_t seq = 0;                 ///< cresce a ogni salvataggio: vince la copia piu' recente
    float    cal = 1.0f;
    uint8_t  auto_cal = 1;
    uint8_t  pad[3] = {};
    uint32_t last_active_epoch = 0;
    Counter  c[kCounters];
    Recent   recent;
};

/// Statistiche di risparmio (file e chiave NVS separati: lo stato dei
/// contatori resta compatibile con le versioni precedenti)
constexpr uint32_t kEcoMagic = 0x45434F31;   // "ECO1"
constexpr uint16_t kEcoVersion = 1;
struct EcoState {
    uint32_t magic = kEcoMagic;
    uint16_t version = kEcoVersion;
    uint16_t size = sizeof(EcoState);
    uint32_t seq = 0;
    uint32_t month_id = 0;            ///< anno*12+mese del contatore mensile
    double   saved_l[3] = {};         ///< viaggio, mese, sempre
    double   saved_eur[3] = {};
    eco::ScoreAcc acc;                ///< del Viaggio in corso
    int16_t  best = -1, last = -1;
    eco::Bands bands;
};

/// Stato del task per l'andatura (non salvato)
struct EcoTask {
    eco::Window win;
    float acc_dt = 0, acc_km = 0, acc_l = 0, acc_cut = 0;
    float prev_spd = -1;
};

std::mutex g_mx;
// In PSRAM: la RAM interna e' al limite (con 2 KB in meno la creazione dei task di
// sistema all'avvio falliva e il display andava in boot loop)
State* g_st = nullptr;                // [2]: 0 reale, 1 simulazione
EcoState* g_eco = nullptr;            // [2]
EcoTask* g_et = nullptr;
struct SaveBuf { State st; EcoState eco; };
SaveBuf* g_save_buf = nullptr;
bool  g_loaded = false;
Snapshot* g_snap_p = nullptr;
#define g_snap (*g_snap_p)
bool  g_dirty_sd[2] = {false, false};
bool  g_dirty_nvs[2] = {false, false};
bool  g_nvs_now[2] = {false, false};

int cur() { return settings::current().demo_mode ? 1 : 0; }
const char* file_of(int k) { return k ? "/sdcard/trip_sim.bin" : "/sdcard/trip.bin"; }
const char* nvs_key(int k) { return k ? "st_sim" : "st_real"; }
const char* eco_file_of(int k) { return k ? "/sdcard/eco_sim.bin" : "/sdcard/eco.bin"; }
const char* eco_nvs_key(int k) { return k ? "eco_sim" : "eco_real"; }

uint32_t now_epoch() {
    const time_t t = time(nullptr);
    struct tm lt;
    localtime_r(&t, &lt);
    return lt.tm_year + 1900 >= 2024 ? static_cast<uint32_t>(t) : 0;
}

bool valid(const State& s) {
    return s.magic == kMagic && s.version == kVersion && s.size == sizeof(State) &&
           s.recent.head < Recent::kBuckets && s.recent.count <= Recent::kBuckets &&
           std::isfinite(s.cal) && s.cal >= kCalMin && s.cal <= kCalMax;
}

bool eco_valid(const EcoState& e) {
    if (e.magic != kEcoMagic || e.version != kEcoVersion || e.size != sizeof(EcoState)) return false;
    for (int i = 0; i < eco::Bands::kBands; ++i)
        if (!std::isfinite(e.bands.km[i]) || !std::isfinite(e.bands.l[i]) || e.bands.km[i] < 0) return false;
    return std::isfinite(e.saved_l[2]) && std::isfinite(e.acc.drive_s);
}

// Le copie lette (SD e NVS) stanno in PSRAM, non sulla pila: load() gira nel
// task "main", che ha una pila piccola (allocata prima dello scheduler)
void load_eco(int k) {
    EcoState* tmp = static_cast<EcoState*>(heap_caps_malloc(2 * sizeof(EcoState), MALLOC_CAP_SPIRAM));
    if (!tmp) { g_eco[k] = EcoState{}; return; }
    EcoState& sd_s = tmp[0];
    EcoState& nvs_s = tmp[1];
    bool sd_ok = false, nvs_ok = false;
    if (storage::sd().isMounted()) {
        sd_ok = storage::readFileExact(eco_file_of(k), &sd_s, sizeof(EcoState)) && eco_valid(sd_s);
    }
    nvs_handle_t h;
    if (nvs_open("abarth_trip", NVS_READONLY, &h) == ESP_OK) {
        size_t sz = sizeof(EcoState);
        nvs_ok = nvs_get_blob(h, eco_nvs_key(k), &nvs_s, &sz) == ESP_OK && sz == sizeof(EcoState) && eco_valid(nvs_s);
        nvs_close(h);
    }
    if (sd_ok && (!nvs_ok || sd_s.seq >= nvs_s.seq)) g_eco[k] = sd_s;
    else if (nvs_ok) g_eco[k] = nvs_s;
    else g_eco[k] = EcoState{};
    heap_caps_free(tmp);
}

void load(int k) {
    State* tmp = static_cast<State*>(heap_caps_malloc(2 * sizeof(State), MALLOC_CAP_SPIRAM));
    if (!tmp) { g_st[k] = State{}; return; }
    State& sd_s = tmp[0];
    State& nvs_s = tmp[1];
    bool sd_ok = false, nvs_ok = false;
    if (storage::sd().isMounted()) {
        sd_ok = storage::readFileExact(file_of(k), &sd_s, sizeof(State)) && valid(sd_s);
    }
    nvs_handle_t h;
    if (nvs_open("abarth_trip", NVS_READONLY, &h) == ESP_OK) {
        size_t sz = sizeof(State);
        nvs_ok = nvs_get_blob(h, nvs_key(k), &nvs_s, &sz) == ESP_OK && sz == sizeof(State) && valid(nvs_s);
        nvs_close(h);
    }
    if (sd_ok && (!nvs_ok || sd_s.seq >= nvs_s.seq)) g_st[k] = sd_s;
    else if (nvs_ok) g_st[k] = nvs_s;
    else {
        g_st[k] = State{};
        const uint32_t e = now_epoch();
        for (auto& c : g_st[k].c) c.start_epoch = e;
    }
    heap_caps_free(tmp);
}

/// Salva la copia del registro k (sd e/o nvs); fuori dal mutex
void save(int k, bool to_sd, bool to_nvs) {
    // copie in PSRAM (solo il task salva): lo stack del task resta piccolo
    State& s = g_save_buf->st;
    EcoState& e = g_save_buf->eco;
    {
        std::lock_guard<std::mutex> l(g_mx);
        ++g_st[k].seq;
        s = g_st[k];
        ++g_eco[k].seq;
        e = g_eco[k];
    }
    if (to_sd && storage::sd().isMounted()) {
        storage::writeFileAtomic(file_of(k), &s, sizeof(State));
        storage::writeFileAtomic(eco_file_of(k), &e, sizeof(EcoState));
    }
    if (to_nvs) {
        nvs_handle_t h;
        if (nvs_open("abarth_trip", NVS_READWRITE, &h) == ESP_OK) {
            nvs_set_blob(h, nvs_key(k), &s, sizeof(State));
            nvs_set_blob(h, eco_nvs_key(k), &e, sizeof(EcoState));
            nvs_commit(h);
            nvs_close(h);
        }
    }
}

CounterView view(const Counter& c) {
    CounterView v;
    v.km = static_cast<float>(c.km);
    v.liters = static_cast<float>(c.liters);
    v.eur = static_cast<float>(c.eur);
    v.l100 = c.l100();
    v.km_per_l = v.l100 > 0 ? 100.0f / v.l100 : -1.0f;
    v.avg_kmh = c.avgKmh();
    v.drive_s = c.drive_s;
    v.start_epoch = c.start_epoch;
    return v;
}

void reset_locked(State& s, CounterId id) {
    s.c[id] = Counter{};
    s.c[id].start_epoch = now_epoch();
}

// Stato del task (solo task)
float   g_log_l100 = -1;                 // media del registro rifornimenti (aggiornata ogni 30 s)

/// Media di riferimento per il risparmio: Totale (da 100 km), altrimenti
/// quella tra i pieni del registro rifornimenti
float ref_l100(const State& s) {
    if (s.c[Total].km >= 100) return s.c[Total].l100();
    return g_log_l100 > 0 ? g_log_l100 : -1.0f;
}

/// Chiude il Viaggio: eco score in "ultimo" e record, azzera i dati del viaggio
void finish_journey_locked(int k) {
    State& s = g_st[k];
    EcoState& e = g_eco[k];
    const Counter& j = s.c[Journey];
    const int sc = eco::score(j.l100(), ref_l100(s), static_cast<float>(j.km), e.acc);
    if (sc >= 0 && j.km >= 10) {
        e.last = static_cast<int16_t>(sc);
        if (sc > e.best) e.best = static_cast<int16_t>(sc);
    }
    e.acc = eco::ScoreAcc{};
    e.saved_l[0] = e.saved_eur[0] = 0;
}

uint32_t month_of(uint32_t ep) {
    if (!ep) return 0;
    const time_t t = ep;
    struct tm lt;
    localtime_r(&t, &lt);
    return static_cast<uint32_t>((lt.tm_year + 1900) * 12 + lt.tm_mon);
}
float   g_flow_f = 0, g_spd_f = 0;       // valori filtrati per l'istantaneo
double  g_drive_acc = 0;
bool    g_was_on = false;
int64_t g_off_since = -1;

void publish(const Snapshot& s) {
    auto& ds = data::store();
    using data::Metric;
    if (s.flow_lh >= 0) ds.set(Metric::FuelFlowLh, s.flow_lh); else ds.invalidate(Metric::FuelFlowLh);
    if (s.inst_l100 >= 0) ds.set(Metric::FuelConsumptionL100, s.inst_l100); else ds.invalidate(Metric::FuelConsumptionL100);
    if (s.tank_l >= 0) ds.set(Metric::TankLiters, s.tank_l);
    if (s.range_km >= 0) ds.set(Metric::RangeKm, s.range_km);
    if (s.c[Journey].l100 >= 0) ds.set(Metric::JourneyAvgL100, s.c[Journey].l100);
    if (s.c[TripA].l100 >= 0) ds.set(Metric::TripAvgL100, s.c[TripA].l100);
    if (s.c[Total].l100 >= 0) ds.set(Metric::TotalAvgL100, s.c[Total].l100);
}

/// Un passo del calcolo; ritorna true se il motore si e' appena spento
bool step(int64_t now, float dt, float price) {
    const int k = cur();
    auto& ds = data::store();
    using data::Metric;
    auto rd = [&](Metric m, uint32_t age, bool& ok, float& v) {
        const auto s = ds.get(m);
        ok = s.fresh(age, now) && std::isfinite(s.value);
        v = s.value;
    };
    Inputs in;
    rd(Metric::Rpm, 2000, in.rpm_ok, in.rpm);
    rd(Metric::BoostKpa, 2000, in.map_ok, in.map_kpa);
    rd(Metric::IntakeAirTempC, 15000, in.iat_ok, in.iat_c);
    rd(Metric::Afr, 3000, in.afr_ok, in.afr);
    rd(Metric::Throttle, 2000, in.thr_ok, in.throttle);
    rd(Metric::Speed, 3000, in.spd_ok, in.speed_kmh);
    rd(Metric::FuelRateLh, 5000, in.rate_ok, in.rate_lh);
    rd(Metric::MafGs, 3000, in.maf_ok, in.maf_gs);
    bool clt_ok;
    float clt;
    rd(Metric::CoolantTempC, 15000, clt_ok, clt);
    const bool warm = !clt_ok || clt >= 70.0f;   // senza il dato non si blocca

    float cal;
    { std::lock_guard<std::mutex> l(g_mx); cal = g_st[k].cal; }
    const Flow f = estimateFlow(in, cal);
    const float spd = in.spd_ok && in.speed_kmh > 0.5f ? in.speed_kmh : 0.0f;
    const double dkm = spd * dt / 3600.0;
    const double dl = f.src != Source::None ? f.lh * dt / 3600.0 : 0.0;

    // filtro ~1.5 s per l'istantaneo (le letture arrivano a scatti)
    const float a = dt / (1.0f + dt);
    g_flow_f += a * (f.lh - g_flow_f);
    g_spd_f += a * (spd - g_spd_f);

    const bool on = f.engine_on;
    bool just_off = false;
    if (on) g_off_since = -1;
    else if (g_was_on) {
        if (g_off_since < 0) g_off_since = now;
        if (now - g_off_since > 5000) { g_was_on = false; just_off = true; }
    }
    const uint32_t ep = now_epoch();

    Snapshot snap;
    {
        std::lock_guard<std::mutex> l(g_mx);
        State& s = g_st[k];
        if (on && !g_was_on) {
            // accensione: nuovo Viaggio dopo una sosta lunga
            if (ep && s.last_active_epoch && ep > s.last_active_epoch + kJourneyGapS) {
                finish_journey_locked(k);
                reset_locked(s, Journey);
            }
            g_was_on = true;
        }
        if (on && ep) s.last_active_epoch = ep;
        if (dkm > 0 || dl > 0) {
            const double deur = dl * price;
            for (auto& c : s.c) c.add(dkm, dl, deur);
            s.recent.add(static_cast<float>(dkm), static_cast<float>(dl));
            g_dirty_sd[k] = g_dirty_nvs[k] = true;
        }
        if (on) {
            g_drive_acc += dt;
            if (g_drive_acc >= 1.0) {
                const uint32_t add = static_cast<uint32_t>(g_drive_acc);
                g_drive_acc -= add;
                for (auto& c : s.c) c.drive_s += add;
            }
        }
        if (just_off) g_nvs_now[k] = true;

        // --- guida a risparmio
        EcoState& e = g_eco[k];
        EcoTask& t = *g_et;
        const float ref = ref_l100(s);
        if (on && ref > 0) {
            // litri risparmiati rispetto alla media (negativi se si consuma di piu')
            const double sv = dkm * ref / 100.0 - dl;
            for (int i = 0; i < 3; ++i) {
                e.saved_l[i] += sv;
                e.saved_eur[i] += sv * price;
            }
        }
        const uint32_t mo = month_of(ep);
        if (mo && mo != e.month_id) {
            if (e.month_id) e.saved_l[1] = e.saved_eur[1] = 0;
            e.month_id = mo;
        }
        // campioni da 1 s: andatura, fasce di velocita', guida brusca
        t.acc_dt += dt;
        t.acc_km += static_cast<float>(dkm);
        t.acc_l += static_cast<float>(dl);
        if (f.fuel_cut) t.acc_cut += dt;
        if (t.acc_dt >= 1.0f) {
            if (on) {
                t.win.push(spd, t.acc_km, t.acc_l, t.acc_cut > t.acc_dt * 0.5f);
                const float accel = t.prev_spd >= 0 ? (spd - t.prev_spd) / 3.6f / t.acc_dt : 0.0f;
                const bool harsh = spd > 3 && (accel > 2.5f || accel < -3.5f || (in.thr_ok && in.throttle > 80.0f));
                e.acc.drive_s += t.acc_dt;
                if (spd < 3) e.acc.idle_s += t.acc_dt;
                if (harsh) e.acc.harsh_s += t.acc_dt;
                if (warm && t.win.steady(20, 5.0f, 10.0f)) e.bands.add(spd, t.acc_km, t.acc_l);
                t.prev_spd = spd;
            } else {
                t.win.clear();
                t.prev_spd = -1;
            }
            t.acc_dt = t.acc_km = t.acc_l = t.acc_cut = 0;
        }
        EcoView& ev = snap.eco;
        ev.ref_l100 = ref;
        ev.speed_kmh = t.win.meanKmh(45);
        ev.pace_l100 = t.win.l100(45);
        // il ritmo vale solo in andatura stabile, a motore caldo e con un
        // consumo plausibile (non in discesa)
        ev.steady = on && warm && ref > 0 && t.win.steady(45, 6.0f, 30.0f) && ev.pace_l100 >= 1.5f;
        if (ev.steady) ev.tip = eco::idealSpeed(e.bands, ev.speed_kmh);
        ev.score = eco::score(s.c[Journey].l100(), ref, static_cast<float>(s.c[Journey].km), e.acc);
        ev.best = e.best;
        ev.last = e.last;
        for (int i = 0; i < 3; ++i) {
            ev.saved_l[i] = static_cast<float>(e.saved_l[i]);
            ev.saved_eur[i] = static_cast<float>(e.saved_eur[i]);
        }

        snap.src = f.src;
        snap.engine_on = on;
        snap.fuel_cut = f.fuel_cut;
        snap.moving = spd > 3.0f && g_spd_f > 3.0f;
        if (f.src != Source::None) snap.flow_lh = std::max(0.0f, g_flow_f);
        if (snap.flow_lh >= 0 && snap.moving) snap.inst_l100 = std::min(99.9f, snap.flow_lh / g_spd_f * 100.0f);
        snap.cal = s.cal;
        snap.auto_cal = s.auto_cal;
        snap.price_eur = price;
        for (int i = 0; i < kCounters; ++i) snap.c[i] = view(s.c[i]);
        snap.recent_l100 = s.recent.l100();
    }
    // serbatoio e autonomia
    const float lvl = fuel::levelPct();
    if (lvl >= 0) {
        snap.level_pct = lvl;
        snap.tank_l = lvl / 100.0f * settings::current().tank_liters;
        float l100 = snap.recent_l100;
        if (l100 < 0 && snap.c[SinceRefuel].km >= 20) l100 = snap.c[SinceRefuel].l100;
        if (l100 < 0 && snap.c[Total].km >= 20) l100 = snap.c[Total].l100;
        if (l100 < 0) l100 = g_log_l100;   // media tra i pieni del registro rifornimenti
        // autonomia prudente: la riserva scelta non si conta
        const float usable = std::max(0.0f, snap.tank_l - settings::current().fuel_reserve_x2 * 0.5f);
        snap.range_km = rangeKm(usable, l100);
        if (snap.eco.steady) snap.eco.advice = eco::advise(snap.eco.pace_l100, snap.eco.ref_l100, usable, price);
    } else if (snap.eco.steady) {
        snap.eco.advice = eco::advise(snap.eco.pace_l100, snap.eco.ref_l100, -1, price);
    }
    {
        std::lock_guard<std::mutex> l(g_mx);
        g_snap = snap;
    }
    // diagnosi da monitor seriale: ingressi e risultato ogni 2 s a motore acceso
    static int64_t last_log = 0;
    if (on && now - last_log >= 2000) {
        last_log = now;
        ESP_LOGI(TAG, "src=%d rpm=%.0f%s map=%.0f%s iat=%.0f%s afr=%.1f%s thr=%.0f%s spd=%.0f%s maf=%s 5e=%s cut=%d -> %.2f L/h inst=%.1f liv=%.0f%% rng=%.0f cal=%.3f",
                 static_cast<int>(f.src), in.rpm, in.rpm_ok ? "" : "!", in.map_kpa, in.map_ok ? "" : "!", in.iat_c, in.iat_ok ? "" : "!",
                 in.afr, in.afr_ok ? "" : "!", in.throttle, in.thr_ok ? "" : "!", in.speed_kmh, in.spd_ok ? "" : "!",
                 in.maf_ok ? "si" : "no", in.rate_ok ? "si" : "no", f.fuel_cut ? 1 : 0, f.lh, snap.inst_l100, snap.level_pct, snap.range_km, cal);
    }
    static int64_t last_eco_log = 0;
    if (on && now - last_eco_log >= 10000) {
        last_eco_log = now;
        const EcoView& ev = snap.eco;
        ESP_LOGI(TAG, "eco: stabile=%d v=%.0f ritmo=%.1f rif=%.1f -> %+.2f L/%.0f km (%+.0f km) aut.ritmo=%.0f tip=%d->%d score=%d rec=%d risp=%+.2f/%+.2f/%+.2f L",
                 ev.steady ? 1 : 0, ev.speed_kmh, ev.pace_l100, ev.ref_l100, ev.advice.save_l, ev.advice.horizon_km, ev.advice.save_km,
                 ev.advice.range_pace, ev.tip.ok ? ev.tip.from_kmh : 0, ev.tip.ok ? ev.tip.to_kmh : 0, ev.score, ev.best,
                 ev.saved_l[0], ev.saved_l[1], ev.saved_l[2]);
    }
    static int64_t last_pub = 0;
    if (now - last_pub >= 500) { last_pub = now; publish(snap); }
    return just_off;
}

void task(void*) {
    int64_t last = esp_timer_get_time() / 1000;
    int64_t last_sd[2] = {last, last}, last_nvs[2] = {last, last}, last_price = 0;
    float price = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(kStepMs));
        const int64_t now = esp_timer_get_time() / 1000;
        const float dt = std::min(1.0f, (now - last) / 1000.0f);
        last = now;
        if (now - last_price >= 1000) { last_price = now; price = fuel::lastPriceMilli() / 1000.0f; }
        static int64_t last_log_avg = -30000;
        if (now - last_log_avg >= 30000) {
            last_log_avg = now;
            const auto st = fuel::stats();
            g_log_l100 = st.has_consumption ? st.l_per_100km : -1.0f;
        }
        step(now, dt, price);

        const bool mounted = storage::sd().isMounted();
        for (int k = 0; k < 2; ++k) {
            bool sd = false, nvs = false;
            {
                std::lock_guard<std::mutex> l(g_mx);
                if (g_nvs_now[k]) {
                    // motore spento o azione dell'utente: subito su entrambi
                    sd = mounted;
                    nvs = true;
                    g_nvs_now[k] = false;
                } else {
                    sd = mounted && g_dirty_sd[k] && now - last_sd[k] >= kSdEveryMs;
                    nvs = g_dirty_nvs[k] && now - last_nvs[k] >= kNvsEveryMs;
                }
                if (sd) g_dirty_sd[k] = false;
                if (nvs) g_dirty_sd[k] = g_dirty_nvs[k] = false;
            }
            if (sd || nvs) {
                save(k, sd, nvs);
                if (sd) last_sd[k] = now;
                if (nvs) last_nvs[k] = now;
            }
        }
    }
}
}  // namespace

void start() {
    {
        std::lock_guard<std::mutex> l(g_mx);
        if (g_loaded) return;
        void* a = heap_caps_calloc(2, sizeof(State), MALLOC_CAP_SPIRAM);
        void* b = heap_caps_calloc(1, sizeof(Snapshot), MALLOC_CAP_SPIRAM);
        void* c = heap_caps_calloc(2, sizeof(EcoState), MALLOC_CAP_SPIRAM);
        void* d = heap_caps_calloc(1, sizeof(EcoTask), MALLOC_CAP_SPIRAM);
        void* e = heap_caps_calloc(1, sizeof(SaveBuf), MALLOC_CAP_SPIRAM);
        if (!a || !b || !c || !d || !e) {
            ESP_LOGE(TAG, "memoria insufficiente");
            heap_caps_free(a); heap_caps_free(b); heap_caps_free(c); heap_caps_free(d); heap_caps_free(e);
            return;
        }
        g_st = new (a) State[2];
        g_snap_p = new (b) Snapshot();
        g_eco = new (c) EcoState[2];
        g_et = new (d) EcoTask();
        g_save_buf = new (e) SaveBuf();
        load(0);
        load(1);
        load_eco(0);
        load_eco(1);
        g_loaded = true;
    }
    xTaskCreate(task, "trip", 4096, nullptr, 2, nullptr);
    ESP_LOGI(TAG, "totale %.0f km / %.1f L, calibrazione %.3f, risparmio %.2f L, record %d", g_st[0].c[Total].km,
             g_st[0].c[Total].liters, g_st[0].cal, g_eco[0].saved_l[2], g_eco[0].best);
}

Snapshot snapshot() {
    std::lock_guard<std::mutex> l(g_mx);
    if (!g_loaded) return Snapshot{};
    return g_snap;
}

double realTotalKm() {
    std::lock_guard<std::mutex> l(g_mx);
    return g_loaded && g_st ? g_st[0].c[Total].km : 0.0;
}

void reset(CounterId id) {
    if (id >= kCounters) return;
    std::lock_guard<std::mutex> l(g_mx);
    if (!g_loaded) return;
    const int k = cur();
    if (id == Journey) finish_journey_locked(k);
    reset_locked(g_st[k], id);
    if (id == Total) g_st[k].recent = Recent{};
    g_snap.c[id] = view(g_st[k].c[id]);
    g_nvs_now[k] = true;
}

void onRefuel(float level_used_l) {
    std::lock_guard<std::mutex> l(g_mx);
    if (!g_loaded) return;
    const int k = cur();
    State& s = g_st[k];
    const Counter& r = s.c[SinceRefuel];
    if (s.auto_cal && level_used_l > 0) {
        const float old = s.cal;
        s.cal = recalibrate(s.cal, level_used_l, static_cast<float>(r.liters), static_cast<float>(r.km));
        ESP_LOGI(TAG, "rifornimento: scesi %.1f L, stimati %.1f L su %.0f km: calibrazione %.3f -> %.3f",
                 level_used_l, r.liters, r.km, old, s.cal);
    }
    reset_locked(s, SinceRefuel);
    g_nvs_now[k] = true;
}

void setCalibration(float cal) {
    std::lock_guard<std::mutex> l(g_mx);
    if (!g_loaded) return;
    const int k = cur();
    g_st[k].cal = std::clamp(cal, kCalMin, kCalMax);
    g_snap.cal = g_st[k].cal;
    g_nvs_now[k] = true;
}

void setAutoCalibration(bool on) {
    std::lock_guard<std::mutex> l(g_mx);
    if (!g_loaded) return;
    const int k = cur();
    g_st[k].auto_cal = on ? 1 : 0;
    g_snap.auto_cal = on;
    g_nvs_now[k] = true;
}

BandsView ecoBands() {
    BandsView v;
    std::lock_guard<std::mutex> l(g_mx);
    if (!g_loaded) return v;
    const auto& b = g_eco[cur()].bands;
    for (int i = 0; i < eco::Bands::kBands; ++i) {
        v.km[i] = b.km[i];
        v.l100[i] = b.l100(i);
    }
    return v;
}

void resetEco() {
    std::lock_guard<std::mutex> l(g_mx);
    if (!g_loaded) return;
    const int k = cur();
    const uint32_t mo = g_eco[k].month_id;
    const uint32_t seq = g_eco[k].seq;
    g_eco[k] = EcoState{};
    g_eco[k].month_id = mo;
    g_eco[k].seq = seq;
    g_nvs_now[k] = true;
}

const char* sourceName(Source s) {
    switch (s) {
        case Source::EcuRate:      return "Centralina (PID 5E)";
        case Source::Maf:          return "Sensore MAF";
        case Source::SpeedDensity: return "Stima giri/MAP";
        default:                   return "Nessun dato";
    }
}

const char* counterName(CounterId id) {
    switch (id) {
        case Journey:     return "Viaggio";
        case TripA:       return "Parziale";
        case SinceRefuel: return "Dal rifornimento";
        case Total:       return "Totale";
        default:          return "";
    }
}

}  // namespace abarth::trip
