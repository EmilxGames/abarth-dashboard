// Impostazioni della UI Moderno: elenco categorie -> sottopagine con righe.
// Solo presentazione: ogni azione chiama le stesse funzioni della UI Classica,
// con le stesse protezioni (worker per le operazioni lente, guardie DTC, WiFi...).
#include "ui_v2/settings_pages.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <sys/stat.h>
#include <vector>
#include <esp_chip_info.h>
#include <esp_log.h>
#include <esp_heap_caps.h>
#include <esp_idf_version.h>
#include <esp_system.h>
#include "lvgl.h"

#include "can/can_manager.h"
#include "config/alert_manager.h"
#include "config/connection.h"
#include "config/auto_brightness.h"
#include "config/fuel_log.h"
#include "config/maint_log.h"
#include "config/tyre_log.h"
#include "config/notify_log.h"
#include "config/trip_computer.h"
#include "config/saved_links.h"
#include "config/settings.h"
#include "config/warmup_manager.h"
#include "display/lvgl_v8_port.h"
#include "obd/ble_stream.h"
#include "obd/obd_manager.h"
#include "storage/ota_updater.h"
#include "storage/rtc_manager.h"
#include "storage/sd_card_manager.h"
#include "storage/telemetry_logger.h"
#include "storage/web_server.h"
#include "ui_v2/async_ui.h"
#include "ui_v2/background.h"
#include "ui_v2/metric_info.h"
#include "ui_v2/sp_kit.h"
#include "ui_v2/ui_v2.h"
#include "ui_v2/theme.h"
#include "ui_v2/widgets.h"
#include "wifi_manager.h"

