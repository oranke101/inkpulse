#pragma once

/* The task the touch controller's INT interrupt wakes (touch_gt911.c); main.c sets it to the main loop task. */

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

extern TaskHandle_t s_main_task;
