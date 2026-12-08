#include "settings.h"

#include <string.h>

#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

#define SETTINGS_VERSION 2

static const char *TAG = "settings";
settings_t g_set;

static void defaults(void) {
  memset(&g_set, 0, sizeof(g_set));
  g_set.version = SETTINGS_VERSION;
  g_set.rate = 1000000;
  g_set.samples = 20000;
  g_set.dcount = 8;
  g_set.amask = 0;
}

void settings_load(void) {
  esp_err_t err = nvs_flash_init();
  if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    ESP_ERROR_CHECK(nvs_flash_erase());
    err = nvs_flash_init();
  }
  ESP_ERROR_CHECK(err);
  defaults();
  nvs_handle_t h;
  if (nvs_open("cydsr", NVS_READONLY, &h) != ESP_OK)
    return;
  settings_t s;
  size_t len = sizeof(s);
  if (nvs_get_blob(h, "cfg", &s, &len) == ESP_OK && len == sizeof(s) &&
      s.version == SETTINGS_VERSION) {
    g_set = s;
  } else {
    ESP_LOGI(TAG, "no stored settings, using defaults");
  }
  nvs_close(h);
}

void settings_save(void) {
  nvs_handle_t h;
  if (nvs_open("cydsr", NVS_READWRITE, &h) != ESP_OK)
    return;
  if (nvs_set_blob(h, "cfg", &g_set, sizeof(g_set)) == ESP_OK)
    nvs_commit(h);
  nvs_close(h);
}
