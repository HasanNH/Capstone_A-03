/* Implementasi stub FreeRTOS satu thread: antrean ring, semaphore no-op, jam simulasi. */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include "esp_err.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
int g_stub_log = 0;
int64_t g_sim_us = 1000000;
int64_t esp_timer_get_time(void) { return g_sim_us; }
struct stub_queue { UBaseType_t len, sz, head, n; unsigned char *buf; };
QueueHandle_t xQueueCreate(UBaseType_t len, UBaseType_t sz)
{
    struct stub_queue *q = calloc(1, sizeof(*q));
    q->len = len; q->sz = sz; q->buf = calloc(len, sz);
    return q;
}
BaseType_t xQueueSend(QueueHandle_t q, const void *item, TickType_t t)
{
    (void)t;
    if (q->n >= q->len) return pdFALSE;
    memcpy(q->buf + ((q->head + q->n) % q->len) * q->sz, item, q->sz);
    q->n++;
    return pdTRUE;
}
BaseType_t xQueueSendFromISR(QueueHandle_t q, const void *item, BaseType_t *w) { if (w) *w = 0; return xQueueSend(q, item, 0); }
#ifndef STUB_CUSTOM_RECEIVE
BaseType_t xQueueReceive(QueueHandle_t q, void *item, TickType_t t)
{
    if (q->n == 0) { g_sim_us += (int64_t)t * 1000; return pdFALSE; }
    memcpy(item, q->buf + q->head * q->sz, q->sz);
    q->head = (q->head + 1) % q->len;
    q->n--;
    return pdTRUE;
}
#endif
BaseType_t xQueueReset(QueueHandle_t q) { q->n = 0; q->head = 0; return pdTRUE; }
#ifndef STUB_CUSTOM_WAITING
UBaseType_t uxQueueMessagesWaiting(QueueHandle_t q) { return q->n; }
#endif
UBaseType_t stub_queue_count(QueueHandle_t q) { return q->n; }
static int s_dummy;
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return &s_dummy; }
SemaphoreHandle_t xSemaphoreCreateBinary(void) { return &s_dummy; }
SemaphoreHandle_t xSemaphoreCreateRecursiveMutex(void) { return &s_dummy; }
BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t t) { (void)s; (void)t; return pdTRUE; }
BaseType_t xSemaphoreGive(SemaphoreHandle_t s) { (void)s; return pdTRUE; }
BaseType_t xSemaphoreTakeRecursive(SemaphoreHandle_t s, TickType_t t) { (void)s; (void)t; return pdTRUE; }
BaseType_t xSemaphoreGiveRecursive(SemaphoreHandle_t s) { (void)s; return pdTRUE; }
BaseType_t xTaskCreate(TaskFunction_t f, const char *n, uint32_t st, void *a, UBaseType_t p, TaskHandle_t *h)
{ (void)f; (void)n; (void)st; (void)a; (void)p; if (h) *h = NULL; return pdPASS; }
#ifndef STUB_CUSTOM_DELAY
void vTaskDelay(TickType_t t) { g_sim_us += (int64_t)t * 1000; }
#endif
void xTaskNotifyGive(TaskHandle_t h) { (void)h; }
TaskHandle_t xTaskGetCurrentTaskHandle(void) { return NULL; }
const char *esp_err_to_name(esp_err_t e) { static char b[16]; snprintf(b, sizeof(b), "0x%x", e); return b; }
BaseType_t stub_queue_pop(QueueHandle_t q, void *item)
{
    if (q->n == 0) return pdFALSE;
    memcpy(item, q->buf + q->head * q->sz, q->sz);
    q->head = (q->head + 1) % q->len;
    q->n--;
    return pdTRUE;
}
