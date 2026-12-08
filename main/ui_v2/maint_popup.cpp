#include "ui_v2/maint_popup.h"

#include <cstdio>
#include <string>
#include "lvgl.h"

#include "config/maint_log.h"
#include "config/notify_log.h"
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

void show() {
    if (g_overlay) return;
    maint::markShownThisBoot();
    const int32_t W = LV_HOR_RES, H = LV_VER_RES;
    // sfondo opaco (niente trasparenze: la pagina sotto continua ad aggiornarsi)
    g_overlay = w::box(lv_layer_top(), 0, 0, W, H, kBg);
    lv_obj_add_flag(g_overlay, LV_OBJ_FLAG_CLICKABLE);   // blocca i tocchi sotto
    lv_obj_remove_flag(g_overlay, LV_OBJ_FLAG_GESTURE_BUBBLE);

    const int32_t cw = W - 2 * kMargin;
    const int32_t rows_h = maint::kFluids * kRowH + 2 * 6;
    // livello basso registrato: popup "urgente" con cosa usare per il rabbocco
    int urgent = -1, low = -1;
    for (int i = 0; i < maint::kFluids; ++i) {
        const auto a = maint::due(static_cast<maint::Fluid>(i)).alarm;
        if (a == maint::Alarm::Urgent && urgent < 0) urgent = i;
        if (a == maint::Alarm::Low && low < 0) low = i;
    }
    const int alarm_f = urgent >= 0 ? urgent : low;
    std::string hint_txt;
    if (alarm_f >= 0) {
        const auto af = static_cast<maint::Fluid>(alarm_f);
        hint_txt = std::string(maint::fluidName(af)) + (urgent >= 0 ? " al minimo o sotto" : " appena sopra il minimo") +
                   " all'ultimo controllo. Rabbocca il prima possibile con " + maint::topUpWhat(af) + ".";
    } else {
        hint_txt = "Motore spento e auto in piano: aspetta qualche minuto prima di guardare l'asta dell'olio.";
    }
    lv_point_t hs;
    lv_text_get_size(&hs, hint_txt.c_str(), fontStatus(), 0, 0, cw - 2 * kCardPad, LV_TEXT_FLAG_NONE);
    const int32_t hint_h = hs.y;
    const int32_t card_h = kCardPad + 76 + 22 + rows_h + 22 + hint_h + 22 + kRowH + 16 + 24 + kCardPad;
    lv_obj_t* card = w::box(g_overlay, kMargin, (H - card_h) / 2 - 40, cw, card_h, 0x1A1C22, kRadius);

    int32_t y = kCardPad;
    if (urgent >= 0) {   // bordo rosso: si nota anche da lontano
        lv_obj_set_style_border_width(card, 3, 0);
        lv_obj_set_style_border_color(card, c(kCrit), 0);
    }
    lv_obj_t* t = w::label(card, urgent >= 0 ? "Rabbocco urgente" : low >= 0 ? "Livello basso" : "Controllo liquidi", fontMedium(),
                           urgent >= 0 ? kCrit : low >= 0 ? kWarn : kText);
    lv_obj_set_pos(t, kCardPad, y);
    lv_obj_t* st = w::label(card, alarm_f >= 0 ? "Per la salute del motore e della frenata" : "\xC3\x88 da un po' che non li controlli",
                            fontUnit(), kSecondary);
    lv_obj_set_pos(st, kCardPad, y + 44);
    y += 76 + 22;

    lv_obj_t* list = w::box(card, kCardPad - 8, y, cw - 2 * kCardPad + 16, rows_h, kCard, 20);
    std::string names;
    for (int i = 0; i < maint::kFluids; ++i) {
        const auto f = static_cast<maint::Fluid>(i);
        const int32_t ry = 6 + i * kRowH;
        if (i > 0) w::box(list, 22, ry, cw - 2 * kCardPad + 16 - 44, 1, kTrack);
        uint32_t col = kStaleText;
        const std::string s = status_text(f, col);
        const bool enabled = maint::config().rule[f].enabled;
        const auto dd = maint::due(f);
        const bool due = dd.due || dd.alarm != maint::Alarm::None;
        if (due) { if (!names.empty()) names += ", "; names += maint::fluidName(f); }
        lv_obj_t* dot = w::box(list, 22, ry + (kRowH - 12) / 2, 12, 12, due ? col : (enabled ? kOk : kDotIdle), 6);
        (void)dot;
        lv_obj_t* n = w::label(list, maint::fluidName(f), fontBody(), kText);
        lv_obj_set_pos(n, 48, ry + (kRowH - lv_font_get_line_height(fontBody())) / 2);
        lv_obj_t* v = w::label(list, (enabled || dd.alarm != maint::Alarm::None) ? s.c_str() : "spento", fontUnit(), col);
        lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_width(v, 200);
        lv_obj_set_pos(v, cw - 2 * kCardPad + 16 - 22 - 200, ry + (kRowH - lv_font_get_line_height(fontUnit())) / 2);
    }
    y += rows_h + 22;

    lv_obj_t* hint = w::label(card, hint_txt.c_str(), fontStatus(), alarm_f >= 0 ? kText : kSecondary);
    lv_label_set_long_mode(hint, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(hint, cw - 2 * kCardPad);
    lv_obj_set_pos(hint, kCardPad, y);
    y += hint_h + 22;

    const int32_t gap = 14;
    const int32_t bw1 = (cw - 2 * kCardPad - gap) * 2 / 5;
    const int32_t bw2 = cw - 2 * kCardPad - gap - bw1;
    lv_obj_t* later = button(card, kCardPad, y, bw1, "Pi\xC3\xB9 tardi", kTrack, kText);
    lv_obj_add_event_cb(later, [](lv_event_t*) { maint::snooze(); close(); }, LV_EVENT_CLICKED, nullptr);
    lv_obj_t* go = button(card, kCardPad + bw1 + gap, y, bw2, alarm_f >= 0 ? "Registra rabbocco" : "Registra controllo",
                          urgent >= 0 ? kCrit : accent(), urgent >= 0 ? kText : kBg);
    lv_obj_add_event_cb(go, [](lv_event_t*) {
        close();
        int first = -1;
        for (int i = 0; i < maint::kFluids && first < 0; ++i)
            if (maint::due(static_cast<maint::Fluid>(i)).alarm == maint::Alarm::Urgent) first = i;
        for (int i = 0; i < maint::kFluids && first < 0; ++i) {
            const auto d = maint::due(static_cast<maint::Fluid>(i));
            if (d.due || d.alarm != maint::Alarm::None) first = i;
        }
        if (first < 0) first = 0;
        notify_page::close();
        settings_pages::openMaint(first);
    }, LV_EVENT_CLICKED, nullptr);
    y += kRowH + 16;

    char foot[96];
    const unsigned sh = maint::config().snooze_hours;
    if (alarm_f >= 0) std::snprintf(foot, sizeof(foot), "Torna a ogni accensione finch\xC3\xA8 non registri il rabbocco");
    else if (sh % 24 == 0) std::snprintf(foot, sizeof(foot), "\"Pi\xC3\xB9 tardi\" lo ripropone tra %u %s", sh / 24, sh == 24 ? "giorno" : "giorni");
    else std::snprintf(foot, sizeof(foot), "\"Pi\xC3\xB9 tardi\" lo ripropone tra %u or%s", sh, sh == 1 ? "a" : "e");
    lv_obj_t* fl = w::label(card, foot, fontLabel(), kStaleText);
    lv_obj_set_width(fl, cw - 2 * kCardPad);
    lv_obj_set_style_text_align(fl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(fl, kCardPad, y);

    if (urgent >= 0)
        notify::add(2, "Rabbocco urgente", (std::string(maint::fluidName(static_cast<maint::Fluid>(urgent))) + " al minimo: rabbocca il prima possibile con " +
                                            maint::topUpWhat(static_cast<maint::Fluid>(urgent)) + ".").c_str());
    else if (!names.empty()) notify::add(alarm_f >= 0 ? 1 : 0, "Controllo liquidi", ("Da controllare: " + names + ". Registra il controllo in Impostazioni > Manutenzione.").c_str());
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
    if (!maint::popupWanted()) return;
    show();
}

bool isOpen() { return g_overlay != nullptr; }
void debugShow() { show(); }
void debugClose() { close(); }

}  // namespace abarth::ui_v2::maint_popup
