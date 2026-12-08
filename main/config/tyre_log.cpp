#include "config/tyre_log.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <mutex>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <nvs.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "config/maint_log.h"
#include "config/trip_computer.h"
#include "storage/safe_file.h"
#include "storage/sd_card_manager.h"

namespace abarth::tyre {
namespace {
constexpr const char* TAG = "gomme";
constexpr uint32_t kMagic = 0x54595231;   // "TYR1"
constexpr uint16_t kVersion = 1;
constexpr int kNvsKeep = 20;
constexpr const char* kFile = "/sdcard/gomme.bin";
constexpr const char* kCsv = "/sdcard/gomme.csv";
constexpr const char* kNvsNs = "abarth_tyre";

struct Db {
    uint32_t magic;
    uint16_t version;
    uint16_t count;
    uint32_t size_check;
    Config   cfg;
    Check    e[kMax];
};

// in PSRAM, allocato a init() (la RAM interna all'avvio e' al limite)
std::mutex g_mx;
Db* g_db = nullptr;
std::atomic<uint32_t> g_rev{1};
std::atomic<bool> g_dirty{false};
TaskHandle_t g_io = nullptr;
bool g_on_sd = false;

Config defaults() {
    Config c;
    c.pressure = Rule{1, 0, 30, 0, 0};
    c.tread = Rule{1, 0, 90, 5000, 0};
    return c;
}

void reset_db(Db* d) {
    std::memset(static_cast<void*>(d), 0, sizeof(Db));
    d->magic = kMagic;
    d->version = kVersion;
    d->size_check = sizeof(Check);
    d->cfg = defaults();
}

bool valid(const Db* d) {
    return d->magic == kMagic && d->version == kVersion && d->size_check == sizeof(Check) && d->count <= kMax;
}

void sanitize_rule(Rule& r) {
    r.every_days = std::min<uint16_t>(r.every_days, 730);
    r.every_km = std::min<uint16_t>(r.every_km, 50000);
}

void sanitize(Db* d) {
    Config& c = d->cfg;
    sanitize_rule(c.pressure);
    sanitize_rule(c.tread);
    if (c.rec_front_cbar > 500) c.rec_front_cbar = 0;
    if (c.rec_rear_cbar > 500) c.rec_rear_cbar = 0;
    if (c.season >= static_cast<uint8_t>(Season::kCount)) c.season = 0;
    if (c.low_summer_x10 < kLegalMinX10 || c.low_summer_x10 > 80) c.low_summer_x10 = 30;
    if (c.low_winter_x10 < kLegalMinX10 || c.low_winter_x10 > 80) c.low_winter_x10 = 40;
    c.size[sizeof(c.size) - 1] = 0;
    for (int i = 0; i < d->count; ++i) {
        Check& k = d->e[i];
        k.note[kNoteLen - 1] = 0;
        if (k.season >= static_cast<uint8_t>(Season::kCount)) k.season = 0;
        for (int w = 0; w < kWheels; ++w) {
            if (k.p_cbar[w] > 500) k.p_cbar[w] = 0;
            if (k.tread_x10[w] > 150) k.tread_x10[w] = 0;
        }
    }
}

uint32_t now_epoch() {
    const time_t t = time(nullptr);
    struct tm lt;
    localtime_r(&t, &lt);
    return lt.tm_year + 1900 >= 2024 ? static_cast<uint32_t>(t) : 0;
}

uint32_t disp_km_x10_now() {
    const double km = trip::realTotalKm();
    return km > 0 ? static_cast<uint32_t>(km * 10.0 + 0.5) : 0;
}

bool has_pressure(const Check& c) {
    for (int w = 0; w < kWheels; ++w) if (c.p_cbar[w]) return true;
    return false;
}
bool has_tread(const Check& c) {
    for (int w = 0; w < kWheels; ++w) if (c.tread_x10[w]) return true;
    return false;
}

// --- CSV (Excel italiano: separatore ';', virgola decimale) -----------------
size_t csv_write(const Db* d, char* buf, size_t cap) {
    size_t n = 0;
    auto put = [&](const char* f, auto... a) {
        if (n >= cap) return;
        const int w = std::snprintf(buf + n, cap - n, f, a...);
        if (w > 0) n = std::min(cap, n + static_cast<size_t>(w));
    };
    put("\xEF\xBB\xBF" "Data;Ora;Km cruscotto;Km display;"
        "Pressione ant sx (bar);Pressione ant dx (bar);Pressione post sx (bar);Pressione post dx (bar);"
        "Battistrada ant sx (mm);Battistrada ant dx (mm);Battistrada post sx (mm);Battistrada post dx (mm);"
        "Interventi;Danni;Gomme montate;Nota\r\n");
    for (int i = 0; i < d->count; ++i) {
        const Check& c = d->e[i];
        char dt[40] = "", tm_[16] = "";
        if (c.epoch) {
            const time_t t = c.epoch;
            struct tm lt;
            localtime_r(&t, &lt);
            std::snprintf(dt, sizeof(dt), "%02d/%02d/%04d", lt.tm_mday, lt.tm_mon + 1, lt.tm_year + 1900);
            std::snprintf(tm_, sizeof(tm_), "%02d:%02d", lt.tm_hour, lt.tm_min);
        }
        put("%s;%s;", dt, tm_);
        if (c.odo_km) put("%u", static_cast<unsigned>(c.odo_km));
        put(";%u,%u", static_cast<unsigned>(c.disp_km_x10 / 10), static_cast<unsigned>(c.disp_km_x10 % 10));
        for (int w = 0; w < kWheels; ++w) {
            if (c.p_cbar[w]) put(";%u,%02u", c.p_cbar[w] / 100u, c.p_cbar[w] % 100u);
            else put(";");
        }
        for (int w = 0; w < kWheels; ++w) {
            if (c.tread_x10[w]) put(";%u,%u", c.tread_x10[w] / 10u, c.tread_x10[w] % 10u);
            else put(";");
        }
        char acts[96];
        actionsText(c.actions, acts, sizeof(acts));
        char dmg[96] = "";
        for (int b = 0; b < kDamages; ++b) {
            if (!(c.damage & (1u << b))) continue;
            const size_t l = std::strlen(dmg);
            std::snprintf(dmg + l, sizeof(dmg) - l, "%s%s", l ? ", " : "", damageName(b));
        }
        char note[kNoteLen];
        std::snprintf(note, sizeof(note), "%s", c.note);
        for (char* p = note; *p; ++p) if (*p == ';' || *p == '\n' || *p == '\r') *p = ',';
        put(";%s;%s;%s;%s\r\n", acts, dmg, c.season ? seasonName(static_cast<Season>(c.season)) : "", note);
    }
    return n;
}

void save() {
    Db* copy = static_cast<Db*>(heap_caps_malloc(sizeof(Db), MALLOC_CAP_SPIRAM));
    if (!copy) return;
    { std::lock_guard<std::mutex> l(g_mx); std::memcpy(copy, g_db, sizeof(Db)); }
    bool done = false;
    if (storage::sd().isMounted()) {
        done = storage::writeFileAtomic(kFile, copy, sizeof(Db));
        const size_t cap = 1024 + static_cast<size_t>(copy->count) * 260;
        char* csv = static_cast<char*>(heap_caps_malloc(cap, MALLOC_CAP_SPIRAM));
        if (csv) {
            const size_t len = csv_write(copy, csv, cap);
            storage::writeFileAtomic(kCsv, csv, len);
            heap_caps_free(csv);
        }
    }
    g_on_sd = done;
    if (!done) {
        const int n = std::min<int>(copy->count, kNvsKeep);
        nvs_handle_t h;
        if (nvs_open(kNvsNs, NVS_READWRITE, &h) == ESP_OK) {
            nvs_set_blob(h, "cfg", &copy->cfg, sizeof(Config));
            nvs_set_blob(h, "log", &copy->e[copy->count - n], n * sizeof(Check));
            nvs_commit(h);
            nvs_close(h);
        }
    }
    heap_caps_free(copy);
}

void io_task(void*) {
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        vTaskDelay(pdMS_TO_TICKS(800));   // raggruppa tocchi ravvicinati (es. +/-)
        if (g_dirty.exchange(false)) save();
    }
}

void mark_dirty() {
    g_rev.fetch_add(1);
    g_dirty.store(true);
    if (!g_io) xTaskCreate(io_task, "gomme", 4096, nullptr, 1, &g_io);
    if (g_io) xTaskNotifyGive(g_io);
}

void insert_sorted_locked(const Check& c) {
    Db* d = g_db;
    if (d->count == kMax) {
        std::memmove(&d->e[0], &d->e[1], (kMax - 1) * sizeof(Check));
        --d->count;
    }
    int pos = d->count;
    if (c.epoch) while (pos > 0 && d->e[pos - 1].epoch > c.epoch) --pos;
    std::memmove(&d->e[pos + 1], &d->e[pos], (d->count - pos) * sizeof(Check));
    d->e[pos] = c;
    ++d->count;
}

int slot_of(int idx) { return g_db->count - 1 - idx; }

uint16_t rec_locked(Wheel w) {
    return (w == FL || w == FR) ? g_db->cfg.rec_front_cbar : g_db->cfg.rec_rear_cbar;
}

/// Calcola giorni/km dal controllo c e la scadenza secondo la regola r
void elapsed(const Check& c, const Rule& r, uint32_t now, uint32_t km_now, int& days_since, int& days_left, float& km_since,
             float& km_left, bool& by_days, bool& by_km, bool& due) {
    if (now && c.epoch && now >= c.epoch) days_since = static_cast<int>((now - c.epoch) / 86400);
    km_since = (km_now >= c.disp_km_x10 ? km_now - c.disp_km_x10 : km_now) / 10.0f;
    if (!r.enabled) return;
    by_days = r.every_days > 0 && days_since >= 0;
    by_km = r.every_km > 0;
    if (by_days) { days_left = static_cast<int>(r.every_days) - days_since; if (days_left <= 0) due = true; }
    if (by_km) { km_left = static_cast<float>(r.every_km) - km_since; if (km_left <= 0) due = true; }
}
}  // namespace

