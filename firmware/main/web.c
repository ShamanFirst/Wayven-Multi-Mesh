// The page and its requests over HTTP.
#include "web.h"

#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <string.h>
#include <strings.h>

#include "api.h"
#include "cert.h"
#include "dev_cfg.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_https_server.h"
#include "esp_app_format.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "mbedtls/ssl.h"
#include "mesh_store.h"
#include "mesh_svc.h"
#include "net.h"

extern const uint8_t page_start[] asm("_binary_index_html_gz_start");
extern const uint8_t page_end[] asm("_binary_index_html_gz_end");
// The page's texts in one language each, a script that index.html loads first (tools/gen_web.py).
#define WORDS(l) extern const uint8_t words_##l[] asm("_binary_" #l "_js_gz_start"), words_##l##_end[] asm("_binary_" #l "_js_gz_end");
WORDS(pl)
WORDS(en)
WORDS(de)
WORDS(el)
WORDS(es)
WORDS(fr)
WORDS(it)
WORDS(nl)
WORDS(ru)
#undef WORDS
static const struct {
    char lang[3];
    const uint8_t *from;
    const uint8_t *to;
} WORDS[] = {{"pl", words_pl, words_pl_end}, {"en", words_en, words_en_end}, {"de", words_de, words_de_end}, {"el", words_el, words_el_end}, {"es", words_es, words_es_end}, {"fr", words_fr, words_fr_end}, {"it", words_it, words_it_end}, {"nl", words_nl, words_nl_end}, {"ru", words_ru, words_ru_end}};
extern const uint8_t medium_start[] asm("_binary_medium_woff2_start");
extern const uint8_t medium_end[] asm("_binary_medium_woff2_end");
extern const uint8_t bold_start[] asm("_binary_bold_woff2_start");
extern const uint8_t bold_end[] asm("_binary_bold_woff2_end");

#define BODY_MAX 4096

static const char *TAG = "web";

static esp_err_t answer(httpd_req_t *r, int status, const char *type, const void *data, size_t len)
{
    static const struct { int code; const char *line; } lines[] = {{200, "200 OK"}, {400, "400 Bad Request"}, {401, "401 Unauthorized"},
        {403, "403 Forbidden"}, {404, "404 Not Found"}, {409, "409 Conflict"}, {413, "413 Payload Too Large"}, {429, "429 Too Many Requests"},
        {503, "503 Service Unavailable"}};
    const char *line = "500 Internal Server Error";
    for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); i++) {
        line = lines[i].code == status ? lines[i].line : line;
    }
    httpd_resp_set_status(r, line);
    httpd_resp_set_type(r, type);
    httpd_resp_set_hdr(r, "X-Content-Type-Options", "nosniff");
    return httpd_resp_send(r, data, (ssize_t)len);
}

static esp_err_t answer_text(httpd_req_t *r, int status, const char *error)
{
    sbuf_t b = {0};
    sb_add(&b, "{\"error\":");
    sb_str(&b, error);
    sb_add(&b, "}");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    const esp_err_t e = answer(r, status, "application/json", b.p != NULL ? b.p : "{}", b.p != NULL ? b.len : 2);
    sb_free(&b);
    return e;
}

// The request names us: an address in numbers, <host>.local or <host>. Any other name is a phone
// looking for the internet in our own network, or a strange page that had its name pointed at us.
static bool for_us(httpd_req_t *r)
{
    char h[64];
    if (httpd_req_get_hdr_value_str(r, "Host", h, sizeof(h)) != ESP_OK) {
        return false;
    }
    h[strcspn(h, ":")] = '\0';
    if (h[0] != '\0' && strspn(h, "0123456789.") == strlen(h)) {
        return true;
    }
    dev_cfg_t *d = heap_caps_malloc(sizeof(*d), MALLOC_CAP_SPIRAM);
    if (d == NULL) {
        return false;
    }
    dev_cfg_get(d);
    const size_t n = strlen(d->host);
    const bool ok = strncasecmp(h, d->host, n) == 0 && (h[n] == '\0' || strcasecmp(h + n, ".local") == 0);
    free(d);
    return ok;
}