namespace abarth::ui_v2::settings_pages {

namespace {
using namespace abarth::settings;
using std::string;
using namespace theme;
lv_obj_t* g_root = nullptr;

string fmt(const char* f, ...) __attribute__((format(printf, 1, 2)));
string fmt(const char* f, ...) {
    char b[256];
    va_list a;
    va_start(a, f);
    vsnprintf(b, sizeof(b), f, a);
    va_end(a);
    return b;
}
const char* yesno(bool v) { return v ? "S\xC3\xAC" : "No"; }

// =========================================================== COLLEGAMENTO
const char* mode_name(ConnectionMode m) {
    return m == ConnectionMode::BleObd ? "OBD Bluetooth" : m == ConnectionMode::WifiObd ? "OBD Wi-Fi" : "CAN diretto";
}

// Collegamenti salvati come su un telefono (config/saved_links): cercare e'
// sempre possibile, aggiungere non toglie nulla, cambiare modalita' non
// cancella niente.
using links::WifiRole;

void page_collegamento();
void page_web();
bool g_web_after_connect = false;   ///< avvia il web server appena la rete e' collegata
bool g_ble_scanning = false;
bool g_wifi_scanning = false;

void reopen_collegamento() { sp::popAll(); page_collegamento(); }

void start_web_server() {
    const esp_err_t err = web::startServer();
    if (err == ESP_OK) sp::message("Web Server", "Web server attivo.\nApri dal telefono: " + web::getServerUrl());
    else sp::message("Web Server", fmt("Avvio non riuscito (%s).", esp_err_to_name(err)));
}

/// Collega la rete; se va a buon fine la salva (o la aggiorna) nell'elenco
void wifi_connect(const string& ssid, const string& pw, WifiRole role) {
    sp::message("Wi-Fi", "Connessione a " + ssid + " in corso...");
    wifi::WifiManager::instance().connect(ssid, pw, [ssid, pw, role](bool ok, const std::string& ip, const std::string& gw) {
        async::postToUi([ok, ssid, pw, role, ip, gw]() {
            if (!ok) {
                g_web_after_connect = false;
                const string why = wifi::WifiManager::instance().lastError();
                sp::message("Wi-Fi", why.empty() ? "Connessione non riuscita. Controlla la password e che la rete sia vicina, poi riprova."
                                                 : "Wi-Fi non disponibile: " + why);
                return;
            }
            if (role == WifiRole::Dongle) {
                setSavedWifi(ssid, pw);   // rete del dongle in uso (finisce anche nell'elenco)
                if (current().connection_mode == ConnectionMode::WifiObd) obd::obd().connectWiFi(gw, 35000);
            } else {
                links::addWifi(ssid, pw, WifiRole::Internet);
            }
            if (g_web_after_connect) {
                g_web_after_connect = false;
                start_web_server();
                return;
            }
            sp::message("Wi-Fi", "Collegato a " + ssid + "\nIP: " + ip);
        });
    });
}

/// Collega una rete scegliendo l'uso: se servirebbe staccare il dongle Wi-Fi in uso, chiede conferma
void wifi_connect_checked(const string& ssid, const string& pw, WifiRole role) {
    auto& wm = wifi::WifiManager::instance();
    const bool dongle_link = current().connection_mode == ConnectionMode::WifiObd && wm.isConnected() &&
                             wm.getCurrentSSID() == current().saved_wifi_ssid && ssid != wm.getCurrentSSID();
    if (dongle_link) {
        sp::confirm("Wi-Fi", "Ora il Wi-Fi e' collegato al dongle OBD: collegandoti a " + ssid +
                    " i dati OBD si fermano finche' non torni alla rete del dongle.", "Collega",
                    [ssid, pw, role]() { wifi_connect(ssid, pw, role); }, false);
        return;
    }
    wifi_connect(ssid, pw, role);
}

/// Dopo la password: a cosa serve la rete (salvata con l'uso scelto)
void ask_role_then_connect(const string& ssid, const string& pw) {
    sp::choice("Uso della rete", {"Internet e web server", "Dongle OBD Wi-Fi"}, []() { return -1; },
               [ssid, pw](int i) {
                   const WifiRole role = i == 1 ? WifiRole::Dongle : WifiRole::Internet;
                   async::postToUi([ssid, pw, role]() { wifi_connect_checked(ssid, pw, role); });
               });
}

void open_wifi_results(const std::vector<wifi::WifiNetwork>& nets) {
    lv_obj_t* l = sp::push("Reti Wi-Fi");
    const string err = wifi::WifiManager::instance().lastError();
    sp::section(l, nets.empty() ? "NESSUNA RETE TROVATA" : "RETI TROVATE");
    if (nets.empty() && !err.empty()) sp::rowInfo(l, [err]() { return "Wi-Fi non disponibile: " + err; });
    for (const auto& n : nets) {
        const string ssid = n.ssid;
        const bool open = n.auth_mode == WIFI_AUTH_OPEN;
        links::WifiEntry saved;
        const bool known = links::findWifi(ssid, saved);
        sp::rowNav(l, ssid.c_str(), [n, known]() {
            // breve, cosi' anche i nomi di rete lunghi restano leggibili
            return known ? string("salvata") : fmt("%d dBm%s", n.rssi, n.auth_mode == WIFI_AUTH_OPEN ? " \xC2\xB7 aperta" : "");
        }, [ssid, open, known, saved]() {
            if (known) { wifi_connect_checked(ssid, saved.pass, saved.role); return; }   // password gia' salvata
            if (open) { ask_role_then_connect(ssid, ""); return; }
            sp::textInput(("Password " + ssid).c_str(), "", true, [ssid](const string& pw) {
                async::postToUi([ssid, pw]() { ask_role_then_connect(ssid, pw); });
            }, "Collega");
        });
    }
}

void wifi_scan() {
    // sempre permesso: la ricerca non stacca la rete collegata
    if (g_wifi_scanning) return;
    g_wifi_scanning = true;
    sp::message("Wi-Fi", "Ricerca reti in corso...");
    wifi::WifiManager::instance().startScan([](const std::vector<wifi::WifiNetwork>& nets) {
        async::postToUi([nets]() {
            g_wifi_scanning = false;
            const bool from_web = g_web_after_connect;
            sp::popAll();
            if (from_web) page_web(); else page_collegamento();
            open_wifi_results(nets);
        });
    });
}

void page_wifi_item(const string& ssid) {
    links::WifiEntry e;
    if (!links::findWifi(ssid, e)) return;
    lv_obj_t* l = sp::push(ssid.c_str());
    sp::section(l, "RETE SALVATA");
    sp::rowNav(l, "Uso", [ssid]() { links::WifiEntry x; return string(links::findWifi(ssid, x) ? links::roleName(x.role) : "-"); }, [ssid]() {
        links::WifiEntry x;
        if (!links::findWifi(ssid, x)) return;
        sp::choice("Uso della rete", {"Internet e web server", "Dongle OBD Wi-Fi"},
                   [ssid]() { links::WifiEntry y; return links::findWifi(ssid, y) ? static_cast<int>(y.role) : 0; },
                   [ssid](int i) { links::setWifiRole(ssid, i == 1 ? WifiRole::Dongle : WifiRole::Internet); });
    });
    sp::rowAction(l, "Collega", [ssid]() {
        links::WifiEntry x;
        if (links::findWifi(ssid, x)) wifi_connect_checked(ssid, x.pass, x.role);
    });
    sp::rowAction(l, "Rimuovi dall'elenco", [ssid]() {
        sp::confirm("Rimuovi rete", "Togliere " + ssid + " dalle reti salvate? Per ricollegarla servira' di nuovo la password.", "Rimuovi",
                    [ssid]() { links::removeWifi(ssid); async::postToUi([]() { reopen_collegamento(); }); }, true);
    }, true);
}

void open_ble_results(const std::vector<std::string>& devs) {
    lv_obj_t* l = sp::push("Dispositivi Bluetooth");
    sp::section(l, devs.empty() ? "NESSUN DISPOSITIVO TROVATO" : "DISPOSITIVI TROVATI");
    for (const auto& d : devs) {
        string mac, name = d;
        const size_t p1 = d.find('['), p2 = d.find(']');
        if (p1 != string::npos && p2 != string::npos) {
            mac = d.substr(p1 + 1, p2 - p1 - 1);
            name = d.substr(0, p1);
            while (!name.empty() && name.back() == ' ') name.pop_back();
        }
        sp::rowAction(l, d.c_str(), [mac, name]() {
            if (mac.empty()) return;
            links::addBle(name, mac);   // si aggiunge, non sostituisce
            setAutoConnect(true);
            obd::obd().connectBLE(mac);
            sp::popAll();
            page_collegamento();
            sp::message("Bluetooth", "Collegamento a " + (name.empty() ? mac : name) + " avviato.");
        });
    }
}

void ble_scan() {
    if (g_ble_scanning) return;
    g_ble_scanning = true;
    sp::message("Bluetooth", "Ricerca in corso (5 secondi)...");
    async::runInWorker([]() {
        obd::BleStream temp;
        temp.begin({});
        auto devs = temp.scanDevices(5);
        async::postToUi([devs]() { g_ble_scanning = false; reopen_collegamento(); open_ble_results(devs); });
    });
}

void page_ble_item(const string& mac) {
    string name;
    for (const auto& b : links::bleList()) if (b.mac == mac) name = b.name;
    lv_obj_t* l = sp::push(name.empty() ? mac.c_str() : name.c_str());
    sp::section(l, "DONGLE SALVATO");
    sp::rowValue(l, "MAC", [mac]() { return mac; });
    sp::rowAction(l, "Usa questo dongle", [mac]() {
        setAutoConnect(true);
        if (current().connection_mode == ConnectionMode::BleObd) {
            obd::obd().connectBLE(mac);
            reopen_collegamento();
            sp::message("Bluetooth", "Collegamento avviato.");
        } else {
            setSavedDongleMac(mac);
            reopen_collegamento();
            sp::message("Bluetooth", "Scelto: verra' usato quando la modalita' e' \"OBD Bluetooth\".");
        }
    });
    sp::rowAction(l, "Rimuovi dall'elenco", [mac]() {
        sp::confirm("Rimuovi dongle", "Togliere questo dongle dall'elenco? Potrai ritrovarlo con \"Cerca dispositivi\".", "Rimuovi", [mac]() {
            if (current().saved_dongle_mac == mac) obd::obd().forgetDevice();
            links::removeBle(mac);
            async::postToUi([]() { reopen_collegamento(); });
        }, true);
    }, true);
}

void page_collegamento() {
    lv_obj_t* l = sp::push("Collegamento");
    sp::section(l, "MODALIT\xC3\x80");
    sp::rowNav(l, "Modalit\xC3\xA0", []() { return string(mode_name(current().connection_mode)); }, []() {
        sp::choice("Modalit\xC3\xA0", {"OBD Bluetooth", "OBD Wi-Fi", "CAN diretto"},
                   []() { return static_cast<int>(current().connection_mode); },
                   [](int i) {
                       const auto m = static_cast<ConnectionMode>(i);
                       connection::switchMode(m);   // non cancella nulla di salvato
                       links::WifiEntry d;
                       if (m == ConnectionMode::WifiObd && current().saved_wifi_ssid.empty() && !links::lastWifi(WifiRole::Dongle, d))
                           sp::message("OBD Wi-Fi", "Collega la rete Wi-Fi del dongle: Collegamento > Cerca reti, poi scegli \"Dongle OBD Wi-Fi\".");
                   });
    });
    sp::rowToggle(l, "Connessione automatica", []() { return current().auto_connect; }, [](bool v) { setAutoConnect(v); });
    sp::rowValue(l, "Stato", []() {
        if (current().connection_mode == ConnectionMode::DirectCan) return string(can::canStateName(can::can().state(0)));
        return string(obd::stateName(obd::obd().state()));
    });
    sp::rowValue(l, "Ultimo errore", []() {
        const string e = current().connection_mode == ConnectionMode::DirectCan ? can::can().lastError(0) : obd::obd().lastError();
        return e.empty() ? string("nessuno") : e;
    });

    sp::section(l, "DONGLE BLUETOOTH SALVATI");
    const auto bl = links::bleList();
    if (bl.empty()) sp::rowInfo(l, []() { return string("Nessun dongle salvato: usa \"Cerca dispositivi\"."); });
    for (const auto& b : bl) {
        const string mac = b.mac;
        sp::rowNav(l, b.name.empty() ? b.mac.c_str() : b.name.c_str(),
                   [mac]() { return string(current().saved_dongle_mac == mac ? "in uso" : mac.c_str()); },
                   [mac]() { page_ble_item(mac); });
    }
    sp::rowAction(l, "Cerca dispositivi", []() { ble_scan(); });

    sp::section(l, "RETI WI-FI SALVATE");
    const auto wl = links::wifiList();
    if (wl.empty()) sp::rowInfo(l, []() { return string("Nessuna rete salvata: usa \"Cerca reti\"."); });
    for (const auto& w : wl) {
        const string ssid = w.ssid;
        const WifiRole role = w.role;
        sp::rowNav(l, ssid.c_str(), [ssid, role]() {
            auto& wm = wifi::WifiManager::instance();
            const bool on = wm.isConnected() && wm.getCurrentSSID() == ssid;
            return string(role == WifiRole::Dongle ? "Dongle OBD" : "Internet") + (on ? " \xC2\xB7 collegata" : "");
        }, [ssid]() { page_wifi_item(ssid); });
    }
    sp::rowAction(l, "Cerca reti", []() { g_web_after_connect = false; wifi_scan(); });
    sp::rowValue(l, "Collegato a", []() {
        auto& wm = wifi::WifiManager::instance();
        return wm.isConnected() ? wm.getCurrentSSID() + " \xC2\xB7 " + wm.getCurrentIP() : string("nessuna rete");
    });
    sp::rowAction(l, "Scollega Wi-Fi", []() {
        wifi::WifiManager::instance().disconnect();   // le reti restano salvate
        sp::message("Wi-Fi", "Scollegato. Le reti restano salvate.");
    });
}

// =========================================================== CAN
string can_diag(uint8_t b) {
    auto& c = can::can();
    const string e = c.lastError(b);
    return fmt("Stato: %s\nFrame ricevuti: %lu  (%.0f/s)\nInviati: %lu   Errori: %lu\nUltimo errore: %s",
               can::canStateName(c.state(b)), (unsigned long)c.rxFrames(b), c.rxRateFps(b),
               (unsigned long)c.txFrames(b), (unsigned long)c.busErrors(b), e.empty() ? "nessuno" : e.c_str());
}

// =========================================================== SCHEMA COLLEGAMENTI
// Pagina statica: niente si aggiorna, si disegna una volta all'apertura.
struct Wire { const char* from; bool to_module; const char* to; };

constexpr int32_t kWireRowH = 44;
constexpr int32_t kColFrom = kCardPad;         ///< lato sinistro
constexpr int32_t kColArrow = 254;             ///< freccia (direzione del segnale)
constexpr int32_t kColTo = 306;                ///< lato destro

/// Blocco a due colonne: intestazioni, righe "da → a" e una nota opzionale
void wire_block(lv_obj_t* list, const char* head_l, const char* head_r, const Wire* rows, int n, const char* note) {
    int32_t note_h = 0;
    if (note) {
        lv_point_t sz;
        lv_text_get_size(&sz, note, fontLabel(), 0, 4, sp::rowWidth() - 2 * kCardPad, LV_TEXT_FLAG_NONE);
        note_h = sz.y + 12;
    }
    lv_obj_t* r = sp::rowCustom(list, 58 + n * kWireRowH + note_h + 18);
    if (!r) return;
    const int32_t lh = lv_font_get_line_height(fontUnit());
    lv_obj_t* h = w::label(r, head_l, fontLabel(), kDim, true);
    lv_obj_set_pos(h, kColFrom, 22);
    h = w::label(r, head_r, fontLabel(), kDim, true);
    lv_obj_set_pos(h, kColTo, 22);
    for (int i = 0; i < n; ++i) {
        const int32_t y = 58 + i * kWireRowH + (kWireRowH - lh) / 2;
        lv_obj_t* a = w::label(r, rows[i].from, fontUnit(), kText);
        lv_obj_set_pos(a, kColFrom, y);
        if (rows[i].to[0]) {
            lv_obj_t* ar = w::label(r, rows[i].to_module ? "\xE2\x86\x92" : "\xE2\x86\x90", fontUnit(), accent());
            lv_obj_set_pos(ar, kColArrow, y);
        }
        lv_obj_t* b = w::label(r, rows[i].to[0] ? rows[i].to : "non usato", fontUnit(), rows[i].to[0] ? kText : kDim);
        lv_obj_set_pos(b, kColTo, y);
    }
    if (note) {
        lv_obj_t* nl = w::label(r, note, fontLabel(), kSecondary);
        lv_label_set_long_mode(nl, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_line_space(nl, 4, 0);
        lv_obj_set_width(nl, sp::rowWidth() - 2 * kCardPad);
        lv_obj_set_pos(nl, kColFrom, 58 + n * kWireRowH + 10);
    }
}

/// Presa OBD-II vista di fronte (in auto): 1-8 sopra, 9-16 sotto; i pin usati nel colore accento
void obd_socket(lv_obj_t* list) {
    constexpr int32_t kH = 232;
    lv_obj_t* r = sp::rowCustom(list, kH);
    if (!r) return;
    const int32_t W = sp::rowWidth();
    // contorno trapezoidale (piu' largo in alto, come la presa vera)
    static lv_point_precise_t pts[5];
    const int32_t x0 = 40, x1 = W - 40, y0 = 26, y1 = 160, inset = 26;
    pts[0] = {x0, y0}; pts[1] = {x1, y0}; pts[2] = {x1 - inset, y1}; pts[3] = {x0 + inset, y1}; pts[4] = {x0, y0};
    lv_obj_t* ln = lv_line_create(r);
    lv_line_set_points(ln, pts, 5);
    lv_obj_set_style_line_width(ln, 2, 0);
    lv_obj_set_style_line_color(ln, c(kTrack), 0);
    lv_obj_set_style_line_rounded(ln, true, 0);
    constexpr int32_t kPin = 40, kPinGap = 11;
    const int32_t px0 = (W - (8 * kPin + 7 * kPinGap)) / 2;
    for (int i = 0; i < 16; ++i) {
        const int n = i + 1;
        const bool used = n == 1 || n == 4 || n == 5 || n == 6 || n == 9 || n == 14;
        const int32_t x = px0 + (i % 8) * (kPin + kPinGap);
        const int32_t y = i < 8 ? y0 + 16 : y0 + 16 + kPin + 22;
        lv_obj_t* p = w::box(r, x, y, kPin, kPin, used ? accent() : kCard, 10);
        if (!used) {
            lv_obj_set_style_border_width(p, 2, 0);
            lv_obj_set_style_border_color(p, c(kTrack), 0);
        }
        char num[4];
        std::snprintf(num, sizeof(num), "%d", n);
        lv_obj_t* nl = w::label(p, num, fontLabel(), used ? kText : kDim);
        lv_obj_center(nl);
    }
    // legenda su tre colonne fisse
    static const char* const kLegend[3][2] = {{"6 \xC2\xB7 14", "C-CAN"}, {"1 \xC2\xB7 9", "B-CAN"}, {"4 \xC2\xB7 5", "massa"}};
    for (int i = 0; i < 3; ++i) {
        const int32_t lx = kCardPad + i * ((W - 2 * kCardPad) / 3);
        lv_obj_t* a = w::label(r, kLegend[i][0], fontLabel(), kText);
        lv_obj_set_pos(a, lx, y1 + 24);
        lv_obj_t* b = w::label(r, kLegend[i][1], fontLabel(), kSecondary);
        lv_obj_set_pos(b, lx + w::textWidth(kLegend[i][0], fontLabel()) + 10, y1 + 24);
    }
}

void page_schema() {
    lv_obj_t* l = sp::push("Schema collegamenti");
    const auto s = current();
    char tx1[16], rx1[16], tx2[16], rx2[16], h1[48], h2[64];
    std::snprintf(tx1, sizeof(tx1), "GPIO %u", s.can1_tx_pin);
    std::snprintf(rx1, sizeof(rx1), "GPIO %u", s.can1_rx_pin);
    std::snprintf(tx2, sizeof(tx2), "GPIO %u", s.can2_tx_pin);
    std::snprintf(rx2, sizeof(rx2), "GPIO %u", s.can2_rx_pin);
    std::snprintf(h1, sizeof(h1), "CAN MOTORE (C-CAN) \xC2\xB7 %lu KBIT/S", (unsigned long)(s.can1_baud_rate / 1000));
    std::snprintf(h2, sizeof(h2), "CAN CARROZZERIA (B-CAN) \xC2\xB7 %lu KBIT/S", (unsigned long)(s.can2_baud_rate / 1000));

    sp::section(l, "PRESA OBD-II \xC2\xB7 VISTA DI FRONTE");
    obd_socket(l);

    // Modulo 1: WeAct ISOCANFD (CA-IS2062A, isolato)
    sp::section(l, h1);
    const Wire d1[] = {{tx1, true, "TXD"}, {rx1, false, "RXD"}, {"5 V", true, "VDDP (5V)"},
                       {"3,3 V", true, "VDDL (3V3)"}, {"GND", true, "GND"}};
    wire_block(l, "DISPLAY", "MODULO 1", d1, 5, "Servono sia 5 V sia 3,3 V: senza 5 V il lato CAN del modulo resta spento.");
    const Wire o1[] = {{"CAN-H", true, "pin 6"}, {"CAN-L", true, "pin 14"}, {"GND", true, "pin 4 / 5"}};
    wire_block(l, "MODULO 1", "PRESA OBD", o1, 3, "Jumper 120 \xCE\xA9 sul modulo: lasciare aperto (la terminazione c'\xC3\xA8 gi\xC3\xA0 in auto).");

    // Modulo 2: stessa struttura, rete carrozzeria (solo ascolto)
    sp::section(l, h2);
    const Wire d2[] = {{tx2, true, "TXD"}, {rx2, false, "RXD"}, {"5 V", true, "VDDP (5V)"},
                       {"3,3 V", true, "VDDL (3V3)"}, {"GND", true, "GND"}};
    wire_block(l, "DISPLAY", "MODULO 2", d2, 5, "Rete carrozzeria: il display la legge soltanto.");
    const Wire o2[] = {{"CAN-H", true, "pin 1"}, {"CAN-L", true, "pin 9"}, {"GND", true, "pin 4 / 5"}};
    wire_block(l, "MODULO 2", "PRESA OBD", o2, 3, "Jumper 120 \xCE\xA9 sul modulo: lasciare aperto.");

    sp::section(l, "ALIMENTAZIONE");
    const Wire pw[] = {{"Presa USB auto", true, "USB-C display"}, {"Pin 16 \xC2\xB7 +12 V", true, ""}};
    wire_block(l, "DA", "A", pw, 2, "5 V dalla presa USB dell'auto: si spegne 1\xE2\x80\x93" "2 minuti dopo aver spento il motore.");
}

void page_can() {
    lv_obj_t* l = sp::push("CAN diretto");
    sp::section(l, "C-CAN MOTORE (CAN 1)");
    sp::rowToggle(l, "Abilitato", []() { return current().can1_enabled; }, [](bool en) {
        setCan1Enabled(en);
        if (current().connection_mode == ConnectionMode::DirectCan) { if (en) can::can().startBus(0); else can::can().stopBus(0); }
    });
    sp::rowNav(l, "Velocit\xC3\xA0 bus", []() { return fmt("%lu kbit/s", (unsigned long)(current().can1_baud_rate / 1000)); }, []() {
        static const uint32_t b[] = {125000, 250000, 500000, 1000000};
        sp::choice("Velocit\xC3\xA0 C-CAN", {"125 kbit/s", "250 kbit/s", "500 kbit/s", "1000 kbit/s"},
                   []() { for (int i = 0; i < 4; ++i) if (b[i] == current().can1_baud_rate) return i; return -1; },
                   [](int i) { const auto s = current(); setCan1Config(s.can1_tx_pin, s.can1_rx_pin, b[i]); can::can().restartBus(0); });
    });
    sp::rowAction(l, "Riavvia C-CAN", []() { can::can().restartBus(0); });
    sp::rowInfo(l, []() { return can_diag(0); });

    sp::section(l, "B-CAN CARROZZERIA (CAN 2)");
    sp::rowToggle(l, "Abilitato", []() { return current().can2_enabled; }, [](bool en) {
        setCan2Enabled(en);
        if (current().connection_mode == ConnectionMode::DirectCan) { if (en) can::can().startBus(1); else can::can().stopBus(1); }
    });
    sp::rowNav(l, "Velocit\xC3\xA0 bus", []() { return fmt("%lu kbit/s", (unsigned long)(current().can2_baud_rate / 1000)); }, []() {
        static const uint32_t b[] = {50000, 100000, 125000, 250000, 500000};
        sp::choice("Velocit\xC3\xA0 B-CAN", {"50 kbit/s", "100 kbit/s", "125 kbit/s", "250 kbit/s", "500 kbit/s"},
                   []() { for (int i = 0; i < 5; ++i) if (b[i] == current().can2_baud_rate) return i; return -1; },
                   [](int i) { const auto s = current(); setCan2Config(s.can2_tx_pin, s.can2_rx_pin, b[i]); can::can().restartBus(1); });
    });
    sp::rowAction(l, "Riavvia B-CAN", []() { can::can().restartBus(1); });
    sp::rowInfo(l, []() { return can_diag(1); });

    sp::section(l, "SICUREZZA");
    sp::rowToggle(l, "Solo ascolto (listen-only)", []() { return current().can_listen_only; }, [](bool lo) {
        setCanListenOnly(lo);
        if (current().connection_mode == ConnectionMode::DirectCan) can::can().restart();
    });
    sp::rowInfo(l, []() {
        return string("Con 'solo ascolto' disattivato il display invia richieste OBD (0x7E0) solo dopo aver ricevuto "
                      "traffico valido, le sospende a quadro spento e torna in ascolto dopo 3 bus-off.");
    });
    sp::section(l, "COLLEGAMENTI");
    sp::rowNav(l, "Vedi schema collegamenti", nullptr, []() { page_schema(); });
}

// =========================================================== RIFORNIMENTI
void page_fuel();
void reopen_fuel() { async::postToUi([]() { sp::popAll(); page_fuel(); }); }

string date_time(uint32_t epoch) {
    if (!epoch) return "data sconosciuta";
    const time_t t = epoch;
    struct tm lt;
    localtime_r(&t, &lt);
    return fmt("%02d/%02d/%04d %02d:%02d", lt.tm_mday, lt.tm_mon + 1, lt.tm_year + 1900, lt.tm_hour, lt.tm_min);
}

void page_fuel_item(int idx) {
    const auto v = fuel::list();
    if (idx < 0 || idx >= static_cast<int>(v.size())) return;
    lv_obj_t* l = sp::push("Rifornimento");
    sp::section(l, date_time(v[idx].epoch).c_str());
    // modifica sul posto: litri e prezzo (il totale si calcola)
    auto get = [idx]() { const auto w = fuel::list(); return idx < static_cast<int>(w.size()) ? w[idx] : fuel::Refuel{}; };
    sp::rowStepper(l, "Litri", [get]() { return fmt("%.1f L", get().liters_x10 / 10.0f); },
                   [idx, get]() { auto e = get(); e.liters_x10 = e.liters_x10 > 5 ? e.liters_x10 - 5 : 0; fuel::update(idx, e); },
                   [idx, get]() { auto e = get(); e.liters_x10 = std::min(1200, e.liters_x10 + 5); fuel::update(idx, e); });
    sp::rowStepper(l, "Prezzo al litro", [get]() {
        const auto e = get();
        return e.price_milli ? fmt("%.3f \xE2\x82\xAC", e.price_milli / 1000.0f) : string("non inserito");
    }, [idx, get]() {
        auto e = get();
        if (!e.price_milli) e.price_milli = fuel::lastPriceMilli() ? fuel::lastPriceMilli() : 1850;
        else e.price_milli = e.price_milli > 10 ? e.price_milli - 10 : 0;
        fuel::update(idx, e);
    }, [idx, get]() {
        auto e = get();
        e.price_milli = e.price_milli ? e.price_milli + 10 : (fuel::lastPriceMilli() ? fuel::lastPriceMilli() : 1850);
        fuel::update(idx, e);
    });
    sp::rowValue(l, "Totale", [get]() {
        const auto e = get();
        return e.price_milli ? fmt("%.2f \xE2\x82\xAC", e.liters_x10 / 10.0f * e.price_milli / 1000.0f) : string("-");
    });
    sp::rowValue(l, "Livello", [get]() { const auto e = get(); return fmt("%u%% \xE2\x86\x92 %u%%", e.level_before, e.level_after); });
    sp::rowValue(l, "Km dal precedente", [get]() { return fmt("%.0f km", get().km_x10 / 10.0f); });
    sp::section(l, "");
    sp::rowAction(l, "Elimina rifornimento", [idx]() {
        sp::confirm("Elimina", "Eliminare questo rifornimento dallo storico?", "Elimina", [idx]() { fuel::remove(idx); reopen_fuel(); }, true);
    }, true);
}

string dur(uint32_t s) {
    return s >= 3600 ? fmt("%uh %02um", static_cast<unsigned>(s / 3600), static_cast<unsigned>(s / 60 % 60))
                     : fmt("%u min", static_cast<unsigned>(s / 60));
}

void page_trip_counter(int id) {
    if (id < 0 || id >= trip::kCounters) return;
    const auto cid = static_cast<trip::CounterId>(id);
    lv_obj_t* l = sp::push(trip::counterName(cid));
    auto cv = [id]() { return trip::snapshot().c[id]; };
    sp::section(l, cid == trip::Journey ? "SI AZZERA DA SOLO DOPO 4 ORE DI SOSTA"
                 : cid == trip::SinceRefuel ? "SI AZZERA DA SOLO A OGNI RIFORNIMENTO" : "CONTATORE");
    sp::rowValue(l, "Consumo medio", [cv]() { const auto c = cv(); return c.l100 >= 0 ? fmt("%.1f L/100 km", c.l100) : string("-"); });
    sp::rowValue(l, "Chilometri al litro", [cv]() { const auto c = cv(); return c.km_per_l > 0 ? fmt("%.1f km/L", c.km_per_l) : string("-"); });
    sp::rowValue(l, "Distanza", [cv]() { return fmt("%.1f km", cv().km); });
    sp::rowValue(l, "Carburante consumato", [cv]() { return fmt("%.2f L", cv().liters); });
    sp::rowValue(l, "Costo", [cv]() { const auto c = cv(); return c.eur > 0 ? fmt("%.2f \xE2\x82\xAC", c.eur) : string("serve il prezzo"); });
    sp::rowValue(l, "Tempo di guida", [cv]() { return dur(cv().drive_s); });
    sp::rowValue(l, "Velocit\xC3\xA0 media", [cv]() { const auto c = cv(); return c.avg_kmh >= 0 ? fmt("%.0f km/h", c.avg_kmh) : string("-"); });
    sp::rowValue(l, "Dal", [cv]() { return date_time(cv().start_epoch); });
    sp::section(l, "");
    const bool total = cid == trip::Total;
    sp::rowAction(l, total ? "Azzera totale" : "Azzera", [cid, total]() {
        sp::confirm("Azzera", total ? "Azzerare il totale? Si perdono km, litri e media di tutta la vita del display."
                                    : fmt("Azzerare il contatore %s?", trip::counterName(cid)),
                    "Azzera", [cid]() { trip::reset(cid); }, total);
    }, total);
}

/// litri risparmiati con segno, euro se c'e' il prezzo
string saved_text(float l_, float eur) {
    if (std::fabs(l_) < 0.005f) return string("0 L");
    // + = risparmiati, - = consumati in piu' rispetto alla media
    string t = fmt("%+.2f L", l_);
    if (std::fabs(eur) >= 0.01f) t += fmt(" \xC2\xB7 %.2f \xE2\x82\xAC", std::fabs(eur));
    return t;
}

void page_eco() {
    lv_obj_t* l = sp::push("Guida a risparmio");
    sp::section(l, "ADESSO");
    sp::rowValue(l, "Ritmo attuale", []() {
        const auto e = trip::snapshot().eco;
        return e.steady ? fmt("%.1f L/100 a %.0f km/h", e.pace_l100, e.speed_kmh) : string("andatura variabile");
    });
    sp::rowValue(l, "La tua media", []() {
        const auto e = trip::snapshot().eco;
        return e.ref_l100 > 0 ? fmt("%.1f L/100 km", e.ref_l100) : string("dopo 100 km");
    });
    sp::rowValue(l, "Prossimi 50 km", []() {
        const auto a = trip::snapshot().eco.advice;
        if (!a.ok) return string("-");
        // litri in meno (o in piu') rispetto alla media e km che valgono
        return fmt("%+.1f L \xC2\xB7 %+.0f km", -a.save_l, a.save_km);
    });
    sp::rowValue(l, "Autonomia al ritmo", []() {
        const auto a = trip::snapshot().eco.advice;
        return a.ok && a.range_pace >= 0 ? fmt("%.0f km (media %.0f)", a.range_pace, a.range_ref) : string("-");
    });
    sp::rowValue(l, "Velocit\xC3\xA0 ideale", []() {
        const auto e = trip::snapshot().eco;
        return e.tip.ok ? fmt("%d: -%.1f L/100", e.tip.to_kmh, e.tip.save_l100) : string("-");
    });

    sp::section(l, "ECO SCORE");
    sp::rowValue(l, "Viaggio in corso", []() { const int v = trip::snapshot().eco.score; return v >= 0 ? fmt("%d / 100", v) : string("dopo 3 km"); });
    sp::rowValue(l, "Ultimo viaggio", []() { const int v = trip::snapshot().eco.last; return v >= 0 ? fmt("%d / 100", v) : string("-"); });
    sp::rowValue(l, "Record", []() { const int v = trip::snapshot().eco.best; return v >= 0 ? fmt("%d / 100", v) : string("-"); });
    sp::rowInfo(l, []() {
        return string("60% consumo rispetto alla tua media, 25% guida fluida (niente accelerazioni o frenate brusche), "
                      "15% poco tempo fermo a motore acceso. Il record conta i viaggi di almeno 10 km.");
    });

    sp::section(l, "RISPARMIO RISPETTO ALLA MEDIA");
    static const char* const kNames[3] = {"Questo viaggio", "Questo mese", "Da sempre"};
    for (int i = 0; i < 3; ++i) {
        sp::rowValue(l, kNames[i], [i]() { const auto e = trip::snapshot().eco; return saved_text(e.saved_l[i], e.saved_eur[i]); });
    }

    sp::section(l, "CONSUMO PER VELOCIT\xC3\x80");
    const auto bv = trip::ecoBands();
    bool any = false;
    for (int b = 3; b < trip::eco::Bands::kBands; ++b) {
        if (bv.l100[b] < 0) continue;
        any = true;
        const string name = b == trip::eco::Bands::kBands - 1 ? string("oltre 150 km/h") : fmt("%d-%d km/h", b * 10, b * 10 + 9);
        sp::rowValue(l, name.c_str(), [b]() {
            const auto v = trip::ecoBands();
            return v.l100[b] >= 0 ? fmt("%.1f L/100 \xC2\xB7 %.0f km", v.l100[b], v.km[b]) : string("-");
        });
    }
    sp::rowInfo(l, [any]() {
        return string(any ? "" : "Ancora pochi dati. ") +
               "Il display impara quanto consuma la tua auto a ogni velocit\xC3\xA0, solo nei tratti ad andatura costante "
               "e a motore caldo, e usa questi dati per la velocit\xC3\xA0 ideale. I dati vecchi pesano sempre meno.";
    });
    sp::section(l, "");
    sp::rowAction(l, "Azzera statistiche risparmio", []() {
        sp::confirm("Azzera", "Azzerare risparmio, eco score, record e consumi per velocit\xC3\xA0?", "Azzera",
                    []() { trip::resetEco(); }, true);
    }, true);
}

void page_fuel() {
    lv_obj_t* l = sp::push("Consumi e rifornimenti");
    const bool sim = current().demo_mode;
    const auto v = fuel::list();
    sp::section(l, sim ? "COMPUTER DI BORDO (SIMULAZIONE)" : "COMPUTER DI BORDO");
    for (int i = 0; i < trip::kCounters; ++i) {
        sp::rowNav(l, trip::counterName(static_cast<trip::CounterId>(i)), [i]() {
            const auto c = trip::snapshot().c[i];
            return c.l100 >= 0 ? fmt("%.1f L/100 \xC2\xB7 %.0f km", c.l100, c.km) : fmt("%.0f km", c.km);
        }, [i]() { page_trip_counter(i); });
    }
    sp::rowValue(l, "Carburante nel serbatoio", []() {
        const auto s = trip::snapshot();
        return s.tank_l >= 0 ? fmt("%.1f L (%.0f%%)", s.tank_l, s.level_pct) : string("livello non disponibile");
    });
    sp::rowValue(l, "Autonomia", []() {
        const auto s = trip::snapshot();
        if (s.range_km < 0) return string("-");
        return s.recent_l100 > 0 ? fmt("%.0f km (a %.1f L/100)", s.range_km, s.recent_l100) : fmt("%.0f km", s.range_km);
    });
    sp::rowNav(l, "Guida a risparmio", []() {
        const auto e = trip::snapshot().eco;
        return e.score >= 0 ? fmt("eco score %d", e.score) : string("");
    }, []() { page_eco(); });
    sp::rowStepper(l, "Riserva esclusa", []() {
        const uint8_t r = current().fuel_reserve_x2;
        return r ? fmt("%.1f L", r * 0.5f) : string("nessuna");
    }, []() { setFuelReserveX2(current().fuel_reserve_x2 - 1); }, []() { setFuelReserveX2(current().fuel_reserve_x2 + 1); });
    sp::rowStepper(l, "Prezzo benzina", []() {
        const uint32_t p = fuel::lastPriceMilli();
        return p ? fmt("%.3f \xE2\x82\xAC/L", p / 1000.0f) : string("non inserito");
    }, []() {
        const uint32_t p = fuel::lastPriceMilli();
        fuel::setPriceMilli(p ? (p > 10 ? p - 10 : 0) : 1850);
    }, []() {
        const uint32_t p = fuel::lastPriceMilli();
        fuel::setPriceMilli(p ? p + 10 : 1850);
    });
    sp::section(l, sim ? "ULTIMO RIFORNIMENTO (SIMULAZIONE)" : "ULTIMO RIFORNIMENTO");
    if (v.empty()) {
        sp::rowInfo(l, []() {
            return string("Nessun rifornimento ancora. Il display lo riconosce da solo quando il livello del serbatoio "
                          "sale (serve il livello carburante dall'OBD), oppure aggiungilo qui sotto.");
        });
    } else {
        const auto e = v[0];
        sp::rowNav(l, date_time(e.epoch).c_str(), [e]() {
            return e.price_milli ? fmt("%.1f L \xC2\xB7 %.2f \xE2\x82\xAC", e.liters_x10 / 10.0f, e.liters_x10 / 10.0f * e.price_milli / 1000.0f)
                                 : fmt("%.1f L", e.liters_x10 / 10.0f);
        }, []() { page_fuel_item(0); });
    }
    sp::rowAction(l, "Aggiungi rifornimento manuale", []() {
        fuel::addManual(20.0f);
        async::postToUi([]() { sp::popAll(); page_fuel(); page_fuel_item(0); });
    });

    sp::section(l, "STATISTICHE RIFORNIMENTI");
    sp::rowValue(l, "Consumo tra i pieni", []() {
        const auto st = fuel::stats();
        return st.has_consumption ? fmt("%.1f L/100 km \xC2\xB7 %.1f km/L", st.l_per_100km, st.km_per_l) : string("dopo due rifornimenti");
    });
    sp::rowValue(l, "Costo per km", []() { const auto st = fuel::stats(); return st.has_cost ? fmt("%.3f \xE2\x82\xAC/km", st.eur_per_km) : string("serve il prezzo"); });
    sp::rowValue(l, "Spesa del mese", []() { return fmt("%.2f \xE2\x82\xAC", fuel::stats().month_eur); });
    sp::rowValue(l, "Km dall'ultimo rifornimento", []() { return fmt("%.0f km", fuel::stats().km_since_last); });

    if (v.size() > 1) {
        sp::section(l, "STORICO");
        for (size_t i = 1; i < v.size() && i < 30; ++i) {
            const auto e = v[i];
            const int idx = static_cast<int>(i);
            sp::rowNav(l, date_time(e.epoch).c_str(), [e]() { return fmt("%.1f L", e.liters_x10 / 10.0f); }, [idx]() { page_fuel_item(idx); });
        }
    }

    sp::section(l, "IMPOSTAZIONI");
    sp::rowStepper(l, "Capacit\xC3\xA0 serbatoio", []() { return fmt("%u L", current().tank_liters); },
                   []() { setTankLiters(current().tank_liters - 1); }, []() { setTankLiters(current().tank_liters + 1); });
    sp::rowStepper(l, "Soglia rilevamento", []() { return fmt("+%u%%", current().refuel_threshold_pct); },
                   []() { setRefuelThreshold(current().refuel_threshold_pct - 1); },
                   []() { setRefuelThreshold(current().refuel_threshold_pct + 1); });
    sp::rowInfo(l, []() {
        return string("Litri stimati = aumento del livello x capacit\xC3\xA0 del serbatoio (Abarth 595: 35 L). "
                      "I km si calcolano dalla velocit\xC3\xA0. I rifornimenti della simulazione restano separati.");
    });

    sp::section(l, "CALCOLO DEI CONSUMI");
    sp::rowValue(l, "Fonte", []() { return string(trip::sourceName(trip::snapshot().src)); });
    sp::rowToggle(l, "Calibrazione automatica", []() { return trip::snapshot().auto_cal; },
                  [](bool on) { trip::setAutoCalibration(on); });
    sp::rowStepper(l, "Correzione", []() { return fmt("%+.0f%%", (trip::snapshot().cal - 1.0f) * 100.0f); },
                   []() { trip::setCalibration(trip::snapshot().cal - 0.01f); },
                   []() { trip::setCalibration(trip::snapshot().cal + 0.01f); });
    sp::rowInfo(l, []() {
        return string("Il motore non comunica i litri: il consumo si stima da giri, pressione collettore, temperatura "
                      "aria e sonda lambda. A ogni rifornimento la correzione si regola da sola confrontando i litri "
                      "stimati con quelli scesi nel serbatoio. Se il consumo ti sembra alto o basso, correggilo qui.");
    });
}

// =========================================================== MANUTENZIONE
// Controlli dei liquidi: promemoria, scheda del controllo e registro (config/maint_log)
void page_maint();
void page_fluid(maint::Fluid f);
void page_check_form(maint::Fluid f, int edit_idx);
void page_tyres();
void page_tyre_form(int edit_idx);
string tyre_due_p();
string tyre_due_t();

maint::Check* g_draft = nullptr;   ///< controllo in compilazione (in PSRAM)
int g_draft_idx = -1;              ///< voce modificata (-1 = nuova)

string day_date(uint32_t epoch) {
    if (!epoch) return "data sconosciuta";
    const time_t t = epoch;
    struct tm lt;
    localtime_r(&t, &lt);
    return fmt("%02d/%02d/%04d", lt.tm_mday, lt.tm_mon + 1, lt.tm_year + 1900);
}

/// 48210 -> "48.210"
string thousands(uint32_t v) {
    if (v < 1000) return fmt("%u", static_cast<unsigned>(v));
    if (v < 1000000) return fmt("%u.%03u", static_cast<unsigned>(v / 1000), static_cast<unsigned>(v % 1000));
    return fmt("%u.%03u.%03u", static_cast<unsigned>(v / 1000000), static_cast<unsigned>(v / 1000 % 1000), static_cast<unsigned>(v % 1000));
}

string due_text(maint::Fluid f) {
    const auto r = maint::config().rule[f];
    const auto d = maint::due(f);
    if (d.alarm == maint::Alarm::Urgent) return "LIVELLO AL MINIMO: rabbocca!";
    if (d.alarm == maint::Alarm::Low) return "livello basso: rabbocca";
    if (!r.enabled) return d.has_last ? fmt("ultimo %s", day_date(d.last_epoch).c_str()) : string("promemoria spento");
    if (!d.has_last) return "mai registrato";
    if (d.due) {
        if (d.by_days && d.days_left <= 0) return d.days_left == 0 ? string("da controllare oggi") : fmt("scaduto da %d gg", -d.days_left);
        return fmt("scaduto da %.0f km", -d.km_left);
    }
    string t;
    if (d.by_days) t = d.days_left == 1 ? string("domani") : fmt("tra %d giorni", d.days_left);
    if (d.by_km) t += (t.empty() ? string("tra ") : string(" \xC2\xB7 ")) + fmt("%.0f km", d.km_left);
    return t.empty() ? string("-") : t;
}

string check_summary(const maint::Check& c) {
    const auto res = static_cast<maint::Result>(c.result);
    string t = res == maint::Result::ToppedUp ? fmt("+%u ml", c.added_ml)
             : res == maint::Result::Ok ? string("a livello") : string("non controllato");
    if (c.level) t += fmt(" \xC2\xB7 %s", maint::levelName(static_cast<maint::Level>(c.level), static_cast<maint::Fluid>(c.fluid)));
    return t;
}

const char* fluid_short(uint8_t f) { return f == maint::Oil ? "Olio" : f == maint::Coolant ? "Refrigerante" : "Freni"; }

void reopen_maint_then(std::function<void()> then) {
    async::postToUi([then]() { sp::popAll(); page_maint(); if (then) then(); });
}

/// Consigli dopo il salvataggio (livello basso, olio rovinato)
void save_advice(const maint::Check& c) {
    const auto lv = static_cast<maint::Level>(c.level);
    const auto col = static_cast<maint::Color>(c.color);
    const auto res = static_cast<maint::Result>(c.result);
    const auto fl = static_cast<maint::Fluid>(c.fluid);
    const auto al = maint::alarmOf(c);
    string msg;
    if (al != maint::Alarm::None) {
        // avviso anche nel centro notifiche: urgente se al minimo o sotto
        const string title = fmt("%s %s", al == maint::Alarm::Urgent ? "Rabbocco urgente:" : "Livello basso:", fluid_short(c.fluid));
        const string body = fmt("%s %s all'ultimo controllo. Rabbocca il prima possibile con %s.",
                                maint::fluidName(fl), al == maint::Alarm::Urgent ? "al minimo o sotto" : "appena sopra il minimo",
                                maint::topUpWhat(fl));
        notify::add(al == maint::Alarm::Urgent ? 2 : 1, title.c_str(), body.c_str());
    }
    if (c.fluid == maint::Oil && col == maint::Color::Milky)
        msg = "Olio lattiginoso o con schiuma: pu\xC3\xB2 esserci acqua o liquido refrigerante nell'olio. Fallo vedere da un meccanico prima di fare strada.";
    else if (al == maint::Alarm::Urgent)
        msg = fmt("%s al minimo o sotto e non rabboccato. Rabbocca il prima possibile con %s%s. "
                  "Finch\xC3\xA8 non lo fai il display te lo ricorda a ogni accensione.",
                  maint::fluidName(fl), maint::topUpWhat(fl),
                  fl == maint::Oil ? ", senza tirare il motore" : fl == maint::Brake ? " e fai controllare pastiglie e impianto" : "");
    else if (al == maint::Alarm::Low)
        msg = fmt("%s appena sopra il minimo: conviene rabboccare presto con %s.", maint::fluidName(fl), maint::topUpWhat(fl));
    else if (c.fluid == maint::Brake && (lv == maint::Level::BelowMin || res == maint::Result::ToppedUp))
        msg = "Il liquido freni cala soprattutto con le pastiglie consumate, o se c'\xC3\xA8 una perdita: fai controllare l'impianto.";
    else if (c.fluid == maint::Oil && col == maint::Color::Black)
        msg = "Olio molto scuro: controlla quando \xC3\xA8 previsto il prossimo cambio olio.";
    else if (c.fluid == maint::Brake && col == maint::Color::Dark)
        msg = "Liquido freni scuro: di solito va sostituito (ogni 2 anni circa).";
    if (!msg.empty()) async::postToUi([msg]() { sp::message("Attenzione", msg); });
}

void page_check_form(maint::Fluid f, int edit_idx) {
    if (!g_draft) {
        g_draft = static_cast<maint::Check*>(heap_caps_malloc(sizeof(maint::Check), MALLOC_CAP_SPIRAM));
        if (!g_draft) return;
    }
    g_draft_idx = edit_idx;
    if (edit_idx >= 0) {
        const auto v = maint::list();
        if (edit_idx >= static_cast<int>(v.size())) return;
        *g_draft = v[edit_idx];
        f = static_cast<maint::Fluid>(g_draft->fluid);
    } else {
        *g_draft = maint::draft(f);
    }
    maint::Check* d = g_draft;
    lv_obj_t* l = sp::push(edit_idx >= 0 ? "Modifica controllo" : f == maint::Oil ? "Controllo olio motore"
                           : f == maint::Coolant ? "Controllo refrigerante" : "Controllo liquido freni");
    if (edit_idx >= 0) sp::section(l, maint::fluidName(f));
    sp::rowStepper(l, "Giorno", [d]() { return day_date(d->epoch); },
                   [d]() { if (d->epoch > 86400) d->epoch -= 86400; },
                   [d]() {
                       const uint32_t now = static_cast<uint32_t>(time(nullptr));
                       if (d->epoch && d->epoch + 86400 <= now + 60) d->epoch += 86400;   // non nel futuro
                   });
    sp::rowStepper(l, "Ora", [d]() {
        if (!d->epoch) return string("-");
        const time_t t = d->epoch;
        struct tm lt;
        localtime_r(&t, &lt);
        return fmt("%02d:%02d", lt.tm_hour, lt.tm_min);
    }, [d]() { if (d->epoch > 900) d->epoch -= 900; }, [d]() { if (d->epoch) d->epoch += 900; });
    sp::rowNav(l, "Km cruscotto", [d]() { return d->odo_km ? fmt("%s km", thousands(d->odo_km).c_str()) : string("inserisci"); }, [d]() {
        sp::textInput("Km sul cruscotto", d->odo_km ? fmt("%u", static_cast<unsigned>(d->odo_km)) : string(""), false,
                      [d](const string& s) {
                          unsigned long v = 0;
                          for (char ch : s) if (ch >= '0' && ch <= '9') v = v * 10 + (ch - '0');
                          if (v <= 2000000) d->odo_km = static_cast<uint32_t>(v);
                      });
    });

    if (f == maint::Oil) {
        sp::section(l, "LIVELLO SULL'ASTA (PRIMA DEL RABBOCCO)");
        sp::rowSegment(l, "", {"< MIN", "MIN", "1/4", "2/4", "3/4", "MAX", "> MAX"},
                       [d]() { return static_cast<int>(d->level) - 1; },
                       [d](int i) { d->level = static_cast<uint8_t>(i + 1); }, 4);
    } else {
        sp::section(l, "LIVELLO TRA LE TACCHE MIN E MAX (PRIMA)");
        sp::rowSegment(l, "", {"Sotto MIN", "Al MIN", "Sopra MIN", "A met\xC3\xA0", "Vicino MAX", "Al MAX", "Sopra MAX"},
                       [d]() { return static_cast<int>(d->level) - 1; },
                       [d](int i) { d->level = static_cast<uint8_t>(i + 1); }, 3);
    }

    sp::section(l, "RABBOCCO");
    sp::rowSegment(l, "", {"Niente, a livello", "Rabboccato"},
                   [d]() { return d->result == static_cast<uint8_t>(maint::Result::ToppedUp) ? 1 : 0; },
                   [d](int i) {
                       d->result = static_cast<uint8_t>(i ? maint::Result::ToppedUp : maint::Result::Ok);
                       if (i && !d->added_ml) d->added_ml = d->fluid == maint::Brake ? 20 : 100;
                   });
    const uint16_t step = f == maint::Brake ? 10 : 50;
    sp::rowStepper(l, "Aggiunto", [d]() {
        return d->result == static_cast<uint8_t>(maint::Result::ToppedUp) ? fmt("%u ml", d->added_ml) : string("-");
    }, [d, step]() {
        if (d->result != static_cast<uint8_t>(maint::Result::ToppedUp)) return;
        d->added_ml = d->added_ml > step ? d->added_ml - step : 0;
        if (!d->added_ml) d->result = static_cast<uint8_t>(maint::Result::Ok);
    }, [d, step]() {
        if (d->result != static_cast<uint8_t>(maint::Result::ToppedUp)) { d->result = static_cast<uint8_t>(maint::Result::ToppedUp); d->added_ml = 0; }
        d->added_ml = std::min<uint16_t>(5000, d->added_ml + step);
    });

    if (maint::hasColor(f)) {
        sp::section(l, f == maint::Oil ? "COLORE DELL'OLIO" : "COLORE DEL LIQUIDO");
        if (f == maint::Oil)
            sp::rowSegment(l, "", {"Chiaro", "Ambra", "Scuro", "Nero", "Lattiginoso"},
                           [d]() { return static_cast<int>(d->color) - 1; },
                           [d](int i) { d->color = static_cast<uint8_t>(i + 1); }, 3);
        else
            sp::rowSegment(l, "", {"Chiaro", "Ambra", "Scuro"},
                           [d]() { return static_cast<int>(d->color) - 1; },
                           [d](int i) { d->color = static_cast<uint8_t>(i + 1); });
    }

    sp::section(l, "");
    sp::rowNav(l, "Nota", [d]() { return d->note[0] ? string(d->note) : string("aggiungi"); }, [d]() {
        sp::textInput("Nota", d->note, false, [d](const string& s) { std::snprintf(d->note, sizeof(d->note), "%s", s.c_str()); });
    });
    sp::rowAction(l, edit_idx >= 0 ? "Salva modifiche" : "Salva nel registro", [d, f]() {
        const maint::Check c = *d;
        if (g_draft_idx >= 0) maint::update(g_draft_idx, c);
        else maint::add(c);
        reopen_maint_then([f]() { page_fluid(f); });
        save_advice(c);   // dopo: la riapertura delle pagine chiuderebbe il messaggio
    });
    if (edit_idx >= 0) {
        sp::rowAction(l, "Elimina controllo", [f]() {
            sp::confirm("Elimina", "Eliminare questo controllo dal registro?", "Elimina", [f]() {
                maint::remove(g_draft_idx);
                reopen_maint_then([f]() { page_fluid(f); });
            }, true);
        }, true);
    }
}

void open_check(int global_idx) { page_check_form(maint::Oil, global_idx); }

uint16_t step_list(uint16_t v, const uint16_t* opts, int n, int dir) {
    int i = 0;
    while (i < n - 1 && opts[i] < v) ++i;      // primo >= v
    if (opts[i] != v && dir < 0) return i > 0 ? opts[i - 1] : opts[0];
    i = std::clamp(i + dir, 0, n - 1);
    return opts[i];
}

constexpr uint16_t kDays[] = {0, 7, 14, 21, 30, 45, 60, 90, 120, 180, 365};
constexpr uint16_t kKms[] = {0, 300, 500, 1000, 1500, 2000, 3000, 5000, 10000, 15000};

string days_text(uint16_t d) {
    if (!d) return "solo a km";
    if (d % 30 == 0) return d == 30 ? string("1 mese") : fmt("%u mesi", d / 30);
    if (d == 365) return "1 anno";
    if (d % 7 == 0) return d == 7 ? string("1 settimana") : fmt("%u settimane", d / 7);
    return fmt("%u giorni", d);
}

void page_fluid(maint::Fluid f) {
    lv_obj_t* l = sp::push(maint::fluidName(f));
    sp::section(l, "ULTIMO CONTROLLO");
    sp::rowValue(l, "Data", [f]() { const auto d = maint::due(f); return d.has_last ? date_time(d.last_epoch) : string("mai registrato"); });
    sp::rowValue(l, maint::hasColor(f) ? "Livello \xC2\xB7 colore" : "Livello", [f]() {
        const auto d = maint::due(f);
        if (!d.has_last) return string("-");
        string t = maint::levelName(d.last_level, f);
        if (maint::hasColor(f) && d.last_color != maint::Color::Unknown) t += fmt(" \xC2\xB7 %s", maint::colorName(d.last_color));
        return t;
    });
    sp::rowValue(l, "Prossimo", [f]() { return due_text(f); });
    sp::rowAction(l, "+ Aggiungi controllo", [f]() { page_check_form(f, -1); });

    sp::section(l, "PROMEMORIA");
    auto rule = [f]() { return maint::config().rule[f]; };
    sp::rowToggle(l, "Attivo", [rule]() { return rule().enabled != 0; },
                  [f, rule](bool on) { auto r = rule(); r.enabled = on; maint::setRule(f, r); });
    sp::rowStepper(l, "Ogni", [rule]() { return days_text(rule().every_days); },
                   [f, rule]() { auto r = rule(); r.every_days = step_list(r.every_days, kDays, 11, -1); if (!r.every_days && !r.every_km) r.every_days = 7; maint::setRule(f, r); },
                   [f, rule]() { auto r = rule(); r.every_days = step_list(r.every_days, kDays, 11, +1); maint::setRule(f, r); });
    sp::rowStepper(l, "Oppure ogni", [rule]() { const auto r = rule(); return r.every_km ? fmt("%s km", thousands(r.every_km).c_str()) : string("solo a tempo"); },
                   [f, rule]() { auto r = rule(); r.every_km = step_list(r.every_km, kKms, 10, -1); if (!r.every_days && !r.every_km) r.every_km = 300; maint::setRule(f, r); },
                   [f, rule]() { auto r = rule(); r.every_km = step_list(r.every_km, kKms, 10, +1); maint::setRule(f, r); });
    if (f == maint::Oil) {
        sp::rowNav(l, "Olio da usare", []() { const auto c = maint::config(); return c.oil_type[0] ? string(c.oil_type) : string("scrivilo qui"); }, []() {
            sp::textInput("Olio da usare (es. 5W-40 ...)", maint::config().oil_type, false,
                          [](const string& t) { maint::setOilType(t.c_str()); });
        });
    }
    sp::rowInfo(l, []() {
        return string("Vale la scadenza che arriva prima. I km sono quelli del contatore Totale del display "
                      "(dalla velocit\xC3\xA0), non della simulazione.");
    });

    sp::section(l, "STATISTICHE");
    sp::rowValue(l, "Aggiunto in 12 mesi", [f]() {
        const auto s = maint::stats(f);
        return s.topups_12m ? fmt("%u ml in %d rabbocc%s", static_cast<unsigned>(s.added_ml_12m), s.topups_12m, s.topups_12m == 1 ? "o" : "hi")
                            : string("niente");
    });
    if (f == maint::Oil) {
        sp::rowValue(l, "Consumo stimato", []() {
            const auto s = maint::stats(maint::Oil);
            return s.l_per_1000km >= 0 ? fmt("%.2f L ogni 1.000 km", s.l_per_1000km) : string("dopo 500 km di controlli");
        });
    }

    const auto v = maint::list(f);
    sp::section(l, "REGISTRO");
    if (v.empty()) {
        sp::rowInfo(l, []() { return string("Nessun controllo registrato."); });
    }
    for (size_t i = 0; i < v.size() && i < 40; ++i) {
        const auto c = v[i];
        const int gi = maint::globalIndex(f, static_cast<int>(i));
        string t = day_date(c.epoch);
        if (maint::hasColor(f) && c.color) t += fmt(" \xC2\xB7 %s", maint::colorName(static_cast<maint::Color>(c.color)));
        sp::rowNav(l, t.c_str(), [c]() { return check_summary(c); }, [gi]() { open_check(gi); });
    }
}

void page_maint_log() {
    lv_obj_t* l = sp::push("Registro controlli");
    const auto v = maint::list();
    if (v.empty()) sp::rowInfo(l, []() { return string("Nessun controllo registrato."); });
    for (size_t i = 0; i < v.size() && i < 120; ++i) {
        const auto c = v[i];
        const int gi = static_cast<int>(i);
        const string t = fmt("%s \xC2\xB7 %s", day_date(c.epoch).c_str(), fluid_short(c.fluid));
        sp::rowNav(l, t.c_str(), [c]() { return check_summary(c); }, [gi]() { open_check(gi); });
    }
    if (v.size() > 120) sp::rowInfo(l, [n = v.size()]() { return fmt("Qui le ultime 120 voci su %u: tutte nel file manutenzione.csv sulla microSD.", static_cast<unsigned>(n)); });
}

constexpr uint8_t kSnooze[] = {1, 2, 4, 8, 12, 24, 48, 72, 168};

string snooze_text(uint8_t h) {
    if (h >= 24 && h % 24 == 0) return h == 24 ? string("1 giorno") : fmt("%u giorni", h / 24);
    return h == 1 ? string("1 ora") : fmt("%u ore", h);
}

void page_maint() {
    lv_obj_t* l = sp::push("Manutenzione");
    sp::section(l, "PROSSIMI CONTROLLI");
    for (int i = 0; i < maint::kFluids; ++i) {
        const auto f = static_cast<maint::Fluid>(i);
        sp::rowNav(l, maint::fluidName(f), [f]() { return due_text(f); }, [f]() { page_fluid(f); });
    }
    sp::rowAction(l, "+ Registra un controllo", []() {
        sp::choice("Quale liquido?", {"Olio motore", "Liquido refrigerante", "Liquido freni"}, []() { return -1; },
                   [](int i) { async::postToUi([i]() { page_check_form(static_cast<maint::Fluid>(i), -1); }); });
    });

    sp::section(l, "GOMME");
    sp::rowNav(l, "Pressione", []() { return tyre_due_p(); }, []() { page_tyres(); });
    sp::rowNav(l, "Battistrada", []() { return tyre_due_t(); }, []() { page_tyres(); });
    sp::rowNav(l, "Montate", []() {
        const auto c = tyre::config();
        return c.season ? string(tyre::seasonName(static_cast<tyre::Season>(c.season))) : string("indica quali");
    }, []() { page_tyres(); });
    sp::rowAction(l, "+ Registra controllo gomme", []() { page_tyre_form(-1); });

    const auto v = maint::list();
    sp::section(l, "REGISTRO LIQUIDI");
    if (v.empty()) {
        sp::rowInfo(l, []() {
            return string("Ancora nessun controllo. Registra il primo per far partire i promemoria: "
                          "da quel giorno il display conta tempo e km.");
        });
    }
    for (size_t i = 0; i < v.size() && i < 3; ++i) {
        const auto c = v[i];
        const int gi = static_cast<int>(i);
        const string t = fmt("%s \xC2\xB7 %s", day_date(c.epoch).c_str(), fluid_short(c.fluid));
        sp::rowNav(l, t.c_str(), [c]() { return check_summary(c); }, [gi]() { open_check(gi); });
    }
    if (v.size() > 3) sp::rowNav(l, "Tutto il registro", [n = v.size()]() { return fmt("%u voci", static_cast<unsigned>(n)); }, []() { page_maint_log(); });

    sp::section(l, "PROMEMORIA");
    sp::rowToggle(l, "Avviso a veicolo fermo", []() { return maint::config().popup != 0; }, [](bool on) { maint::setPopup(on); });
    sp::rowStepper(l, "Ripeti dopo", []() { return snooze_text(maint::config().snooze_hours); },
                   []() {
                       const uint8_t h = maint::config().snooze_hours;
                       uint8_t nv = kSnooze[0];
                       for (uint8_t o : kSnooze) if (o < h) nv = o;
                       maint::setSnoozeHours(nv);
                   },
                   []() {
                       const uint8_t h = maint::config().snooze_hours;
                       uint8_t nv = kSnooze[sizeof(kSnooze) - 1];
                       for (int i = static_cast<int>(sizeof(kSnooze)) - 1; i >= 0; --i) if (kSnooze[i] > h) nv = kSnooze[i];
                       maint::setSnoozeHours(nv);
                   });
    sp::rowInfo(l, []() {
        return string("L'avviso compare solo a veicolo fermo (all'accensione o a una sosta), mai mentre guidi. "
                      "\"Pi\xC3\xB9 tardi\" lo ripropone dopo il tempo scelto in \"Ripeti dopo\". "
                      "Le scadenze di ogni liquido si cambiano toccandone il nome qui sopra, quelle delle gomme toccando Pressione o Battistrada.");
    });

    sp::section(l, "");
    sp::rowInfo(l, []() {
        return maint::onSd() ? string("Registro sulla microSD: manutenzione.bin e manutenzione.csv (si apre con Excel).")
                             : string("MicroSD assente: si tengono solo gli ultimi 20 controlli.");
    });
    if (!v.empty()) {
        sp::rowAction(l, "Cancella tutto il registro", []() {
            sp::confirm("Cancella registro", "Cancellare tutti i controlli registrati? Non si pu\xC3\xB2 annullare.", "Cancella",
                        []() { maint::clearAll(); reopen_maint_then(nullptr); }, true);
        }, true);
    }
}

// =========================================================== GOMME
// Pressione, battistrada, interventi: promemoria, scheda del controllo e
// registro (config/tyre_log). Popup e "Piu' tardi" in comune con i liquidi.
void page_tyres();
void page_tyre_form(int edit_idx);

tyre::Check* g_tdraft = nullptr;   ///< controllo gomme in compilazione (in PSRAM)
int g_tdraft_idx = -1;
int g_tmode = 0;                   ///< 0 pressione e battistrada, 1 solo pressione, 2 solo battistrada

/// 230 -> "2,3"; 235 -> "2,35"
string bar_txt(uint16_t cb) {
    if (!cb) return "-";
    if (cb % 10 == 0) return fmt("%u,%u", cb / 100u, cb / 10u % 10u);
    return fmt("%u,%02u", cb / 100u, cb % 100u);
}
string mm_txt(uint8_t x10) { return x10 ? fmt("%u,%u mm", x10 / 10u, x10 % 10u) : string("-"); }

string tyre_due_p() {
    const auto d = tyre::due();
    const auto r = tyre::config().pressure;
    if (d.p_alarm == tyre::Alarm::Urgent) return fmt("%s MOLTO BASSA", tyre::wheelName(static_cast<tyre::Wheel>(d.p_worst)));
    if (d.p_alarm == tyre::Alarm::Low) return fmt("%s bassa: gonfia", tyre::wheelName(static_cast<tyre::Wheel>(d.p_worst)));
    if (!r.enabled) return d.p_has ? fmt("ultima %s", day_date(d.last_p.epoch).c_str()) : string("promemoria spento");
    if (!d.p_has) return "mai registrata";
    if (d.p_due) {
        if (d.p_by_days && d.p_days_left <= 0) return d.p_days_left == 0 ? string("da controllare oggi") : fmt("scaduto da %d gg", -d.p_days_left);
        return fmt("scaduto da %.0f km", -d.p_km_left);
    }
    string t;
    if (d.p_by_days) t = d.p_days_left == 1 ? string("domani") : fmt("tra %d giorni", d.p_days_left);
    if (d.p_by_km) t += (t.empty() ? string("tra ") : string(" \xC2\xB7 ")) + fmt("%.0f km", d.p_km_left);
    return t.empty() ? string("-") : t;
}

string tyre_due_t() {
    const auto d = tyre::due();
    const auto r = tyre::config().tread;
    if (d.t_alarm == tyre::Alarm::Urgent) return "AL LIMITE: da cambiare";
    if (d.t_alarm == tyre::Alarm::Low) return fmt("basso: %s", mm_txt(d.t_min_x10).c_str());
    if (!r.enabled) return d.t_has ? fmt("ultimo %s", day_date(d.last_t.epoch).c_str()) : string("promemoria spento");
    if (!d.t_has) return "mai registrato";
    if (d.t_due) {
        if (d.t_by_days && d.t_days_left <= 0) return d.t_days_left == 0 ? string("da controllare oggi") : fmt("scaduto da %d gg", -d.t_days_left);
        return fmt("scaduto da %.0f km", -d.t_km_left);
    }
    string t;
    if (d.t_by_days) t = d.t_days_left == 1 ? string("domani") : fmt("tra %d giorni", d.t_days_left);
    if (d.t_by_km) t += (t.empty() ? string("tra ") : string(" \xC2\xB7 ")) + fmt("%s km", thousands(static_cast<uint32_t>(d.t_km_left)).c_str());
    return t.empty() ? string("-") : t;
}

string tyre_summary(const tyre::Check& c) {
    char acts[96];
    tyre::actionsText(c.actions, acts, sizeof(acts));
    string t = acts[0] ? string(acts) : string();
    uint16_t pmin = 0, pmax = 0;
    uint8_t tmin = 0;
    for (int w = 0; w < tyre::kWheels; ++w) {
        if (c.p_cbar[w]) { if (!pmin || c.p_cbar[w] < pmin) pmin = c.p_cbar[w]; if (c.p_cbar[w] > pmax) pmax = c.p_cbar[w]; }
        if (c.tread_x10[w] && (!tmin || c.tread_x10[w] < tmin)) tmin = c.tread_x10[w];
    }
    if (pmin) {
        if (!t.empty()) t += " \xC2\xB7 ";
        t += pmin == pmax ? fmt("%s bar", bar_txt(pmin).c_str()) : fmt("%s-%s bar", bar_txt(pmin).c_str(), bar_txt(pmax).c_str());
    }
    if (tmin && t.size() < 24) { if (!t.empty()) t += " \xC2\xB7 "; t += mm_txt(tmin); }
    if (c.damage) t += " \xC2\xB7 !";
    return t.empty() ? string("controllo") : t;
}

void reopen_tyres() {
    async::postToUi([]() { sp::popAll(); page_maint(); page_tyres(); });
}

/// Consigli e avvisi dopo il salvataggio
void tyre_advice(const tyre::Check& c) {
    const auto d = tyre::due();
    string msg;
    if (c.damage & tyre::DmgCuts)
        msg = "Tagli o bolle sul fianco: la gomma pu\xC3\xB2 cedere all'improvviso. Falla vedere da un gommista prima di fare strada veloce.";
    else if (d.t_alarm == tyre::Alarm::Urgent)
        msg = fmt("Battistrada a %s: sei al minimo di legge (1,6 mm). Le gomme vanno cambiate, soprattutto con la pioggia frenano molto peggio.",
                  mm_txt(d.t_min_x10).c_str());
    else if (d.p_alarm == tyre::Alarm::Urgent)
        msg = fmt("%s %s bar sotto la pressione consigliata: gonfiala il prima possibile e controlla che non ci sia una foratura lenta.",
                  tyre::wheelName(static_cast<tyre::Wheel>(d.p_worst)), bar_txt(static_cast<uint16_t>(d.p_deficit_cbar)).c_str());
    else if (d.p_alarm == tyre::Alarm::Low)
        msg = fmt("%s un po' sgonfia (%s bar sotto la consigliata): gonfiala alla prima occasione.",
                  tyre::wheelName(static_cast<tyre::Wheel>(d.p_worst)), bar_txt(static_cast<uint16_t>(d.p_deficit_cbar)).c_str());
    else if (d.t_alarm == tyre::Alarm::Low)
        msg = fmt("Battistrada a %s: comincia a pensare al cambio gomme.", mm_txt(d.t_min_x10).c_str());
    else if (c.damage & tyre::DmgNail)
        msg = "Chiodo o vite nel battistrada: non toglierlo, fai riparare la gomma da un gommista.";
    else if (c.damage & tyre::DmgUneven)
        msg = "Usura irregolare: di solito dipende da convergenza o pressioni sbagliate. Conviene far controllare l'assetto.";
    if (d.p_alarm == tyre::Alarm::Urgent || d.t_alarm == tyre::Alarm::Urgent)
        notify::add(2, "Gomme: intervento urgente", d.t_alarm == tyre::Alarm::Urgent ? "Battistrada al minimo di legge: cambia le gomme."
                                                                                     : "Pressione molto bassa: gonfia e controlla le forature.");
    else if (d.p_alarm == tyre::Alarm::Low || d.t_alarm == tyre::Alarm::Low)
        notify::add(1, "Gomme", d.p_alarm == tyre::Alarm::Low ? "Pressione bassa: gonfia la gomma alla prima occasione." : "Battistrada basso.");
    if (!msg.empty()) async::postToUi([msg]() { sp::message("Attenzione", msg); });
}

void page_tyre_form(int edit_idx) {
    if (!g_tdraft) {
        g_tdraft = static_cast<tyre::Check*>(heap_caps_malloc(sizeof(tyre::Check), MALLOC_CAP_SPIRAM));
        if (!g_tdraft) return;
    }
    g_tdraft_idx = edit_idx;
    if (edit_idx >= 0) {
        const auto v = tyre::list();
        if (edit_idx >= static_cast<int>(v.size())) return;
        *g_tdraft = v[edit_idx];
    } else {
        *g_tdraft = tyre::draft();
    }
    tyre::Check* d = g_tdraft;
    // valori da cui partire se si riaccende una misura spenta
    static uint16_t s_p[tyre::kWheels];
    static uint8_t s_t[tyre::kWheels];
    {
        const tyre::Check base = tyre::draft();
        for (int w = 0; w < tyre::kWheels; ++w) {
            s_p[w] = d->p_cbar[w] ? d->p_cbar[w] : base.p_cbar[w];
            s_t[w] = d->tread_x10[w] ? d->tread_x10[w] : base.tread_x10[w];
        }
    }
    bool hp = false, ht = false;
    for (int w = 0; w < tyre::kWheels; ++w) { hp |= d->p_cbar[w] != 0; ht |= d->tread_x10[w] != 0; }
    g_tmode = (hp && !ht) ? 1 : (!hp && ht) ? 2 : 0;
    if (edit_idx < 0) {   // nuovo controllo: di solito si misura solo la pressione
        g_tmode = tyre::due().t_due ? 0 : 1;
        if (g_tmode == 1) for (auto& t : d->tread_x10) t = 0;
    }

    lv_obj_t* l = sp::push(edit_idx >= 0 ? "Modifica controllo gomme" : "Controllo gomme");
    sp::rowStepper(l, "Giorno", [d]() { return day_date(d->epoch); },
                   [d]() { if (d->epoch > 86400) d->epoch -= 86400; },
                   [d]() {
                       const uint32_t now = static_cast<uint32_t>(time(nullptr));
                       if (d->epoch && d->epoch + 86400 <= now + 60) d->epoch += 86400;
                   });
    sp::rowStepper(l, "Ora", [d]() {
        if (!d->epoch) return string("-");
        const time_t t = d->epoch;
        struct tm lt;
        localtime_r(&t, &lt);
        return fmt("%02d:%02d", lt.tm_hour, lt.tm_min);
    }, [d]() { if (d->epoch > 900) d->epoch -= 900; }, [d]() { if (d->epoch) d->epoch += 900; });
    sp::rowNav(l, "Km cruscotto", [d]() { return d->odo_km ? fmt("%s km", thousands(d->odo_km).c_str()) : string("inserisci"); }, [d]() {
        sp::textInput("Km sul cruscotto", d->odo_km ? fmt("%u", static_cast<unsigned>(d->odo_km)) : string(""), false,
                      [d](const string& s) {
                          unsigned long v = 0;
                          for (char ch : s) if (ch >= '0' && ch <= '9') v = v * 10 + (ch - '0');
                          if (v <= 2000000) d->odo_km = static_cast<uint32_t>(v);
                      });
    });

    sp::section(l, "COSA HAI MISURATO");
    sp::rowSegment(l, "", {"Tutto", "Pressione", "Battistrada"}, []() { return g_tmode; }, [d](int i) {
        g_tmode = i;
        for (int w = 0; w < tyre::kWheels; ++w) {
            if (d->p_cbar[w]) s_p[w] = d->p_cbar[w];
            if (d->tread_x10[w]) s_t[w] = d->tread_x10[w];
            d->p_cbar[w] = i == 2 ? 0 : s_p[w];
            d->tread_x10[w] = i == 1 ? 0 : s_t[w];
        }
    });

    sp::section(l, "PRESSIONE (BAR, A GOMME FREDDE)");
    auto pstep = [d](int w, int delta) {
        if (g_tmode == 2) return;
        const int v = std::clamp(static_cast<int>(d->p_cbar[w]) + delta, 50, 450);
        d->p_cbar[w] = static_cast<uint16_t>(v);
        s_p[w] = d->p_cbar[w];
    };
    sp::rowStepper(l, "Tutte insieme", [d]() { return g_tmode == 2 ? string("-") : string("\xC2\xB1 0,1"); },
                   [pstep]() { for (int w = 0; w < tyre::kWheels; ++w) pstep(w, -10); },
                   [pstep]() { for (int w = 0; w < tyre::kWheels; ++w) pstep(w, +10); });
    for (int w = 0; w < tyre::kWheels; ++w) {
        sp::rowStepper(l, tyre::wheelName(static_cast<tyre::Wheel>(w)), [d, w]() {
            if (!d->p_cbar[w]) return string("-");
            const int rec = tyre::recommendedCbar(static_cast<tyre::Wheel>(w));
            const int diff = rec ? static_cast<int>(d->p_cbar[w]) - rec : 0;
            if (rec && diff <= -10) return fmt("%s bar (-%s)", bar_txt(d->p_cbar[w]).c_str(), bar_txt(static_cast<uint16_t>(-diff)).c_str());
            return fmt("%s bar", bar_txt(d->p_cbar[w]).c_str());
        }, [pstep, w]() { pstep(w, -10); }, [pstep, w]() { pstep(w, +10); });
    }

    sp::section(l, "BATTISTRADA (MM)");
    for (int w = 0; w < tyre::kWheels; ++w) {
        sp::rowStepper(l, tyre::wheelName(static_cast<tyre::Wheel>(w)), [d, w]() { return mm_txt(d->tread_x10[w]); },
                       [d, w]() { if (g_tmode == 1) return; d->tread_x10[w] = static_cast<uint8_t>(std::max(5, d->tread_x10[w] - 5)); s_t[w] = d->tread_x10[w]; },
                       [d, w]() { if (g_tmode == 1) return; d->tread_x10[w] = static_cast<uint8_t>(std::min(120, d->tread_x10[w] + 5)); s_t[w] = d->tread_x10[w]; });
    }
    sp::rowInfo(l, []() {
        return string("Minimo di legge 1,6 mm. Consigliati almeno 3 mm per le estive e 4 mm per le invernali. "
                      "Misura nella scanalatura pi\xC3\xB9 consumata.");
    });

    sp::section(l, "INTERVENTO (ANCHE PI\xC3\x99 DI UNO)");
    sp::rowSegmentMulti(l, "", {"Gonfiate", "Rotazione", "Cambio stagione", "Riparata", "Nuove"},
                        [d]() { return static_cast<int>(d->actions); },
                        [d](int i) { d->actions ^= static_cast<uint8_t>(1u << i); }, 3);
    sp::rowSegment(l, "Gomme montate", {"Estive", "Invernali", "4 stagioni"},
                   [d]() { return static_cast<int>(d->season) - 1; },
                   [d](int i) { d->season = static_cast<uint8_t>(i + 1); });

    sp::section(l, "DANNI / NOTE");
    sp::rowSegmentMulti(l, "", {"Tagli o bolle", "Usura irregolare", "Chiodo"},
                        [d]() { return static_cast<int>(d->damage); },
                        [d](int i) { d->damage ^= static_cast<uint8_t>(1u << i); });
    sp::rowNav(l, "Nota", [d]() { return d->note[0] ? string(d->note) : string("aggiungi"); }, [d]() {
        sp::textInput("Nota", d->note, false, [d](const string& s) { std::snprintf(d->note, sizeof(d->note), "%s", s.c_str()); });
    });

    sp::section(l, "");
    sp::rowAction(l, edit_idx >= 0 ? "Salva modifiche" : "Salva nel registro", [d]() {
        tyre::Check c = *d;
        // la misura spenta non si salva
        for (int w = 0; w < tyre::kWheels; ++w) {
            if (g_tmode == 2) c.p_cbar[w] = 0;
            if (g_tmode == 1) c.tread_x10[w] = 0;
        }
        if (g_tdraft_idx >= 0) tyre::update(g_tdraft_idx, c);
        else tyre::add(c);
        reopen_tyres();
        tyre_advice(c);
    });
    if (edit_idx >= 0) {
        sp::rowAction(l, "Elimina controllo", []() {
            sp::confirm("Elimina", "Eliminare questo controllo dal registro gomme?", "Elimina", []() {
                tyre::remove(g_tdraft_idx);
                reopen_tyres();
            }, true);
        }, true);
    }
}

/// Le 4 ruote dell'ultimo controllo, come sul popup (disegnate una volta)
void tyre_grid(lv_obj_t* l) {
    const auto d = tyre::due();
    if (!d.p_has && !d.t_has) return;
    const auto cfg = tyre::config();
    constexpr int32_t kH = 116, kGap = 10, kPadX = 24;
    lv_obj_t* row = sp::rowCustom(l, kH + 16);
    if (!row) return;
    const int32_t cw = (sp::rowWidth() - 2 * kPadX - 3 * kGap) / 4;
    const uint8_t low = cfg.season == static_cast<uint8_t>(tyre::Season::Winter) ? cfg.low_winter_x10 : cfg.low_summer_x10;
    for (int i = 0; i < tyre::kWheels; ++i) {
        lv_obj_t* b = w::box(row, kPadX + i * (cw + kGap), 4, cw, kH, kTrack, 14);
        const uint16_t p = d.last_p.p_cbar[i];
        const uint16_t rec = tyre::recommendedCbar(static_cast<tyre::Wheel>(i));
        const bool inflated = d.last_p.actions & tyre::ActInflated;
        const int def = rec && p && !inflated ? rec - p : 0;
        const uint32_t pc = def >= tyre::kUrgentCbar ? kCrit : def >= tyre::kLowCbar ? kWarn : kText;
        const uint8_t t = d.last_t.tread_x10[i];
        const uint32_t tc = t && t <= tyre::kLegalMinX10 ? kCrit : t && t < low ? kWarn : kSecondary;
        if (pc != kText) { lv_obj_set_style_border_width(b, 2, 0); lv_obj_set_style_border_color(b, c(pc), 0); }
        lv_obj_t* n = w::label(b, tyre::wheelShort(static_cast<tyre::Wheel>(i)), fontLabel(), kStaleText);
        lv_obj_align(n, LV_ALIGN_TOP_MID, 0, 10);
        lv_obj_t* pv = w::label(b, bar_txt(p).c_str(), fontMedium(), pc);
        lv_obj_align(pv, LV_ALIGN_CENTER, 0, 2);
        lv_obj_t* tv = w::label(b, mm_txt(t).c_str(), fontLabel(), tc);
        lv_obj_align(tv, LV_ALIGN_BOTTOM_MID, 0, -10);
    }
}

constexpr uint16_t kRecSteps = 10;   ///< 0,1 bar

void page_tyres() {
    lv_obj_t* l = sp::push("Gomme");
    sp::section(l, "ULTIMO CONTROLLO");
    sp::rowValue(l, "Data", []() { const auto d = tyre::due(); return d.has_last ? date_time(d.last_epoch) : string("mai registrato"); });
    tyre_grid(l);
    sp::rowValue(l, "Pressione", []() { return tyre_due_p(); });
    sp::rowValue(l, "Battistrada", []() { return tyre_due_t(); });
    sp::rowAction(l, "+ Aggiungi controllo", []() { page_tyre_form(-1); });

    sp::section(l, "GOMME MONTATE");
    sp::rowNav(l, "Tipo", []() { return string(tyre::seasonName(static_cast<tyre::Season>(tyre::config().season))); }, []() {
        sp::choice("Gomme montate", {"Estive", "Invernali", "4 stagioni"},
                   []() { return static_cast<int>(tyre::config().season) - 1; },
                   [](int i) { tyre::setSeason(static_cast<tyre::Season>(i + 1), false); });
    });
    sp::rowNav(l, "Misura", []() { const auto c = tyre::config(); return c.size[0] ? string(c.size) : string("scrivila qui"); }, []() {
        sp::textInput("Misura (scritta sul fianco)", tyre::config().size, false, [](const string& t) { tyre::setSize(t.c_str()); });
    });
    sp::rowValue(l, "Montate", []() {
        const auto c = tyre::config();
        if (!c.mounted_epoch) return string("registra un cambio stagione");
        const uint32_t now = tyre::draft().disp_km_x10;
        const uint32_t km = now >= c.mounted_km_x10 ? (now - c.mounted_km_x10) / 10 : now / 10;
        return fmt("%s \xC2\xB7 %s km fa", day_date(c.mounted_epoch).c_str(), thousands(km).c_str());
    });

    sp::section(l, "PRESSIONE CONSIGLIATA");
    auto rec_row = [l](const char* name, bool front) {
        sp::rowStepper(l, name, [front]() {
            const auto c = tyre::config();
            const uint16_t v = front ? c.rec_front_cbar : c.rec_rear_cbar;
            return v ? fmt("%s bar", bar_txt(v).c_str()) : string("non impostata");
        }, [front]() {
            const auto c = tyre::config();
            uint16_t f = c.rec_front_cbar, r = c.rec_rear_cbar;
            uint16_t& v = front ? f : r;
            v = v ? static_cast<uint16_t>(std::max(100, v - kRecSteps)) : 220;
            tyre::setRecommended(f, r);
        }, [front]() {
            const auto c = tyre::config();
            uint16_t f = c.rec_front_cbar, r = c.rec_rear_cbar;
            uint16_t& v = front ? f : r;
            v = v ? static_cast<uint16_t>(std::min(400, v + kRecSteps)) : 220;
            tyre::setRecommended(f, r);
        });
    };
    rec_row("Anteriori", true);
    rec_row("Posteriori", false);
    sp::rowInfo(l, []() {
        return string("Metti i valori dell'etichetta sullo sportellino del carburante o del libretto, per la tua misura "
                      "e il carico normale. Servono per gli avvisi di gomma sgonfia.");
    });

    sp::section(l, "PROMEMORIA");
    sp::rowToggle(l, "Pressione", []() { return tyre::config().pressure.enabled != 0; },
                  [](bool on) { auto r = tyre::config().pressure; r.enabled = on; tyre::setPressureRule(r); });
    sp::rowStepper(l, "Ogni", []() { return days_text(tyre::config().pressure.every_days); },
                   []() { auto r = tyre::config().pressure; r.every_days = step_list(r.every_days, kDays, 11, -1); if (!r.every_days && !r.every_km) r.every_days = 7; tyre::setPressureRule(r); },
                   []() { auto r = tyre::config().pressure; r.every_days = step_list(r.every_days, kDays, 11, +1); tyre::setPressureRule(r); });
    sp::rowToggle(l, "Battistrada", []() { return tyre::config().tread.enabled != 0; },
                  [](bool on) { auto r = tyre::config().tread; r.enabled = on; tyre::setTreadRule(r); });
    sp::rowStepper(l, "Ogni", []() { return days_text(tyre::config().tread.every_days); },
                   []() { auto r = tyre::config().tread; r.every_days = step_list(r.every_days, kDays, 11, -1); if (!r.every_days && !r.every_km) r.every_days = 30; tyre::setTreadRule(r); },
                   []() { auto r = tyre::config().tread; r.every_days = step_list(r.every_days, kDays, 11, +1); tyre::setTreadRule(r); });
    sp::rowStepper(l, "Oppure ogni", []() { const auto r = tyre::config().tread; return r.every_km ? fmt("%s km", thousands(r.every_km).c_str()) : string("solo a tempo"); },
                   []() { auto r = tyre::config().tread; r.every_km = step_list(r.every_km, kKms, 10, -1); if (!r.every_days && !r.every_km) r.every_km = 1000; tyre::setTreadRule(r); },
                   []() { auto r = tyre::config().tread; r.every_km = step_list(r.every_km, kKms, 10, +1); tyre::setTreadRule(r); });
    sp::rowStepper(l, "Basso sotto (estive)", []() { return mm_txt(tyre::config().low_summer_x10); },
                   []() { const auto c = tyre::config(); tyre::setLowTread(static_cast<uint8_t>(std::max<int>(20, c.low_summer_x10 - 5)), c.low_winter_x10); },
                   []() { const auto c = tyre::config(); tyre::setLowTread(static_cast<uint8_t>(std::min<int>(60, c.low_summer_x10 + 5)), c.low_winter_x10); });
    sp::rowStepper(l, "Basso sotto (invernali)", []() { return mm_txt(tyre::config().low_winter_x10); },
                   []() { const auto c = tyre::config(); tyre::setLowTread(c.low_summer_x10, static_cast<uint8_t>(std::max<int>(20, c.low_winter_x10 - 5))); },
                   []() { const auto c = tyre::config(); tyre::setLowTread(c.low_summer_x10, static_cast<uint8_t>(std::min<int>(60, c.low_winter_x10 + 5))); });
    sp::rowInfo(l, []() {
        return string("Avvisi: 0,3 bar sotto la consigliata = pressione bassa; 0,5 bar sotto o battistrada a 1,6 mm = urgente "
                      "(il popup torna a ogni accensione finch\xC3\xA8 non registri un nuovo controllo). "
                      "\"Avviso a veicolo fermo\" e \"Ripeti dopo\" sono quelli della pagina Manutenzione.");
    });

    const auto v = tyre::list();
    sp::section(l, "REGISTRO GOMME");
    if (v.empty()) sp::rowInfo(l, []() { return string("Ancora nessun controllo: registra il primo per far partire i promemoria."); });
    for (size_t i = 0; i < v.size() && i < 40; ++i) {
        const auto c = v[i];
        const int gi = static_cast<int>(i);
        sp::rowNav(l, day_date(c.epoch).c_str(), [c]() { return tyre_summary(c); }, [gi]() { page_tyre_form(gi); });
    }
    if (v.size() > 40) sp::rowInfo(l, [n = v.size()]() { return fmt("Qui gli ultimi 40 su %u: tutti nel file gomme.csv sulla microSD.", static_cast<unsigned>(n)); });

    sp::section(l, "");
    sp::rowInfo(l, []() {
        return tyre::onSd() ? string("Registro sulla microSD: gomme.bin e gomme.csv (si apre con Excel).")
                            : string("MicroSD assente: si tengono solo gli ultimi 20 controlli.");
    });
    if (!v.empty()) {
        sp::rowAction(l, "Cancella il registro gomme", []() {
            sp::confirm("Cancella registro", "Cancellare tutti i controlli delle gomme? Non si pu\xC3\xB2 annullare.", "Cancella",
                        []() { tyre::clearAll(); reopen_tyres(); }, true);
        }, true);
    }
}

// =========================================================== ORDINE PAGINE
const char* const kDataPageNames[page_order::kData] = {"GUIDA", "TEMPERATURE", "PRESSIONI", "ELETTRICO", "PERSONALE", "CONSUMI"};

void page_order_edit();
lv_obj_t* g_order_btns[page_order::kData][3] = {};   ///< solo per i test: occhio, su, giu'

/// Pulsantino con simbolo (frecce, occhio) dentro una riga dell'ordine pagine
lv_obj_t* order_btn(lv_obj_t* row, int32_t x, const char* sym, bool enabled, lv_event_cb_t cb, int arg) {
    lv_obj_t* b = w::box(row, x, (kRowH - 52) / 2, 60, 52, kTrack, 14);
    lv_obj_t* l = w::label(b, sym, &lv_font_montserrat_22, enabled ? kText : kDim);
    lv_obj_center(l);
    if (!enabled) {
        lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
        return b;
    }
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(b, c(kCardPress), LV_STATE_PRESSED);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, reinterpret_cast<void*>(static_cast<intptr_t>(arg)));
    return b;
}

void order_apply_and_reopen(const page_order::Order& o) {
    setPageOrder(o);
    sp::pop();             // ridisegna la sottopagina con il nuovo ordine
    page_order_edit();
}

int order_arg(lv_event_t* e) { return static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e))); }

