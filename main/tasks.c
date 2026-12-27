// SPDX-License-Identifier: AGPL-3.0-or-later
#include "tasks.h"

#include "esp_heap_caps.h"

bool task_psram(TaskFunction_t fn, const char *name, uint32_t stack, void *arg, UBaseType_t prio, TaskHandle_t *out,
                BaseType_t core) {
    StackType_t *st = heap_caps_malloc(stack, MALLOC_CAP_SPIRAM);
    StaticTask_t *tcb = heap_caps_malloc(sizeof *tcb, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (st && tcb) {
        TaskHandle_t h = xTaskCreateStaticPinnedToCore(fn, name, stack, arg, prio, st, tcb, core);
        if (out) *out = h;
        return h != NULL;
    }
    heap_caps_free(st);
    heap_caps_free(tcb);
    return xTaskCreatePinnedToCore(fn, name, stack, arg, prio, out, core) == pdPASS;
}
