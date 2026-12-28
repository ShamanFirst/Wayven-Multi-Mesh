// Wi-Fi: the device's own network, open until the first setup gives it a password, and a network to join. Our own
// comes back by itself when the other one cannot be reached, so the page is never out of reach.
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum { NET_STA_OFF, NET_STA_CONNECTING, NET_STA_UP, NET_STA_FAILED } net_sta_t;

typedef struct {
    bool on;                    // Wi-Fi runs at all
    bool set;                   // the settings want it; without "on" it only sleeps
    bool ap;                    // our own network is on the air
    int ap_clients;
    net_sta_t sta;
    char sta_error[64];         // why it failed, for people
    char sta_ip[16];
    char ap_ip[16];
    int rssi;                   // of the joined network
    int channel;
    bool time_net;              // the clock was set from the internet
} net_stat_t;

void net_start(void);
void net_get(net_stat_t *out);
// Takes new settings into use; the answer to the request that brought them still gets out. stay: somebody sets up
// a new device over its open network. That one takes its password only when nobody is on it any more, or after
// three minutes, so that the page can say how joining the other network went.
void net_apply(bool stay);
// Own network off: the joined one works and its address is known to the user.
void net_ap_release(void);
// The page was used: puts off the pause of Wi-Fi.
void net_touch(void);
// Wi-Fi on again after a pause; switched off in the settings it stays off.
void net_wake(void);
// Own network on and open, whatever the settings say (button held).
void net_rescue(void);

typedef struct {
    char ssid[33];
    int8_t rssi;
    bool open;
} net_ap_t;
// Networks around, strongest first, each name once. Takes 2 to 3 seconds; negative when busy.
int net_scan(net_ap_t *out, int max);

// The clock from a phone or computer that opened the page; ignored once the internet set it.
void net_set_time(int64_t utc);

// names.c: the DNS server of our own network and <host>.local on both.
void names_start(void);
void names_set_ap(bool on, uint32_t ip);
