/*
 * display.c — Guition JC4880P443C-I-W
 * ESP32-P4 + ESP32-C6, MIPI-DSI ST7701S 480x800, touch GT911
 *
 * Este arquivo substitui a versão EK79007/JC4880P433 do projeto original.
 */

#include <assert.h>
#include <string.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/i2c_master.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_touch_gt911.h"
#include "esp_ldo_regulator.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_check.h"
#include "hal/lcd_types.h"
#include "lvgl.h"
#include "app_config.h"
#include "display.h"

static const char *TAG = "display";

#define MIPI_DSI_PHY_LDO_CHAN       3
#define MIPI_DSI_PHY_LDO_VOLTAGE_MV 2500

#define LVGL_TICK_PERIOD_MS  2
#define LVGL_TASK_STACK_SIZE (8 * 1024)
#define LVGL_TASK_PRIORITY   4

#define BACKLIGHT_LEDC_MODE      LEDC_LOW_SPEED_MODE
#define BACKLIGHT_LEDC_TIMER     LEDC_TIMER_0
#define BACKLIGHT_LEDC_CHANNEL   LEDC_CHANNEL_0
#define BACKLIGHT_LEDC_RES       LEDC_TIMER_13_BIT
#define BACKLIGHT_LEDC_FREQ_HZ   1000

static SemaphoreHandle_t s_lvgl_mux = NULL;
static esp_lcd_dsi_bus_handle_t s_dsi_bus = NULL;
static esp_lcd_panel_io_handle_t s_dbi_io = NULL;
static esp_lcd_panel_handle_t s_panel = NULL;
static esp_ldo_channel_handle_t s_ldo_mipi_phy = NULL;
static i2c_master_bus_handle_t s_i2c_bus = NULL;
static esp_lcd_touch_handle_t s_touch = NULL;

static lv_obj_t   *s_label_wifi  = NULL;
static lv_obj_t   *s_label_mqtt  = NULL;
static lv_obj_t   *s_msg_box     = NULL;
static lv_obj_t   *s_msg_label   = NULL;
static lv_obj_t   *s_idle_label  = NULL;
static lv_timer_t *s_msg_timer   = NULL;

/* Init sequence do modelo JC4880P443 no ESPHome mipi_dsi/Guition.
 * Nesta versao NAO usamos esp_lcd_st7701.
 * Usamos painel DPI cru + comandos DCS via DBI, igual a arquitetura do ESPHome mipi_dsi.
 */
typedef struct {
    uint8_t cmd;
    const uint8_t *data;
    size_t data_bytes;
    uint32_t delay_ms;
} lcd_init_cmd_t;

