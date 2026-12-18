#pragma once
#define xTaskGetCurrentTaskHandle() ((void *)0)
#define xTaskNotifyGive(a) ((void)(a))
#define ulTaskNotifyTake(a, b) 1
#define vTaskDelay(a) ((void)0)
#define xTaskCreatePinnedToCore(f, n, s, a, p, h, c) ((void)(f), 1)