void page_order_edit() {
    lv_obj_t* l = sp::push("Ordine pagine");
    const page_order::Order o = pageOrder();
    sp::section(l, "DALLA PRIMA ALL'ULTIMA");
    const int32_t W = sp::rowWidth();
    for (int pos = 0; pos < page_order::kData; ++pos) {
        const int pg = o.order[pos];
        const bool hidden = page_order::isHidden(o, pg);
        lv_obj_t* r = sp::rowCustom(l, kRowH);
        if (!r) return;
        char num[4];
        std::snprintf(num, sizeof(num), "%d", pos + 1);
        lv_obj_t* n = w::label(r, num, fontBody(), kDim);
        lv_obj_set_pos(n, kCardPad, (kRowH - lv_font_get_line_height(fontBody())) / 2);
        lv_obj_t* name = w::label(r, kDataPageNames[pg], fontBody(), hidden ? kDim : kText);
        lv_obj_set_pos(name, kCardPad + 36, (kRowH - lv_font_get_line_height(fontBody())) / 2);
        // a destra: mostra/nascondi, su, giu'
        const int32_t xr = W - kCardPad + 10;
        g_order_btns[pos][2] = order_btn(r, xr - 60, LV_SYMBOL_DOWN, pos < page_order::kData - 1, [](lv_event_t* e) {
            page_order::Order no = pageOrder();
            if (page_order::moveDown(no, order_arg(e))) order_apply_and_reopen(no);
        }, pos);
        g_order_btns[pos][1] = order_btn(r, xr - 128, LV_SYMBOL_UP, pos > 0, [](lv_event_t* e) {
            page_order::Order no = pageOrder();
            if (page_order::moveUp(no, order_arg(e))) order_apply_and_reopen(no);
        }, pos);
        lv_obj_t* eye = order_btn(r, xr - 208, hidden ? LV_SYMBOL_EYE_CLOSE : LV_SYMBOL_EYE_OPEN, true, [](lv_event_t* e) {
            page_order::Order no = pageOrder();
            const int page = order_arg(e);
            if (!page_order::setVisible(no, page, page_order::isHidden(no, page))) {
                sp::message("Ordine pagine", "Almeno una pagina deve restare visibile.");
                return;
            }
            order_apply_and_reopen(no);
        }, pg);
        g_order_btns[pos][0] = eye;
        if (hidden) lv_obj_set_style_text_color(lv_obj_get_child(eye, 0), c(kDim), 0);
    }
    sp::rowInfo(l, []() {
        return string("La prima pagina \xC3\xA8 quella che vedi all'accensione. L'occhio mostra o nasconde una pagina. "
                      "IMPOSTAZIONI resta sempre ultima (e c'\xC3\xA8 sempre la rotellina).");
    });
    sp::section(l, "");
    sp::rowAction(l, "Ripristina ordine predefinito", []() { order_apply_and_reopen(page_order::defaults()); });
}