static const lcd_init_cmd_t jc4880p443_init_cmds[] = {
    {0xFF, (uint8_t[]){0x77, 0x01, 0x00, 0x00, 0x13}, 5, 0},
    {0xEF, (uint8_t[]){0x08}, 1, 0},
    {0xFF, (uint8_t[]){0x77, 0x01, 0x00, 0x00, 0x10}, 5, 0},
    {0xC0, (uint8_t[]){0x63, 0x00}, 2, 0},
    {0xC1, (uint8_t[]){0x0D, 0x02}, 2, 0},
    {0xC2, (uint8_t[]){0x10, 0x08}, 2, 0},
    {0xCC, (uint8_t[]){0x10}, 1, 0},
    {0xB0, (uint8_t[]){0x80, 0x09, 0x53, 0x0C, 0xD0, 0x07, 0x0C, 0x09, 0x09, 0x28, 0x06, 0xD4, 0x13, 0x69, 0x2B, 0x71}, 16, 0},
    {0xB1, (uint8_t[]){0x80, 0x94, 0x5A, 0x10, 0xD3, 0x06, 0x0A, 0x08, 0x08, 0x25, 0x03, 0xD3, 0x12, 0x66, 0x6A, 0x0D}, 16, 0},
    {0xFF, (uint8_t[]){0x77, 0x01, 0x00, 0x00, 0x11}, 5, 0},
    {0xB0, (uint8_t[]){0x5D}, 1, 0},
    {0xB1, (uint8_t[]){0x58}, 1, 0},
    {0xB2, (uint8_t[]){0x87}, 1, 0},
    {0xB3, (uint8_t[]){0x80}, 1, 0},
    {0xB5, (uint8_t[]){0x4E}, 1, 0},
    {0xB7, (uint8_t[]){0x85}, 1, 0},
    {0xB8, (uint8_t[]){0x21}, 1, 0},
    {0xB9, (uint8_t[]){0x10, 0x1F}, 2, 0},
    {0xBB, (uint8_t[]){0x03}, 1, 0},
    {0xBC, (uint8_t[]){0x00}, 1, 0},
    {0xC1, (uint8_t[]){0x78}, 1, 0},
    {0xC2, (uint8_t[]){0x78}, 1, 0},
    {0xD0, (uint8_t[]){0x88}, 1, 0},
    {0xE0, (uint8_t[]){0x00, 0x3A, 0x02}, 3, 0},
    {0xE1, (uint8_t[]){0x04, 0xA0, 0x00, 0xA0, 0x05, 0xA0, 0x00, 0xA0, 0x00, 0x40, 0x40}, 11, 0},
    {0xE2, (uint8_t[]){0x30, 0x00, 0x40, 0x40, 0x32, 0xA0, 0x00, 0xA0, 0x00, 0xA0, 0x00, 0xA0, 0x00}, 13, 0},
    {0xE3, (uint8_t[]){0x00, 0x00, 0x33, 0x33}, 4, 0},
    {0xE4, (uint8_t[]){0x44, 0x44}, 2, 0},
    {0xE5, (uint8_t[]){0x09, 0x2E, 0xA0, 0xA0, 0x0B, 0x30, 0xA0, 0xA0, 0x05, 0x2A, 0xA0, 0xA0, 0x07, 0x2C, 0xA0, 0xA0}, 16, 0},
    {0xE6, (uint8_t[]){0x00, 0x00, 0x33, 0x33}, 4, 0},
    {0xE7, (uint8_t[]){0x44, 0x44}, 2, 0},
    {0xE8, (uint8_t[]){0x08, 0x2D, 0xA0, 0xA0, 0x0A, 0x2F, 0xA0, 0xA0, 0x04, 0x29, 0xA0, 0xA0, 0x06, 0x2B, 0xA0, 0xA0}, 16, 0},
    {0xEB, (uint8_t[]){0x00, 0x00, 0x4E, 0x4E, 0x00, 0x00, 0x00}, 7, 0},
    {0xEC, (uint8_t[]){0x08, 0x01}, 2, 0},
    {0xED, (uint8_t[]){0xB0, 0x2B, 0x98, 0xA4, 0x56, 0x7F, 0xFF, 0xFF, 0xFF, 0xFF, 0xF7, 0x65, 0x4A, 0x89, 0xB2, 0x0B}, 16, 0},
    {0xEF, (uint8_t[]){0x08, 0x08, 0x08, 0x45, 0x3F, 0x54}, 6, 0},
    {0xFF, (uint8_t[]){0x77, 0x01, 0x00, 0x00, 0x00}, 5, 0},
};

static uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b)
{
    return ((uint16_t)(r & 0xF8) << 8) | ((uint16_t)(g & 0xFC) << 3) | (b >> 3);
}

static void backlight_set_percent(int percent)
{
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    const uint32_t max_duty = (1U << 13) - 1U;
    const uint32_t duty = (max_duty * (uint32_t)percent) / 100U;
    ledc_set_duty(BACKLIGHT_LEDC_MODE, BACKLIGHT_LEDC_CHANNEL, duty);
    ledc_update_duty(BACKLIGHT_LEDC_MODE, BACKLIGHT_LEDC_CHANNEL);
}

static void backlight_init(void)
{
    ledc_timer_config_t t = {
        .speed_mode = BACKLIGHT_LEDC_MODE,
        .duty_resolution = BACKLIGHT_LEDC_RES,
        .timer_num = BACKLIGHT_LEDC_TIMER,
        .freq_hz = BACKLIGHT_LEDC_FREQ_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&t));

    ledc_channel_config_t c = {
        .speed_mode = BACKLIGHT_LEDC_MODE,
        .channel = BACKLIGHT_LEDC_CHANNEL,
        .timer_sel = BACKLIGHT_LEDC_TIMER,
        .gpio_num = BACKLIGHT_GPIO,
        .duty = 0,
        .hpoint = 0,
        .intr_type = LEDC_INTR_DISABLE,
        .flags.output_invert = 0,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&c));
    backlight_set_percent(80);
    ESP_LOGI(TAG, "Backlight GPIO%d em 80%%", BACKLIGHT_GPIO);
}