void init() {
    std::lock_guard<std::mutex> l(g_mx);
    if (g_db) return;
    g_db = static_cast<Db*>(heap_caps_malloc(sizeof(Db), MALLOC_CAP_SPIRAM));
    if (!g_db) { ESP_LOGE(TAG, "memoria insufficiente"); return; }
    reset_db(g_db);
    bool ok = false;
    if (storage::sd().isMounted()) {
        ok = storage::readFileExact(kFile, g_db, sizeof(Db)) && valid(g_db);
        if (!ok) reset_db(g_db);
        g_on_sd = true;
    }
    if (!ok) {
        nvs_handle_t h;
        if (nvs_open(kNvsNs, NVS_READONLY, &h) == ESP_OK) {
            size_t sz = sizeof(Config);
            Config c;
            if (nvs_get_blob(h, "cfg", &c, &sz) == ESP_OK && sz == sizeof(Config)) g_db->cfg = c;
            sz = kNvsKeep * sizeof(Check);
            if (nvs_get_blob(h, "log", g_db->e, &sz) == ESP_OK && sz % sizeof(Check) == 0)
                g_db->count = static_cast<uint16_t>(sz / sizeof(Check));
            nvs_close(h);
        }
    }
    sanitize(g_db);
    ESP_LOGI(TAG, "%u controlli nel registro (%s)", g_db->count, g_on_sd ? "microSD" : "NVS");
}

