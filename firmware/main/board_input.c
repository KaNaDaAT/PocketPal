#include "board_input.h"

#include <math.h>
#include <stdbool.h>

#include "bsp/esp-bsp.h"
#include "button_gpio.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "iot_button.h"
#include "pocketpal/app.h"

#define BOOT_GPIO 0
#define I2C_HZ 400000
#define I2C_TIMEOUT_MS 20
#define POLL_MS 20
#define TASK_STACK 8192
#define QUEUE_LEN 8

/* QMI8658 accelerometer, set to +-8 g at 125 Hz. */
#define IMU_ADDR 0x6B
#define IMU_ADDR_ALT 0x6A
#define IMU_WHO_AM_I 0x00
#define IMU_ID 0x05
#define IMU_CTRL1 0x02
#define IMU_CTRL1_AUTO_INCREMENT 0x40
#define IMU_CTRL2 0x03
#define IMU_CTRL2_8G_125HZ 0x26
#define IMU_CTRL7 0x08
#define IMU_CTRL7_ACCEL_ON 0x01
#define IMU_AX_L 0x35
#define IMU_LSB_PER_G 4096.0f

/* Sideways tilt with the screen facing you. The IMU's +x points to the top of the screen, +y to
 * the right and +z out of the back, so a lower right edge reads negative on y. TILT_FILTER smooths
 * it, as a share of each new sample. */
#define TILT_AXIS 1
#define TILT_SIGN (-1.0f)
#define TILT_FILTER 0.3f
#define IMU_LOG_POLLS 1000 /* 20 s */
#define IMU_LOG_EVERY 12

/* A shake is SHAKE_JOLTS jolts within SHAKE_WINDOW_MS. A jolt is a change of more than SHAKE_JOLT_G
 * between two samples, which a tap on the screen alone does not repeat. */
#define SHAKE_JOLT_G 1.0f
#define SHAKE_JOLTS 4
#define SHAKE_WINDOW_MS 800
#define SHAKE_COOLDOWN_MS 1500

/* The PWR button's state is on input P4 of the TCA9554 IO expander, high while pressed. Holding it
 * switches the board off in hardware, so only short presses count. */
#define EXPANDER_ADDR 0x20
#define EXPANDER_INPUT 0x00
#define EXPANDER_PWR 0x10
#define PWR_SHORT_MS 1000

static const char *TAG = "board_input";
static const char *const NAMES[] = {
    [APP_INPUT_BUTTON] = "BOOT", [APP_INPUT_BUTTON_HOLD] = "BOOT held", [APP_INPUT_SHAKE] = "shake",
    [APP_INPUT_LOUD_SOUND] = "loud sound", [APP_INPUT_POWER] = "PWR", [APP_INPUT_BUTTON_DOUBLE] = "BOOT twice",
};

static QueueHandle_t inputs;
static i2c_master_dev_handle_t imu;
static i2c_master_dev_handle_t expander;
static int64_t pwr_down_at;
static volatile float tilt;
static volatile int imu_log;

static struct {
    float last[3];
    bool primed;
    int64_t jolts[SHAKE_JOLTS];
    int next;
    int64_t quiet_until;
} shake;

static void post(app_input_t input)
{
    xQueueSend(inputs, &input, 0);
}

/** Runs in the button component's timer task, so it only queues. */
static void boot_cb(void *button, void *user)
{
    post((app_input_t)(intptr_t)user);
}

static void boot_start(void)
{
    const button_config_t config = {0};
    const button_gpio_config_t gpio = {.gpio_num = BOOT_GPIO, .active_level = 0};
    button_handle_t button;
    if (iot_button_new_gpio_device(&config, &gpio, &button) != ESP_OK) {
        ESP_LOGE(TAG, "BOOT button not available");
        return;
    }
    iot_button_register_cb(button, BUTTON_SINGLE_CLICK, NULL, boot_cb, (void *)(intptr_t)APP_INPUT_BUTTON);
    iot_button_register_cb(button, BUTTON_DOUBLE_CLICK, NULL, boot_cb, (void *)(intptr_t)APP_INPUT_BUTTON_DOUBLE);
    iot_button_register_cb(button, BUTTON_LONG_PRESS_START, NULL, boot_cb, (void *)(intptr_t)APP_INPUT_BUTTON_HOLD);
}

static bool reg_write(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t value)
{
    const uint8_t data[2] = {reg, value};
    return i2c_master_transmit(dev, data, sizeof data, I2C_TIMEOUT_MS) == ESP_OK;
}

static bool reg_read(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t *out, size_t len)
{
    return i2c_master_transmit_receive(dev, &reg, 1, out, len, I2C_TIMEOUT_MS) == ESP_OK;
}

static i2c_master_dev_handle_t device_add(i2c_master_bus_handle_t bus, uint8_t addr)
{
    if (i2c_master_probe(bus, addr, I2C_TIMEOUT_MS) != ESP_OK) {
        return NULL;
    }
    const i2c_device_config_t config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = addr, .scl_speed_hz = I2C_HZ};
    i2c_master_dev_handle_t dev = NULL;
    i2c_master_bus_add_device(bus, &config, &dev);
    return dev;
}