static void lvgl_flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    if (s_panel) {
        esp_lcd_panel_draw_bitmap(s_panel, area->x1, area->y1, area->x2 + 1, area->y2 + 1, px_map);
    }
    lv_display_flush_ready(disp);
}

static void lvgl_tick_cb(void *arg)
{
    (void)arg;
    lv_tick_inc(LVGL_TICK_PERIOD_MS);
}

static void lvgl_task(void *arg)
{
    (void)arg;
    uint32_t delay_ms = 10;
    while (1) {
        if (xSemaphoreTake(s_lvgl_mux, portMAX_DELAY)) {
            delay_ms = lv_timer_handler();
            xSemaphoreGive(s_lvgl_mux);
        }
        vTaskDelay(pdMS_TO_TICKS(delay_ms > 0 ? delay_ms : 1));
    }
}

static void msg_timeout_cb(lv_timer_t *timer)
{
    (void)timer;
    if (s_msg_box) lv_obj_add_flag(s_msg_box, LV_OBJ_FLAG_HIDDEN);
    if (s_idle_label) lv_obj_remove_flag(s_idle_label, LV_OBJ_FLAG_HIDDEN);
    if (s_msg_timer) {
        lv_timer_delete(s_msg_timer);
        s_msg_timer = NULL;
    }
}