const char* wheelName(Wheel w) {
    static const char* const k[] = {"Ant. sx", "Ant. dx", "Post. sx", "Post. dx"};
    return w < kWheels ? k[w] : "-";
}
const char* wheelShort(Wheel w) {
    static const char* const k[] = {"ANT SX", "ANT DX", "POST SX", "POST DX"};
    return w < kWheels ? k[w] : "-";
}
const char* seasonName(Season s) {
    static const char* const k[] = {"Non indicate", "Estive", "Invernali", "4 stagioni"};
    const auto i = static_cast<unsigned>(s);
    return i < sizeof(k) / sizeof(k[0]) ? k[i] : "-";
}
const char* actionName(int b) {
    static const char* const k[] = {"Gonfiate", "Rotazione", "Cambio stagione", "Riparata", "Nuove"};
    return b >= 0 && b < kActions ? k[b] : "-";
}
const char* damageName(int b) {
    static const char* const k[] = {"Tagli o bolle", "Usura irregolare", "Chiodo"};
    return b >= 0 && b < kDamages ? k[b] : "-";
}

void actionsText(uint8_t actions, char* out, int cap) {
    if (cap <= 0) return;
    out[0] = 0;
    for (int b = 0; b < kActions; ++b) {
        if (!(actions & (1u << b))) continue;
        const size_t l = std::strlen(out);
        char name[24];
        std::snprintf(name, sizeof(name), "%s", actionName(b));
        if (l) name[0] = static_cast<char>(name[0] - 'A' + 'a');   // minuscola dopo la prima
        std::snprintf(out + l, cap - l, "%s%s", l ? ", " : "", name);
    }
}