string order_summary() {
    const page_order::Order& o = pageOrder();
    uint8_t v[page_order::kData];
    const int n = page_order::visible(o, v);
    if (n == page_order::kData && std::memcmp(o.order, page_order::defaults().order, sizeof(o.order)) == 0) return "Predefinito";
    return fmt("Prima: %s", kDataPageNames[v[0]]);
}

// =========================================================== DISPLAY
string hhmm(int m) { return m < 0 ? string("-") : fmt("%02d:%02d", (m / 60) % 24, m % 60); }

void page_display();

void reopen_display() { async::postToUi([]() { sp::pop(); page_display(); }); }

void page_display() {
    lv_obj_t* l = sp::push("Display");
    // --- luminosita': manuale o automatica in base all'ora (non c'e' un sensore di luce)
    sp::section(l, "LUMINOSIT\xC3\x80");
    static const char* const kModes[] = {"Manuale", "Automatica (alba e tramonto)", "Automatica (orari fissi)"};
    sp::rowNav(l, "Modalit\xC3\xA0", []() { return string(kModes[current().bright_mode % 3]); }, []() {
        sp::choice("Luminosit\xC3\xA0", {kModes[0], kModes[1], kModes[2]}, []() { return static_cast<int>(current().bright_mode); },
                   [](int i) {
                       setBrightnessMode(static_cast<uint8_t>(i));
                       if (i == 0) setBrightness(current().brightness);   // torna subito alla manuale
                       brightness::refreshNow();
                       reopen_display();   // mostra le regolazioni della modalita' scelta
                   });
    });
    const uint8_t mode = current().bright_mode;
    if (mode == 0) {
        sp::rowSlider(l, "Luminosit\xC3\xA0", 10, 100, []() { return static_cast<int>(current().brightness); },
                      [](int v) { previewBrightness(static_cast<uint8_t>(v)); }, [](int v) { setBrightness(static_cast<uint8_t>(v)); });
    } else {
        sp::rowSlider(l, "Di giorno", 10, 100, []() { return static_cast<int>(current().bright_day); },
                      [](int v) { previewBrightness(static_cast<uint8_t>(v)); },
                      [](int v) { setBrightnessDayNight(static_cast<uint8_t>(v), current().bright_night); brightness::refreshNow(); });
        sp::rowSlider(l, "Di notte", 10, 100, []() { return static_cast<int>(current().bright_night); },
                      [](int v) { previewBrightness(static_cast<uint8_t>(v)); },
                      [](int v) { setBrightnessDayNight(current().bright_day, static_cast<uint8_t>(v)); brightness::refreshNow(); });
        if (mode == 2) {
            sp::rowStepper(l, "Giorno dalle", []() { return hhmm(current().day_from_min); },
                           []() { setDayNightTimes((current().day_from_min + 1440 - 15) % 1440, current().night_from_min); },
                           []() { setDayNightTimes((current().day_from_min + 15) % 1440, current().night_from_min); });
            sp::rowStepper(l, "Notte dalle", []() { return hhmm(current().night_from_min); },
                           []() { setDayNightTimes(current().day_from_min, (current().night_from_min + 1440 - 15) % 1440); },
                           []() { setDayNightTimes(current().day_from_min, (current().night_from_min + 15) % 1440); });
        } else {
            sp::rowValue(l, "Alba \xC2\xB7 tramonto oggi", []() {
                const auto st = brightness::status();
                return st.time_valid ? hhmm(st.sunrise_min) + " \xC2\xB7 " + hhmm(st.sunset_min) : string("ora non impostata");
            });
            sp::rowStepper(l, "Latitudine", []() { return fmt("%.1f\xC2\xB0", current().lat_x100 / 100.0f); },
                           []() { setLocation(current().lat_x100 - 50, current().lon_x100); },
                           []() { setLocation(current().lat_x100 + 50, current().lon_x100); });
            sp::rowStepper(l, "Longitudine", []() { return fmt("%.1f\xC2\xB0", current().lon_x100 / 100.0f); },
                           []() { setLocation(current().lat_x100, current().lon_x100 - 50); },
                           []() { setLocation(current().lat_x100, current().lon_x100 + 50); });
        }
        sp::rowValue(l, "Adesso", []() {
            const auto st = brightness::status();
            if (!st.time_valid) return string("ora non valida: manuale");
            return fmt("%s \xC2\xB7 %u%%", st.is_day ? "giorno" : "notte", st.current);
        });
        sp::rowInfo(l, []() {
            return string("Il passaggio tra giorno e notte e' graduale (circa 45 secondi). Serve l'ora giusta: "
                          "Impostazioni > Data e ora.");
        });
    }
    sp::section(l, "SCHERMO");
    sp::rowNav(l, "Orientamento", []() {
        const auto o = current().screen_orientation;
        return string(o == ScreenOrientation::Landscape ? "Orizzontale" : o == ScreenOrientation::Portrait ? "Verticale" : "Verticale capovolto");
    }, []() {
        sp::choice("Orientamento", {"Orizzontale", "Verticale", "Verticale capovolto"},
                   []() { return static_cast<int>(current().screen_orientation); },
                   [](int i) {
                       if (i == static_cast<int>(current().screen_orientation)) return;
                       setScreenOrientation(static_cast<ScreenOrientation>(i));
                       sp::confirm("Orientamento", "Il nuovo orientamento si applica al riavvio.", "Riavvia ora", []() { esp_restart(); }, false);
                   });
    });
    sp::section(l, "INTERFACCIA");
    sp::rowNav(l, "Ordine pagine", []() { return order_summary(); }, []() { page_order_edit(); });
    sp::rowNav(l, "Stile interfaccia", []() { return string(current().ui_style == UiStyle::Racing ? "Moderno" : "Classica"); }, []() {
        sp::choice("Stile interfaccia", {"Classica", "Moderno"}, []() { return static_cast<int>(current().ui_style); }, [](int i) {
            if (i == static_cast<int>(current().ui_style)) return;
            setUiStyle(static_cast<UiStyle>(i));
            sp::confirm("Stile interfaccia", "Lo stile si applica al riavvio.", "Riavvia ora", []() { esp_restart(); }, false);
        });
    });
    sp::rowNav(l, "Sfondo", []() { return string(background::kNames[current().ui_background % background::Count]); }, []() {
        std::vector<std::string> names(background::kNames, background::kNames + background::Count);
        sp::choice("Sfondo", names, []() { return static_cast<int>(current().ui_background); }, [](int i) {
            setUiBackground(static_cast<uint8_t>(i));
            background::apply(static_cast<uint8_t>(i));   // subito, senza riavvio
        });
    });
    sp::rowNav(l, "Colore accento", []() { return string(theme::kAccentNames[current().ui_accent & 3]); }, []() {
        sp::choice("Colore accento", {"Bianco", "Rosso Abarth", "Azzurro ghiaccio", "Ambra"},
                   []() { return static_cast<int>(current().ui_accent); },
                   [](int i) {
                       if (i == current().ui_accent) return;
                       setUiAccent(static_cast<uint8_t>(i));
                       sp::confirm("Colore accento", "Il colore si applica al riavvio.", "Riavvia ora", []() { esp_restart(); }, false);
                   });
    });
    sp::rowStepper(l, "Zona rossa giri", []() { return fmt("%u", current().redline_rpm); },
                   []() { setRedlineRpm(static_cast<uint16_t>(current().redline_rpm - 250)); },
                   []() { setRedlineRpm(static_cast<uint16_t>(current().redline_rpm + 250)); });
    sp::rowNav(l, "Sfondo (Classica)", []() {
        static const char* n[] = {"Originale", "Carbonio", "Scacchi", "Tricolore", "Scorpione", "Asfalto"};
        return string(n[static_cast<int>(current().bg_texture) % 6]);
    }, []() {
        sp::choice("Sfondo (Classica)", {"Originale", "Carbonio", "Scacchi", "Tricolore", "Scorpione", "Asfalto"},
                   []() { return static_cast<int>(current().bg_texture); },
                   [](int i) { setBgTexture(static_cast<BgTexture>(i)); });
    });
}