static void ui_build(void)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x101827), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    lv_obj_t *top = lv_obj_create(scr);
    lv_obj_set_size(top, DISPLAY_WIDTH, 48);
    lv_obj_align(top, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_bg_color(top, lv_color_hex(0x172033), 0);
    lv_obj_set_style_border_width(top, 0, 0);
    lv_obj_set_style_radius(top, 0, 0);
    lv_obj_set_style_pad_all(top, 6, 0);
    lv_obj_clear_flag(top, LV_OBJ_FLAG_SCROLLABLE);

    s_label_wifi = lv_label_create(top);
    lv_label_set_text(s_label_wifi, LV_SYMBOL_WIFI " Wi-Fi: --");
    lv_obj_align(s_label_wifi, LV_ALIGN_LEFT_MID, 8, 0);
    lv_obj_set_style_text_color(s_label_wifi, lv_color_hex(0x8fa3b8), 0);
    lv_obj_set_style_text_font(s_label_wifi, &lv_font_montserrat_14, 0);

    s_label_mqtt = lv_label_create(top);
    lv_label_set_text(s_label_mqtt, "MQTT: --");
    lv_obj_align(s_label_mqtt, LV_ALIGN_RIGHT_MID, -8, 0);
    lv_obj_set_style_text_color(s_label_mqtt, lv_color_hex(0x8fa3b8), 0);
    lv_obj_set_style_text_font(s_label_mqtt, &lv_font_montserrat_14, 0);

    s_idle_label = lv_label_create(scr);
    lv_label_set_text(s_idle_label, "Homelab Monitor\nJC4880P443 online");
    lv_label_set_long_mode(s_idle_label, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(s_idle_label, DISPLAY_WIDTH - 40);
    lv_obj_align(s_idle_label, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_text_align(s_idle_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(s_idle_label, lv_color_hex(0xe8edf2), 0);
    lv_obj_set_style_text_font(s_idle_label, &lv_font_montserrat_20, 0);

    s_msg_box = lv_obj_create(scr);
    lv_obj_set_size(s_msg_box, DISPLAY_WIDTH - 40, DISPLAY_HEIGHT - 140);
    lv_obj_align(s_msg_box, LV_ALIGN_CENTER, 0, 30);
    lv_obj_set_style_bg_color(s_msg_box, lv_color_hex(0x172033), 0);
    lv_obj_set_style_border_color(s_msg_box, lv_color_hex(0x3e556f), 0);
    lv_obj_set_style_border_width(s_msg_box, 2, 0);
    lv_obj_set_style_radius(s_msg_box, 14, 0);
    lv_obj_set_style_pad_all(s_msg_box, 20, 0);
    lv_obj_add_flag(s_msg_box, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(s_msg_box, LV_OBJ_FLAG_SCROLLABLE);

    s_msg_label = lv_label_create(s_msg_box);
    lv_label_set_long_mode(s_msg_label, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(s_msg_label, lv_pct(100));
    lv_obj_align(s_msg_label, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_text_align(s_msg_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(s_msg_label, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(s_msg_label, lv_color_hex(0xe8edf2), 0);

    ESP_LOGI(TAG, "UI montada para %dx%d", DISPLAY_WIDTH, DISPLAY_HEIGHT);
}

static void lcd_direct_color_test(void)
{
    const int w = DISPLAY_WIDTH;
    const int h = DISPLAY_HEIGHT;
    const int chunk_h = 20;
    const size_t pixels = (size_t)w * chunk_h;
    uint16_t *buf = heap_caps_aligned_alloc(64, pixels * sizeof(uint16_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!buf) {
        ESP_LOGW(TAG, "Sem RAM interna DMA para teste direto de cor");
        return;
    }

    ESP_LOGI(TAG, "Teste direto LCD: faixas RGB");
    for (int y = 0; y < h; y += chunk_h) {
        int hh = ((y + chunk_h) <= h) ? chunk_h : (h - y);
        uint16_t color = (y < h / 3) ? rgb565(255, 0, 0) : (y < (2 * h) / 3) ? rgb565(0, 255, 0) : rgb565(0, 0, 255);
        for (int i = 0; i < w * hh; i++) buf[i] = color;
        esp_lcd_panel_draw_bitmap(s_panel, 0, y, w, y + hh, buf);
    }
    heap_caps_free(buf);
}

static esp_err_t touch_init(void)
{
    ESP_LOGI(TAG, "Inicializando touch GT911 SDA=%d SCL=%d", TOUCH_I2C_SDA_GPIO, TOUCH_I2C_SCL_GPIO);

    i2c_master_bus_config_t i2c_bus_conf = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = TOUCH_I2C_SDA_GPIO,
        .scl_io_num = TOUCH_I2C_SCL_GPIO,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&i2c_bus_conf, &s_i2c_bus), TAG, "falha criando I2C touch");

    esp_lcd_panel_io_handle_t tp_io = NULL;
    esp_lcd_panel_io_i2c_config_t tp_io_config = ESP_LCD_TOUCH_IO_I2C_GT911_CONFIG();
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_i2c(s_i2c_bus, &tp_io_config, &tp_io), TAG, "falha criando IO touch");

    const esp_lcd_touch_config_t tp_cfg = {
        .x_max = DISPLAY_WIDTH,
        .y_max = DISPLAY_HEIGHT,
        .rst_gpio_num = GPIO_NUM_NC,
        .int_gpio_num = GPIO_NUM_NC,
        .levels = {
            .reset = 0,
            .interrupt = 0,
        },
        .flags = {
            .swap_xy = 0,
            .mirror_x = 0,
            .mirror_y = 0,
        },
    };

    ESP_RETURN_ON_ERROR(esp_lcd_touch_new_i2c_gt911(tp_io, &tp_cfg, &s_touch), TAG, "falha inicializando GT911");
    return ESP_OK;
}

static void touch_task(void *arg)
{
    (void)arg;
    while (1) {
        if (s_touch) {
            uint16_t x[1] = {0};
            uint16_t y[1] = {0};
            uint8_t cnt = 0;
            esp_lcd_touch_read_data(s_touch);
            bool touched = esp_lcd_touch_get_coordinates(s_touch, x, y, NULL, &cnt, 1);
            if (touched && cnt > 0) {
                ESP_LOGI(TAG, "Touch: x=%u y=%u", x[0], y[0]);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(200));
    }
}

esp_err_t display_init(void)
{
    ESP_LOGI(TAG, "Iniciando JC4880P443 RAW MIPI-DPI %dx%d", DISPLAY_WIDTH, DISPLAY_HEIGHT);
    backlight_init();

    esp_ldo_channel_config_t ldo_cfg = {
        .chan_id = MIPI_DSI_PHY_LDO_CHAN,
        .voltage_mv = MIPI_DSI_PHY_LDO_VOLTAGE_MV,
    };
    ESP_RETURN_ON_ERROR(esp_ldo_acquire_channel(&ldo_cfg, &s_ldo_mipi_phy), TAG, "falha no LDO MIPI PHY");

    esp_lcd_dsi_bus_config_t bus_cfg = {
        .bus_id = 0,
        .num_data_lanes = 2,
        .phy_clk_src = MIPI_DSI_PHY_CLK_SRC_DEFAULT,
        .lane_bit_rate_mbps = DSI_LANE_BITRATE_MBPS,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_dsi_bus(&bus_cfg, &s_dsi_bus), TAG, "falha criando DSI bus");

    esp_lcd_dbi_io_config_t dbi_cfg = {
        .virtual_channel = 0,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_dbi(s_dsi_bus, &dbi_cfg, &s_dbi_io), TAG, "falha criando DBI IO");

    esp_lcd_dpi_panel_config_t dpi_cfg = {
        .virtual_channel = 0,
        .dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_DEFAULT,
        .dpi_clock_freq_mhz = DISPLAY_PCLK_MHZ,
        .in_color_format = LCD_COLOR_FMT_RGB565,
        .num_fbs = 1,
        .video_timing = {
            .h_size = DISPLAY_WIDTH,
            .v_size = DISPLAY_HEIGHT,
            .hsync_pulse_width = 12,
            .hsync_back_porch = 42,
            .hsync_front_porch = 42,
            .vsync_pulse_width = 2,
            .vsync_back_porch = 8,
            .vsync_front_porch = 166,
        },
    };

    ESP_LOGI(TAG, "Criando painel DPI cru: pclk=%dMHz lane=%dMbps", DISPLAY_PCLK_MHZ, DSI_LANE_BITRATE_MBPS);
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_dpi(s_dsi_bus, &dpi_cfg, &s_panel), TAG, "falha criando painel DPI");

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(6, 0, 0)
    esp_err_t dma2d_ret = esp_lcd_dpi_panel_enable_dma2d(s_panel);
    if (dma2d_ret != ESP_OK) {
        ESP_LOGW(TAG, "DMA2D nao habilitado: %s", esp_err_to_name(dma2d_ret));
    }
#endif

    if (RESET_LCD_GPIO >= 0) {
        gpio_config_t rst_cfg = {
            .pin_bit_mask = 1ULL << RESET_LCD_GPIO,
            .mode = GPIO_MODE_OUTPUT,
            .pull_up_en = GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        ESP_RETURN_ON_ERROR(gpio_config(&rst_cfg), TAG, "falha configurando reset LCD");
        gpio_set_level(RESET_LCD_GPIO, 1);
        vTaskDelay(pdMS_TO_TICKS(5));
        gpio_set_level(RESET_LCD_GPIO, 0);
        vTaskDelay(pdMS_TO_TICKS(5));
        gpio_set_level(RESET_LCD_GPIO, 1);
        vTaskDelay(pdMS_TO_TICKS(120));
    }

    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(s_panel), TAG, "falha init painel DPI");

    ESP_LOGI(TAG, "Enviando init sequence JC4880P443 via DBI/DCS");
    for (size_t i = 0; i < sizeof(jc4880p443_init_cmds) / sizeof(jc4880p443_init_cmds[0]); i++) {
        const lcd_init_cmd_t *c = &jc4880p443_init_cmds[i];
        esp_err_t ret = esp_lcd_panel_io_tx_param(s_dbi_io, c->cmd, c->data, c->data_bytes);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Falha DCS cmd 0x%02X: %s", c->cmd, esp_err_to_name(ret));
            return ret;
        }
        if (c->delay_ms) {
            vTaskDelay(pdMS_TO_TICKS(c->delay_ms));
        }
    }

    ESP_LOGI(TAG, "DCS: Sleep Out / Display On");
    esp_lcd_panel_io_tx_param(s_dbi_io, 0x11, NULL, 0);
    vTaskDelay(pdMS_TO_TICKS(120));
    esp_lcd_panel_io_tx_param(s_dbi_io, 0x29, NULL, 0);
    vTaskDelay(pdMS_TO_TICKS(50));

    esp_lcd_panel_disp_on_off(s_panel, true);
    vTaskDelay(pdMS_TO_TICKS(50));

    lcd_direct_color_test();

    lv_init();
    lv_display_t *disp = lv_display_create(DISPLAY_WIDTH, DISPLAY_HEIGHT);
    const size_t buf_lines = 40;
    const size_t buf_size = DISPLAY_WIDTH * buf_lines * sizeof(uint16_t);
    void *buf1 = heap_caps_malloc(buf_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    void *buf2 = heap_caps_malloc(buf_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    assert(buf1 && buf2);
    lv_display_set_buffers(disp, buf1, buf2, buf_size, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, lvgl_flush_cb);

    esp_timer_handle_t tick_timer;
    esp_timer_create_args_t tick_args = {.callback = lvgl_tick_cb, .name = "lvgl_tick"};
    ESP_RETURN_ON_ERROR(esp_timer_create(&tick_args, &tick_timer), TAG, "falha criando tick LVGL");
    ESP_RETURN_ON_ERROR(esp_timer_start_periodic(tick_timer, LVGL_TICK_PERIOD_MS * 1000), TAG, "falha iniciando tick LVGL");

    s_lvgl_mux = xSemaphoreCreateMutex();
    assert(s_lvgl_mux);
    xTaskCreatePinnedToCore(lvgl_task, "lvgl", LVGL_TASK_STACK_SIZE, NULL, LVGL_TASK_PRIORITY, NULL, 1);

    if (xSemaphoreTake(s_lvgl_mux, portMAX_DELAY)) {
        ui_build();
        xSemaphoreGive(s_lvgl_mux);
    }

    esp_err_t touch_ret = touch_init();
    if (touch_ret == ESP_OK) {
        xTaskCreatePinnedToCore(touch_task, "touch", 4096, NULL, 3, NULL, 1);
    } else {
        ESP_LOGW(TAG, "Touch GT911 nao inicializou: %s", esp_err_to_name(touch_ret));
    }

    ESP_LOGI(TAG, "Display init finalizado");
    return ESP_OK;
}

void display_set_wifi_status(bool connected, const char *ip_str)
{
    if (!s_label_wifi || !s_lvgl_mux) return;
    if (xSemaphoreTake(s_lvgl_mux, pdMS_TO_TICKS(100))) {
        if (connected && ip_str) {
            lv_label_set_text_fmt(s_label_wifi, LV_SYMBOL_WIFI " %s", ip_str);
            lv_obj_set_style_text_color(s_label_wifi, lv_color_hex(0x00d4aa), 0);
        } else {
            lv_label_set_text(s_label_wifi, LV_SYMBOL_WIFI " Offline");
            lv_obj_set_style_text_color(s_label_wifi, lv_color_hex(0xff4757), 0);
        }
        xSemaphoreGive(s_lvgl_mux);
    }
}

void display_set_mqtt_status(bool connected)
{
    if (!s_label_mqtt || !s_lvgl_mux) return;
    if (xSemaphoreTake(s_lvgl_mux, pdMS_TO_TICKS(100))) {
        if (connected) {
            lv_label_set_text(s_label_mqtt, "MQTT: OK");
            lv_obj_set_style_text_color(s_label_mqtt, lv_color_hex(0x00d4aa), 0);
        } else {
            lv_label_set_text(s_label_mqtt, "MQTT: --");
            lv_obj_set_style_text_color(s_label_mqtt, lv_color_hex(0xff4757), 0);
        }
        xSemaphoreGive(s_lvgl_mux);
    }
}

void display_show_message(const char *text, msg_type_t type)
{
    if (!s_msg_label || !text || !s_lvgl_mux) return;
    static const uint32_t type_colors[] = {
        [MSG_TYPE_INFO]  = 0xe8edf2,
        [MSG_TYPE_ALERT] = 0xffc857,
        [MSG_TYPE_ERROR] = 0xff4757,
    };
    if (xSemaphoreTake(s_lvgl_mux, pdMS_TO_TICKS(200))) {
        if (s_msg_timer) {
            lv_timer_delete(s_msg_timer);
            s_msg_timer = NULL;
        }
        lv_label_set_text(s_msg_label, text);
        uint32_t color = type <= MSG_TYPE_ERROR ? type_colors[type] : type_colors[MSG_TYPE_INFO];
        lv_obj_set_style_text_color(s_msg_label, lv_color_hex(color), 0);
        if (s_idle_label) lv_obj_add_flag(s_idle_label, LV_OBJ_FLAG_HIDDEN);
        if (s_msg_box) lv_obj_remove_flag(s_msg_box, LV_OBJ_FLAG_HIDDEN);
        s_msg_timer = lv_timer_create(msg_timeout_cb, MSG_DISPLAY_TIMEOUT_MS, NULL);
        lv_timer_set_repeat_count(s_msg_timer, 1);
        xSemaphoreGive(s_lvgl_mux);
    }
}
