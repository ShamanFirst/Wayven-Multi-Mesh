#include "ota.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <sys/lock.h>

#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_ota_ops.h"
#include "mesh_store.h"

static struct {
    bool active;
    bool open;                  // the slot is being written
    size_t total;
    size_t got;
    esp_ota_handle_t h;
    const esp_partition_t *to;
    const void *data;
    size_t len;
    int step;                   // 0 begin, 1 write, 2 end and switch, 3 give up
    esp_err_t err;
} s;

// The page and the app may both send a program: one call at a time. Parts of two files mixed
// together make a broken one, which ota_end refuses.
static _lock_t s_lock;

static void job(void *arg)
{
    if (s.step == 0) {
        s.err = esp_ota_begin(s.to, OTA_WITH_SEQUENTIAL_WRITES, &s.h);
    } else if (s.step == 1) {
        s.err = esp_ota_write(s.h, s.data, s.len);
    } else if (s.step == 2) {
        s.err = esp_ota_end(s.h);
        s.err = s.err == ESP_OK ? esp_ota_set_boot_partition(s.to) : s.err;
    } else {
        s.err = esp_ota_abort(s.h);
    }
}

static bool step(int what, const void *data, size_t len)
{
    s.step = what;
    s.data = data;
    s.len = len;
    mesh_store_run(job, NULL);          // writes flash: on a stack in internal RAM
    return s.err == ESP_OK;
}

static void give_up(void)
{
    if (s.open) {
        s.open = false;
        step(3, NULL, 0);
    }
    s.active = false;
}

static const char *no(const char *why)
{
    give_up();
    return why;
}

static const char *begin(size_t total)
{
    give_up();
    s.to = esp_ota_get_next_update_partition(NULL);
    if (s.to == NULL || total < 200000 || total > s.to->size) {
        return "To nie jest plik z programem tego urządzenia";
    }
    s.active = true;
    s.total = total;
    s.got = 0;
    return NULL;
}

static bool ours(const uint8_t *p, size_t len)
{
    esp_image_header_t h;
    esp_app_desc_t d;
    if (len < sizeof(h) + sizeof(esp_image_segment_header_t) + sizeof(d)) {
        return false;
    }
    memcpy(&h, p, sizeof(h));
    memcpy(&d, p + sizeof(h) + sizeof(esp_image_segment_header_t), sizeof(d));
    return h.magic == ESP_IMAGE_HEADER_MAGIC && h.chip_id == CONFIG_IDF_FIRMWARE_CHIP_ID && d.magic_word == ESP_APP_DESC_MAGIC_WORD &&
           strncmp(d.project_name, esp_app_get_description()->project_name, sizeof(d.project_name)) == 0;
}

static const char *put(const void *data, size_t len)
{
    if (!s.active || s.got + len > s.total) {
        return no("Zapis nowego programu nie powiódł się");
    }
    if (s.got == 0) {
        if (!ours(data, len)) {
            return no("To nie jest plik z programem tego urządzenia");
        }
        s.open = step(0, NULL, 0);
        if (!s.open) {
            return no("Nie udało się przygotować pamięci na nowy program");
        }
    }
    if (!step(1, data, len)) {
        return no("Zapis nowego programu nie powiódł się");
    }
    s.got += len;
    return NULL;
}

static const char *finish(void)
{
    if (!s.open || s.got != s.total) {
        return no("Zapis nowego programu nie powiódł się");
    }
    s.open = false;
    s.active = false;
    return step(2, NULL, 0) ? NULL : "Plik jest uszkodzony. Zostaje dotychczasowy program.";
}

void ota_abort(void)
{
    _lock_acquire(&s_lock);
    give_up();
    _lock_release(&s_lock);
}

const char *ota_begin(size_t total)
{
    _lock_acquire(&s_lock);
    const char *bad = begin(total);
    _lock_release(&s_lock);
    return bad;
}

const char *ota_write(const void *data, size_t len)
{
    _lock_acquire(&s_lock);
    const char *bad = put(data, len);
    _lock_release(&s_lock);
    return bad;
}

const char *ota_end(void)
{
    _lock_acquire(&s_lock);
    const char *bad = finish();
    _lock_release(&s_lock);
    return bad;
}