static bool logged_in(httpd_req_t *r)
{
    if (!api_pin_set()) {
        return true;
    }
    char v[48] = "";
    size_t n = sizeof(v);
    return httpd_req_get_cookie_val(r, "wmm", v, &n) == ESP_OK && api_token_ok(v);
}

// Phones ask well-known addresses whether there is internet. Until the assistant is done they are
// sent to the page (which opens it by itself); afterwards they hear that all is well, so that they
// stay in this network.
static esp_err_t strange_host(httpd_req_t *r)
{
    dev_cfg_t *d = heap_caps_malloc(sizeof(*d), MALLOC_CAP_SPIRAM);
    bool ready = false;
    if (d != NULL) {
        dev_cfg_get(d);
        ready = d->setup_done;
        free(d);
    }
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    if (ready) {
        if (strstr(r->uri, "generate_204") != NULL || strstr(r->uri, "gen_204") != NULL) {
            httpd_resp_set_status(r, "204 No Content");
            return httpd_resp_send(r, NULL, 0);
        }
        if (strstr(r->uri, "hotspot-detect") != NULL || strstr(r->uri, "library/test/success") != NULL) {
            static const char ok[] = "<HTML><HEAD><TITLE>Success</TITLE></HEAD><BODY>Success</BODY></HTML>";
            return answer(r, 200, "text/html", ok, sizeof(ok) - 1);
        }
        if (strstr(r->uri, "connecttest.txt") != NULL) {
            return answer(r, 200, "text/plain", "Microsoft Connect Test", 22);
        }
        if (strstr(r->uri, "ncsi.txt") != NULL) {
            return answer(r, 200, "text/plain", "Microsoft NCSI", 14);
        }
    }
    net_stat_t n;
    net_get(&n);
    char to[40];
    snprintf(to, sizeof(to), "http://%s/", n.ap_ip[0] != '\0' ? n.ap_ip : n.sta_ip);
    httpd_resp_set_status(r, "302 Found");
    httpd_resp_set_hdr(r, "Location", to);
    return httpd_resp_send(r, NULL, 0);
}

static esp_err_t run_api(httpd_req_t *r, char *body)
{
    char path[32];
    const char *q = strchr(r->uri, '?');
    const char *from = r->uri + strlen("/api/");
    const size_t n = q != NULL ? (size_t)(q - from) : strlen(from);
    if (n >= sizeof(path)) {
        return answer_text(r, 404, "Nie ma takiej funkcji");
    }
    memcpy(path, from, n);
    path[n] = '\0';
    if (!logged_in(r) && strcmp(path, "login") != 0) {
        return answer_text(r, 401, "Podaj PIN");
    }
    const api_req_t a = {.path = path, .query = q != NULL ? q + 1 : "", .body = body};
    sbuf_t out = {0};
    const int status = api_handle(&a, &out);
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    const esp_err_t e = answer(r, status, "application/json", out.p != NULL ? out.p : "{}", out.p != NULL ? out.len : 2);
    sb_free(&out);
    return e;
}

// The page belongs to this firmware: a browser asks again every time, and mostly hears "unchanged".
// tag must live until the answer is sent.
static bool unchanged(httpd_req_t *r, const char *kind, char *tag, size_t size)
{
    const uint8_t *h = esp_app_get_description()->app_elf_sha256;
    snprintf(tag, size, "\"%02x%02x%02x%02x%s\"", h[0], h[1], h[2], h[3], kind);
    char seen[24] = "";
    httpd_resp_set_hdr(r, "ETag", tag);
    httpd_resp_set_hdr(r, "Cache-Control", "no-cache");
    if (httpd_req_get_hdr_value_str(r, "If-None-Match", seen, sizeof(seen)) != ESP_OK || strcmp(seen, tag) != 0) {
        return false;
    }
    httpd_resp_set_status(r, "304 Not Modified");
    httpd_resp_send(r, NULL, 0);
    return true;
}

