#include <Arduino.h>
#include <lvgl.h>
#include <Wire.h>
#include <esp_timer.h>

#include "board_config.h"
#include "display.h"
#include "touch.h"
#include "player.h"
#include "ui.h"

static LGFX tft;

static constexpr uint32_t BUF_LINES = 40;
static lv_disp_draw_buf_t drawBuf;
static lv_color_t *buf1 = nullptr;
static lv_color_t *buf2 = nullptr;

static void flushCb(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *px) {
    uint32_t w = area->x2 - area->x1 + 1;
    uint32_t h = area->y2 - area->y1 + 1;

    tft.startWrite();
    tft.setAddrWindow(area->x1, area->y1, w, h);
    tft.writePixels((lgfx::rgb565_t *)px, w * h);
    tft.endWrite();

    lv_disp_flush_ready(drv);
}

static void touchCb(lv_indev_drv_t *, lv_indev_data_t *data) {
    int32_t x, y;
    if (touch::read(x, y)) {
        data->state   = LV_INDEV_STATE_PRESSED;
        data->point.x = x;
        data->point.y = y;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }
}

static void lvglTick(void *) { lv_tick_inc(1); }
void setup() {
    Serial.begin(115200);
    while (!Serial && millis() < 3000) delay(10);
    delay(300);
    pinMode(PIN_BOOT_KEY, INPUT_PULLUP);
    Serial.println("\n[boot] ES3C28P DAP");
    Serial.printf("[boot] PSRAM: %s (%u bytes free)\n",
                  psramFound() ? "found" : "ABSENT", ESP.getFreePsram());

    // One I2C owner for both the touch controller and the codec.
    Wire.begin(PIN_TP_SDA, PIN_TP_SCL, 400000);
    touch::scanBus();

    tft.init();
    tft.setRotation(0);
    tft.setBrightness(160);
    tft.fillScreen(TFT_BLACK);

    bool touchOk = touch::begin();

    // Both axes are mirrored on this panel relative to the controller's
    // native orientation.
    touch::setTransform(false, true, true);

    lv_init();

    size_t bufPixels = LCD_WIDTH * BUF_LINES;
    buf1 = (lv_color_t *)heap_caps_malloc(bufPixels * sizeof(lv_color_t), MALLOC_CAP_SPIRAM);
    buf2 = (lv_color_t *)heap_caps_malloc(bufPixels * sizeof(lv_color_t), MALLOC_CAP_SPIRAM);
    if (!buf1) {
        Serial.println("[boot] no PSRAM buffer, falling back to internal RAM");
        bufPixels = LCD_WIDTH * 16;
        buf1 = (lv_color_t *)heap_caps_malloc(bufPixels * sizeof(lv_color_t), MALLOC_CAP_DMA);
        buf2 = nullptr;
    }
    lv_disp_draw_buf_init(&drawBuf, buf1, buf2, bufPixels);

    static lv_disp_drv_t dispDrv;
    lv_disp_drv_init(&dispDrv);
    dispDrv.hor_res  = LCD_WIDTH;
    dispDrv.ver_res  = LCD_HEIGHT;
    dispDrv.flush_cb = flushCb;
    dispDrv.draw_buf = &drawBuf;
    lv_disp_drv_register(&dispDrv);

    static lv_indev_drv_t indevDrv;
    lv_indev_drv_init(&indevDrv);
    indevDrv.type    = LV_INDEV_TYPE_POINTER;
    indevDrv.read_cb = touchCb;
    lv_indev_drv_register(&indevDrv);

    const esp_timer_create_args_t targs = {
        .callback = &lvglTick, .arg = nullptr,
        .dispatch_method = ESP_TIMER_TASK, .name = "lv_tick",
        .skip_unhandled_events = true
    };
    esp_timer_handle_t th;
    esp_timer_create(&targs, &th);
    esp_timer_start_periodic(th, 1000);

    // Failures here are no longer fatal - the UI still loads so the display
    // and touch can be verified independently of the card and the codec.
    player::begin();

    ui::begin();
    Serial.println("[boot] ready");
}

void loop() {
    static bool screenOn = true;
    static bool bootReleased = true;
    static uint32_t bootChangedAt = 0;

    bool bootPressed = digitalRead(PIN_BOOT_KEY) == LOW;
    if (bootPressed != !bootReleased && millis() - bootChangedAt >= 250) {
        bootReleased = !bootPressed;
        bootChangedAt = millis();
        if (bootPressed) {
            screenOn = !screenOn;
            tft.setBrightness(screenOn ? 160 : 0);
        }
    }

    lv_timer_handler();
    ui::tick();
    delay(5);
}
