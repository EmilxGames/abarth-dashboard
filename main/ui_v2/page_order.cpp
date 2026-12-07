#include "ui_v2/page_order.h"

#include <cstring>
#ifdef ESP_PLATFORM
#include <esp_log.h>
#include <nvs.h>
#endif

namespace abarth::ui_v2::page_order {

Order defaults() { return Order{}; }

bool migrateV1(const uint8_t* b, size_t size, Order& out) {
    if (size != 8 || b[0] != 1) return false;
    out = defaults();
    out.order[0] = b[1];
    out.order[1] = 5;
    for (int i = 1; i < 5; ++i) out.order[i + 1] = b[1 + i];
    out.hidden = b[6] & 0x1F;
    out.reserved = 0;
    return validate(out);
}

bool validate(Order& o) {
    bool ok = o.version == kVersion && o.reserved == 0;
    bool seen[kData] = {};
    for (int i = 0; i < kData && ok; ++i) {
        if (o.order[i] >= kData || seen[o.order[i]]) ok = false;
        else seen[o.order[i]] = true;
    }
    o.hidden &= (1u << kData) - 1;
    if (!ok) o = defaults();
    if ((o.hidden & ((1u << kData) - 1)) == (1u << kData) - 1) {   // almeno una visibile
        o.hidden = 0;
        ok = false;
    }
    return ok;
}

bool isHidden(const Order& o, int page) { return page >= 0 && page < kData && (o.hidden >> page) & 1; }

int visible(const Order& o, uint8_t* out) {
    int n = 0;
    for (int i = 0; i < kData; ++i)
        if (!isHidden(o, o.order[i])) out[n++] = o.order[i];
    return n;
}

bool moveUp(Order& o, int pos) {
    if (pos <= 0 || pos >= kData) return false;
    const uint8_t t = o.order[pos - 1];
    o.order[pos - 1] = o.order[pos];
    o.order[pos] = t;
    return true;
}

bool moveDown(Order& o, int pos) { return pos >= 0 && pos < kData - 1 && moveUp(o, pos + 1); }

bool setVisible(Order& o, int page, bool on) {
    if (page < 0 || page >= kData) return false;
    if (on) {
        o.hidden &= ~(1u << page);
        return true;
    }
    uint8_t tmp[kData];
    if (!isHidden(o, page) && visible(o, tmp) <= 1) return false;
    o.hidden |= 1u << page;
    return true;
}

#ifdef ESP_PLATFORM
namespace {
constexpr const char* kNs = "abarth_v2";
constexpr const char* kKey = "page_order";
constexpr const char* TAG = "page_order";
}

Order load() {
    Order o;
    nvs_handle_t h;
    if (nvs_open(kNs, NVS_READONLY, &h) == ESP_OK) {
        uint8_t raw[16];
        size_t rsz = sizeof(raw);
        const esp_err_t err = nvs_get_blob(h, kKey, raw, &rsz);
        nvs_close(h);
        if (err == ESP_OK && rsz == 8) {
            if (migrateV1(raw, rsz, o)) { ESP_LOGI(TAG, "ordine pagine v1 convertito (aggiunta CONSUMI)"); return o; }
            return defaults();
        }
        if (err == ESP_OK && rsz == sizeof(o)) {
            std::memcpy(&o, raw, sizeof(o));
            if (!validate(o)) ESP_LOGW(TAG, "ordine pagine non valido: uso quello predefinito");
            return o;
        }
    }
    return defaults();
}

bool save(const Order& in) {
    Order o = in;
    validate(o);
    nvs_handle_t h;
    if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return false;
    esp_err_t err = nvs_set_blob(h, kKey, &o, sizeof(o));
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) ESP_LOGE(TAG, "salvataggio ordine pagine fallito: %s", esp_err_to_name(err));
    return err == ESP_OK;
}
#endif

}  // namespace abarth::ui_v2::page_order