// The language the owner set, or that of the country; before the assistant ran, the browser's.
static esp_err_t words(httpd_req_t *r)
{
    dev_cfg_t *d = heap_caps_malloc(sizeof(*d), MALLOC_CAP_SPIRAM);
    char lang[3] = "en";
    if (d != NULL) {
        dev_cfg_get(d);
        strlcpy(lang, dev_lang(d), sizeof(lang));
        free(d);
    }
    char want[96] = "";
    if (lang[0] == '\0') {
        strlcpy(lang, "en", sizeof(lang));
        const esp_err_t e = httpd_req_get_hdr_value_str(r, "Accept-Language", want, sizeof(want));
        const char first[3] = {(char)tolower((unsigned char)want[0]), want[0] != '\0' ? (char)tolower((unsigned char)want[1]) : '\0', '\0'};
        if ((e == ESP_OK || e == ESP_ERR_HTTPD_RESULT_TRUNC) && dev_lang_ok(first)) {
            strlcpy(lang, first, sizeof(lang));
        }
    }
    httpd_resp_set_hdr(r, "Vary", "Accept-Language");
    char tag[24];
    if (unchanged(r, lang, tag, sizeof(tag))) {
        return ESP_OK;
    }
    for (size_t i = 0; i < sizeof(WORDS) / sizeof(WORDS[0]); i++) {
        if (strcmp(WORDS[i].lang, lang) == 0) {
            httpd_resp_set_hdr(r, "Content-Encoding", "gzip");
            return answer(r, 200, "text/javascript; charset=utf-8", WORDS[i].from, (size_t)(WORDS[i].to - WORDS[i].from));
        }
    }
    return answer(r, 404, "text/plain", "404", 3);
}

static esp_err_t on_get(httpd_req_t *r)
{
    if (!for_us(r)) {
        return strange_host(r);
    }
    net_touch();
    if (strncmp(r->uri, "/api/", 5) == 0) {
        return run_api(r, NULL);
    }
    if (strncmp(r->uri, "/f/", 3) == 0) {
        const bool bold = strstr(r->uri, "bold") != NULL;
        httpd_resp_set_hdr(r, "Cache-Control", "public, max-age=31536000, immutable");
        return answer(r, 200, "font/woff2", bold ? bold_start : medium_start,
                      bold ? (size_t)(bold_end - bold_start) : (size_t)(medium_end - medium_start));
    }
    if (strcmp(r->uri, "/l.js") == 0) {
        return words(r);
    }
    if (strcmp(r->uri, "/") != 0 && strncmp(r->uri, "/?", 2) != 0 && strcmp(r->uri, "/index.html") != 0) {
        return answer(r, 404, "text/plain", "404", 3);
    }
    char tag[24];
    if (unchanged(r, "", tag, sizeof(tag))) {
        return ESP_OK;
    }
    httpd_resp_set_hdr(r, "Content-Encoding", "gzip");
    httpd_resp_set_hdr(r, "X-Frame-Options", "DENY");
    httpd_resp_set_hdr(r, "Referrer-Policy", "origin");
    return answer(r, 200, "text/html; charset=utf-8", page_start, (size_t)(page_end - page_start));
}

// --- Update: the body is the firmware image ---

typedef struct {
    esp_ota_handle_t h;
    const esp_partition_t *to;
    const void *data;
    size_t len;
    int step;                   // 0 begin, 1 write, 2 end and switch, 3 give up
    esp_err_t err;
} ota_job_t;

static void ota_job(void *arg)
{
    ota_job_t *j = arg;
    if (j->step == 0) {
        j->err = esp_ota_begin(j->to, OTA_WITH_SEQUENTIAL_WRITES, &j->h);
    } else if (j->step == 1) {
        j->err = esp_ota_write(j->h, j->data, j->len);
    } else if (j->step == 2) {
        j->err = esp_ota_end(j->h);
        j->err = j->err == ESP_OK ? esp_ota_set_boot_partition(j->to) : j->err;
    } else {
        j->err = esp_ota_abort(j->h);
    }
}

static esp_err_t ota_step(ota_job_t *j, int step, const void *data, size_t len)
{
    j->step = step;
    j->data = data;
    j->len = len;
    mesh_store_run(ota_job, j);         // writes flash: on a stack in internal RAM
    return j->err;
}