Config config() {
    std::lock_guard<std::mutex> l(g_mx);
    return g_db ? g_db->cfg : defaults();
}

#define TYRE_SET(body)                                              \
    {                                                               \
        std::lock_guard<std::mutex> l(g_mx);                        \
        if (!g_db) return;                                          \
        body;                                                       \
        sanitize(g_db);                                             \
    }                                                               \
    mark_dirty();

void setPressureRule(const Rule& r) { TYRE_SET(g_db->cfg.pressure = r) }
void setTreadRule(const Rule& r) { TYRE_SET(g_db->cfg.tread = r) }
void setRecommended(uint16_t f, uint16_t r) { TYRE_SET(g_db->cfg.rec_front_cbar = f; g_db->cfg.rec_rear_cbar = r) }
void setLowTread(uint8_t s, uint8_t w) { TYRE_SET(g_db->cfg.low_summer_x10 = s; g_db->cfg.low_winter_x10 = w) }
void setSize(const char* txt) { TYRE_SET(std::snprintf(g_db->cfg.size, sizeof(g_db->cfg.size), "%s", txt ? txt : "")) }
void setSeason(Season s, bool remember_mount_now) {
    const uint32_t now = now_epoch(), km = disp_km_x10_now();
    TYRE_SET(g_db->cfg.season = static_cast<uint8_t>(s);
             if (remember_mount_now) { g_db->cfg.mounted_epoch = now; g_db->cfg.mounted_km_x10 = km; })
}
#undef TYRE_SET

std::vector<Check> list() {
    std::vector<Check> v;
    std::lock_guard<std::mutex> l(g_mx);
    if (!g_db) return v;
    v.reserve(g_db->count);
    for (int i = g_db->count - 1; i >= 0; --i) v.push_back(g_db->e[i]);
    return v;
}

void add(const Check& c) {
    {
        std::lock_guard<std::mutex> l(g_mx);
        if (!g_db) return;
        Check x = c;
        x.note[kNoteLen - 1] = 0;
        insert_sorted_locked(x);
        // controllo piu' recente: aggiorna le gomme montate (e, con cambio
        // stagione o gomme nuove, da quando sono montate)
        const bool newest = g_db->e[g_db->count - 1].epoch == x.epoch;
        if (newest && x.season) g_db->cfg.season = x.season;
        if (newest && (x.actions & (ActSeason | ActNew))) {
            g_db->cfg.mounted_epoch = x.epoch;
            g_db->cfg.mounted_km_x10 = x.disp_km_x10;
        }
        sanitize(g_db);
    }
    mark_dirty();
}

void update(int idx, const Check& c) {
    {
        std::lock_guard<std::mutex> l(g_mx);
        if (!g_db || idx < 0 || idx >= g_db->count) return;
        const int s = slot_of(idx);
        std::memmove(&g_db->e[s], &g_db->e[s + 1], (g_db->count - 1 - s) * sizeof(Check));
        --g_db->count;
        Check x = c;
        x.note[kNoteLen - 1] = 0;
        insert_sorted_locked(x);
    }
    mark_dirty();
}

void remove(int idx) {
    {
        std::lock_guard<std::mutex> l(g_mx);
        if (!g_db || idx < 0 || idx >= g_db->count) return;
        const int s = slot_of(idx);
        std::memmove(&g_db->e[s], &g_db->e[s + 1], (g_db->count - 1 - s) * sizeof(Check));
        --g_db->count;
    }
    mark_dirty();
}

void clearAll() {
    { std::lock_guard<std::mutex> l(g_mx); if (!g_db) return; g_db->count = 0; }
    mark_dirty();
}

uint16_t recommendedCbar(Wheel w) {
    std::lock_guard<std::mutex> l(g_mx);
    return g_db && w < kWheels ? rec_locked(w) : 0;
}

Check draft() {
    Check c;
    c.epoch = now_epoch();
    c.disp_km_x10 = disp_km_x10_now();
    c.odo_km = maint::estimatedOdoKm();
    std::lock_guard<std::mutex> l(g_mx);
    if (!g_db) return c;
    c.season = g_db->cfg.season;
    // si parte dalla consigliata; se non c'e', dall'ultima misura; se no 2,20
    const Check* lp = nullptr;
    const Check* lt = nullptr;
    for (int i = g_db->count - 1; i >= 0 && (!lp || !lt); --i) {
        if (!lp && has_pressure(g_db->e[i])) lp = &g_db->e[i];
        if (!lt && has_tread(g_db->e[i])) lt = &g_db->e[i];
    }
    for (int w = 0; w < kWheels; ++w) {
        const uint16_t rec = rec_locked(static_cast<Wheel>(w));
        c.p_cbar[w] = rec ? rec : (lp && lp->p_cbar[w] ? lp->p_cbar[w] : 220);
        c.tread_x10[w] = lt && lt->tread_x10[w] ? lt->tread_x10[w] : 60;
    }
    return c;
}

