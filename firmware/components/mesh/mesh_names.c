#include "mesh_names.h"

#include "mc_proto.h"

// Config.DeviceConfig.Role of the Meshtastic protocol, by number.
static const char *const MT_ROLES[] = {
    "klient", "klient cichy", "router", "router i klient", "przekaźnik", "lokalizator",
    "czujnik", "TAK", "klient ukryty", "zgubiony", "lokalizator TAK", "router późny",
    "klient bazowy",
};

// HardwareModel of the Meshtastic protocol (mesh.proto), by number: the product names.
static const char *const MT_HW[] = {
    "", "T-LoRa V2", "T-LoRa V1", "T-LoRa V2.1-1.6", "T-Beam", "Heltec V2.0", "T-Beam V0.7", "T-Echo",
    "T-LoRa V1.3", "RAK4631", "Heltec V2.1", "Heltec V1", "T-Beam S3 Core", "RAK11200", "Nano G1",
    "T-LoRa V2.1-1.8", "T-LoRa T3-S3", "Nano G1 Explorer", "Nano G2 Ultra", "LoRa Type", "WiPhone", "Wio WM1110",
    "RAK2560", "Heltec HRU-3601", "Heltec Wireless Bridge", "Station G1", "RAK11310", "Makerfabs Tracker", "Makerfabs",
    "CanaryOne", "RP2040 LoRa", "Station G2", "LoRa Relay V1", "T-Echo Plus", "PPR", "GenieBlocks", "nRF52",
    "Portduino", "Android", "DIY V1", "nRF52840 PCA10059", "DR-Dev", "M5Stack", "Heltec V3", "Heltec WSL V3",
    "BetaFPV 2400 TX", "BetaFPV 900 Nano TX", "Raspberry Pi Pico", "Heltec Wireless Tracker",
    "Heltec Wireless Paper", "T-Deck", "T-Watch S3", "PiComputer S3", "Heltec HT62", "EByte ESP32-S3",
    "ESP32-S3 Pico", "Chatter 2", "Heltec Wireless Paper 1.0", "Heltec Wireless Tracker 1.0", "unPhone", "TD-LoRaC",
    "CDEbyte EoRa-S3", "TWC Mesh V4", "nRF52 Pro Micro DIY", "RadioMaster 900 Bandit Nano", "Heltec Capsule Sensor V3",
    "Heltec Vision Master T190", "Heltec Vision Master E213", "Heltec Vision Master E290", "Heltec Mesh Node T114",
    "SenseCAP Indicator", "SenseCAP T1000-E", "RAK3172", "Wio-E5", "RadioMaster 900 Bandit", "ME25LS01",
    "RP2040 Feather RFM95", "M5Stack Core Basic", "M5Stack Core2", "Raspberry Pi Pico 2", "M5Stack CoreS3",
    "Seeed XIAO S3", "MS24SF1", "T-LoRa C6", "WisMesh Tap", "Routastic", "Mesh Tab", "MeshLink", "XIAO nRF52 Kit",
    "ThinkNode M1", "ThinkNode M2", "T-ETH Elite", "Heltec Sensor Hub", "Muzi Base", "Heltec Mesh Pocket",
    "Seeed Solar Node", "NomadStar Meteor Pro", "CrowPanel", "Link 32", "Wio Tracker L1", "Wio Tracker L1 E-Ink",
    "Muzi R1 Neo", "T-Deck Pro", "T-LoRa Pager", "M5Stack", "WisMesh Tag", "RAK3312", "ThinkNode M5",
    "Heltec Mesh Solar", "T-Echo Lite", "Heltec V4", "M5Stack C6L", "M5Stack Cardputer Adv",
    "Heltec Wireless Tracker V2", "T-Watch Ultra", "ThinkNode M3", "WisMesh Tap V2", "RAK3401", "RAK6421",
    "ThinkNode M4", "ThinkNode M6", "MeshStick 1262", "T-Beam 1 W", "T5-S3 E-Paper Pro", "T-Beam BPF",
    "Mini E-Paper S3", "T-Display S3 Pro", "Heltec Mesh Node T096", "Mesh Tracker X1", "ThinkNode M7", "ThinkNode M8",
    "ThinkNode M9", "Heltec V4 R8", "Heltec Mesh Node T1", "Station G3", "T-Impulse Plus", "T-Echo Card",
    "Wio Tracker L2", "CrowPanel P4", "Heltec Mesh Tower V2", "Meshnology W10", "Heltec RC32", "Heltec RC52",
    "Heltec RCC6", "Wio Tracker L1 Pro 1 W", "Meshnology W12", "MeshPager X2", "T-Connect Pro",
    "Axiometa Genesis Mini", "Makerfabs Nomad Terminal", "ThinkNode MX", "Nodara", "Heltec Mesh Pocket V2",
    "Meshnology W15", "M5Stack Solar Node",
};

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

const char *mesh_mt_role_name(uint8_t role)
{
    if (role == 7) {
        return "TAK";       // a name, not the Polish "yes"
    }
    return role < COUNT(MT_ROLES) ? (MT_ROLES[role]) : "";
}

const char *mesh_mc_type_name(uint8_t type)
{
    switch (type) {
    case MC_NODE_CHAT: return ("czat");
    case MC_NODE_REPEATER: return ("przekaźnik");
    case MC_NODE_ROOM: return ("pokój");
    case MC_NODE_SENSOR: return ("czujnik");
    }
    return "";
}

const char *mesh_mt_hw_name(uint16_t hw)
{
    if (hw == 254) {
        return "Virtual node";
    }
    return hw < COUNT(MT_HW) ? MT_HW[hw] : "";
}
