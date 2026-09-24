#include <esp_err.h>
// Arduino initArduino() normally initializes NVS and can erase it on a version
// mismatch or full partition. This offline benchmark requires no NVS at all.
// Linker wrapping prevents that initialization and its erase-recovery branch.
extern "C" esp_err_t __wrap_nvs_flash_init(void) {
    return ESP_OK;
}
