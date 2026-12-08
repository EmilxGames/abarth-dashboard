#pragma once
/**
 * @file maint_log.h
 * @brief Manutenzione: controlli dei liquidi (olio motore, liquido
 *        refrigerante, liquido freni), registro dei controlli e promemoria.
 *
 * Registro, regole dei promemoria e "Piu' tardi" stanno in un solo file su
 * microSD (/sdcard/manutenzione.bin, salvataggio resistente al taglio di
 * corrente) con una copia leggibile /sdcard/manutenzione.csv (Excel). Senza
 * microSD: regole e ultimi 20 controlli in NVS. Si scrive solo dopo un tocco
 * dell'utente (mai durante la guida o all'avvio).
 *
 * Un liquido e' "da controllare" quando dall'ultimo controllo sono passati i
 * giorni scelti oppure i km scelti (vale il primo che arriva). I km sono quelli
 * del contatore Totale del computer di bordo (dati reali, non la simulazione).
 * Il registro e' unico: la simulazione dati non lo tocca.
 */
#include <cstdint>
#include <vector>

namespace abarth::maint {

enum Fluid : uint8_t { Oil = 0, Coolant, Brake, kFluids };

/// Livello letto sull'asta (olio) o tra le tacche MIN/MAX del serbatoio
/// (refrigerante, freni), prima di un eventuale rabbocco.
/// Olio: < MIN, MIN, 1/4, 2/4, 3/4, MAX, > MAX. Serbatoi: sotto MIN, al MIN,
/// sopra MIN, a meta', vicino al MAX, al MAX, sopra MAX.
enum class Level : uint8_t { Unknown = 0, BelowMin, AtMin, Q1, Q2, Q3, Max, AboveMax, kCount };
/// Gravita' dell'ultimo controllo: livello basso non rabboccato
enum class Alarm : uint8_t { None = 0, Low, Urgent };
/// Esito del controllo
enum class Result : uint8_t { NotChecked = 0, Ok, ToppedUp, kCount };
/// Colore del liquido
enum class Color : uint8_t { Unknown = 0, Light, Amber, Dark, Black, Milky, kCount };

constexpr int kMax = 400;        ///< voci nel registro (le piu' vecchie si sovrascrivono)
constexpr int kNoteLen = 48;

struct Check {
    uint32_t epoch = 0;          ///< data e ora (0 = orologio non impostato)
    uint32_t disp_km_x10 = 0;    ///< km del contatore Totale del display al controllo
    uint32_t odo_km = 0;         ///< km del cruscotto (inseriti o stimati; 0 = non noti)
    uint8_t  fluid = Oil;
    uint8_t  level = 0;          ///< Level
    uint8_t  result = 0;         ///< Result
    uint8_t  color = 0;          ///< Color
    uint16_t added_ml = 0;       ///< ml aggiunti (solo con ToppedUp)
    uint8_t  pad[2] = {};
    char     note[kNoteLen] = "";
};

struct Rule {
    uint8_t  enabled = 1;
    uint8_t  pad = 0;
    uint16_t every_days = 30;    ///< 0 = solo a km
    uint16_t every_km = 0;       ///< 0 = solo a tempo
    uint16_t pad2 = 0;
};

struct Config {
    Rule     rule[kFluids];
    uint8_t  popup = 1;          ///< popup quando un liquido e' da controllare
    uint8_t  snooze_hours = 24;  ///< "Piu' tardi" lo ripropone dopo
    uint8_t  pad[2] = {};
    uint32_t snooze_until = 0;   ///< epoch fino a cui il popup tace
    char     oil_type[32] = "";  ///< olio da usare per i rabbocchi (testo libero)
};

/// Stato di un liquido rispetto al suo promemoria
struct Due {
    bool     has_last = false;   ///< almeno un controllo registrato
    uint32_t last_epoch = 0;
    int      days_since = -1;    ///< -1 = non noto
    float    km_since = -1;      ///< -1 = non noto
    int      days_left = 0;      ///< giorni al prossimo (negativo = scaduto da)
    float    km_left = 0;        ///< km al prossimo (negativo = scaduto da)
    bool     by_days = false, by_km = false;   ///< quali scadenze valgono
    bool     due = false;        ///< da controllare adesso
    Level    last_level = Level::Unknown;
    Color    last_color = Color::Unknown;
    Alarm    alarm = Alarm::None;   ///< livello basso all'ultimo controllo e non rabboccato
};

struct Stats {
    uint32_t added_ml_12m = 0;   ///< ml aggiunti negli ultimi 12 mesi
    int      topups_12m = 0;
    float    l_per_1000km = -1;  ///< consumo stimato (-1 = pochi dati)
};

/// Carica registro e regole (dopo l'avvio della microSD)
void init();

const char* fluidName(Fluid f);
const char* levelName(Level l, Fluid f);
/// Livello che fa scattare l'avviso (Urgent: al MIN o sotto; Low: appena sopra il MIN)
Alarm alarmOf(const Check& c);
/// Testo con l'olio da usare (impostato, o "quello indicato sul libretto")
const char* topUpWhat(Fluid f);
const char* colorName(Color c);
/// true se per questo liquido ha senso il colore (olio e freni)
bool hasColor(Fluid f);

Config config();
void setRule(Fluid f, const Rule& r);
void setPopup(bool on);
void setSnoozeHours(uint8_t h);
void setOilType(const char* txt);

/// Registro, dal piu' recente (f = kFluids: tutti i liquidi)
std::vector<Check> list(Fluid f = kFluids);
/// Indice nel registro completo (list()) dell'n-esima voce del liquido f
int globalIndex(Fluid f, int n);
/// Aggiunge un controllo (ordinato per data); azzera il promemoria del liquido
void add(const Check& c);
/// Modifica/cancella la voce idx di list()
void update(int idx, const Check& c);
void remove(int idx);
void clearAll();

Due due(Fluid f);
Stats stats(Fluid f);
/// Km del contatore Totale reale del display (0 se non disponibile)
uint32_t displayKmX10();
/// Km del cruscotto stimati: ultimo inserito + km fatti da allora (0 = non noti)
uint32_t estimatedOdoKm();
/// Nuovo controllo con data, ora e km di adesso
Check draft(Fluid f);

/// Popup: true se c'e' almeno un liquido da controllare (e non e' in pausa)
/// o con livello basso (questo anche in pausa: solo una volta per accensione)
bool popupWanted();
/// "Piu' tardi": nessun popup per snooze_hours (o fino al prossimo avvio senza orologio)
void snooze();
/// Popup gia' mostrato in questa accensione (non lo ripropone finche' non si riavvia o scade)
void markShownThisBoot();
bool shownThisBoot();
/// "Piu' tardi" in corso (vale anche per le gomme)
bool snoozeActive();

/// Incrementato a ogni modifica
uint32_t revision();
/// true se si salva su microSD (altrimenti NVS, solo ultimi controlli)
bool onSd();

}  // namespace abarth::maint
