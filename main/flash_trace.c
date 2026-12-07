// Diagnosi lampi: stampa ogni scrittura/cancellazione della flash
// (compilato solo con -DABARTH_FLASH_TRACE=1, vedi main/CMakeLists.txt)
#ifdef ABARTH_FLASH_TRACE
#include "esp_flash.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
esp_err_t __real_esp_flash_write(esp_flash_t* chip, const void* buffer, uint32_t address, uint32_t length);
esp_err_t __real_esp_flash_erase_region(esp_flash_t* chip, uint32_t start, uint32_t len);
esp_err_t __wrap_esp_flash_write(esp_flash_t* chip, const void* buffer, uint32_t address, uint32_t length) {
    esp_rom_printf("FLASH_TRACE t=%lld scrittura 0x%06lx %lu byte\n", (long long)(esp_timer_get_time() / 1000), (unsigned long)address, (unsigned long)length);
    return __real_esp_flash_write(chip, buffer, address, length);
}
esp_err_t __wrap_esp_flash_erase_region(esp_flash_t* chip, uint32_t start, uint32_t len) {
    esp_rom_printf("FLASH_TRACE t=%lld cancellazione 0x%06lx %lu byte\n", (long long)(esp_timer_get_time() / 1000), (unsigned long)start, (unsigned long)len);
    return __real_esp_flash_erase_region(chip, start, len);
}
#endif  // ABARTH_FLASH_TRACE
