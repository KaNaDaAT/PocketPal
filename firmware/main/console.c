#include "console.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_input.h"
#include "files.h"
#include "bsp/esp-bsp.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_log.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "pocketpal/app.h"
#include "pocketpal/sound.h"

#define LINE_LEN 256
#define CHUNK 4096 /* the PC waits for @@next after each, so the receive buffer never overflows */
#define RX_BUFFER 8192
#define BYTE_TIMEOUT_MS 3000
#define TASK_STACK 6144
#define REPORT_US 2000000
#define HOUR 3600

static const char *TAG = "console";

static struct {
    bool on;
    int64_t start;
    int64_t window;
    uint32_t frames;
    int64_t total;
    int64_t worst;
} draw;

/** Measures each screen refresh in the LVGL task and logs a summary every 2 s while turned on. */
static void refresh_cb(lv_event_t *e)
{
    const int64_t now = esp_timer_get_time();
    if (lv_event_get_code(e) == LV_EVENT_REFR_START) {
        draw.start = now;
        return;
    }
    if (!draw.on || !draw.start) {
        return;
    }
    const int64_t took = now - draw.start;
    draw.frames++;
    draw.total += took;
    draw.worst = took > draw.worst ? took : draw.worst;
    if (now - draw.window >= REPORT_US) {
        ESP_LOGI(TAG, "draw: %u refreshes in %d ms, %d ms each on average, %d ms at most", (unsigned)draw.frames,
                 (int)((now - draw.window) / 1000), (int)(draw.total / draw.frames / 1000), (int)(draw.worst / 1000));
        draw.window = now;
        draw.frames = 0;
        draw.total = 0;
        draw.worst = 0;
    }
}

/* File commands for installing packs over USB, used by studio flash --to sd. Replies start with @@
 * so the PC can find them between log lines. Paths must be on the SD card or the assets partition. */

static void reply(const char *fmt, const char *detail)
{
    printf(fmt, detail);
    fflush(stdout);
}

static bool path_allowed(const char *path)
{
    return path && (strncmp(path, "/sdcard/", 8) == 0 || strncmp(path, "/assets/", 8) == 0) && !strstr(path, "..");
}

/**
 * put PATH SIZE CRC32: answers @@ready, then reads SIZE raw bytes into PATH in blocks of CHUNK,
 * answering @@next after each block but the last, and @@ok once the CRC matches.
 */
static void put(const char *path, const char *size_text, const char *crc_text)
{
    const long size = size_text ? strtol(size_text, NULL, 10) : -1;
    const uint32_t crc = crc_text ? (uint32_t)strtoul(crc_text, NULL, 10) : 0;
    FILE *f = path_allowed(path) && size >= 0 && ensure_parent_dir(path) ? fopen(path, "wb") : NULL;
    if (!f) {
        reply("@@err cannot write %s\n", path ? path : "");
        return;
    }
    reply("@@ready%s\n", "");
    static uint8_t buf[CHUNK];
    uint32_t got_crc = 0;
    long left = size;
    bool ok = true;
    while (ok && left > 0) {
        const uint32_t block = left < CHUNK ? (uint32_t)left : CHUNK;
        uint32_t got = 0;
        while (got < block) {
            const int n = usb_serial_jtag_read_bytes(buf + got, block - got, pdMS_TO_TICKS(BYTE_TIMEOUT_MS));
            if (n <= 0) {
                break;
            }
            got += (uint32_t)n;
        }
        ok = got == block && fwrite(buf, 1, block, f) == block;
        got_crc = esp_rom_crc32_le(got_crc, buf, block);
        left -= block;
        if (ok && left > 0) {
            reply("@@next%s\n", "");
        }
    }
    ok = fclose(f) == 0 && ok;
    if (!ok || got_crc != crc) {
        remove(path);
        reply("@@err %s\n", !ok ? "write failed or timed out" : "checksum mismatch");
        return;
    }
    reply("@@ok%s\n", "");
}

/** Handles the file commands. False if `cmd` is none of them. */
static bool file_command(const char *cmd, const char *a, const char *b, const char *c)
{
    if (strcmp(cmd, "put") == 0) {
        put(a, b, c);
    } else if (strcmp(cmd, "rm") == 0) {
        const bool ok = path_allowed(a) && (!file_exists(a) || delete_tree(a));
        reply(ok ? "@@ok%s\n" : "@@err cannot remove %s\n", ok ? "" : a ? a : "");
    } else if (strcmp(cmd, "mv") == 0) {
        const bool ok = path_allowed(a) && path_allowed(b) && ensure_parent_dir(b) && rename(a, b) == 0;
        reply(ok ? "@@ok%s\n" : "@@err cannot move %s\n", ok ? "" : a ? a : "");
    } else if (strcmp(cmd, "storage") == 0) {
        reply("@@ok sd=%s\n", file_exists("/sdcard") ? "1" : "0");
    } else if (strcmp(cmd, "reload") == 0) {
        if (bsp_display_lock(-1) == ESP_OK) {
            app_reload();
            bsp_display_unlock();
        }
        reply("@@ok%s\n", "");
    } else {
        return false;
    }
    return true;
}

