#pragma once
#include <stdbool.h>
#include <stdint.h>

bool web_start(void);               // false: nobody can open the page
uint32_t web_strangers(void);       // encrypted connections refused because they were meant for another server