static esp_err_t update(httpd_req_t *r)
{
    if (api_pin_missing()) {
        return answer_text(r, 403, "Najpierw ustaw PIN panelu, aby zaktualizować firmware.");
    }
    ota_job_t j = {.to = esp_ota_get_next_update_partition(NULL)};
    if (j.to == NULL || r->content_len < 200000 || r->content_len > j.to->size) {
        return answer_text(r, 400, "To nie jest plik z programem tego urządzenia");
    }
    const size_t cap = 4096;
    char *buf = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
    size_t got = 0;
    bool open = false;
    const char *bad = buf == NULL ? "Brak pamięci" : NULL;
    while (bad == NULL && got < r->content_len) {
        size_t n = 0;
        unsigned timeouts = 0;
        while (n < cap && got + n < r->content_len) {
            const int k = httpd_req_recv(r, buf + n, cap - n < r->content_len - got - n ? cap - n : r->content_len - got - n);
            if (k == HTTPD_SOCK_ERR_TIMEOUT && timeouts++ < 2) {
                continue;
            }
            if (k <= 0) {
                free(buf);
                if (open) {
                    ota_step(&j, 3, NULL, 0);
                }
                return ESP_FAIL;
            }
            timeouts = 0;
            n += (size_t)k;
        }
        if (got == 0) {
            esp_image_header_t header;
            memcpy(&header, buf, sizeof(header));
            esp_app_desc_t d;
            memcpy(&d, buf + sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t), sizeof(d));
            if (header.magic != ESP_IMAGE_HEADER_MAGIC || header.chip_id != CONFIG_IDF_FIRMWARE_CHIP_ID || d.magic_word != ESP_APP_DESC_MAGIC_WORD ||
                strncmp(d.project_name, esp_app_get_description()->project_name, sizeof(d.project_name)) != 0) {
                bad = "To nie jest plik z programem tego urządzenia";
                break;
            }
            open = ota_step(&j, 0, NULL, 0) == ESP_OK;
            bad = open ? NULL : "Nie udało się przygotować pamięci na nowy program";
        }
        if (bad == NULL && ota_step(&j, 1, buf, n) != ESP_OK) {
            bad = "Zapis nowego programu nie powiódł się";
        }
        got += n;
        net_touch();
    }
    free(buf);
    if (bad == NULL) {
        open = false;
        bad = ota_step(&j, 2, NULL, 0) == ESP_OK ? NULL : "Plik jest uszkodzony. Zostaje dotychczasowy program.";
    }
    if (open) {
        ota_step(&j, 3, NULL, 0);
    }
    if (bad != NULL) {
        ESP_LOGW(TAG, "update refused: %s", bad);
        answer_text(r, 400, bad);
        return ESP_FAIL;                // the rest of the body is not wanted
    }
    sbuf_t out = {0};
    const api_req_t a = {.path = "restart", .query = "", .body = "{}"};
    const int status = api_handle(&a, &out);
    const esp_err_t e = answer(r, status, "application/json", out.p, out.len);
    sb_free(&out);
    return e;
}

static esp_err_t on_post(httpd_req_t *r)
{
    // The extra header cannot come from a form or script of another site without asking first, and
    // that question is never answered.
    if (!for_us(r) || httpd_req_get_hdr_value_len(r, "X-Wmm") == 0) {
        return answer_text(r, 403, "Zapytanie z obcej strony");
    }
    net_touch();
    if (strcmp(r->uri, "/api/update") == 0) {
        return logged_in(r) ? update(r) : answer_text(r, 401, "Podaj PIN");
    }
    if (strncmp(r->uri, "/api/", 5) != 0) {
        return answer(r, 404, "text/plain", "404", 3);
    }
    if (r->content_len == 0 || r->content_len > BODY_MAX) {
        return answer_text(r, 413, "Złe zapytanie");
    }
    char *body = heap_caps_malloc(r->content_len + 1, MALLOC_CAP_SPIRAM);
    if (body == NULL) {
        return answer_text(r, 503, "Brak pamięci, spróbuj za chwilę");
    }
    size_t got = 0;
    for (int waits = 0; got < r->content_len;) {
        const int k = httpd_req_recv(r, body + got, r->content_len - got);
        if (k == HTTPD_SOCK_ERR_TIMEOUT && waits++ < 2) {
            continue;
        }
        if (k <= 0) {
            free(body);
            return ESP_FAIL;
        }
        got += (size_t)k;
    }
    body[got] = '\0';
    const esp_err_t e = run_api(r, body);
    free(body);
    return e;
}

