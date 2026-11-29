#include "net_worker.h"

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>

#include <atomic>
#include <string.h>

struct NetItem {
    NetJob fn;
    uint8_t arg[kNetArgMax];
};

static QueueHandle_t g_jobs = nullptr;
static TaskHandle_t g_task = nullptr;
static std::atomic<void (*)()> g_idle{nullptr};

static void run(void*) {
    static NetItem item;
    for (;;) {
        if (xQueueReceive(g_jobs, &item, pdMS_TO_TICKS(15)) == pdTRUE) {
            if (item.fn) item.fn(item.arg);
        } else {
            void (*idle)() = g_idle.load();
            if (idle) idle();
        }
    }
}

static bool start() {
    if (g_task) return true;
    if (!g_jobs) g_jobs = xQueueCreate(6, sizeof(NetItem));
    if (!g_jobs) return false;
    // Core 0, next to the Wi-Fi stack. The Arduino loop sends infrared from
    // core 1 with software timing, and must not be interrupted by this task.
    // The stack is sized for TLS handshakes and RSA keygen (the loop task has 8 KB).
    if (xTaskCreatePinnedToCore(run, "net", 12288, nullptr, 1, &g_task, 0) != pdPASS) {
        g_task = nullptr;
        return false;
    }
    return true;
}

bool net_post(NetJob fn, const void* arg, size_t len) {
    if (!fn || len > kNetArgMax) return false;
    if (!start()) return false;
    static NetItem item;
    memset(&item, 0, sizeof(item));
    item.fn = fn;
    if (arg && len) memcpy(item.arg, arg, len);
    return xQueueSend(g_jobs, &item, 0) == pdTRUE;
}

void net_set_idle(void (*fn)()) { g_idle.store(fn); }
