#pragma once
static int s_dummy;
#define xSemaphoreCreateMutex() ((void *)&s_dummy)
#define xSemaphoreCreateBinary() ((void *)&s_dummy)
#define xSemaphoreTake(a, b) ((void)(a), 1)
#define xSemaphoreGive(a) ((void)(a))
#define xSemaphoreCreateMutexStatic(b) ((void *)(b))
