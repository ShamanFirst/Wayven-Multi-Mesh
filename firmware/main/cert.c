#include "cert.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "mbedtls/ecp.h"
#include "mbedtls/oid.h"
#include "mbedtls/pk.h"
#include "mbedtls/x509_crt.h"
#include "mesh_store.h"

typedef struct {
    char host[25];
    uint16_t cert_len;
    uint16_t key_len;
    uint8_t data[860];          // certificate, then key
} stored_t;

static int chip_random(void *ctx, unsigned char *out, size_t n)
{
    esp_fill_random(out, n);
    return 0;
}

static bool make(const char *host, stored_t *s)
{
    mbedtls_pk_context pk;
    mbedtls_x509write_cert w;
    mbedtls_pk_init(&pk);
    mbedtls_x509write_crt_init(&w);
    char subject[64];
    char local[40];
    snprintf(subject, sizeof(subject), "CN=%s.local,O=Wayven multi mesh", host);
    snprintf(local, sizeof(local), "%s.local", host);
    static const uint8_t own[4] = {192, 168, 4, 1};
    mbedtls_x509_san_list san[2] = {0};
    san[0].node.type = MBEDTLS_X509_SAN_DNS_NAME;
    san[0].node.san.unstructured_name.p = (unsigned char *)local;
    san[0].node.san.unstructured_name.len = strlen(local);
    san[0].next = &san[1];
    san[1].node.type = MBEDTLS_X509_SAN_IP_ADDRESS;
    san[1].node.san.unstructured_name.p = (unsigned char *)own;
    san[1].node.san.unstructured_name.len = 4;
    mbedtls_asn1_sequence use = {.buf = {.tag = MBEDTLS_ASN1_OID, .p = (unsigned char *)MBEDTLS_OID_SERVER_AUTH, .len = MBEDTLS_OID_SIZE(MBEDTLS_OID_SERVER_AUTH)}};
    uint8_t serial[8];
    esp_fill_random(serial, sizeof(serial));
    serial[0] = (uint8_t)((serial[0] & 0x3F) | 0x40);
    int e = mbedtls_pk_setup(&pk, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY));
    e = e != 0 ? e : mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(pk), chip_random, NULL);
    mbedtls_x509write_crt_set_version(&w, MBEDTLS_X509_CRT_VERSION_3);
    mbedtls_x509write_crt_set_md_alg(&w, MBEDTLS_MD_SHA256);
    mbedtls_x509write_crt_set_subject_key(&w, &pk);
    mbedtls_x509write_crt_set_issuer_key(&w, &pk);
    e = e != 0 ? e : mbedtls_x509write_crt_set_subject_name(&w, subject);
    e = e != 0 ? e : mbedtls_x509write_crt_set_issuer_name(&w, subject);
    e = e != 0 ? e : mbedtls_x509write_crt_set_serial_raw(&w, serial, sizeof(serial));
    // Fixed dates: the device may not know the time when it makes this.
    e = e != 0 ? e : mbedtls_x509write_crt_set_validity(&w, "20260101000000", "20451231235959");
    e = e != 0 ? e : mbedtls_x509write_crt_set_basic_constraints(&w, 0, -1);
    e = e != 0 ? e : mbedtls_x509write_crt_set_subject_alternative_name(&w, san);
    e = e != 0 ? e : mbedtls_x509write_crt_set_ext_key_usage(&w, &use);
    // Both writers fill their buffer from the end.
    uint8_t *buf = heap_caps_malloc(1200, MALLOC_CAP_SPIRAM);
    const int cert = e == 0 && buf != NULL ? mbedtls_x509write_crt_der(&w, buf, 1200, chip_random, NULL) : -1;
    bool ok = cert > 0 && cert <= (int)sizeof(((cert_t *)0)->cert);
    if (ok) {
        memcpy(s->data, buf + 1200 - cert, (size_t)cert);
        const int key = mbedtls_pk_write_key_der(&pk, buf, 1200);
        ok = key > 0 && key <= (int)sizeof(((cert_t *)0)->key);
        if (ok) {
            memcpy(s->data + cert, buf + 1200 - key, (size_t)key);
            s->cert_len = (uint16_t)cert;
            s->key_len = (uint16_t)key;
            strlcpy(s->host, host, sizeof(s->host));
        }
    }
    if (!ok) {
        ESP_LOGE("cert", "not made: -%04x, %d bytes", -e, cert);
    }
    free(buf);
    mbedtls_x509write_crt_free(&w);
    mbedtls_pk_free(&pk);
    return ok;
}

bool cert_get(const char *host, cert_t *out)
{
    stored_t *s = heap_caps_calloc(1, sizeof(*s), MALLOC_CAP_SPIRAM);
    if (s == NULL) {
        return false;
    }
    bool ok = mesh_store_read("cert", s, sizeof(*s)) == sizeof(*s) && strcmp(s->host, host) == 0 &&
              s->cert_len <= sizeof(out->cert) && s->key_len <= sizeof(out->key);
    if (!ok) {
        memset(s, 0, sizeof(*s));
        ok = make(host, s) && mesh_store_write("cert", s, sizeof(*s));
    }
    if (ok) {
        memcpy(out->cert, s->data, s->cert_len);
        memcpy(out->key, s->data + s->cert_len, s->key_len);
        out->cert_len = s->cert_len;
        out->key_len = s->key_len;
    }
    free(s);
    return ok;
}
