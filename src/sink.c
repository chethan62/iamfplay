/* sink.c - output backends: PipeWire stream (real-time) and WAV file (tests).
 *
 * Ring buffer is a single-producer/single-consumer byte ring with relaxed
 * atomics; the producer polls when full instead of using a condvar so the
 * RT process callback never takes a lock.
 */
#include "sink.h"

#include <errno.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>

#define RING_SECONDS 1

struct sink {
  sink_kind_t kind;
  uint32_t rate, ch, bits, bps, frame_bytes;

  /* ring (PW only) */
  uint8_t *ring;
  size_t cap;
  _Atomic size_t head, tail;

  /* wav */
  FILE *f;
  uint64_t frames;

  /* pipewire */
  struct pw_thread_loop *loop;
  struct pw_stream *stream;
  int underruns;
};

/* ---- ring ---------------------------------------------------------------- */

static size_t ring_free(sink_t *s) {
  size_t h = atomic_load_explicit(&s->head, memory_order_acquire);
  size_t t = atomic_load_explicit(&s->tail, memory_order_acquire);
  return s->cap - (h - t);
}

static size_t ring_read(sink_t *s, void *dst, size_t n) {
  size_t h = atomic_load_explicit(&s->head, memory_order_acquire);
  size_t t = atomic_load_explicit(&s->tail, memory_order_relaxed);
  size_t avail = h - t;
  if (n > avail) n = avail;
  size_t first = s->cap - (t % s->cap);
  if (first > n) first = n;
  memcpy(dst, s->ring + (t % s->cap), first);
  if (n > first) memcpy((uint8_t *)dst + first, s->ring, n - first);
  atomic_store_explicit(&s->tail, t + n, memory_order_release);
  return n;
}

static void ring_write(sink_t *s, const void *src, size_t n) {
  size_t h = atomic_load_explicit(&s->head, memory_order_relaxed);
  size_t off = h % s->cap;
  size_t first = s->cap - off;
  if (first > n) first = n;
  memcpy(s->ring + off, src, first);
  if (n > first) memcpy(s->ring, (const uint8_t *)src + first, n - first);
  atomic_store_explicit(&s->head, h + n, memory_order_release);
}

/* ---- pipewire ------------------------------------------------------------ */

static const uint32_t *positions_for(uint32_t ch) {
  static const uint32_t mono[] = {SPA_AUDIO_CHANNEL_MONO};
  static const uint32_t stereo[] = {SPA_AUDIO_CHANNEL_FL, SPA_AUDIO_CHANNEL_FR};
  static const uint32_t l51[] = {SPA_AUDIO_CHANNEL_FL, SPA_AUDIO_CHANNEL_FR,
                                 SPA_AUDIO_CHANNEL_FC, SPA_AUDIO_CHANNEL_LFE,
                                 SPA_AUDIO_CHANNEL_RL, SPA_AUDIO_CHANNEL_RR};
  static const uint32_t l71[] = {SPA_AUDIO_CHANNEL_FL, SPA_AUDIO_CHANNEL_FR,
                                 SPA_AUDIO_CHANNEL_FC, SPA_AUDIO_CHANNEL_LFE,
                                 SPA_AUDIO_CHANNEL_RL, SPA_AUDIO_CHANNEL_RR,
                                 SPA_AUDIO_CHANNEL_SL, SPA_AUDIO_CHANNEL_SR};
  static const uint32_t l714[] = {SPA_AUDIO_CHANNEL_FL,  SPA_AUDIO_CHANNEL_FR,
                                  SPA_AUDIO_CHANNEL_FC,  SPA_AUDIO_CHANNEL_LFE,
                                  SPA_AUDIO_CHANNEL_RL,  SPA_AUDIO_CHANNEL_RR,
                                  SPA_AUDIO_CHANNEL_SL,  SPA_AUDIO_CHANNEL_SR,
                                  SPA_AUDIO_CHANNEL_TFL, SPA_AUDIO_CHANNEL_TFR,
                                  SPA_AUDIO_CHANNEL_TRL, SPA_AUDIO_CHANNEL_TRR};
  switch (ch) {
    case 1: return mono;
    case 2: return stereo;
    case 6: return l51;
    case 8: return l71;
    case 12: return l714;
    default: return NULL;
  }
}

