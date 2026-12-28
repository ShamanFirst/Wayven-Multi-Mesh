#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
typedef void *SemaphoreHandle_t; typedef void *TaskHandle_t; typedef int BaseType_t;
#define portMAX_DELAY 0
#define pdTRUE 1
#define pdPASS 1
typedef int portMUX_TYPE; typedef int StaticSemaphore_t;
#define portMUX_INITIALIZER_UNLOCKED 0
#define taskENTER_CRITICAL(m) ((void)(m))
#define taskEXIT_CRITICAL(m) ((void)(m))