static void handlers(httpd_handle_t h)
{
    const httpd_uri_t get = {.uri = "/*", .method = HTTP_GET, .handler = on_get};
    const httpd_uri_t pst = {.uri = "/*", .method = HTTP_POST, .handler = on_post};
    httpd_register_uri_handler(h, &get);
    httpd_register_uri_handler(h, &pst);
}

// A phone in our own network finds every name at our address, so all its apps try to open their
// encrypted connections here. They say whom they want before anything expensive is computed: only
// those that mean us go on. A browser that was given an address instead of a name says nothing.
static uint32_t s_strangers;

static int for_us_tls(mbedtls_ssl_context *ssl)
{
    size_t n = 0;
    const char *name = (const char *)mbedtls_ssl_get_hs_sni(ssl, &n);
    if (name == NULL || n == 0) {
        return 0;
    }
    dev_cfg_t d;
    dev_cfg_get(&d);
    net_stat_t net;
    net_get(&net);
    char own[32];
    snprintf(own, sizeof(own), "%s.local", d.host);
    const char *const ok[] = {own, net.ap_ip, net.sta_ip};
    for (size_t i = 0; i < sizeof(ok) / sizeof(ok[0]); i++) {
        if (strlen(ok[i]) == n && strncasecmp(ok[i], name, n) == 0) {
            return 0;
        }
    }
    s_strangers++;
    return MBEDTLS_ERR_SSL_UNRECOGNIZED_NAME;
}

uint32_t web_strangers(void)
{
    return s_strangers;
}

// The same page encrypted: only there does a browser tell it where the phone is. Started in a task
// of its own, because the first time the certificate has to be made.
static void secure_task(void *arg)
{
    cert_t *c = heap_caps_malloc(sizeof(*c), MALLOC_CAP_SPIRAM);
    dev_cfg_t *d = heap_caps_malloc(sizeof(*d), MALLOC_CAP_SPIRAM);
    if (c != NULL && d != NULL) {
        dev_cfg_get(d);
        if (cert_get(d->host, c)) {
            httpd_ssl_config_t s = HTTPD_SSL_CONFIG_DEFAULT();
            s.servercert = c->cert;
            s.servercert_len = c->cert_len;
            s.prvtkey_pem = c->key;             // DER goes here too
            s.prvtkey_len = c->key_len;
            s.session_tickets = true;
            s.cert_select_cb = for_us_tls;
            esp_log_level_set("esp_https_server", ESP_LOG_NONE);       // a refused stranger is no error
            esp_log_level_set("esp-tls-mbedtls", ESP_LOG_NONE);
            esp_log_level_set("httpd", ESP_LOG_NONE);
            s.httpd.stack_size = 12288;
            s.httpd.task_caps = MALLOC_CAP_SPIRAM;
            s.httpd.task_priority = 3;          // below the decoders and the plain page
            s.httpd.core_id = 0;
            s.httpd.max_open_sockets = 4;
            s.httpd.lru_purge_enable = true;
            s.httpd.max_resp_headers = 10;
            s.httpd.uri_match_fn = httpd_uri_match_wildcard;
            httpd_handle_t h = NULL;
            const esp_err_t e = httpd_ssl_start(&h, &s);
            if (e == ESP_OK) {
                handlers(h);
            } else {
                ESP_LOGE(TAG, "encrypted page: %s", esp_err_to_name(e));
            }
        }
    }
    free(d);
    free(c);
    vTaskDeleteWithCaps(NULL);
}

void web_start(void)
{
    httpd_config_t c = HTTPD_DEFAULT_CONFIG();
    c.stack_size = 9216;
    c.task_caps = MALLOC_CAP_SPIRAM;
    c.task_priority = 4;
    c.core_id = 0;
    c.max_open_sockets = 7;
    c.lru_purge_enable = true;
    c.max_resp_headers = 10;
    c.uri_match_fn = httpd_uri_match_wildcard;
    c.recv_wait_timeout = 6;
    c.send_wait_timeout = 6;
    httpd_handle_t h;
    if (httpd_start(&h, &c) != ESP_OK) {
        ESP_LOGE(TAG, "server did not start");
        return;
    }
    handlers(h);
    xTaskCreatePinnedToCoreWithCaps(secure_task, "secure", 10240, NULL, 2, NULL, 0, MALLOC_CAP_SPIRAM);
}