static void on_process(void *userdata) {
  sink_t *s = userdata;
  struct pw_buffer *b = pw_stream_dequeue_buffer(s->stream);
  if (!b) return;

  struct spa_buffer *buf = b->buffer;
  uint8_t *dst = buf->datas[0].data;
  uint32_t size = buf->datas[0].maxsize;
  if (!dst) {
    pw_stream_queue_buffer(s->stream, b);
    return;
  }
  size -= size % s->frame_bytes;

  size_t got = ring_read(s, dst, size);
  if (got < size) {
    memset(dst + got, 0, size - got);
    s->underruns++;
  }
  buf->datas[0].chunk->offset = 0;
  buf->datas[0].chunk->size = size;
  buf->datas[0].chunk->stride = s->frame_bytes;
  pw_stream_queue_buffer(s->stream, b);
}

static const struct pw_stream_events stream_events = {
    PW_VERSION_STREAM_EVENTS, .process = on_process};

static int pw_open(sink_t *s, const char *target) {
  pw_init(NULL, NULL);
  s->loop = pw_thread_loop_new("iamfplay", NULL);
  if (!s->loop) return -1;

  struct pw_properties *props =
      pw_properties_new(PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY,
                        "Playback", PW_KEY_MEDIA_ROLE, "Music",
                        PW_KEY_NODE_NAME, "iamfplay", PW_KEY_NODE_DESCRIPTION,
                        "IAMF player", NULL);
  if (target) pw_properties_set(props, PW_KEY_TARGET_OBJECT, target);

  s->stream = pw_stream_new_simple(pw_thread_loop_get_loop(s->loop), "iamfplay",
                                   props, &stream_events, s);
  if (!s->stream) return -1;

  enum spa_audio_format fmt =
      s->bits == 32 ? SPA_AUDIO_FORMAT_S32_LE : SPA_AUDIO_FORMAT_S16_LE;
  uint8_t podbuf[1024];
  struct spa_pod_builder b = SPA_POD_BUILDER_INIT(podbuf, sizeof(podbuf));
  const uint32_t *pos = positions_for(s->ch);
  struct spa_pod_frame f;
  spa_pod_builder_push_object(&b, &f, SPA_TYPE_OBJECT_Format,
                              SPA_PARAM_EnumFormat);
  spa_pod_builder_add(&b, SPA_FORMAT_mediaType,
                      SPA_POD_Id(SPA_MEDIA_TYPE_audio),
                      SPA_FORMAT_mediaSubtype,
                      SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw), SPA_FORMAT_AUDIO_format,
                      SPA_POD_Id(fmt), SPA_FORMAT_AUDIO_rate,
                      SPA_POD_Int(s->rate), SPA_FORMAT_AUDIO_channels,
                      SPA_POD_Int(s->ch), 0);
  if (pos)
    spa_pod_builder_add(&b, SPA_FORMAT_AUDIO_position,
                        SPA_POD_Array(sizeof(uint32_t), SPA_TYPE_Id, s->ch, pos),
                        0);
  const struct spa_pod *params[1] = {spa_pod_builder_pop(&b, &f)};

  int rc = pw_stream_connect(s->stream, PW_DIRECTION_OUTPUT, PW_ID_ANY,
                             PW_STREAM_FLAG_AUTOCONNECT |
                                 PW_STREAM_FLAG_MAP_BUFFERS |
                                 PW_STREAM_FLAG_RT_PROCESS,
                             params, 1);
  if (rc < 0) {
    fprintf(stderr, "pw_stream_connect: %s\n", strerror(-rc));
    return -1;
  }
  if (pw_thread_loop_start(s->loop) < 0) return -1;
  return 0;
}

/* ---- wav ----------------------------------------------------------------- */

