// Pagina CONSUMI (design "Schede"): consumo istantaneo grande con le medie di
// Viaggio e Totale, serbatoio con litri, autonomia e due righe di "guida a
// risparmio", Parziale e Dal pieno.
// Si aggiorna 4 volte al secondo e ridisegna solo i testi che cambiano.
// Un tocco su una scheda apre Impostazioni > Consumi e rifornimenti.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include "lvgl.h"
#include "config/trip_computer.h"
#include "ui_v2/data_fmt.h"
#include "ui_v2/page_consumi.h"
#include "ui_v2/settings_pages.h"
#include "ui_v2/theme.h"
#include "ui_v2/widgets.h"

namespace abarth::ui_v2::consumi {

namespace {
using namespace theme;

int32_t g_cw = 0;
// scheda principale
lv_obj_t* g_int = nullptr;       ///< parte intera (font grande)
lv_obj_t* g_dec = nullptr;       ///< ".4"
lv_obj_t* g_unit = nullptr;      ///< L/100 KM o L/H
lv_obj_t* g_journey = nullptr;
lv_obj_t* g_total = nullptr;
uint32_t  g_int_col = 0, g_journey_col = 0, g_total_col = 0;
int32_t   g_int_x = 0, g_int_y = 0;
// serbatoio
lv_obj_t* g_tank_title = nullptr;
lv_obj_t* g_liters = nullptr;
lv_obj_t* g_liters_unit = nullptr;
lv_obj_t* g_range = nullptr;
lv_obj_t* g_range_unit = nullptr;
uint32_t  g_liters_col = 0, g_range_col = 0;
int32_t   g_tank_vy = 0;
w::PillBar g_level_bar;
lv_obj_t* g_eco1 = nullptr;      ///< consiglio (o eco score)
lv_obj_t* g_eco2 = nullptr;      ///< autonomia a questo ritmo / velocita' ideale (o risparmio del mese)
uint32_t  g_eco1_col = 0;
// Parziale / Dal pieno
struct Small {
    lv_obj_t* value = nullptr;
    lv_obj_t* line1 = nullptr;
    lv_obj_t* line2 = nullptr;
    uint32_t  col = 0;
};
Small g_trip, g_refuel;

/// Scheda toccabile: apre le Impostazioni dei consumi (contatore se >= 0)
void make_tappable(lv_obj_t* card, int counter) {
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(card, c(kCardPress), LV_STATE_PRESSED);
    lv_obj_add_event_cb(card, [](lv_event_t* e) {
        settings_pages::openFuel(static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e))));
    }, LV_EVENT_CLICKED, reinterpret_cast<void*>(static_cast<intptr_t>(counter)));
}

/// y di un'etichetta piccola allineata alla base di un testo con font `big` in y
int32_t base_align(int32_t y_big, const lv_font_t* big, const lv_font_t* small) {
    const int32_t base = y_big + lv_font_get_line_height(big) - big->base_line;
    return base - (lv_font_get_line_height(small) - small->base_line);
}

Small make_small(lv_obj_t* p, int32_t x, int32_t y, int32_t wdt, int32_t hgt, const char* title, int counter) {
    Small s;
    lv_obj_t* card = w::card(p, x, y, wdt, hgt);
    make_tappable(card, counter);
    lv_obj_t* t = w::label(card, title, fontLabel(), kDim, true);
    lv_obj_set_pos(t, kCardPad, kCardPad);
    lv_obj_t* u = w::label(card, "L/100", fontLabel(), kDim, true);
    lv_obj_align(u, LV_ALIGN_TOP_RIGHT, -kCardPad, kCardPad);
    s.value = w::label(card, fmt::kNoData, fontValue(), kDim);
    lv_obj_set_pos(s.value, kCardPad, kCardPad + 44);
    s.col = kDim;
    const int32_t lh = lv_font_get_line_height(fontUnit());
    s.line2 = w::label(card, "", fontUnit(), kSecondary);
    lv_obj_set_pos(s.line2, kCardPad, hgt - kCardPad - lh);
    s.line1 = w::label(card, "", fontUnit(), kSecondary);
    lv_obj_set_pos(s.line1, kCardPad, hgt - kCardPad - 2 * lh - 6);
    return s;
}

std::string drive_time(uint32_t s) {
    char b[24];
    if (s >= 3600) std::snprintf(b, sizeof(b), "%uh %02um", static_cast<unsigned>(s / 3600), static_cast<unsigned>(s / 60 % 60));
    else std::snprintf(b, sizeof(b), "%u min", static_cast<unsigned>(s / 60));
    return b;
}

