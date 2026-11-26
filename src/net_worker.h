#pragma once

#include <stddef.h>
#include <stdint.h>

// One background task for everything that waits on the network.
// The keyboard and the screen keep running while a TV takes its time.
// Jobs run one after another, in the order they were posted.

static constexpr size_t kNetArgMax = 160;

typedef void (*NetJob)(const void* arg);

// Queues fn(arg). arg is copied, up to kNetArgMax bytes. Call it from the
// Arduino loop only. False when the task could not start, the queue is full or arg is too large.
bool net_post(NetJob fn, const void* arg, size_t len);

// Runs on the worker between jobs, about every 15 ms. One hook.
void net_set_idle(void (*fn)());