static void wav_header(sink_t *s, uint32_t data_bytes) {
  uint8_t h[44];
  uint32_t block = s->frame_bytes;
  uint32_t byte_rate = s->rate * block;
  uint16_t align = (uint16_t)block;
  memcpy(h, "RIFF", 4);
  uint32_t riff = 36 + data_bytes;
  memcpy(h + 4, &riff, 4);
  memcpy(h + 8, "WAVEfmt ", 8);
  uint32_t fmtlen = 16;
  memcpy(h + 16, &fmtlen, 4);
  uint16_t pcm = 1, ch = (uint16_t)s->ch, bits = (uint16_t)s->bits;
  memcpy(h + 20, &pcm, 2);
  memcpy(h + 22, &ch, 2);
  memcpy(h + 24, &s->rate, 4);
  memcpy(h + 28, &byte_rate, 4);
  memcpy(h + 32, &align, 2);
  memcpy(h + 34, &bits, 2);
  memcpy(h + 36, "data", 4);
  memcpy(h + 40, &data_bytes, 4);
  fseek(s->f, 0, SEEK_SET);
  fwrite(h, 1, 44, s->f);
  fseek(s->f, 0, SEEK_END);
}

/* ---- public -------------------------------------------------------------- */

sink_t *sink_open(sink_kind_t kind, const char *path, uint32_t rate,
                  uint32_t channels, uint32_t bits) {
  return sink_open_target(kind, path, rate, channels, bits, NULL);
}

sink_t *sink_open_target(sink_kind_t kind, const char *path, uint32_t rate,
                         uint32_t channels, uint32_t bits, const char *target) {
  sink_t *s = calloc(1, sizeof(*s));
  if (!s) return NULL;
  s->kind = kind;
  s->rate = rate;
  s->ch = channels;
  s->bits = bits;
  s->bps = bits / 8;
  s->frame_bytes = s->ch * s->bps;

  if (kind == SINK_WAV) {
    s->f = fopen(path, "wb+");
    if (!s->f) {
      fprintf(stderr, "cannot open %s: %s\n", path, strerror(errno));
      free(s);
      return NULL;
    }
    wav_header(s, 0);
    return s;
  }

  s->cap = (size_t)rate * s->frame_bytes * RING_SECONDS;
  s->ring = malloc(s->cap);
  if (!s->ring || pw_open(s, target) < 0) {
    fprintf(stderr, "pipewire sink init failed\n");
    free(s->ring);
    free(s);
    return NULL;
  }
  return s;
}

int sink_write(sink_t *s, const void *pcm, uint32_t frames) {
  size_t n = (size_t)frames * s->frame_bytes;
  if (s->kind == SINK_WAV) {
    if (fwrite(pcm, 1, n, s->f) != n) return -1;
    s->frames += frames;
    return 0;
  }
  const uint8_t *p = pcm;
  while (n) {
    size_t freeb = ring_free(s);
    if (!freeb) {
      usleep(500);
      continue;
    }
    size_t take = freeb < n ? freeb : n;
    ring_write(s, p, take);
    p += take;
    n -= take;
  }
  return 0;
}

void sink_pause(sink_t *s, int paused) {
  if (s->kind != SINK_PW || !s->stream) return;
  pw_thread_loop_lock(s->loop);
  pw_stream_set_active(s->stream, !paused);
  pw_thread_loop_unlock(s->loop);
}

void sink_flush(sink_t *s, int paused) {
  if (s->kind != SINK_PW || !s->stream) return;
  /* Deactivate first: the loop lock then guarantees the RT callback is not
   * mid-read on the ring when it is reset. */
  pw_thread_loop_lock(s->loop);
  pw_stream_set_active(s->stream, 0);
  atomic_store_explicit(&s->head, 0, memory_order_relaxed);
  atomic_store_explicit(&s->tail, 0, memory_order_relaxed);
  pw_stream_set_active(s->stream, !paused);
  pw_thread_loop_unlock(s->loop);
}

void sink_drain(sink_t *s) {
  if (s->kind != SINK_PW) return;
  while (ring_free(s) < s->cap) usleep(1000);
  usleep(100000); /* let the last queued buffer reach the device */
}

void sink_close(sink_t *s) {
  if (!s) return;
  if (s->kind == SINK_WAV) {
    uint32_t bytes = (uint32_t)(s->frames * s->frame_bytes);
    wav_header(s, bytes);
    fclose(s->f);
  } else {
    if (s->underruns) fprintf(stderr, "underruns: %d\n", s->underruns);
    if (s->loop) pw_thread_loop_stop(s->loop);
    if (s->stream) pw_stream_destroy(s->stream);
    if (s->loop) pw_thread_loop_destroy(s->loop);
    pw_deinit();
    free(s->ring);
  }
  free(s);
}