// =========================================================== UNITA'
void page_unita() {
    lv_obj_t* l = sp::push("Unit\xC3\xA0 di misura");
    sp::section(l, "UNIT\xC3\x80");
    sp::rowNav(l, "Temperatura", []() { return string(current().temp_unit == TempUnit::Celsius ? "\xC2\xB0" "C" : "\xC2\xB0" "F"); }, []() {
        sp::choice("Temperatura", {"Celsius (\xC2\xB0" "C)", "Fahrenheit (\xC2\xB0" "F)"}, []() { return static_cast<int>(current().temp_unit); },
                   [](int i) { setTempUnit(static_cast<TempUnit>(i)); });
    });
    sp::rowNav(l, "Velocit\xC3\xA0", []() { return string(current().speed_unit == SpeedUnit::KmH ? "km/h" : "mph"); }, []() {
        sp::choice("Velocit\xC3\xA0", {"Chilometri orari (km/h)", "Miglia orarie (mph)"}, []() { return static_cast<int>(current().speed_unit); },
                   [](int i) { setSpeedUnit(static_cast<SpeedUnit>(i)); });
    });
    sp::rowNav(l, "Pressione", []() {
        const auto p = current().pressure_unit;
        return string(p == PressureUnit::Kpa ? "kPa" : p == PressureUnit::Bar ? "bar" : "kPa + bar");
    }, []() {
        sp::choice("Pressione", {"kPa", "bar", "kPa + bar"}, []() { return static_cast<int>(current().pressure_unit); },
                   [](int i) { setPressureUnit(static_cast<PressureUnit>(i)); });
    });
}

