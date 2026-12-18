// Names for people: in our own network a DNS server that answers every question with our address
// (phones then open the page by themselves), and <host>.local over multicast DNS in both networks.
#include <errno.h>
#include <string.h>
#include <strings.h>

#include "dev_cfg.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/igmp.h"
#include "lwip/sockets.h"
#include "net.h"

static volatile uint32_t s_ap_ip;

void names_set_ap(bool on, uint32_t ip)
{
    s_ap_ip = on ? ip : 0;
}

// Name of the first question as "a.b.c"; returns where it ends, 0 when it makes no sense.
static size_t read_name(const uint8_t *q, size_t len, char *out, size_t cap)
{
    size_t at = 12;
    size_t n = 0;
    while (at < len && q[at] != 0) {
        const size_t part = q[at];
        if (part > 63 || at + 1 + part >= len || n + part + 2 > cap) {
            return 0;
        }
        if (n > 0) {
            out[n++] = '.';
        }
        memcpy(out + n, q + at + 1, part);
        n += part;
        at += 1 + part;
    }
    out[n] = '\0';
    return at < len ? at + 1 : 0;
}

static size_t put_answer(uint8_t *p, uint32_t ip, uint16_t cls, uint32_t ttl)
{
    const uint8_t a[] = {0, 1, (uint8_t)(cls >> 8), (uint8_t)cls, (uint8_t)(ttl >> 24), (uint8_t)(ttl >> 16), (uint8_t)(ttl >> 8),
                         (uint8_t)ttl, 0, 4};
    memcpy(p, a, sizeof(a));
    memcpy(p + sizeof(a), &ip, 4);
    return sizeof(a) + 4;
}

static int open_socket(uint16_t port, bool multicast)
{
    const int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    const int yes = 1;
    const struct sockaddr_in me = {.sin_family = AF_INET, .sin_port = htons(port), .sin_addr.s_addr = htonl(INADDR_ANY)};
    if (s < 0 || setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes)) != 0 || bind(s, (const struct sockaddr *)&me, sizeof(me)) != 0) {
        ESP_LOGE("names", "port %u: %d", port, errno);
        if (s >= 0) {
            close(s);
        }
        return -1;
    }
    if (multicast) {
        const uint8_t ttl = 255;
        setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));
    }
    return s;
}

static void dns(int sock, uint8_t *b, size_t cap)
{
    struct sockaddr_in from;
    socklen_t fl = sizeof(from);
    const int n = recvfrom(sock, b, cap - 32, 0, (struct sockaddr *)&from, &fl);
    char name[128];
    const uint32_t ip = s_ap_ip;
    // Only questions of our own network; in the joined one this server does not exist.
    if (n < 17 || ip == 0 || (from.sin_addr.s_addr & 0x00FFFFFF) != (ip & 0x00FFFFFF) || (b[2] & 0x80) != 0) {
        return;
    }
    const size_t end = read_name(b, (size_t)n, name, sizeof(name));
    if (end == 0 || end + 4 > (size_t)n) {
        return;
    }
    const bool a = b[end] == 0 && b[end + 1] == 1;
    b[2] = 0x84;
    b[3] = 0;
    memset(b + 4, 0, 8);
    b[5] = 1;
    b[7] = a;                               // other kinds of question: no such record
    size_t len = end + 4;
    if (a) {
        b[len++] = 0xC0;
        b[len++] = 12;
        len += put_answer(b + len, ip, 1, 30);
    }
    sendto(sock, b, len, 0, (struct sockaddr *)&from, fl);
}

static uint32_t address_for(uint32_t peer)
{
    esp_netif_t *const ifs[2] = {esp_netif_get_handle_from_ifkey("WIFI_STA_DEF"), esp_netif_get_handle_from_ifkey("WIFI_AP_DEF")};
    for (int i = 0; i < 2; i++) {
        esp_netif_ip_info_t ip;
        if (ifs[i] != NULL && esp_netif_get_ip_info(ifs[i], &ip) == ESP_OK && ip.ip.addr != 0 &&
            (ip.ip.addr & ip.netmask.addr) == (peer & ip.netmask.addr)) {
            return ip.ip.addr;
        }
    }
    return 0;
}