void set_small(Small& s, const trip::CounterView& c, float price) {
    char b[48];
    const bool ok = c.l100 >= 0;
    if (ok) std::snprintf(b, sizeof(b), "%.1f", std::min(99.9f, c.l100));
    w::setText(s.value, ok ? b : fmt::kNoData);
    w::setColor(s.value, ok ? kText : kDim, s.col);
    std::snprintf(b, sizeof(b), "%.0f km \xC2\xB7 %.1f L", c.km, c.liters);
    w::setText(s.line1, b);
    if (c.eur > 0.005f || price > 0) std::snprintf(b, sizeof(b), "%.2f \xE2\x82\xAC \xC2\xB7 %s", c.eur, drive_time(c.drive_s).c_str());
    else std::snprintf(b, sizeof(b), "%s", drive_time(c.drive_s).c_str());
    w::setText(s.line2, b);
}

void set_avg(lv_obj_t* l, float v, uint32_t& col) {
    char b[16];
    if (v >= 0) std::snprintf(b, sizeof(b), "%.1f", std::min(99.9f, v));
    w::setText(l, v >= 0 ? b : fmt::kNoData);
    w::setColor(l, v >= 0 ? kText : kDim, col);
}
lv_obj_t* eco_line(lv_obj_t* card, int32_t y, uint32_t col) {
    lv_obj_t* l = w::label(card, "", fontUnit(), col);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_size(l, g_cw - 2 * kCardPad, lv_font_get_line_height(fontUnit()));
    lv_obj_set_pos(l, kCardPad, y);
    return l;
}

/// Le due righe di guida a risparmio. In andatura stabile: quanto si
/// risparmia (o si spreca) mantenendo il ritmo e l'autonomia a quel ritmo,
/// alternata alla velocita' ideale. Altrimenti eco score e risparmio del mese.
void set_eco(const trip::Snapshot& s, int64_t now_ms) {
    const auto& e = s.eco;
    const auto& a = e.advice;
    char b1[96], b2[96];
    uint32_t col = kSecondary;
    if (e.steady && a.ok) {
        // arrotondati per non far ballare il testo
        const float sl = std::round(a.save_l * 10.0f) / 10.0f;
        const float km = std::round(a.save_km / 5.0f) * 5.0f;
        const float hz = std::round(a.horizon_km);
        if (sl >= 0.1f) {
            col = kOk;
            std::snprintf(b1, sizeof(b1), "Cos\xC3\xAC in %.0f km risparmi %.1f L: +%.0f km", hz, sl, km);
        } else if (sl <= -0.1f) {
            col = kWarn;
            std::snprintf(b1, sizeof(b1), "In %.0f km consumi %.1f L in pi\xC3\xB9: %.0f km", hz, -sl, km);
        } else {
            std::snprintf(b1, sizeof(b1), "Ritmo in linea con la tua media");
        }
        // seconda riga: ogni 5 s alterna autonomia al ritmo e velocita' ideale
        const bool show_tip = e.tip.ok && (now_ms / 5000) % 2 == 1;
        if (show_tip)
            std::snprintf(b2, sizeof(b2), "A %d invece di %d: -%.1f L/100 km", e.tip.to_kmh, e.tip.from_kmh, e.tip.save_l100);
        else if (a.range_pace >= 0)
            std::snprintf(b2, sizeof(b2), "A questo ritmo: autonomia %.0f km", std::round(a.range_pace / 5.0f) * 5.0f);
        else
            std::snprintf(b2, sizeof(b2), "Ritmo %.1f L/100, la tua media %.1f", a.pace_l100, a.ref_l100);
    } else {
        if (e.score >= 0 && e.best >= 0) std::snprintf(b1, sizeof(b1), "Eco score viaggio %d \xC2\xB7 record %d", e.score, e.best);
        else if (e.score >= 0) std::snprintf(b1, sizeof(b1), "Eco score viaggio %d", e.score);
        else if (e.ref_l100 > 0) std::snprintf(b1, sizeof(b1), "Eco score dopo 3 km di viaggio");
        else std::snprintf(b1, sizeof(b1), "Consigli di risparmio dopo 100 km");
        if (e.score >= 0 && e.score >= 80) col = kOk;
        const float m = e.saved_l[1];
        if (e.ref_l100 <= 0) std::snprintf(b2, sizeof(b2), "Serve una media di riferimento");
        else if (m >= 0.05f && e.saved_eur[1] >= 0.01f)
            std::snprintf(b2, sizeof(b2), "Questo mese risparmiati %.1f L (%.2f \xE2\x82\xAC)", m, e.saved_eur[1]);
        else if (m >= 0.05f) std::snprintf(b2, sizeof(b2), "Questo mese risparmiati %.1f L", m);
        else if (m <= -0.05f) std::snprintf(b2, sizeof(b2), "Questo mese %.1f L sopra la tua media", -m);
        else std::snprintf(b2, sizeof(b2), "Questo mese in linea con la tua media");
    }
    w::setText(g_eco1, b1);
    w::setColor(g_eco1, col, g_eco1_col);
    w::setText(g_eco2, b2);
}