static void imu_start(i2c_master_bus_handle_t bus)
{
    imu = device_add(bus, IMU_ADDR);
    if (!imu) {
        imu = device_add(bus, IMU_ADDR_ALT);
    }
    uint8_t id = 0;
    if (!imu || !reg_read(imu, IMU_WHO_AM_I, &id, 1) || id != IMU_ID ||
        !reg_write(imu, IMU_CTRL1, IMU_CTRL1_AUTO_INCREMENT) || !reg_write(imu, IMU_CTRL2, IMU_CTRL2_8G_125HZ) ||
        !reg_write(imu, IMU_CTRL7, IMU_CTRL7_ACCEL_ON)) {
        ESP_LOGE(TAG, "IMU not found (id 0x%02x), no shake input", id);
        imu = NULL;
    }
}

static void pwr_start(i2c_master_bus_handle_t bus)
{
    uint8_t inputs;
    expander = device_add(bus, EXPANDER_ADDR);
    if (!expander || !reg_read(expander, EXPANDER_INPUT, &inputs, 1)) {
        ESP_LOGE(TAG, "IO expander not found, no PWR button");
        expander = NULL;
    }
}

static void imu_poll(void)
{
    uint8_t raw[6];
    if (!imu || !reg_read(imu, IMU_AX_L, raw, sizeof raw)) {
        return;
    }
    float a[3];
    for (int i = 0; i < 3; i++) {
        a[i] = (int16_t)(raw[2 * i] | raw[2 * i + 1] << 8) / IMU_LSB_PER_G;
    }
    tilt += (TILT_SIGN * a[TILT_AXIS] - tilt) * TILT_FILTER;
    if (imu_log > 0 && imu_log-- % IMU_LOG_EVERY == 0) {
        ESP_LOGI(TAG, "accel x %.2f y %.2f z %.2f g, tilt %.2f", a[0], a[1], a[2], tilt);
    }
    const float dx = a[0] - shake.last[0], dy = a[1] - shake.last[1], dz = a[2] - shake.last[2];
    const bool jolt = shake.primed && sqrtf(dx * dx + dy * dy + dz * dz) > SHAKE_JOLT_G;
    for (int i = 0; i < 3; i++) {
        shake.last[i] = a[i];
    }
    shake.primed = true;
    const int64_t now = esp_timer_get_time() / 1000;
    if (!jolt || now < shake.quiet_until) {
        return;
    }
    /* The ring holds the last SHAKE_JOLTS jolts. The one about to be replaced is the oldest. */
    const int64_t oldest = shake.jolts[shake.next];
    shake.jolts[shake.next] = now;
    shake.next = (shake.next + 1) % SHAKE_JOLTS;
    if (oldest && now - oldest <= SHAKE_WINDOW_MS) {
        shake.quiet_until = now + SHAKE_COOLDOWN_MS;
        post(APP_INPUT_SHAKE);
    }
}

/** A short press counts on release. */
static void pwr_poll(void)
{
    uint8_t inputs;
    if (!expander || !reg_read(expander, EXPANDER_INPUT, &inputs, 1)) {
        return;
    }
    const int64_t now = esp_timer_get_time() / 1000;
    if (inputs & EXPANDER_PWR) {
        if (!pwr_down_at) {
            pwr_down_at = now;
        }
    } else if (pwr_down_at) {
        if (now - pwr_down_at < PWR_SHORT_MS) {
            post(APP_INPUT_POWER);
        }
        pwr_down_at = 0;
    }
}

/** Polls the chips and hands queued inputs to the app under the display lock. */
static void input_task(void *arg)
{
    for (;;) {
        app_input_t input;
        if (xQueueReceive(inputs, &input, pdMS_TO_TICKS(POLL_MS)) == pdTRUE) {
            ESP_LOGI(TAG, "%s", NAMES[input]);
            if (bsp_display_lock(-1) == ESP_OK) {
                app_input(input);
                bsp_display_unlock();
            }
            continue;
        }
        imu_poll();
        pwr_poll();
    }
}

bool board_input_tilt(float *x)
{
    *x = tilt;
    return imu != NULL;
}

void board_input_log_imu(void)
{
    imu_log = IMU_LOG_POLLS;
}

void board_input_start(void)
{
    inputs = xQueueCreate(QUEUE_LEN, sizeof(app_input_t));
    boot_start();
    i2c_master_bus_handle_t bus = bsp_i2c_init() == ESP_OK ? bsp_i2c_get_handle() : NULL;
    if (bus) {
        imu_start(bus);
        pwr_start(bus);
    } else {
        ESP_LOGE(TAG, "I2C bus not available");
    }
    ESP_LOGI(TAG, "BOOT ready, IMU %s, PWR %s", imu ? "ready" : "missing", expander ? "ready" : "missing");
    xTaskCreate(input_task, "board_input", TASK_STACK, NULL, 4, NULL);
}