// =========================================================== ALLARMI
const char* const kAutoClose[] = {"Solo OK", "3 s", "5 s", "10 s", "15 s"};
const uint8_t kAutoCloseSec[] = {0, 3, 5, 10, 15};
int auto_close_idx(uint8_t s) { for (int i = 0; i < 5; ++i) if (kAutoCloseSec[i] == s) return i; return 0; }

void page_rule(config::AlertType t) {
    auto* r = config::alerts().getRule(t);
    if (!r) return;
    lv_obj_t* l = sp::push(r->name.c_str());
    sp::section(l, "ALLARME");
    sp::rowToggle(l, "Attivo", [t]() { auto* x = config::alerts().getRule(t); return x && x->enabled; },
                  [t](bool v) { config::alerts().setRuleEnabled(t, v); });
    // passo e formato in base al tipo di allarme
    float step = 1.0f;
    const char* f1 = "%.0f";
    if (t == config::AlertType::HighBoostPressure) { step = 0.05f; f1 = "%.2f bar"; }
    else if (t == config::AlertType::LowBatteryVoltage) { step = 0.1f; f1 = "%.1f V"; }
    else if (t == config::AlertType::ColdEngineRpm) { step = 100.0f; f1 = "%.0f giri"; }
    else f1 = "%.0f \xC2\xB0" "C";
    const string fmt1 = f1;
    sp::rowStepper(l, t == config::AlertType::ColdEngineRpm ? "Giri massimi" : "Soglia",
                   [t, fmt1]() { auto* x = config::alerts().getRule(t); return x ? fmt(fmt1.c_str(), x->threshold1) : string("-"); },
                   [t, step]() { auto* x = config::alerts().getRule(t); if (x) config::alerts().setRuleThreshold1(t, x->threshold1 - step); },
                   [t, step]() { auto* x = config::alerts().getRule(t); if (x) config::alerts().setRuleThreshold1(t, x->threshold1 + step); });
    if (t == config::AlertType::ColdEngineRpm) {
        sp::rowStepper(l, "Acqua sotto",
                       [t]() { auto* x = config::alerts().getRule(t); return x ? fmt("%.0f \xC2\xB0" "C", x->threshold2) : string("-"); },
                       [t]() { auto* x = config::alerts().getRule(t); if (x) config::alerts().setRuleThreshold2(t, x->threshold2 - 1); },
                       [t]() { auto* x = config::alerts().getRule(t); if (x) config::alerts().setRuleThreshold2(t, x->threshold2 + 1); });
    }
    sp::rowNav(l, "Chiusura automatica", [t]() { auto* x = config::alerts().getRule(t); return string(kAutoClose[auto_close_idx(x ? x->auto_close_sec : 0)]); }, [t]() {
        sp::choice("Chiusura automatica", {kAutoClose, kAutoClose + 5},
                   [t]() { auto* x = config::alerts().getRule(t); return auto_close_idx(x ? x->auto_close_sec : 0); },
                   [t](int i) { config::alerts().setRuleAutoClose(t, kAutoCloseSec[i]); });
    });
    sp::rowAction(l, "Prova allarme", [t]() {
        auto* x = config::alerts().getRule(t);
        if (x) config::alerts().triggerAlertPopup(*x, x->threshold1 + (t == config::AlertType::ColdEngineRpm ? 300.0f : 5.0f), x->threshold2 - 10.0f, true);
    });
}

