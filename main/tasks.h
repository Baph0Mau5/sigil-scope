// SPDX-License-Identifier: AGPL-3.0-or-later
// A task whose stack is in PSRAM (internal RAM is the scanner's). Only for tasks that never write
// flash (NVS): a flash write turns the cache off, and with it PSRAM. Falls back to internal RAM.
#pragma once
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

bool task_psram(TaskFunction_t fn, const char *name, uint32_t stack, void *arg, UBaseType_t prio, TaskHandle_t *out,
                BaseType_t core);