Due due() {
    Due d;
    const uint32_t now = now_epoch();
    const uint32_t km_now = disp_km_x10_now();
    std::lock_guard<std::mutex> l(g_mx);
    if (!g_db) return d;
    const Config& cfg = g_db->cfg;
    int ip = -1, it = -1;
    if (g_db->count > 0) {
        d.has_last = true;
        d.last = g_db->e[g_db->count - 1];
        d.last_epoch = d.last.epoch;
    }
    // ultimo con pressioni (o gonfiate) e ultimo con battistrada (o gomme cambiate)
    for (int i = g_db->count - 1; i >= 0 && (ip < 0 || it < 0); --i) {
        const Check& c = g_db->e[i];
        if (ip < 0 && (has_pressure(c) || (c.actions & ActInflated))) ip = i;
        if (it < 0 && (has_tread(c) || (c.actions & (ActNew | ActSeason)))) it = i;
    }
    if (ip >= 0) {
        const Check& c = g_db->e[ip];
        d.p_has = true;
        d.last_p = c;
        elapsed(c, cfg.pressure, now, km_now, d.p_days_since, d.p_days_left, d.p_km_since, d.p_km_left, d.p_by_days, d.p_by_km,
                d.p_due);
        // gonfiate a quel controllo: le pressioni scritte sono quelle trovate, poi corrette
        if (!(c.actions & ActInflated)) {
            for (int w = 0; w < kWheels; ++w) {
                const int rec = rec_locked(static_cast<Wheel>(w));
                if (!rec || !c.p_cbar[w]) continue;
                const int def = rec - c.p_cbar[w];
                if (def > d.p_deficit_cbar) { d.p_deficit_cbar = def; d.p_worst = w; }
            }
            if (d.p_deficit_cbar >= kUrgentCbar) d.p_alarm = Alarm::Urgent;
            else if (d.p_deficit_cbar >= kLowCbar) d.p_alarm = Alarm::Low;
        }
    } else {
        d.p_by_days = cfg.pressure.enabled && cfg.pressure.every_days > 0;
        d.p_by_km = cfg.pressure.enabled && cfg.pressure.every_km > 0;
        d.p_due = d.p_by_days || d.p_by_km;   // mai controllata
    }
    if (it >= 0) {
        const Check& c = g_db->e[it];
        d.t_has = true;
        d.last_t = c;
        elapsed(c, cfg.tread, now, km_now, d.t_days_since, d.t_days_left, d.t_km_since, d.t_km_left, d.t_by_days, d.t_by_km, d.t_due);
        uint8_t mn = 0;
        for (int w = 0; w < kWheels; ++w) {
            const uint8_t t = c.tread_x10[w];
            if (t && (!mn || t < mn)) { mn = t; d.t_worst = w; }
        }
        d.t_min_x10 = mn;
        const uint8_t low = cfg.season == static_cast<uint8_t>(Season::Winter) ? cfg.low_winter_x10 : cfg.low_summer_x10;
        if (mn && mn <= kLegalMinX10) d.t_alarm = Alarm::Urgent;
        else if (mn && mn < low) d.t_alarm = Alarm::Low;
    } else {
        d.t_by_days = cfg.tread.enabled && cfg.tread.every_days > 0;
        d.t_by_km = cfg.tread.enabled && cfg.tread.every_km > 0;
        d.t_due = d.t_by_days || d.t_by_km;
    }
    return d;
}

bool anyAlarm() {
    const Due d = due();
    return d.p_alarm != Alarm::None || d.t_alarm != Alarm::None;
}

bool anyDue() {
    const Due d = due();
    return d.p_due || d.t_due;
}

bool popupWanted() {
    if (maint::shownThisBoot()) return false;
    if (anyAlarm()) return true;   // avviso: anche con il popup spento o in pausa
    if (!maint::config().popup || maint::snoozeActive()) return false;
    return anyDue();
}

uint32_t revision() { return g_rev.load(); }
bool onSd() { return g_on_sd; }

}  // namespace abarth::tyre
