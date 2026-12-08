#include "config/maint_log.h"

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

#include "config/trip_computer.h"
#include "storage/safe_file.h"
#include "storage/sd_card_manager.h"

namespace abarth::maint {
namespace {
constexpr const char* TAG = "manutenzione";
constexpr uint32_t kMagic = 0x4D4E5431;   // "MNT1"
constexpr uint16_t kVersion = 2;   // 2: livello AtMin, tipo d'olio
constexpr int kNvsKeep = 20;              // senza microSD: ultimi 20 controlli
constexpr const char* kFile = "/sdcard/manutenzione.bin";
constexpr const char* kCsv = "/sdcard/manutenzione.csv";
constexpr const char* kNvsNs = "abarth_mnt";

struct Db {
    uint32_t magic;
    uint16_t version;
    uint16_t count;          ///< voci valide in e[0..count), dalla piu' vecchia
    uint32_t size_check;     ///< sizeof(Check): file di un'altra versione = ignorato
    Config   cfg;
    Check    e[kMax];
};

// Tutto in PSRAM (la RAM interna all'avvio e' al limite): qui solo puntatori
std::mutex g_mx;
Db* g_db = nullptr;
std::atomic<uint32_t> g_rev{1};
std::atomic<bool> g_dirty{false};
std::atomic<bool> g_shown{false};
std::atomic<bool> g_snoozed_boot{false};  // "Piu' tardi" senza orologio: vale fino al riavvio
TaskHandle_t g_io = nullptr;
bool g_on_sd = false;

Config defaults() {
    Config c;
    c.rule[Oil] = Rule{1, 0, 30, 1000, 0};
    c.rule[Coolant] = Rule{1, 0, 30, 0, 0};
    c.rule[Brake] = Rule{1, 0, 90, 0, 0};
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

void sanitize(Db* d) {
    for (int i = 0; i < kFluids; ++i) {
        Rule& r = d->cfg.rule[i];
        r.every_days = std::min<uint16_t>(r.every_days, 730);
        r.every_km = std::min<uint16_t>(r.every_km, 30000);
    }
    if (d->cfg.snooze_hours == 0 || d->cfg.snooze_hours > 168) d->cfg.snooze_hours = 24;
    for (int i = 0; i < d->count; ++i) {
        Check& c = d->e[i];
        c.note[kNoteLen - 1] = 0;
        if (c.fluid >= kFluids) c.fluid = Oil;
        if (c.level >= static_cast<uint8_t>(Level::kCount)) c.level = 0;
        d->cfg.oil_type[sizeof(d->cfg.oil_type) - 1] = 0;
        if (c.result >= static_cast<uint8_t>(Result::kCount)) c.result = 0;
        if (c.color >= static_cast<uint8_t>(Color::kCount)) c.color = 0;
    }
}

uint32_t now_epoch() {
    const time_t t = time(nullptr);
    struct tm lt;
    localtime_r(&t, &lt);
    return lt.tm_year + 1900 >= 2024 ? static_cast<uint32_t>(t) : 0;
}

// --- CSV (Excel italiano: separatore ';', virgola decimale) -----------------
size_t csv_write(const Db* d, char* buf, size_t cap) {
    size_t n = 0;
    auto put = [&](const char* f, auto... a) {
        if (n >= cap) return;
        const int w = std::snprintf(buf + n, cap - n, f, a...);
        if (w > 0) n = std::min(cap, n + static_cast<size_t>(w));
    };
    put("\xEF\xBB\xBF" "Data;Ora;Liquido;Esito;Livello;Aggiunto (ml);Colore;Km cruscotto;Km display;Nota\r\n");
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
        // la nota senza ';' e a capo, che romperebbero le colonne
        char note[kNoteLen];
        std::snprintf(note, sizeof(note), "%s", c.note);
        for (char* p = note; *p; ++p) if (*p == ';' || *p == '\n' || *p == '\r') *p = ',';
        const Result r = static_cast<Result>(c.result);
        put("%s;%s;%s;%s;%s;%u;%s;", dt, tm_, fluidName(static_cast<Fluid>(c.fluid)),
            r == Result::ToppedUp ? "Rabboccato" : r == Result::Ok ? "A livello" : "Non controllato",
            levelName(static_cast<Level>(c.level), static_cast<Fluid>(c.fluid)), r == Result::ToppedUp ? c.added_ml : 0u,
            colorName(static_cast<Color>(c.color)));
        if (c.odo_km) put("%u", static_cast<unsigned>(c.odo_km));
        put(";%u,%u;%s\r\n", static_cast<unsigned>(c.disp_km_x10 / 10), static_cast<unsigned>(c.disp_km_x10 % 10), note);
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
        const size_t cap = 512 + static_cast<size_t>(copy->count) * 200;
        char* csv = static_cast<char*>(heap_caps_malloc(cap, MALLOC_CAP_SPIRAM));
        if (csv) {
            const size_t len = csv_write(copy, csv, cap);
            storage::writeFileAtomic(kCsv, csv, len);
            heap_caps_free(csv);
        }
    }
    g_on_sd = done;
    if (!done) {
        // senza microSD: regole + ultimi controlli in NVS (solo dopo un tocco dell'utente)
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
    // task creato al primo salvataggio, non all'avvio
    if (!g_io) xTaskCreate(io_task, "manutenzione", 4096, nullptr, 1, &g_io);
    if (g_io) xTaskNotifyGive(g_io);
}

void insert_sorted_locked(const Check& c) {
    Db* d = g_db;
    if (d->count == kMax) {   // pieno: si perde la piu' vecchia
        std::memmove(&d->e[0], &d->e[1], (kMax - 1) * sizeof(Check));
        --d->count;
    }
    int pos = d->count;
    // dopo tutte le voci con data <= (le voci senza data restano dove capitano)
    if (c.epoch) while (pos > 0 && d->e[pos - 1].epoch > c.epoch) --pos;
    std::memmove(&d->e[pos + 1], &d->e[pos], (d->count - pos) * sizeof(Check));
    d->e[pos] = c;
    ++d->count;
}

/// indice di list() (dal piu' recente) -> posizione nell'array (dal piu' vecchio)
int slot_of(int idx) { return g_db->count - 1 - idx; }

uint32_t disp_km_x10_now() {
    const double km = trip::realTotalKm();
    return km > 0 ? static_cast<uint32_t>(km * 10.0 + 0.5) : 0;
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
    if (!ok) {   // dalla NVS (senza microSD o file mai salvato)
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

const char* fluidName(Fluid f) {
    switch (f) {
        case Oil: return "Olio motore";
        case Coolant: return "Liquido refrigerante";
        case Brake: return "Liquido freni";
        default: return "-";
    }
}

const char* levelName(Level l, Fluid f) {
    static const char* const oil[] = {"-", "Sotto il MIN", "Al MIN", "1/4", "2/4", "3/4", "Al MAX", "Sopra il MAX"};
    static const char* const tank[] = {"-", "Sotto il MIN", "Al MIN", "Sopra il MIN", "A met\xC3\xA0", "Vicino al MAX", "Al MAX", "Sopra il MAX"};
    const auto i = static_cast<unsigned>(l);
    if (i >= sizeof(oil) / sizeof(oil[0])) return "-";
    return f == Oil ? oil[i] : tank[i];
}

Alarm alarmOf(const Check& c) {
    const auto r = static_cast<Result>(c.result);
    if (r != Result::Ok) return Alarm::None;   // rabboccato (o non controllato): il livello letto e' quello di prima
    const auto l = static_cast<Level>(c.level);
    if (l == Level::BelowMin || l == Level::AtMin) return Alarm::Urgent;
    if (l == Level::Q1) return Alarm::Low;
    return Alarm::None;
}

const char* topUpWhat(Fluid f) {
    static char buf[64];
    switch (f) {
        case Oil: {
            const Config c = config();
            if (c.oil_type[0]) std::snprintf(buf, sizeof(buf), "olio %s", c.oil_type);
            else std::snprintf(buf, sizeof(buf), "l'olio indicato sul libretto");
            return buf;
        }
        case Coolant: return "lo stesso liquido gi\xC3\xA0 presente (non mescolare tipi diversi)";
        case Brake: return "liquido freni del tipo scritto sul tappo (di solito DOT 4)";
        default: return "";
    }
}

const char* colorName(Color c) {
    static const char* const k[] = {"-", "Chiaro", "Ambra", "Scuro", "Nero", "Lattiginoso"};
    const auto i = static_cast<unsigned>(c);
    return i < sizeof(k) / sizeof(k[0]) ? k[i] : "-";
}

bool hasColor(Fluid f) { return f == Oil || f == Brake; }

Config config() {
    std::lock_guard<std::mutex> l(g_mx);
    return g_db ? g_db->cfg : defaults();
}

void setRule(Fluid f, const Rule& r) {
    if (f >= kFluids) return;
    {
        std::lock_guard<std::mutex> l(g_mx);
        if (!g_db) return;
        g_db->cfg.rule[f] = r;
        sanitize(g_db);
    }
    mark_dirty();
}

void setPopup(bool on) {
    { std::lock_guard<std::mutex> l(g_mx); if (!g_db) return; g_db->cfg.popup = on ? 1 : 0; }
    mark_dirty();
}

void setOilType(const char* txt) {
    {
        std::lock_guard<std::mutex> l(g_mx);
        if (!g_db) return;
        std::snprintf(g_db->cfg.oil_type, sizeof(g_db->cfg.oil_type), "%s", txt ? txt : "");
    }
    mark_dirty();
}

void setSnoozeHours(uint8_t h) {
    { std::lock_guard<std::mutex> l(g_mx); if (!g_db) return; g_db->cfg.snooze_hours = std::clamp<uint8_t>(h, 1, 168); }
    mark_dirty();
}

std::vector<Check> list(Fluid f) {
    std::vector<Check> v;
    std::lock_guard<std::mutex> l(g_mx);
    if (!g_db) return v;
    for (int i = g_db->count - 1; i >= 0; --i)
        if (f >= kFluids || g_db->e[i].fluid == f) v.push_back(g_db->e[i]);
    return v;
}

int globalIndex(Fluid f, int n) {
    std::lock_guard<std::mutex> l(g_mx);
    if (!g_db) return -1;
    int seen = 0;
    for (int i = g_db->count - 1; i >= 0; --i) {
        if (f < kFluids && g_db->e[i].fluid != f) continue;
        if (seen++ == n) return g_db->count - 1 - i;
    }
    return -1;
}

void add(const Check& c) {
    {
        std::lock_guard<std::mutex> l(g_mx);
        if (!g_db) return;
        Check x = c;
        x.note[kNoteLen - 1] = 0;
        insert_sorted_locked(x);
    }
    mark_dirty();
}

void update(int idx, const Check& c) {
    {
        std::lock_guard<std::mutex> l(g_mx);
        if (!g_db || idx < 0 || idx >= g_db->count) return;
        const int s = slot_of(idx);
        // tolta e reinserita: la data puo' essere cambiata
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

uint32_t displayKmX10() { return disp_km_x10_now(); }

uint32_t estimatedOdoKm() {
    const uint32_t now = disp_km_x10_now();
    std::lock_guard<std::mutex> l(g_mx);
    if (!g_db) return 0;
    for (int i = g_db->count - 1; i >= 0; --i) {
        const Check& c = g_db->e[i];
        if (!c.odo_km) continue;
        const uint32_t since = now >= c.disp_km_x10 ? (now - c.disp_km_x10) / 10 : 0;   // Totale azzerato: 0
        return c.odo_km + since;
    }
    return 0;
}

Check draft(Fluid f) {
    Check c;
    c.fluid = f;
    c.epoch = now_epoch();
    c.disp_km_x10 = disp_km_x10_now();
    c.odo_km = estimatedOdoKm();
    c.result = static_cast<uint8_t>(Result::Ok);
    return c;
}

Due due(Fluid f) {
    Due d;
    if (f >= kFluids) return d;
    const uint32_t now = now_epoch();
    const uint32_t km_now = disp_km_x10_now();
    Rule r;
    {
        std::lock_guard<std::mutex> l(g_mx);
        if (!g_db) return d;
        r = g_db->cfg.rule[f];
        // ultimo controllo vero (le voci "non controllato" non contano)
        for (int i = g_db->count - 1; i >= 0; --i) {
            const Check& c = g_db->e[i];
            if (c.fluid != f || c.result == static_cast<uint8_t>(Result::NotChecked)) continue;
            d.has_last = true;
            d.last_epoch = c.epoch;
            d.last_level = static_cast<Level>(c.level);
            d.last_color = static_cast<Color>(c.color);
            d.alarm = alarmOf(c);
            if (now && c.epoch && now >= c.epoch) d.days_since = static_cast<int>((now - c.epoch) / 86400);
            // contatore Totale azzerato dopo il controllo: si conta da zero
            d.km_since = (km_now >= c.disp_km_x10 ? km_now - c.disp_km_x10 : km_now) / 10.0f;
            break;
        }
    }
    if (!r.enabled) return d;   // promemoria spento: l'avviso di livello basso resta
    d.by_days = r.every_days > 0;
    d.by_km = r.every_km > 0;
    if (!d.has_last) {   // mai controllato: da controllare subito
        d.due = d.by_days || d.by_km;
        return d;
    }
    if (d.by_days && d.days_since >= 0) {
        d.days_left = static_cast<int>(r.every_days) - d.days_since;
        if (d.days_left <= 0) d.due = true;
    } else {
        d.by_days = false;   // senza orologio non si puo' contare
    }
    if (d.by_km && d.km_since >= 0) {
        d.km_left = static_cast<float>(r.every_km) - d.km_since;
        if (d.km_left <= 0) d.due = true;
    }
    return d;
}

Stats stats(Fluid f) {
    Stats s;
    const uint32_t now = now_epoch();
    std::lock_guard<std::mutex> l(g_mx);
    if (!g_db || f >= kFluids) return s;
    // rabbocchi degli ultimi 12 mesi
    for (int i = 0; i < g_db->count; ++i) {
        const Check& c = g_db->e[i];
        if (c.fluid != f || c.result != static_cast<uint8_t>(Result::ToppedUp)) continue;
        if (now && c.epoch && now - c.epoch > 365u * 86400u) continue;
        s.added_ml_12m += c.added_ml;
        ++s.topups_12m;
    }
    // consumo: ml aggiunti dopo il primo controllo / km fatti tra il primo e l'ultimo
    // (sugli ultimi 12 mesi; si ferma se il contatore Totale e' stato azzerato)
    int last = -1, first = -1;
    for (int i = g_db->count - 1; i >= 0; --i) {
        const Check& c = g_db->e[i];
        if (c.fluid != f || c.result == static_cast<uint8_t>(Result::NotChecked)) continue;
        if (last < 0) { last = i; first = i; continue; }
        if (c.disp_km_x10 > g_db->e[first].disp_km_x10) break;   // azzerato in mezzo
        if (now && c.epoch && now - c.epoch > 365u * 86400u) break;
        first = i;
    }
    if (first >= 0 && last > first) {
        const float km = (g_db->e[last].disp_km_x10 - g_db->e[first].disp_km_x10) / 10.0f;
        uint32_t ml = 0;
        for (int i = first + 1; i <= last; ++i)
            if (g_db->e[i].fluid == f && g_db->e[i].result == static_cast<uint8_t>(Result::ToppedUp)) ml += g_db->e[i].added_ml;
        if (km >= 500) s.l_per_1000km = ml / 1000.0f / km * 1000.0f;
    }
    return s;
}

bool popupWanted() {
    if (g_shown.load()) return false;
    // livello basso non rabboccato: sempre, anche con l'avviso spento o in pausa
    for (int f = 0; f < kFluids; ++f) if (due(static_cast<Fluid>(f)).alarm != Alarm::None) return true;
    if (g_snoozed_boot.load()) return false;
    Config c = config();
    if (!c.popup) return false;
    const uint32_t now = now_epoch();
    if (now && c.snooze_until && now < c.snooze_until) return false;
    for (int f = 0; f < kFluids; ++f) if (due(static_cast<Fluid>(f)).due) return true;
    return false;
}

void snooze() {
    const uint32_t now = now_epoch();
    g_shown.store(true);
    if (!now) { g_snoozed_boot.store(true); return; }   // senza orologio: fino al riavvio
    {
        std::lock_guard<std::mutex> l(g_mx);
        if (!g_db) return;
        g_db->cfg.snooze_until = now + g_db->cfg.snooze_hours * 3600u;
    }
    mark_dirty();
}

void markShownThisBoot() { g_shown.store(true); }
bool shownThisBoot() { return g_shown.load(); }
bool snoozeActive() {
    if (g_snoozed_boot.load()) return true;
    const uint32_t now = now_epoch();
    const Config c = config();
    return now && c.snooze_until && now < c.snooze_until;
}
uint32_t revision() { return g_rev.load(); }
bool onSd() { return g_on_sd; }

}  // namespace abarth::maint
