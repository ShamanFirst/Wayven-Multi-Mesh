// Names of what the networks tell about their nodes: Meshtastic roles and devices, MeshCore node
// types. For the screen and the web page; the translated ones follow the radio's language.
#pragma once

#include <stddef.h>
#include <stdint.h>

// Translated, "" when unknown.
const char *mesh_mt_role_name(uint8_t role);
const char *mesh_mc_type_name(uint8_t type);
// The device's product name; "" for none or a private build.
const char *mesh_mt_hw_name(uint16_t hw);