/// valore autonomia + unita' allineati a destra
void layout_range(const char* rt) {
    const int32_t uw = w::textWidth("KM", fontUnit());
    const int32_t vw = w::textWidth(rt, fontValue());
    const int32_t ux = g_cw - kCardPad - uw;
    lv_obj_set_pos(g_range_unit, ux, base_align(g_tank_vy, fontValue(), fontUnit()));
    lv_obj_set_pos(g_range, ux - 8 - vw, g_tank_vy);
}
}  // namespace

void build(lv_obj_t* p, int32_t W, int32_t /*H*/, int32_t y0) {
    const int32_t cw = W - 2 * kMargin;
    g_cw = cw;
    const int32_t hero_h = 330, tank_h = 290;
    const int32_t small_h = kCardsBot - kCardsTop - hero_h - tank_h - 2 * kGap;
    int32_t y = kCardsTop - y0;

    // --- Consumo istantaneo + medie Viaggio / Totale
    lv_obj_t* hero = w::card(p, kMargin, y, cw, hero_h);
    make_tappable(hero, trip::Journey);
    lv_obj_t* l = w::label(hero, "ISTANTANEO", fontLabel(), kDim, true);
    lv_obj_set_pos(l, kCardPad, kCardPad);
    g_unit = w::label(hero, "L/100 KM", fontLabel(), kDim, true);
    lv_obj_align(g_unit, LV_ALIGN_TOP_RIGHT, -kCardPad, kCardPad);
    g_int_x = kCardPad - 4;
    g_int_y = kCardPad + 44;
    g_int = w::label(hero, fmt::kNoData, fontHero(), kDim);
    lv_obj_set_pos(g_int, g_int_x, g_int_y);
    g_int_col = kDim;
    g_dec = w::label(hero, "", fontValue(), kText);
    lv_obj_set_pos(g_dec, g_int_x, base_align(g_int_y, fontHero(), fontValue()));

    const int32_t row_y = hero_h - kCardPad - lv_font_get_line_height(fontMedium());
    const int32_t lab_y = row_y + (lv_font_get_line_height(fontMedium()) - lv_font_get_line_height(fontLabel())) / 2;
    const int32_t half = cw / 2;
    l = w::label(hero, "VIAGGIO", fontLabel(), kDim, true);
    lv_obj_set_pos(l, kCardPad, lab_y);
    g_journey = w::label(hero, fmt::kNoData, fontMedium(), kDim);
    lv_obj_set_style_text_align(g_journey, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_width(g_journey, 110);
    lv_obj_set_pos(g_journey, half - 18 - 110, row_y);
    g_journey_col = kDim;
    w::box(hero, half - 1, row_y + 4, 2, lv_font_get_line_height(fontMedium()) - 8, kTrack);
    l = w::label(hero, "TOTALE", fontLabel(), kDim, true);
    lv_obj_set_pos(l, half + 18, lab_y);
    g_total = w::label(hero, fmt::kNoData, fontMedium(), kDim);
    lv_obj_set_style_text_align(g_total, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_width(g_total, 110);
    lv_obj_set_pos(g_total, cw - kCardPad - 110, row_y);
    g_total_col = kDim;
    y += hero_h + kGap;

    // --- Serbatoio: litri, autonomia, livello
    lv_obj_t* tank = w::card(p, kMargin, y, cw, tank_h);
    make_tappable(tank, settings_pages::kOpenEco);
    g_tank_title = w::label(tank, "SERBATOIO", fontLabel(), kDim, true);
    lv_obj_set_pos(g_tank_title, kCardPad, kCardPad);
    l = w::label(tank, "AUTONOMIA", fontLabel(), kDim, true);
    lv_obj_align(l, LV_ALIGN_TOP_RIGHT, -kCardPad, kCardPad);
    const int32_t ulh = lv_font_get_line_height(fontUnit());
    const int32_t eco2_y = tank_h - kCardPad - ulh;
    const int32_t eco1_y = eco2_y - ulh;
    const int32_t bar_y = eco1_y - 16 - kPillH;
    g_level_bar.create(tank, kCardPad, bar_y, cw - 2 * kCardPad);
    g_tank_vy = bar_y - 18 - lv_font_get_line_height(fontValue());
    g_liters = w::label(tank, fmt::kNoData, fontValue(), kDim);
    lv_obj_set_pos(g_liters, kCardPad, g_tank_vy);
    g_liters_col = kDim;
    g_liters_unit = w::label(tank, "L", fontUnit(), kDim);
    g_range = w::label(tank, fmt::kNoData, fontValue(), kDim);
    g_range_col = kDim;
    g_range_unit = w::label(tank, "KM", fontUnit(), kDim);
    layout_range(fmt::kNoData);
    g_eco1 = eco_line(tank, eco1_y, kSecondary);
    g_eco1_col = kSecondary;
    g_eco2 = eco_line(tank, eco2_y, kSecondary);
    lv_obj_set_pos(g_liters_unit, kCardPad + w::textWidth(fmt::kNoData, fontValue()) + 8, base_align(g_tank_vy, fontValue(), fontUnit()));
    y += tank_h + kGap;

    // --- Parziale (azzerabile) e Dal pieno
    const int32_t sw = (cw - kGap) / 2;
    g_trip = make_small(p, kMargin, y, sw, small_h, "PARZIALE", trip::TripA);
    g_refuel = make_small(p, kMargin + sw + kGap, y, cw - sw - kGap, small_h, "DAL PIENO", trip::SinceRefuel);
}

void update(int64_t now_ms) {
    static int64_t last = 0;
    if (now_ms - last < 250) return;
    last = now_ms;
    const trip::Snapshot s = trip::snapshot();

    // --- istantaneo: L/100 km in marcia, L/h da fermo a motore acceso
    float v = -1;
    const char* unit = "L/100 KM";
    if (s.engine_on && s.inst_l100 >= 0) v = s.inst_l100;
    else if (s.engine_on && s.flow_lh >= 0) { v = s.flow_lh; unit = "L/H"; }
    w::setText(g_unit, unit);
    char ib[16], db[16];
    if (v >= 0) {
        const int t = static_cast<int>(std::lround(std::min(99.9f, v) * 10.0f));
        std::snprintf(ib, sizeof(ib), "%d", t / 10);
        std::snprintf(db, sizeof(db), ".%d", t % 10);
    }
    const char* it = v >= 0 ? ib : fmt::kNoData;
    if (std::strcmp(lv_label_get_text(g_int), it) != 0) {
        lv_label_set_text(g_int, it);
        lv_obj_set_x(g_dec, g_int_x + w::textWidth(it, fontHero()) + 8);
    }
    w::setText(g_dec, v >= 0 ? db : "");
    w::setColor(g_int, v >= 0 ? kText : kDim, g_int_col);
    set_avg(g_journey, s.c[trip::Journey].l100, g_journey_col);
    set_avg(g_total, s.c[trip::Total].l100, g_total_col);

    // --- serbatoio
    char b[32];
    if (s.level_pct >= 0) std::snprintf(b, sizeof(b), "SERBATOIO  %.0f%%", s.level_pct);
    w::setText(g_tank_title, s.level_pct >= 0 ? b : "SERBATOIO");
    const bool has_l = s.tank_l >= 0;
    if (has_l) std::snprintf(b, sizeof(b), "%.1f", s.tank_l);
    const char* lt = has_l ? b : fmt::kNoData;
    if (std::strcmp(lv_label_get_text(g_liters), lt) != 0) {
        lv_label_set_text(g_liters, lt);
        lv_obj_set_pos(g_liters_unit, kCardPad + w::textWidth(lt, fontValue()) + 8, base_align(g_tank_vy, fontValue(), fontUnit()));
    }
    const uint32_t range_col = s.range_km < 0 ? kDim : s.range_km < 30 ? kCrit : s.range_km < 60 ? kWarn : kText;
    w::setColor(g_liters, has_l ? (range_col == kDim ? kText : range_col) : kDim, g_liters_col);
    if (s.range_km >= 0) std::snprintf(b, sizeof(b), "%.0f", s.range_km);
    const char* rt = s.range_km >= 0 ? b : fmt::kNoData;
    if (std::strcmp(lv_label_get_text(g_range), rt) != 0) {
        lv_label_set_text(g_range, rt);
        layout_range(rt);
    }
    w::setColor(g_range, range_col, g_range_col);
    g_level_bar.set(s.level_pct >= 0 ? s.level_pct / 100.0f : NAN,
                    range_col == kCrit || range_col == kWarn ? range_col : accent());

    set_eco(s, now_ms);

    // --- contatori
    set_small(g_trip, s.c[trip::TripA], s.price_eur);
    set_small(g_refuel, s.c[trip::SinceRefuel], s.price_eur);
}

}  // namespace abarth::ui_v2::consumi
