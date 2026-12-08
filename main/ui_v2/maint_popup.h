#pragma once
/**
 * @file maint_popup.h
 * @brief Popup "Controllo liquidi" della UI Moderno: compare solo a veicolo
 *        fermo quando un liquido e' da controllare (config/maint_log), con
 *        "Piu' tardi" e "Registra controllo". Si chiude da solo se si parte.
 */
#include <cstdint>

namespace abarth::ui_v2::maint_popup {
/// Da chiamare dal timer della UI (nel task LVGL), una volta al secondo
void tick(int64_t now_ms);
bool isOpen();
/// Solo test: mostra il popup subito (anche se nessun liquido e' scaduto)
void debugShow();
/// Solo test: chiude il popup senza "Piu' tardi"
void debugClose();
}
