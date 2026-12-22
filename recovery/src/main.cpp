/**
 * StickOS v2.0 — Failsafe 512 KB Recovery Image (M5StickS3 / ESP32-S3-PICO-1-N8R8)
 *
 * Minimal zero-dependency ESP-IDF rescue firmware (< 350 KB) designed to live
 * inside the 512 KB `recovery` slot (0x2E0000) or be flashed standalone in an
 * emergency. Provides both physical button actions and USB-Serial/JTAG menu:
 *   [A] / 'b' : Verify `kernel` (ota_0) image header & reboot into StickOS
 *   [B] / 'd' : Reboot directly into ESP32-S3 ROM USB Download Mode
 *   'w'       : Format `/flash` (`storage` LittleFS partition) to clear bad apps
 *   'i'       : Dump partition table & kernel firmware metadata
 */

#include <cstdio>
#include <cstring>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_system.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_app_format.h"
#include "soc/rtc_cntl_reg.h"
#include "soc/soc.h"

namespace {

constexpr gpio_num_t PIN_KEY1 = GPIO_NUM_11; // Front Button [A]
constexpr gpio_num_t PIN_KEY2 = GPIO_NUM_12; // Side Button [B]

void enter_rom_download_mode() {
    printf("\n[RECOVERY] Rebooting into ESP32-S3 ROM USB Download Mode...\n");
    fflush(stdout);
    vTaskDelay(pdMS_TO_TICKS(150));
    REG_WRITE(RTC_CNTL_OPTION1_REG, RTC_CNTL_FORCE_DOWNLOAD_BOOT);
    esp_restart();
}

void print_partition_info() {
    printf("\n=== StickOS Failsafe Recovery — Partition Audit ===\n");
    esp_partition_iterator_t it = esp_partition_find(
        ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, nullptr);
    while (it) {
        const esp_partition_t *p = esp_partition_get(it);
        printf("  %-10s type=0x%02X sub=0x%02X addr=0x%06lX size=%lu KB\n",
               p->label, (unsigned)p->type, (unsigned)p->subtype,
               (unsigned long)p->address, (unsigned long)(p->size / 1024));
        it = esp_partition_next(it);
    }
    esp_partition_iterator_release(it);

    const esp_partition_t *kernel = esp_partition_find_first(
        ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, "kernel");
    if (!kernel) {
        kernel = esp_partition_find_first(
            ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, nullptr);
    }
    if (kernel) {
        esp_app_desc_t desc = {};
        if (esp_ota_get_partition_description(kernel, &desc) == ESP_OK) {
            printf("  Kernel OK: %s v%s (built %s %s, IDF %s)\n",
                   desc.project_name, desc.version, desc.date, desc.time, desc.idf_ver);
        } else {
            printf("  Kernel WARNING: invalid or empty app image in ota_0!\n");
        }
    } else {
        printf("  Kernel NOT FOUND in partition table.\n");
    }
    printf("===================================================\n");
    fflush(stdout);
}

void boot_kernel_partition() {
    const esp_partition_t *kernel = esp_partition_find_first(
        ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, "kernel");
    if (!kernel) {
        kernel = esp_partition_find_first(
            ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, nullptr);
    }
    if (!kernel) {
        printf("[RECOVERY] ERROR: No ota_0 kernel partition found.\n");
        return;
    }
    esp_app_desc_t desc = {};
    if (esp_ota_get_partition_description(kernel, &desc) != ESP_OK) {
        printf("[RECOVERY] ERROR: Kernel header corrupt! Press 'd' to flash.\n");
        return;
    }
    printf("[RECOVERY] Setting boot target -> %s (%s v%s)...\n",
           kernel->label, desc.project_name, desc.version);
    fflush(stdout);
    if (esp_ota_set_boot_partition(kernel) == ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(150));
        esp_restart();
    } else {
        printf("[RECOVERY] ERROR: esp_ota_set_boot_partition failed.\n");
    }
}

void wipe_littlefs_storage() {
    const esp_partition_t *st = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_LITTLEFS, "storage");
    if (!st) {
        printf("[RECOVERY] ERROR: 'storage' LittleFS partition not found.\n");
        return;
    }
    printf("[RECOVERY] Erasing /flash storage (%lu KB at 0x%06lX)...\n",
           (unsigned long)(st->size / 1024), (unsigned long)st->address);
    fflush(stdout);
    // Erase first 64 KB (LittleFS superblocks) so StickOS cleanly reformats & re-seeds on next boot
    esp_err_t err = esp_partition_erase_range(st, 0, 65536);
    if (err == ESP_OK) {
        printf("[RECOVERY] /flash superblocks wiped! StickOS will auto-reformat & re-seed builtins.\n");
    } else {
        printf("[RECOVERY] ERROR erasing storage: %d\n", (int)err);
    }
    fflush(stdout);
}

void print_menu() {
    printf("\n*** StickOS v2.0 Failsafe Recovery Shell ***\n");
    printf("  [A] or 'b' : Verify & Boot StickOS Kernel (ota_0)\n");
    printf("  [B] or 'd' : Enter ROM USB Download Mode (for flashing)\n");
    printf("  'w'        : Wipe /flash LittleFS (resets user apps/config)\n");
    printf("  'i'        : Inspect Partition Table & Kernel Image\n");
    printf("> ");
    fflush(stdout);
}

} // namespace

extern "C" void app_main(void) {
    gpio_config_t io = {};
    io.pin_bit_mask = (1ULL << PIN_KEY1) | (1ULL << PIN_KEY2);
    io.mode = GPIO_MODE_INPUT;
    io.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&io);

    vTaskDelay(pdMS_TO_TICKS(400));
    print_partition_info();
    print_menu();

    while (true) {
        // Check physical StickS3 buttons (active-low)
        if (gpio_get_level(PIN_KEY1) == 0) {
            vTaskDelay(pdMS_TO_TICKS(60));
            if (gpio_get_level(PIN_KEY1) == 0) {
                boot_kernel_partition();
                while (gpio_get_level(PIN_KEY1) == 0) vTaskDelay(pdMS_TO_TICKS(20));
            }
        }
        if (gpio_get_level(PIN_KEY2) == 0) {
            vTaskDelay(pdMS_TO_TICKS(60));
            if (gpio_get_level(PIN_KEY2) == 0) {
                enter_rom_download_mode();
            }
        }

        // Check USB-Serial/JTAG console commands (non-blocking)
        int ch = fgetc(stdin);
        if (ch != EOF) {
            if (ch == 'b' || ch == 'B') {
                boot_kernel_partition();
            } else if (ch == 'd' || ch == 'D') {
                enter_rom_download_mode();
            } else if (ch == 'w' || ch == 'W') {
                wipe_littlefs_storage();
                print_menu();
            } else if (ch == 'i' || ch == 'I') {
                print_partition_info();
                print_menu();
            } else if (ch == '\r' || ch == '\n') {
                print_menu();
            }
        }

        vTaskDelay(pdMS_TO_TICKS(25));
    }
}
