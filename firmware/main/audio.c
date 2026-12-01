/* The audio half of the HAL: the ES8311 codec through the BSP, fed by core's mixer. */
#include "bsp/esp-bsp.h"
#include "esp_codec_dev.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "pocketpal/hal.h"
#include "pocketpal/sound.h"

#define FRAMES 256
#define TASK_STACK 6144
#define TASK_PRIORITY 6
#define TASK_CORE 1

static const char *TAG = "audio";

static SemaphoreHandle_t lock;
static esp_codec_dev_handle_t speaker;
static int volume = SOUND_VOLUME_DEFAULT;

/** Mixes and writes 16 ms at a time. The codec write blocks, which paces the loop. */
static void audio_task(void *arg)
{
    static int16_t buf[FRAMES];
    for (;;) {
        sound_mix(buf, FRAMES);
        esp_codec_dev_write(speaker, buf, sizeof buf);
    }
}

bool hal_audio_start(uint32_t rate)
{
    lock = xSemaphoreCreateMutex();
    speaker = bsp_audio_codec_speaker_init();
    esp_codec_dev_sample_info_t format = {.sample_rate = rate, .channel = 1, .bits_per_sample = 16};
    if (!lock || !speaker || esp_codec_dev_open(speaker, &format) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "speaker not available, no sound");
        speaker = NULL;
        return false;
    }
    esp_codec_dev_set_out_vol(speaker, volume);
    xTaskCreatePinnedToCore(audio_task, "audio", TASK_STACK, NULL, TASK_PRIORITY, NULL, TASK_CORE);
    return true;
}

void hal_audio_lock(void)
{
    if (lock) {
        xSemaphoreTake(lock, portMAX_DELAY);
    }
}

void hal_audio_unlock(void)
{
    if (lock) {
        xSemaphoreGive(lock);
    }
}

void hal_audio_volume(int percent)
{
    volume = percent;
    if (speaker) {
        esp_codec_dev_set_out_vol(speaker, percent);
    }
}
