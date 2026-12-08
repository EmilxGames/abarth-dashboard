#include "ui_v2/maint_popup.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include "lvgl.h"

#include "config/maint_log.h"
#include "config/notify_log.h"
#include "config/tyre_log.h"
#include "data/data_store.h"
#include "ui_v2/notify_page.h"
#include "ui_v2/page_personale.h"
#include "ui_v2/settings_pages.h"
#include "ui_v2/sp_kit.h"
#include "ui_v2/theme.h"
#include "ui_v2/widgets.h"

namespace abarth::ui_v2::maint_popup {
namespace {
using namespace theme;

constexpr int64_t kBootGraceMs = 15000;   ///< dopo l'avvio si aspetta che tutto sia pronto
constexpr int64_t kStillMs = 5000;        ///< fermo da almeno 5 s
constexpr float kStillKmh = 2.0f, kMovingKmh = 6.0f;

lv_obj_t* g_overlay = nullptr;
int64_t g_still_since = -1;

/// -1 = in marcia, 0 = non si sa, 1 = fermo (velocita' bassa o motore spento/non collegato)
int still_state(int64_t now) {
    auto& ds = data::store();
    const auto sp = ds.get(data::Metric::Speed);
    if (sp.fresh(3000, now)) return sp.value <= kStillKmh ? 1 : (sp.value >= kMovingKmh ? -1 : 0);
    // nessuna velocita': se non arrivano nemmeno i giri l'auto e' spenta o non collegata
    const auto rpm = ds.get(data::Metric::Rpm);
    return rpm.fresh(3000, now) ? 0 : 1;
}

void close() {
    if (g_overlay) { lv_obj_delete_async(g_overlay); g_overlay = nullptr; }
}

std::string status_text(maint::Fluid f, uint32_t& color) {
    const auto d = maint::due(f);
    if (d.alarm == maint::Alarm::Urgent) { color = kCrit; return "al MINIMO"; }
    if (d.alarm == maint::Alarm::Low) { color = kWarn; return "livello basso"; }
    color = d.due ? kWarn : kStaleText;
    if (!d.has_last) return "mai registrato";
    if (d.due) {
        if (d.by_days && d.days_left <= 0 && d.days_since >= 0) {
            char b[48];
            if (d.by_km && d.km_since >= 0) std::snprintf(b, sizeof(b), "%d giorni \xC2\xB7 %.0f km", d.days_since, d.km_since);
            else std::snprintf(b, sizeof(b), "%d giorni fa", d.days_since);
            return b;
        }
        char b[32];
        std::snprintf(b, sizeof(b), "%.0f km fa", d.km_since);
        return b;
    }
    char b[32];
    if (d.by_days) std::snprintf(b, sizeof(b), "tra %d giorni", d.days_left);
    else std::snprintf(b, sizeof(b), "tra %.0f km", d.km_left);
    return b;
}

lv_obj_t* button(lv_obj_t* parent, int32_t x, int32_t y, int32_t wdt, const char* txt, uint32_t bg, uint32_t fg) {
    lv_obj_t* b = w::box(parent, x, y, wdt, kRowH, bg, 18);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_style_bg_color(b, c(kCardPress), LV_STATE_PRESSED);
    lv_obj_t* l = w::label(b, txt, fontBody(), fg);
    lv_obj_center(l);
    return b;
}

/// Riga di stato delle gomme (testo e colore), come status_text dei liquidi
std::string tyre_text(bool pressure, uint32_t& color) {
    const auto d = tyre::due();
    char b[48];
    if (pressure) {
        if (d.p_alarm != tyre::Alarm::None) {
            color = d.p_alarm == tyre::Alarm::Urgent ? kCrit : kWarn;
            std::snprintf(b, sizeof(b), "%s %s", tyre::wheelName(static_cast<tyre::Wheel>(d.p_worst)),
                          d.p_alarm == tyre::Alarm::Urgent ? "molto bassa" : "bassa");
            return b;
        }
        color = d.p_due ? kWarn : kStaleText;
        if (!tyre::config().pressure.enabled) return "spento";
        if (!d.p_has) return "mai registrata";
        if (d.p_due) {
            if (d.p_by_days && d.p_days_left <= 0 && d.p_days_since >= 0) std::snprintf(b, sizeof(b), "%d giorni fa", d.p_days_since);
            else std::snprintf(b, sizeof(b), "%.0f km fa", d.p_km_since);
            return b;
        }
        if (d.p_by_days) std::snprintf(b, sizeof(b), "tra %d giorni", d.p_days_left);
        else std::snprintf(b, sizeof(b), "tra %.0f km", d.p_km_left);
        return b;
    }
    if (d.t_alarm != tyre::Alarm::None) {
        color = d.t_alarm == tyre::Alarm::Urgent ? kCrit : kWarn;
        std::snprintf(b, sizeof(b), "%s%u,%u mm", d.t_alarm == tyre::Alarm::Urgent ? "al limite: " : "basso: ", d.t_min_x10 / 10u, d.t_min_x10 % 10u);
        return b;
    }
    color = d.t_due ? kWarn : kStaleText;
    if (!tyre::config().tread.enabled) return "spento";
    if (!d.t_has) return "mai registrato";
    if (d.t_due) {
        if (d.t_by_days && d.t_days_left <= 0 && d.t_days_since >= 0) std::snprintf(b, sizeof(b), "%d giorni fa", d.t_days_since);
        else std::snprintf(b, sizeof(b), "%.0f km fa", d.t_km_since);
        return b;
    }
    if (d.t_by_days && (!d.t_by_km || d.t_days_left * 50.0f < d.t_km_left)) std::snprintf(b, sizeof(b), "tra %d giorni", d.t_days_left);
    else std::snprintf(b, sizeof(b), "tra %.0f km", d.t_km_left);
    return b;
}

std::string bar1(uint16_t cb) {
    char b[12];
    if (!cb) return "-";
    if (cb % 10 == 0) std::snprintf(b, sizeof(b), "%u,%u", cb / 100u, cb / 10u % 10u);
    else std::snprintf(b, sizeof(b), "%u,%02u", cb / 100u, cb % 100u);
    return b;
}

void show() {
    if (g_overlay) return;
    maint::markShownThisBoot();
    const int32_t W = LV_HOR_RES, H = LV_VER_RES;
    // sfondo opaco (niente trasparenze: la pagina sotto continua ad aggiornarsi)
    g_overlay = w::box(lv_layer_top(), 0, 0, W, H, kBg);
    lv_obj_add_flag(g_overlay, LV_OBJ_FLAG_CLICKABLE);   // blocca i tocchi sotto
    lv_obj_remove_flag(g_overlay, LV_OBJ_FLAG_GESTURE_BUBBLE);

    const int32_t cw = W - 2 * kMargin;
    constexpr int kRows = maint::kFluids + 2;   // liquidi + gomme (pressione, battistrada)
    const int32_t rows_h = kRows * kRowH + 2 * 6;
    // livello basso registrato: popup "urgente" con cosa usare per il rabbocco
    int urgent = -1, low = -1;
    bool fluids_due = false;
    for (int i = 0; i < maint::kFluids; ++i) {
        const auto dd = maint::due(static_cast<maint::Fluid>(i));
        if (dd.alarm == maint::Alarm::Urgent && urgent < 0) urgent = i;
        if (dd.alarm == maint::Alarm::Low && low < 0) low = i;
        if (dd.due) fluids_due = true;
    }
    const int alarm_f = urgent >= 0 ? urgent : low;
    const auto td = tyre::due();
    const bool t_urgent = td.p_alarm == tyre::Alarm::Urgent || td.t_alarm == tyre::Alarm::Urgent;
    const bool t_alarm = t_urgent || td.p_alarm != tyre::Alarm::None || td.t_alarm != tyre::Alarm::None;
    const bool t_due = td.p_due || td.t_due;
    const bool show_tyres = t_alarm || t_due;
    const bool red = urgent >= 0 || t_urgent;

    std::string title, sub, hint_txt;
    uint32_t title_col = kText;
    if (alarm_f >= 0) {
        const auto af = static_cast<maint::Fluid>(alarm_f);
        title = urgent >= 0 ? "Rabbocco urgente" : "Livello basso";
        title_col = urgent >= 0 ? kCrit : kWarn;
        sub = "Per la salute del motore e della frenata";
        hint_txt = std::string(maint::fluidName(af)) + (urgent >= 0 ? " al minimo o sotto" : " appena sopra il minimo") +
                   " all'ultimo controllo. Rabbocca il prima possibile con " + maint::topUpWhat(af) + ".";
    } else if (t_alarm) {
        title = t_urgent ? "Gomme: intervento urgente" : "Gomme da sistemare";
        title_col = t_urgent ? kCrit : kWarn;
        sub = "Per la tenuta di strada e la frenata";
        if (td.t_alarm == tyre::Alarm::Urgent) hint_txt = "Battistrada al minimo di legge (1,6 mm): le gomme vanno cambiate.";
        else if (td.p_alarm != tyre::Alarm::None)
            hint_txt = std::string(tyre::wheelName(static_cast<tyre::Wheel>(td.p_worst))) + " sotto la pressione consigliata all'ultimo controllo: "
                       "gonfiala e registra il controllo.";
        else hint_txt = "Battistrada basso: comincia a pensare al cambio gomme.";
    } else if (show_tyres && !fluids_due) {
        title = "Controllo gomme";
        sub = "\xC3\x88 da un po' che non le controlli";
        hint_txt = "Misura a gomme fredde (ferma da almeno 2 ore o dopo pochi km): a caldo la pressione sembra pi\xC3\xB9 alta.";
    } else {
        title = show_tyres ? "Controlli di manutenzione" : "Controllo liquidi";
        sub = "\xC3\x88 da un po' che non li controlli";
        hint_txt = "Motore spento e auto in piano: aspetta qualche minuto prima di guardare l'asta dell'olio.";
    }

    lv_point_t hs;
    lv_text_get_size(&hs, hint_txt.c_str(), fontStatus(), 0, 0, cw - 2 * kCardPad, LV_TEXT_FLAG_NONE);
    const int32_t hint_h = hs.y;
    // ruote dell'ultimo controllo gomme (solo se le gomme sono nel popup)
    const bool grid = show_tyres && td.p_has;
    constexpr int32_t kGridH = 88;
    const int32_t card_h = kCardPad + 76 + 22 + rows_h + 22 + (grid ? kGridH + 22 : 0) + hint_h + 22 + kRowH + 16 + 24 + kCardPad;
    lv_obj_t* card = w::box(g_overlay, kMargin, std::max<int32_t>(16, (H - card_h) / 2 - 40), cw, card_h, 0x1A1C22, kRadius);

    int32_t y = kCardPad;
    if (red) {   // bordo rosso: si nota anche da lontano
        lv_obj_set_style_border_width(card, 3, 0);
        lv_obj_set_style_border_color(card, c(kCrit), 0);
    }
    lv_obj_t* t = w::label(card, title.c_str(), fontMedium(), title_col);
    lv_obj_set_pos(t, kCardPad, y);
    lv_obj_t* st = w::label(card, sub.c_str(), fontUnit(), kSecondary);
    lv_obj_set_pos(st, kCardPad, y + 44);
    y += 76 + 22;

    const int32_t lw = cw - 2 * kCardPad + 16;
    lv_obj_t* list = w::box(card, kCardPad - 8, y, lw, rows_h, kCard, 20);
    std::string names;
    for (int i = 0; i < kRows; ++i) {
        const int32_t ry = 6 + i * kRowH;
        if (i > 0) w::box(list, 22, ry, lw - 44, 1, kTrack);
        uint32_t col = kStaleText;
        std::string s, name;
        bool due = false, enabled = true;
        if (i < maint::kFluids) {
            const auto f = static_cast<maint::Fluid>(i);
            s = status_text(f, col);
            name = maint::fluidName(f);
            enabled = maint::config().rule[f].enabled;
            const auto dd = maint::due(f);
            due = dd.due || dd.alarm != maint::Alarm::None;
            if (!enabled && dd.alarm == maint::Alarm::None) s = "spento";
        } else {
            const bool pr = i == maint::kFluids;
            s = tyre_text(pr, col);
            name = pr ? "Gomme \xC2\xB7 pressione" : "Gomme \xC2\xB7 battistrada";
            enabled = pr ? tyre::config().pressure.enabled : tyre::config().tread.enabled;
            due = pr ? (td.p_due || td.p_alarm != tyre::Alarm::None) : (td.t_due || td.t_alarm != tyre::Alarm::None);
        }
        if (due) { if (!names.empty()) names += ", "; names += i < maint::kFluids ? name : (i == maint::kFluids ? "pressione gomme" : "battistrada"); }
        w::box(list, 22, ry + (kRowH - 12) / 2, 12, 12, due ? col : (enabled ? kOk : kDotIdle), 6);
        lv_obj_t* n = w::label(list, name.c_str(), fontBody(), kText);
        lv_obj_set_pos(n, 48, ry + (kRowH - lv_font_get_line_height(fontBody())) / 2);
        lv_obj_t* v = w::label(list, s.c_str(), fontUnit(), col);
        lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_width(v, 200);
        lv_obj_set_pos(v, lw - 22 - 200, ry + (kRowH - lv_font_get_line_height(fontUnit())) / 2);
    }
    y += rows_h + 22;

    if (grid) {   // ANT SX 2,3 | ANT DX ... come nella pagina Gomme
        const int32_t gap = 10, bw = (cw - 2 * kCardPad - 3 * gap) / 4;
        const bool inflated = td.last_p.actions & tyre::ActInflated;
        for (int i = 0; i < tyre::kWheels; ++i) {
            lv_obj_t* b = w::box(card, kCardPad + i * (bw + gap), y, bw, kGridH, kTrack, 14);
            const uint16_t p = td.last_p.p_cbar[i];
            const uint16_t rec = tyre::recommendedCbar(static_cast<tyre::Wheel>(i));
            const int def = rec && p && !inflated ? rec - p : 0;
            const uint32_t pc = def >= tyre::kUrgentCbar ? kCrit : def >= tyre::kLowCbar ? kWarn : kText;
            if (pc != kText) { lv_obj_set_style_border_width(b, 2, 0); lv_obj_set_style_border_color(b, c(pc), 0); }
            lv_obj_t* n = w::label(b, tyre::wheelShort(static_cast<tyre::Wheel>(i)), fontLabel(), kStaleText);
            lv_obj_align(n, LV_ALIGN_TOP_MID, 0, 10);
            lv_obj_t* pv = w::label(b, (bar1(p) + " bar").c_str(), fontUnit(), pc);
            lv_obj_align(pv, LV_ALIGN_BOTTOM_MID, 0, -12);
        }
        y += kGridH + 22;
    }

    lv_obj_t* hint = w::label(card, hint_txt.c_str(), fontStatus(), (alarm_f >= 0 || t_alarm) ? kText : kSecondary);
    lv_label_set_long_mode(hint, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(hint, cw - 2 * kCardPad);
    lv_obj_set_pos(hint, kCardPad, y);
    y += hint_h + 22;

    const int32_t gap = 14;
    const int32_t bw1 = (cw - 2 * kCardPad - gap) * 2 / 5;
    const int32_t bw2 = cw - 2 * kCardPad - gap - bw1;
    lv_obj_t* later = button(card, kCardPad, y, bw1, "Pi\xC3\xB9 tardi", kTrack, kText);
    lv_obj_add_event_cb(later, [](lv_event_t*) { maint::snooze(); close(); }, LV_EVENT_CLICKED, nullptr);
    const char* go_txt = alarm_f >= 0 ? "Registra rabbocco" : "Registra controllo";
    lv_obj_t* go = button(card, kCardPad + bw1 + gap, y, bw2, go_txt, red ? kCrit : accent(), red ? kText : kBg);
    lv_obj_add_event_cb(go, [](lv_event_t*) {
        close();
        notify_page::close();
        int first = -1;
        for (int i = 0; i < maint::kFluids && first < 0; ++i)
            if (maint::due(static_cast<maint::Fluid>(i)).alarm == maint::Alarm::Urgent) first = i;
        if (first >= 0) { settings_pages::openMaint(first); return; }
        const auto d2 = tyre::due();
        const bool tyres = d2.p_due || d2.t_due || d2.p_alarm != tyre::Alarm::None || d2.t_alarm != tyre::Alarm::None;
        int fl = 0;
        for (int i = 0; i < maint::kFluids; ++i) {
            const auto d = maint::due(static_cast<maint::Fluid>(i));
            if (d.due || d.alarm != maint::Alarm::None) { if (first < 0) first = i; ++fl; }
        }
        if (tyres && first < 0) settings_pages::openTyres(true);   // solo gomme: dritto alla scheda
        else if (tyres) settings_pages::openMaint(-1);             // liquidi e gomme: la pagina con tutto
        else settings_pages::openMaint(first < 0 ? 0 : first);
    }, LV_EVENT_CLICKED, nullptr);
    y += kRowH + 16;

    char foot[96];
    const unsigned sh = maint::config().snooze_hours;
    if (alarm_f >= 0 || t_alarm) std::snprintf(foot, sizeof(foot), "Torna a ogni accensione finch\xC3\xA8 non registri %s", alarm_f >= 0 ? "il rabbocco" : "un nuovo controllo");
    else if (sh % 24 == 0) std::snprintf(foot, sizeof(foot), "\"Pi\xC3\xB9 tardi\" lo ripropone tra %u %s", sh / 24, sh == 24 ? "giorno" : "giorni");
    else std::snprintf(foot, sizeof(foot), "\"Pi\xC3\xB9 tardi\" lo ripropone tra %u or%s", sh, sh == 1 ? "a" : "e");
    lv_obj_t* fl = w::label(card, foot, fontLabel(), kStaleText);
    lv_obj_set_width(fl, cw - 2 * kCardPad);
    lv_obj_set_style_text_align(fl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(fl, kCardPad, y);

    if (urgent >= 0)
        notify::add(2, "Rabbocco urgente", (std::string(maint::fluidName(static_cast<maint::Fluid>(urgent))) + " al minimo: rabbocca il prima possibile con " +
                                            maint::topUpWhat(static_cast<maint::Fluid>(urgent)) + ".").c_str());
    else if (t_urgent)
        notify::add(2, "Gomme: intervento urgente", hint_txt.c_str());
    else if (!names.empty())
        notify::add((alarm_f >= 0 || t_alarm) ? 1 : 0, show_tyres && !fluids_due && alarm_f < 0 ? "Controllo gomme" : "Controlli di manutenzione",
                    ("Da controllare: " + names + ". Registra il controllo in Impostazioni > Manutenzione.").c_str());
}
}  // namespace

void tick(int64_t now_ms) {
    const int st = still_state(now_ms);
    if (g_overlay) {
        if (st < 0) close();   // si e' partiti: il popup sparisce (torna alla prossima accensione)
        return;
    }
    if (st == 1) { if (g_still_since < 0) g_still_since = now_ms; }
    else g_still_since = -1;
    if (now_ms < kBootGraceMs || g_still_since < 0 || now_ms - g_still_since < kStillMs) return;
    if (personale::editing() || sp::dialogOpen()) return;
    if (!maint::popupWanted() && !tyre::popupWanted()) return;
    show();
}

bool isOpen() { return g_overlay != nullptr; }
void debugShow() { show(); }
void debugClose() { close(); }

}  // namespace abarth::ui_v2::maint_popup
