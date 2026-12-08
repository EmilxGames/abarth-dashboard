#pragma once
/**
 * @file tyre_log.h
 * @brief Manutenzione gomme: pressione delle 4 ruote, battistrada, interventi
 *        (gonfiate, rotazione, cambio stagione...), registro e promemoria.
 *
 * Stessa architettura del registro dei liquidi (config/maint_log.h): un file su
 * microSD (/sdcard/gomme.bin, salvataggio resistente al taglio di corrente) con
 * copia leggibile /sdcard/gomme.csv; senza microSD regole e ultimi 20 controlli
 * in NVS. Si scrive solo dopo un tocco dell'utente. Il popup, l'interruttore
 * "Avviso a veicolo fermo" e il "Piu' tardi" sono quelli dei liquidi: un solo
 * popup per tutta la manutenzione.
 *
 * Pressioni in centesimi di bar (230 = 2,30 bar), battistrada in decimi di mm
 * (65 = 6,5 mm); 0 = non misurato.
 */
#include <cstdint>
#include <vector>

namespace abarth::tyre {

enum Wheel : uint8_t { FL = 0, FR, RL, RR, kWheels };
enum class Season : uint8_t { Unknown = 0, Summer, Winter, AllSeason, kCount };
enum class Alarm : uint8_t { None = 0, Low, Urgent };

/// Interventi (bit, anche piu' di uno)
enum Action : uint8_t { ActInflated = 1, ActRotation = 2, ActSeason = 4, ActRepaired = 8, ActNew = 16 };
constexpr int kActions = 5;
/// Danni visti (bit)
enum Damage : uint8_t { DmgCuts = 1, DmgUneven = 2, DmgNail = 4 };
constexpr int kDamages = 3;

constexpr int kMax = 300;
constexpr int kNoteLen = 48;

struct Check {
    uint32_t epoch = 0;             ///< data e ora (0 = orologio non impostato)
    uint32_t disp_km_x10 = 0;       ///< km del contatore Totale del display
    uint32_t odo_km = 0;            ///< km del cruscotto (0 = non noti)
    uint16_t p_cbar[kWheels] = {};  ///< pressione trovata (0 = non misurata)
    uint8_t  tread_x10[kWheels] = {};   ///< battistrada (0 = non misurato)
    uint8_t  actions = 0;           ///< Action
    uint8_t  damage = 0;            ///< Damage
    uint8_t  season = 0;            ///< gomme montate dopo il controllo (Season)
    uint8_t  pad = 0;
    char     note[kNoteLen] = "";
};

struct Rule {
    uint8_t  enabled = 1;
    uint8_t  pad = 0;
    uint16_t every_days = 30;       ///< 0 = solo a km
    uint16_t every_km = 0;          ///< 0 = solo a tempo
    uint16_t pad2 = 0;
};

struct Config {
    Rule     pressure;
    Rule     tread;
    uint16_t rec_front_cbar = 0;    ///< pressione consigliata (0 = non impostata)
    uint16_t rec_rear_cbar = 0;
    uint8_t  season = 0;            ///< gomme montate adesso (Season)
    uint8_t  low_summer_x10 = 30;   ///< battistrada basso sotto (estive e 4 stagioni)
    uint8_t  low_winter_x10 = 40;   ///< battistrada basso sotto (invernali)
    uint8_t  pad = 0;
    uint32_t mounted_epoch = 0;     ///< quando sono state montate (0 = non noto)
    uint32_t mounted_km_x10 = 0;
    char     size[24] = "";         ///< misura (testo libero)
};

constexpr uint16_t kLegalMinX10 = 16;   ///< 1,6 mm: minimo di legge
constexpr int kLowCbar = 30;            ///< 0,3 bar sotto la consigliata: bassa
constexpr int kUrgentCbar = 50;         ///< 0,5 bar sotto: urgente

struct Due {
    bool     has_last = false;
    uint32_t last_epoch = 0;
    // pressione
    bool     p_has = false;
    int      p_days_since = -1;
    int      p_days_left = 0;
    float    p_km_since = -1, p_km_left = 0;
    bool     p_by_days = false, p_by_km = false, p_due = false;
    // battistrada
    bool     t_has = false;
    int      t_days_since = -1;
    int      t_days_left = 0;
    float    t_km_since = -1, t_km_left = 0;
    bool     t_by_days = false, t_by_km = false, t_due = false;
    // avvisi dall'ultimo controllo
    Alarm    p_alarm = Alarm::None;
    Alarm    t_alarm = Alarm::None;
    int      p_worst = -1;          ///< ruota con la pressione piu' bassa rispetto alla consigliata
    int      p_deficit_cbar = 0;
    int      t_worst = -1;          ///< ruota con il battistrada piu' basso
    uint8_t  t_min_x10 = 0;
    Check    last;                  ///< ultimo controllo (valori ruota per ruota)
    Check    last_p;                ///< ultimo con pressioni misurate
    Check    last_t;                ///< ultimo con battistrada misurato
};

void init();

const char* wheelName(Wheel w);       ///< "Ant. sx"...
const char* wheelShort(Wheel w);      ///< "ANT SX"...
const char* seasonName(Season s);
const char* actionName(int bit_index);
const char* damageName(int bit_index);
/// "gonfiate, rotazione" (vuoto se niente)
void actionsText(uint8_t actions, char* out, int cap);

Config config();
void setPressureRule(const Rule& r);
void setTreadRule(const Rule& r);
void setRecommended(uint16_t front_cbar, uint16_t rear_cbar);
void setSeason(Season s, bool remember_mount_now);
void setLowTread(uint8_t summer_x10, uint8_t winter_x10);
void setSize(const char* txt);

std::vector<Check> list();
void add(const Check& c);
void update(int idx, const Check& c);
void remove(int idx);
void clearAll();

Due due();
/// Consigliata per la ruota (0 = non impostata)
uint16_t recommendedCbar(Wheel w);
/// Nuovo controllo con data, ora, km e pressioni iniziali (consigliate o ultime)
Check draft();

/// Il popup comune deve mostrare le gomme (scadute o con avviso)
bool popupWanted();
bool anyAlarm();
bool anyDue();

uint32_t revision();
bool onSd();

}  // namespace abarth::tyre