void page_custom_rule(uint8_t id);

string op_name(config::AlertOp o) { return o == config::AlertOp::GreaterThan ? "maggiore di" : o == config::AlertOp::LessThan ? "minore di" : "uguale a"; }

void page_custom_rule(uint8_t id) {
    auto* r = config::alerts().getCustomRule(id);
    if (!r) return;
    lv_obj_t* l = sp::push(r->name.c_str());
    auto rule = [id]() { return config::alerts().getCustomRule(id); };
    sp::section(l, "ALLARME PERSONALIZZATO");
    sp::rowToggle(l, "Attivo", [rule]() { auto* x = rule(); return x && x->enabled; },
                  [rule](bool v) { if (auto* x = rule()) { x->enabled = v; config::alerts().saveCustomRules(); } });
    sp::rowNav(l, "Nome", [rule]() { auto* x = rule(); return x ? x->name : string(); }, [rule]() {
        auto* x = rule();
        if (!x) return;
        sp::textInput("Nome allarme", x->name, false, [rule](const string& t) { if (auto* y = rule()) { y->name = t; config::alerts().saveCustomRules(); } }, "Salva");
    });
    sp::rowNav(l, "Grandezza", [rule]() { auto* x = rule(); const auto* mi = x ? metricInfo(x->metric) : nullptr; return string(mi ? mi->long_name : "-"); }, [rule]() {
        size_t n = 0;
        const MetricInfo* cat = metricCatalog(n);
        std::vector<string> names;
        for (size_t i = 0; i < n; ++i) names.push_back(cat[i].long_name);
        sp::choice("Grandezza", names,
                   [rule, cat, n]() { auto* x = rule(); for (size_t i = 0; i < n; ++i) if (x && cat[i].metric == x->metric) return static_cast<int>(i); return -1; },
                   [rule, cat](int i) { if (auto* x = rule()) { x->metric = cat[i].metric; config::alerts().saveCustomRules(); } });
    });
    sp::rowNav(l, "Condizione", [rule]() { auto* x = rule(); return x ? op_name(x->op) : string(); }, [rule]() {
        sp::choice("Condizione", {"maggiore di", "minore di", "uguale a"}, [rule]() { auto* x = rule(); return x ? static_cast<int>(x->op) : 0; },
                   [rule](int i) { if (auto* x = rule()) { x->op = static_cast<config::AlertOp>(i); config::alerts().saveCustomRules(); } });
    });
    auto step_of = [rule]() {
        auto* x = rule();
        if (!x) return 1.0f;
        const auto* mi = metricInfo(x->metric);
        if (x->metric == data::Metric::Rpm) return 100.0f;
        return (mi && mi->decimals >= 2) ? 0.05f : (mi && mi->decimals == 1) ? 0.1f : 1.0f;
    };
    sp::rowStepper(l, "Soglia", [rule]() { auto* x = rule(); return x ? fmt("%.2f", x->threshold) : string("-"); },
                   [rule, step_of]() { if (auto* x = rule()) { x->threshold -= step_of(); config::alerts().saveCustomRules(); } },
                   [rule, step_of]() { if (auto* x = rule()) { x->threshold += step_of(); config::alerts().saveCustomRules(); } });
    sp::rowNav(l, "Messaggio", [rule]() { auto* x = rule(); return x ? x->custom_text : string(); }, [rule]() {
        auto* x = rule();
        if (!x) return;
        sp::textInput("Messaggio", x->custom_text, false, [rule](const string& t) { if (auto* y = rule()) { y->custom_text = t; config::alerts().saveCustomRules(); } }, "Salva");
    });
    sp::rowNav(l, "Chiusura automatica", [rule]() { auto* x = rule(); return string(kAutoClose[auto_close_idx(x ? x->auto_close_sec : 0)]); }, [rule]() {
        sp::choice("Chiusura automatica", {kAutoClose, kAutoClose + 5}, [rule]() { auto* x = rule(); return auto_close_idx(x ? x->auto_close_sec : 0); },
                   [rule](int i) { if (auto* x = rule()) { x->auto_close_sec = kAutoCloseSec[i]; config::alerts().saveCustomRules(); } });
    });
    sp::rowAction(l, "Prova", [rule]() { if (auto* x = rule()) config::alerts().triggerCustomAlertPopup(*x, x->threshold + 10.0f, true); });
    sp::rowAction(l, "Elimina allarme", [id]() {
        sp::confirm("Elimina allarme", "L'allarme personalizzato verra' eliminato.", "Elimina", [id]() {
            config::alerts().removeCustomRule(id);
            sp::pop();
        }, true);
    }, true);
}

void page_allarmi() {
    lv_obj_t* l = sp::push("Allarmi");
    sp::section(l, "AVVISI A SCHERMO");
    sp::rowToggle(l, "Avvisi a schermo", []() { return current().alerts_onscreen; }, [](bool v) { setAlertsOnScreen(v); });
    sp::rowToggle(l, "Avvisi dentro le Impostazioni", []() { return current().alerts_in_setup; }, [](bool v) { setAlertsInSetup(v); });
    sp::rowInfo(l, []() {
        return string("Nelle Impostazioni gli avvisi non coprono quello che stai facendo: compaiono quando esci. "
                      "Gli allarmi critici (es. acqua o olio troppo caldi) si vedono sempre, come striscia "
                      "in alto che non blocca il tocco.");
    });
    sp::section(l, "ALLARMI STANDARD");
    for (const auto& r : config::alerts().rules()) {
        const auto t = r.type;
        sp::rowNav(l, r.name.c_str(), [t]() { auto* x = config::alerts().getRule(t); return string(x && x->enabled ? "Attivo" : "Spento"); },
                   [t]() { page_rule(t); });
    }
    sp::section(l, "ALLARMI PERSONALIZZATI");
    for (const auto& r : config::alerts().customRules()) {
        const uint8_t id = r.id;
        sp::rowNav(l, r.name.c_str(), [id]() { auto* x = config::alerts().getCustomRule(id); return string(x && x->enabled ? "Attivo" : "Spento"); },
                   [id]() { page_custom_rule(id); });
    }
    sp::rowAction(l, "+ Nuovo allarme", []() {
        auto* r = config::alerts().addCustomRule();
        if (!r) { sp::message("Allarmi", "Numero massimo di allarmi personalizzati raggiunto."); return; }
        config::alerts().saveCustomRules();
        const uint8_t id = r->id;
        sp::pop();
        page_allarmi();
        page_custom_rule(id);
    });

    sp::section(l, "RISCALDAMENTO OLIO");
    sp::rowToggle(l, "Protezione motore freddo", []() { return current().oil_warmup_enabled; }, [](bool v) { setOilWarmupEnabled(v); });
    sp::rowStepper(l, "Acqua a regime", []() { return fmt("%.0f \xC2\xB0" "C", current().oil_warmup_water_temp); },
                   []() { setOilWarmupWaterTemp(current().oil_warmup_water_temp - 1); },
                   []() { setOilWarmupWaterTemp(current().oil_warmup_water_temp + 1); });
    sp::rowStepper(l, "Tempo olio", []() { const unsigned v = current().oil_warmup_countdown_sec; return fmt("%u:%02u min", v / 60, v % 60); },
                   []() { const auto v = current().oil_warmup_countdown_sec; setOilWarmupCountdownSec(v > 90 ? v - 30 : 60); },
                   []() { setOilWarmupCountdownSec(current().oil_warmup_countdown_sec + 30); });
    sp::rowStepper(l, "Giri max a freddo", []() { return fmt("%.0f", current().oil_cold_rpm_limit); },
                   []() { setOilColdRpmLimit(current().oil_cold_rpm_limit - 100); },
                   []() { setOilColdRpmLimit(current().oil_cold_rpm_limit + 100); });
    sp::rowToggle(l, "Olio virtuale in plancia", []() { return current().oil_virtual_temp_display; }, [](bool v) { setOilVirtualTempDisplay(v); });
    sp::rowAction(l, "Prova allarme freddo", []() { warmup::warmup_mgr().triggerColdAlert(3400.0f, 52.0f, true); });
    sp::rowAction(l, "Prova olio in temperatura", []() { warmup::warmup_mgr().triggerReadyAlert(true); });
    sp::rowAction(l, "Riavvia ciclo riscaldamento", []() { warmup::warmup_mgr().resetCycle(); });
}

