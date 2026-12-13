#pragma once
#include <stdint.h>

typedef enum { SINK_PW = 0, SINK_WAV = 1 } sink_kind_t;

typedef struct sink sink_t;

/* rate in Hz, channels, bits per sample (16 or 32 for PW, 16/24/32 for WAV).
 * path is the output file for SINK_WAV, unused for SINK_PW. */
sink_t *sink_open(sink_kind_t kind, const char *path, uint32_t rate,
                  uint32_t channels, uint32_t bits);

/* Same, but route the PipeWire stream to a named sink node. */
sink_t *sink_open_target(sink_kind_t kind, const char *path, uint32_t rate,
                         uint32_t channels, uint32_t bits, const char *target);

/* Blocks (polls) while the PipeWire ring is full. Returns 0 or -1. */
int sink_write(sink_t *s, const void *pcm, uint32_t frames);

/* Wait until everything queued has been consumed by the device. */
void sink_drain(sink_t *s);

void sink_close(sink_t *s);
