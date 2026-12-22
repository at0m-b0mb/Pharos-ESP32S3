#ifndef PHAROS_LENS_COPY_H
#define PHAROS_LENS_COPY_H

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

/* A lens's last verdict, copied out under its own lock.
 *
 * Asked from the UI task about something the analytics task writes, so it
 * waits five milliseconds and no longer: a caller that is told false draws
 * what it had, and the screen never stalls the listening. */
static inline bool pharos_lens_copy(SemaphoreHandle_t lock, void *out,
                                    const void *from, size_t size)
{
    if (!out || !lock || xSemaphoreTake(lock, pdMS_TO_TICKS(5)) != pdTRUE) {
        return false;
    }
    memcpy(out, from, size);
    xSemaphoreGive(lock);
    return true;
}

#endif /* PHAROS_LENS_COPY_H */
