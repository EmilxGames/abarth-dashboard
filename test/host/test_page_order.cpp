// Test host della logica ordine/visibilita' pagine (ui_v2/page_order)
#include <cassert>
#include <cstdio>
#include "ui_v2/page_order.h"
using namespace abarth::ui_v2::page_order;

int main() {
    Order o = defaults();
    assert(validate(o));
    uint8_t v[kData];
    assert(visible(o, v) == 6 && v[0] == 0 && v[1] == 5 && v[5] == 4);
    // PERSONALE (4, ultima) in cima: cinque spostamenti in su
    for (int p = 5; p > 0; --p) assert(moveUp(o, p));
    assert(!moveUp(o, 0));
    assert(o.order[0] == 4 && o.order[1] == 0 && o.order[2] == 5 && o.order[5] == 3);
    assert(moveDown(o, 0) && o.order[1] == 4 && o.order[0] == 0);
    assert(!moveDown(o, kData - 1));
    // nascondi tutte tranne una: l'ultima non si puo' nascondere
    assert(setVisible(o, 1, false) && setVisible(o, 2, false) && setVisible(o, 3, false) && setVisible(o, 4, false) && setVisible(o, 5, false));
    assert(!setVisible(o, 0, false));
    assert(visible(o, v) == 1 && v[0] == 0);
    assert(setVisible(o, 3, true) && visible(o, v) == 2);
    // dati corrotti -> predefiniti
    Order bad = defaults();
    bad.order[2] = 0;
    assert(!validate(bad) && bad.order[2] == 1);
    Order all_hidden = defaults();
    all_hidden.hidden = 0x3F;
    assert(!validate(all_hidden) && all_hidden.hidden == 0);
    Order old = defaults();
    old.version = 9;
    assert(!validate(old) && old.version == kVersion);
    // conversione dalla v1 (5 pagine): PERSONALE prima, ELETTRICO nascosta
    const uint8_t v1[8] = {1, 4, 0, 1, 2, 3, 1u << 3, 0};
    Order m;
    assert(migrateV1(v1, 8, m));
    assert(m.order[0] == 4 && m.order[1] == 5 && m.order[2] == 0 && m.order[5] == 3);
    assert(isHidden(m, 3) && !isHidden(m, 5));
    const uint8_t bad1[8] = {1, 4, 4, 1, 2, 3, 0, 0};
    assert(!migrateV1(bad1, 8, m) && !migrateV1(v1, 9, m));
    std::puts("OK test ordine pagine");
    return 0;
}