static void run(char *line)
{
    char *cmd = strtok(line, " ");
    char *arg = strtok(NULL, " ");
    char *arg2 = strtok(NULL, " ");
    char *arg3 = strtok(NULL, " ");
    if (!cmd || file_command(cmd, arg, arg2, arg3)) {
        return;
    }
    if (strcmp(cmd, "imu") == 0) {
        board_input_log_imu();
        return;
    }
    if (strcmp(cmd, "draw") == 0) {
        draw.on = !arg || strcmp(arg, "off") != 0;
        draw.window = esp_timer_get_time();
        draw.frames = 0;
        draw.total = 0;
        draw.worst = 0;
        ESP_LOGI(TAG, "draw timing %s", draw.on ? "on" : "off");
        return;
    }
    static const struct {
        const char *name;
        app_input_t input;
    } INPUTS[] = {
        {"boot", APP_INPUT_BUTTON}, {"boot2", APP_INPUT_BUTTON_DOUBLE}, {"hold", APP_INPUT_BUTTON_HOLD},
        {"pwr", APP_INPUT_POWER}, {"shake", APP_INPUT_SHAKE}, {"loud", APP_INPUT_LOUD_SOUND},
    };
    if (bsp_display_lock(-1) != ESP_OK) {
        return;
    }
    bool known = true;
    if (strcmp(cmd, "zoom") == 0 && arg) {
        app_set_zoom(atoi(arg));
    } else if (strcmp(cmd, "state") == 0) {
        app_debug_set_state(arg);
    } else if (strcmp(cmd, "hour") == 0) {
        app_debug_advance(HOUR);
    } else if (strcmp(cmd, "play") == 0) {
        app_play(APP_GAME_RUNNER);
    } else if (strcmp(cmd, "hop") == 0) {
        app_play(APP_GAME_HOP);
    } else if (strcmp(cmd, "sync") == 0) {
        app_sync();
    } else if (strcmp(cmd, "scene") == 0) {
        app_next_scene();
    } else if (strcmp(cmd, "pet") == 0) {
        app_debug_step_pack(1);
    } else if (strcmp(cmd, "sound") == 0 && arg) {
        known = sound_play(arg);
    } else if (strcmp(cmd, "vol") == 0 && arg) {
        sound_set_volume(atoi(arg));
    } else {
        known = false;
        for (size_t i = 0; i < sizeof INPUTS / sizeof INPUTS[0]; i++) {
            if (strcmp(cmd, INPUTS[i].name) == 0) {
                app_input(INPUTS[i].input);
                known = true;
            }
        }
    }
    bsp_display_unlock();
    if (known) {
        ESP_LOGI(TAG, "ok: %s%s%s", cmd, arg ? " " : "", arg ? arg : "");
    } else {
        ESP_LOGW(TAG, "commands: zoom 1|2, boot, boot2, hold, pwr, shake, loud, state [NAME], hour, play, hop, sync, scene, pet, sound NAME, vol N, imu, draw [off], put, rm, mv, storage, reload");
    }
}

static void console_task(void *arg)
{
    char line[LINE_LEN];
    size_t len = 0;
    for (;;) {
        char c;
        if (usb_serial_jtag_read_bytes(&c, 1, portMAX_DELAY) != 1) {
            continue;
        }
        if (c == '\r' || c == '\n') {
            line[len] = 0;
            if (len) {
                run(line);
            }
            len = 0;
        } else if (len + 1 < sizeof line) {
            line[len++] = c;
        }
    }
}

void console_start(lv_display_t *display)
{
    usb_serial_jtag_driver_config_t config = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    config.rx_buffer_size = RX_BUFFER;
    if (usb_serial_jtag_driver_install(&config) != ESP_OK) {
        ESP_LOGE(TAG, "USB serial driver not available, no console");
        return;
    }
    usb_serial_jtag_vfs_use_driver();
    lv_display_add_event_cb(display, refresh_cb, LV_EVENT_REFR_START, NULL);
    lv_display_add_event_cb(display, refresh_cb, LV_EVENT_REFR_READY, NULL);
    xTaskCreate(console_task, "console", TASK_STACK, NULL, 3, NULL);
}