// =========================================================== DIAGNOSTICA ECU
void page_dtc() {
    lv_obj_t* l = sp::push("Diagnostica ECU");
    sp::section(l, "CODICI ERRORE");
    sp::rowAction(l, "Leggi errori (DTC)", []() {
        if (!async::runInWorker([]() {
                std::vector<obd::DtcItem> codes;
                string msg;
                const bool ok = obd::obd().readDtcCodes(codes, msg);
                async::postToUi([codes, msg, ok]() {
                    lv_obj_t* r = sp::push("Errori ECU");
                    sp::section(r, ok ? "RISULTATO" : "ERRORE");
                    sp::rowInfo(r, [msg]() { return msg; });
                    for (const auto& c : codes) {
                        const string t = c.code + "\n" + c.description;
                        sp::rowInfo(r, [t]() { return t; });
                    }
                });
            })) return;
        sp::message("Diagnostica", "Lettura errori in corso...");
    });
    sp::rowAction(l, "Cancella errori e spia motore", []() {
        string why;
        if (!obd::obd().dtcClearAllowed(why)) { sp::message("Cancellazione non consentita", why); return; }
        sp::confirm("Cancella errori (1/2)", "Azzerare la memoria errori della centralina? La spia motore (MIL) si spegnera'.", "Continua", []() {
            sp::confirm("Conferma definitiva (2/2)",
                        "Verranno cancellati anche i freeze frame e azzerati i monitor di prontezza: la revisione puo' non passare "
                        "finche' non si completano di nuovo guidando.", "Cancella ora", []() {
                if (!async::runInWorker([]() {
                        string msg;
                        obd::obd().clearDtcCodes(msg);  // ricontrolla giri e velocita'
                        async::postToUi([msg]() { sp::message("Esito", msg); });
                    })) return;
                sp::message("Diagnostica", "Cancellazione in corso...");
            }, true);
        }, true);
    }, true);
    sp::rowInfo(l, []() { return string("La cancellazione e' consentita solo a motore spento e auto ferma, con il quadro acceso."); });
}

// =========================================================== DATA E ORA
void page_data() {
    lv_obj_t* l = sp::push("Data e ora");
    auto& rtc = storage::rtc();
    sp::section(l, "OROLOGIO");
    sp::rowValue(l, "Ora attuale", []() { return storage::rtc().getFormattedTime("%H:%M:%S"); });
    sp::rowValue(l, "Data", []() { return storage::rtc().getFormattedTime("%d/%m/%Y"); });
    sp::rowInfo(l, []() {
        auto& r = storage::rtc();
        return fmt("Chip: %s (0x%02X)\nBatteria tampone: %s", r.getChipName(), r.getI2cAddress(), r.isBatteryOk() ? "OK" : "da controllare");
    });
    (void)rtc;
    sp::section(l, "REGOLAZIONE");
    sp::rowStepper(l, "Ore", []() { return storage::rtc().getFormattedTime("%H"); },
                   []() { storage::rtc().adjustHours(-1); }, []() { storage::rtc().adjustHours(1); });
    sp::rowStepper(l, "Minuti", []() { return storage::rtc().getFormattedTime("%M"); },
                   []() { storage::rtc().adjustMinutes(-1); }, []() { storage::rtc().adjustMinutes(1); });
    sp::rowAction(l, "Azzera secondi (:00)", []() { storage::rtc().resetSeconds(); });
    sp::rowStepper(l, "Giorno", []() { return storage::rtc().getFormattedTime("%d"); },
                   []() { storage::rtc().adjustDays(-1); }, []() { storage::rtc().adjustDays(1); });
    sp::rowStepper(l, "Mese", []() { return storage::rtc().getFormattedTime("%m"); },
                   []() { storage::rtc().adjustMonths(-1); }, []() { storage::rtc().adjustMonths(1); });
    sp::rowStepper(l, "Anno", []() { return storage::rtc().getFormattedTime("%Y"); },
                   []() { storage::rtc().adjustYears(-1); }, []() { storage::rtc().adjustYears(1); });
    sp::section(l, "SINCRONIZZAZIONE");
    sp::rowAction(l, "Sincronizza via Wi-Fi (NTP)", []() {
        if (!wifi::WifiManager::instance().isConnected()) { sp::message("NTP", "Serve una rete Wi-Fi con accesso a internet."); return; }
        storage::rtc().enableNtpSync();
        sp::message("NTP", "Sincronizzazione avviata.");
    });
    sp::rowAction(l, "Ripristina data del firmware", []() {
        sp::confirm("Data e ora", "Imposta data e ora della compilazione del firmware?", "Ripristina", []() { storage::rtc().setTimeFromCompile(); }, false);
    });
}

// =========================================================== MICROSD
void page_sd() {
    lv_obj_t* l = sp::push("MicroSD e log");
    sp::section(l, "SCHEDA");
    sp::rowInfo(l, []() {
        auto& sd = storage::sd();
        if (!sd.isMounted()) return string("Scheda non montata.");
        return fmt("Capacit\xC3\xA0: %.1f GB\nLibero: %.1f GB\nFile di log: %u (%.1f MB)\nLog attivo: %s",
                   sd.getTotalSizeMB() / 1024.0, sd.getFreeSizeMB() / 1024.0, (unsigned)sd.getLogFileCount(),
                   sd.getLogFilesTotalBytes() / 1048576.0, sd.getActiveLogPath());
    });
    sp::rowAction(l, "Monta / rimonta la scheda", []() {
        if (!async::runInWorker([]() {
                storage::telemetry::pause();
                const bool ok = storage::sd().remount();
                storage::telemetry::resume();
                async::postToUi([ok]() { sp::message("MicroSD", ok ? "Scheda montata." : "Scheda non trovata o non leggibile."); });
            })) return;
        sp::message("MicroSD", "Montaggio in corso...");
    });
    sp::rowAction(l, "Test velocit\xC3\xA0", []() {
        if (!async::runInWorker([]() {
                float wr = 0, rd = 0;
                const bool ok = storage::sd().runBenchmark(&wr, &rd);
                async::postToUi([ok, wr, rd]() {
                    sp::message("Test MicroSD", ok ? fmt("Scrittura: %.1f MB/s\nLettura: %.1f MB/s", wr, rd) : string("Errore durante il test."));
                });
            })) return;
        sp::message("Test MicroSD", "Test in corso (512 KB)...");
    });
    sp::section(l, "TELEMETRIA");
    sp::rowAction(l, "Nuova sessione di log", []() {
        storage::telemetry::pause();
        const bool ok = storage::sd().startNewLogSession();
        storage::telemetry::resume();
        sp::message("Telemetria", ok ? fmt("Nuovo file: %s", storage::sd().getActiveLogPath()) : string("MicroSD non disponibile."));
    });
    sp::rowAction(l, "Svuota vecchi log", []() {
        sp::confirm("Svuota log", "Eliminare tutti i file di log CSV dalla MicroSD? L'operazione non si puo' annullare.", "Elimina", []() {
            storage::telemetry::pause();
            storage::sd().clearLogs();
            storage::telemetry::resume();
        }, true);
    }, true);
    sp::section(l, "AGGIORNAMENTO FIRMWARE");
    sp::rowAction(l, "Aggiorna da MicroSD", []() {
        struct stat st;
        const bool found = (stat("/sdcard/update.bin", &st) == 0 && st.st_size > 100000) ||
                           (stat("/sdcard/firmware.bin", &st) == 0 && st.st_size > 100000);
        if (!found) { sp::message("Aggiornamento", "Nessun file update.bin o firmware.bin valido nella radice della MicroSD."); return; }
        sp::confirm("Aggiornamento", "Trovato un firmware sulla MicroSD. Installarlo? Il display si riavviera' da solo. Non spegnere l'auto.", "Installa", []() {
            if (!async::runInWorker([]() {
                    const bool ok = ota::ota().checkAndApplySdUpdate(nullptr);  // riavvia da solo se va a buon fine
                    async::postToUi([ok]() { if (!ok) sp::message("Aggiornamento", "File non valido per questo display o errore di scrittura."); });
                })) return;
            sp::message("Aggiornamento", "Installazione in corso, non spegnere...");
        }, false);
    });
}

// =========================================================== WEB SERVER
void page_web() {
    lv_obj_t* l = sp::push("Web Server");
    sp::section(l, "WEB SERVER");
    sp::rowValue(l, "Stato", []() { return string(web::isRunning() ? "Attivo" : "Spento"); });
    sp::rowValue(l, "Indirizzo", []() { return web::getServerUrl(); });
    sp::rowAction(l, "Avvia / arresta", []() {
        if (web::isRunning()) { web::stopServer(); return; }
        if (wifi::WifiManager::instance().isConnected()) { start_web_server(); return; }
        // non collegato: si collega all'ultima rete "internet" salvata, altrimenti propone di cercarne una
        links::WifiEntry e;
        if (links::lastWifi(WifiRole::Internet, e)) {
            g_web_after_connect = true;
            wifi_connect_checked(e.ssid, e.pass, e.role);
            return;
        }
        sp::confirm("Web Server", "Il display non e' collegato a nessuna rete Wi-Fi. Vuoi cercarne una (casa o hotspot del telefono)?",
                    "Cerca reti", []() { g_web_after_connect = true; wifi_scan(); }, false);
    });
    sp::section(l, "RETE");
    sp::rowValue(l, "Collegato a", []() {
        auto& wm = wifi::WifiManager::instance();
        return wm.isConnected() ? wm.getCurrentSSID() : string("nessuna rete");
    });
    sp::rowAction(l, "Collega a una rete", []() { g_web_after_connect = true; wifi_scan(); });
    sp::rowInfo(l, []() {
        return string("Dal browser di telefono o PC puoi scaricare i log CSV e aggiornare il firmware. "
                      "Il server si spegne da solo dopo 10 minuti.");
    });
}

// =========================================================== SISTEMA
void page_sistema() {
    lv_obj_t* l = sp::push("Sistema");
    sp::section(l, "INFORMAZIONI");
    sp::rowInfo(l, []() {
        esp_chip_info_t ci;
        esp_chip_info(&ci);
        return fmt("ESP32-P4 rev %d \xC2\xB7 IDF %s\nSRAM libera: %u KB \xC2\xB7 PSRAM libera: %u KB\nPartizione attiva: %s\nFirmware: %s %s",
                   ci.revision, esp_get_idf_version(),
                   (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                   (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                   ota::ota().getCurrentPartitionName().c_str(), __DATE__, __TIME__);
    });
    sp::rowInfo(l, []() {
        return fmt("Letture OBD: %lu ok \xC2\xB7 %lu errori\nFrame CAN: %lu \xC2\xB7 errori %lu\nTouch: %lu letture vuote corrette",
                   (unsigned long)obd::obd().successfulReads(), (unsigned long)obd::obd().failedReads(),
                   (unsigned long)can::can().totalRxFrames(), (unsigned long)can::can().totalErrors(),
                   (unsigned long)lvgl_port_touch_bridged_count());
    });
    sp::section(l, "STRUMENTI");
    sp::rowToggle(l, "Modalit\xC3\xA0 debug", []() { return current().debug_mode; }, [](bool v) { setDebugMode(v); });
    sp::rowToggle(l, "Simulazione dati", []() { return current().demo_mode && current().debug_mode; }, [](bool v) {
        if (!current().debug_mode) { sp::message("Simulazione", "Attiva prima la Modalit\xC3\xA0 debug."); sp::refresh(); return; }
        setDemoMode(v);
    });
    sp::rowAction(l, "Riavvia il display", []() {
        sp::confirm("Riavvio", "Riavviare il display adesso?", "Riavvia", []() { esp_restart(); }, false);
    });
    sp::section(l, "LICENZA");
    sp::rowInfo(l, []() {
        return string("Abarth Dashboard \xC2\xB7 (C) 2026 Emil. Tutti i diritti riservati.\n"
                      "Font Manrope: SIL Open Font License 1.1. Grafica LVGL (MIT).");
    });
}

// =========================================================== MANOMETRI CLASSICA
// (non piu' nell'elenco della UI Moderno: resta nelle Impostazioni della Classica)
[[maybe_unused]]
void page_manometri() {
    lv_obj_t* l = sp::push("Manometri (Classica)");
    sp::section(l, "SCHEDA PERSONALIZZATA");
    sp::rowToggle(l, "Mostra scheda Custom", []() { return isCustomTabEnabled(); }, [](bool v) { setCustomTabEnabled(v); });
    sp::section(l, "INDICATORI VISIBILI");
    size_t n = 0;
    const MetricInfo* cat = metricCatalog(n);
    for (size_t i = 0; i < n; ++i) {
        const auto m = cat[i].metric;
        sp::rowToggle(l, cat[i].long_name, [m]() { return isMetricVisible(m); }, [m](bool v) { setMetricVisible(m, v); });
    }
    sp::rowInfo(l, []() { return string("Valgono per le pagine della UI Classica. Nella UI Moderno usa la pagina PERSONALE."); });
}

struct Cat { const char* name; void (*open)(); };
const Cat kCats[] = {
    {"Collegamento", page_collegamento},
    {"CAN diretto", page_can},
    {"Schema collegamenti", page_schema},
    {"Display", page_display},
    {"Unit\xC3\xA0 di misura", page_unita},
    {"Allarmi", page_allarmi},
    {"Consumi e rifornimenti", page_fuel},
    {"Manutenzione", page_maint},
    {"Diagnostica ECU", page_dtc},
    {"Data e ora", page_data},
    {"MicroSD e log", page_sd},
    {"Web Server", page_web},
    {"Sistema", page_sistema},
};
}  // namespace

void build(lv_obj_t* host, int32_t w, int32_t h) {
    sp::init(host, w, h);
    g_root = sp::pushRoot();
    sp::section(g_root, "IMPOSTAZIONI");
    for (const auto& c : kCats) {
        sp::rowNav(g_root, c.name, nullptr, c.open);
    }
}

void update(int64_t now_ms) {
    static int64_t last = 0;
    if (now_ms - last >= 500) {
        last = now_ms;
        sp::refresh();
    }
}

bool inSubPage() { return sp::depth() > 0; }
void closeSubPages() { sp::popAll(); }
lv_obj_t* rootList() { return g_root; }
int debugDepth() { return sp::depth(); }
lv_obj_t* debugTopList() { return sp::topList(); }
void debugOpenPageOrder() { page_order_edit(); }
void debugWifiScan() { g_web_after_connect = false; wifi_scan(); }
void debugWebStart() {
    page_web();
    if (!web::isRunning() && !wifi::WifiManager::instance().isConnected()) {
        links::WifiEntry e;
        if (!links::lastWifi(WifiRole::Internet, e))
            sp::confirm("Web Server", "Il display non e' collegato a nessuna rete Wi-Fi. Vuoi cercarne una (casa o hotspot del telefono)?",
                        "Cerca reti", []() { g_web_after_connect = true; wifi_scan(); }, false);
    }
}
lv_obj_t* debugOrderButton(int pos, int which) {
    return (pos >= 0 && pos < page_order::kData && which >= 0 && which < 3) ? g_order_btns[pos][which] : nullptr;
}
int debugCategoryCount() { return static_cast<int>(sizeof(kCats) / sizeof(kCats[0])); }
bool debugScrollBottom() {
    lv_obj_t* l = sp::topList();
    if (!l || lv_obj_get_scroll_bottom(l) <= 0) return false;
    lv_obj_scroll_to_y(l, lv_obj_get_scroll_y(l) + lv_obj_get_scroll_bottom(l), LV_ANIM_OFF);
    return true;
}
void openFuel(int counter) {
    sp::popAll();
    showPage(Page::Setup);
    page_fuel();
    if (counter == kOpenEco) page_eco();
    else if (counter >= 0) page_trip_counter(counter);
}

void openMaint(int fluid) {
    sp::popAll();
    showPage(Page::Setup);
    page_maint();
    if (fluid >= 0 && fluid < maint::kFluids) page_check_form(static_cast<maint::Fluid>(fluid), -1);
}

void openTyres(bool form) {
    sp::popAll();
    showPage(Page::Setup);
    page_maint();
    page_tyres();
    if (form) page_tyre_form(-1);
}

void debugOpen(int n) {
    sp::popAll();
    if (n >= 0 && n < static_cast<int>(sizeof(kCats) / sizeof(kCats[0]))) kCats[n].open();
}

}  // namespace abarth::ui_v2::settings_pages