static void mdns(int sock, uint8_t *b, size_t cap)
{
    struct sockaddr_in from;
    socklen_t fl = sizeof(from);
    const int n = recvfrom(sock, b, cap - 64, 0, (struct sockaddr *)&from, &fl);
    char name[128];
    if (n < 17 || (b[2] & 0x80) != 0) {
        return;
    }
    const size_t end = read_name(b, (size_t)n, name, sizeof(name));
    const uint32_t ip = address_for(from.sin_addr.s_addr);
    dev_cfg_t *c = heap_caps_malloc(sizeof(*c), MALLOC_CAP_SPIRAM);
    if (c == NULL) {
        return;
    }
    dev_cfg_get(c);
    char want[40];
    snprintf(want, sizeof(want), "%s.local", c->host);
    free(c);
    if (end == 0 || end + 4 > (size_t)n || ip == 0 || strcasecmp(name, want) != 0 || (b[end + 1] != 1 && b[end + 1] != 255)) {
        return;
    }
    const bool plain = from.sin_port != htons(5353);        // an ordinary resolver: it wants its question back
    b[2] = 0x84;
    b[3] = 0;
    memset(b + 4, 0, 8);
    b[7] = 1;
    size_t len;
    if (plain) {
        b[5] = 1;
        len = end + 4;
        b[len++] = 0xC0;
        b[len++] = 12;
        len += put_answer(b + len, ip, 1, 10);
    } else {
        b[0] = b[1] = 0;
        len = end;                                          // the name itself stays where the question had it
        len += put_answer(b + len, ip, 0x8001, 120);
        from.sin_addr.s_addr = inet_addr("224.0.0.251");
        struct in_addr out = {.s_addr = ip};
        setsockopt(sock, IPPROTO_IP, IP_MULTICAST_IF, &out, sizeof(out));
    }
    sendto(sock, b, len, 0, (struct sockaddr *)&from, fl);
}

static void names_task(void *arg)
{
    static uint8_t b[600];
    const int d = open_socket(53, false);
    const int m = open_socket(5353, true);
    uint32_t joined[2] = {0};
    while (true) {
        // Addresses come and go with the networks: the multicast group is joined for each new one.
        esp_netif_t *const ifs[2] = {esp_netif_get_handle_from_ifkey("WIFI_STA_DEF"), esp_netif_get_handle_from_ifkey("WIFI_AP_DEF")};
        for (int i = 0; i < 2; i++) {
            esp_netif_ip_info_t ip = {0};
            if (ifs[i] != NULL && esp_netif_is_netif_up(ifs[i])) {
                esp_netif_get_ip_info(ifs[i], &ip);
            }
            if (ip.ip.addr != joined[i] && m >= 0) {
                struct ip_mreq r = {.imr_multiaddr.s_addr = inet_addr("224.0.0.251"), .imr_interface.s_addr = joined[i]};
                if (joined[i] != 0) {
                    setsockopt(m, IPPROTO_IP, IP_DROP_MEMBERSHIP, &r, sizeof(r));
                }
                r.imr_interface.s_addr = ip.ip.addr;
                if (ip.ip.addr == 0 || setsockopt(m, IPPROTO_IP, IP_ADD_MEMBERSHIP, &r, sizeof(r)) == 0) {
                    joined[i] = ip.ip.addr;
                }
            }
        }
        fd_set set;
        FD_ZERO(&set);
        if (d >= 0) {
            FD_SET(d, &set);
        }
        if (m >= 0) {
            FD_SET(m, &set);
        }
        struct timeval t = {.tv_sec = 2};
        if (select((d > m ? d : m) + 1, &set, NULL, NULL, &t) > 0) {
            if (d >= 0 && FD_ISSET(d, &set)) {
                dns(d, b, sizeof(b));
            }
            if (m >= 0 && FD_ISSET(m, &set)) {
                mdns(m, b, sizeof(b));
            }
        } else if (d < 0 && m < 0) {
            vTaskDelay(1000);
        }
    }
}

void names_start(void)
{
    xTaskCreatePinnedToCoreWithCaps(names_task, "names", 4096, NULL, 3, NULL, 0, MALLOC_CAP_SPIRAM);
}
