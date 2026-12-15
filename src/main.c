/* iamfplay - decode an IAMF stream (raw OBU or MP4) and play it through PipeWire.
 *
 *   iamfplay file.iamf                 binaural, default device
 *   iamfplay file.mp4 --ss 9           render to sound system 9 (7.1.4)
 *   iamfplay file.mp4 --out x.wav      write a WAV instead of playing
 *   iamfplay file.iamf --start 30      start 30 s in
 *
 * While playing, stdin takes one command per line: "p" pause/resume,
 * "s SEC" seek, "q" quit. iamfgui uses the same channel.
 */
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "IAMF_decoder.h"
#include "iamf_header.h"
#include "mp4iamfpar.h"
#include "sink.h"

#define BLOCK_SIZE (64 * 1024)

typedef struct {
  const char *in;
  const char *out;
  const char *target;
  int ss; /* -1 = binaural */
  int bits;
  int rate;
  int64_t mix;
  int progress;
  double start; /* seconds; < 0 = from the top */
} args_t;

typedef struct {
  IAMF_DecoderHandle dec;
  sink_t *sink;
  void *pcm;
  int frames;
  uint32_t rate;
  uint32_t stream_rate; /* stream's own rate, not the output rate */
  uint32_t spf;         /* samples per channel per IAMF frame */
  int channels;
  int progress;
  double next_report;
  /* written by the stdin thread and the control loop in between frames */
  _Atomic int paused_cmd;
  _Atomic int seek_ms; /* -1 = none */
  _Atomic int quit;
  int paused;          /* applied pause state */
} player_t;

static void usage(void) {
  fprintf(stderr,
          "usage: iamfplay <file.iamf|file.mp4> [--binaural|--ss N|--layout NAME]\n"
          "                 [--bits 16|24|32] [--rate HZ] [--mix ID] [--start SEC]\n"
          "                 [--target SINK] [--out FILE.wav] [--progress]\n"
          "layouts: mono stereo 5.1 5.1.2 5.1.4 7.1.4\n"
          "stdin while playing: p = pause/resume, s SEC = seek, q = quit\n");
}

static int layout_by_name(const char *n) {
  if (!strcmp(n, "mono")) return SOUND_SYSTEM_MONO;
  if (!strcmp(n, "stereo")) return SOUND_SYSTEM_A;
  if (!strcmp(n, "5.1")) return SOUND_SYSTEM_B;
  if (!strcmp(n, "5.1.2")) return SOUND_SYSTEM_C;
  if (!strcmp(n, "5.1.4")) return SOUND_SYSTEM_D;
  if (!strcmp(n, "7.1.4")) return SOUND_SYSTEM_J;
  return -2;
}

static int parse_args(int argc, char **argv, args_t *a) {
  memset(a, 0, sizeof(*a));
  a->ss = -1;
  a->bits = 16;
  a->rate = 48000;
  a->mix = -1;
  a->start = -1;
  for (int i = 1; i < argc; i++) {
    const char *s = argv[i];
    if (!strcmp(s, "--binaural")) {
      a->ss = -1;
    } else if (!strcmp(s, "--ss") && i + 1 < argc) {
      a->ss = atoi(argv[++i]);
    } else if (!strcmp(s, "--layout") && i + 1 < argc) {
      a->ss = layout_by_name(argv[++i]);
      if (a->ss == -2) return -1;
    } else if (!strcmp(s, "--bits") && i + 1 < argc) {
      a->bits = atoi(argv[++i]);
    } else if (!strcmp(s, "--rate") && i + 1 < argc) {
      a->rate = atoi(argv[++i]);
    } else if (!strcmp(s, "--mix") && i + 1 < argc) {
      a->mix = atoll(argv[++i]);
    } else if (!strcmp(s, "--start") && i + 1 < argc) {
      a->start = atof(argv[++i]);
      if (a->start < 0) return -1;
    } else if (!strcmp(s, "--target") && i + 1 < argc) {
      a->target = argv[++i];
    } else if (!strcmp(s, "--progress")) {
      a->progress = 1;
    } else if (!strcmp(s, "--out") && i + 1 < argc) {
      a->out = argv[++i];
    } else if (s[0] == '-') {
      return -1;
    } else if (!a->in) {
      a->in = s;
    } else {
      return -1;
    }
  }
  return a->in ? 0 : -1;
}

/* ---- stdin control ------------------------------------------------------- */

static void *control_thread(void *arg) {
  player_t *p = arg;
  char line[128];
  while (fgets(line, sizeof line, stdin)) {
    if (line[0] == 'p') {
      atomic_store(&p->paused_cmd, !atomic_load(&p->paused_cmd));
    } else if (line[0] == 's') {
      const char *num = line + 1;
      if (!strncmp(num, "eek", 3)) num += 3; /* "s 12" and "seek 12" */
      double t;
      if (sscanf(num, "%lf", &t) == 1 && t >= 0)
        atomic_store(&p->seek_ms, (int)(t * 1000 + 0.5));
    } else if (line[0] == 'q') {
      atomic_store(&p->quit, 1);
      break;
    }
  }
  return NULL;
}

/* Apply a pause request and wait while paused. Called between frames.
 * Returns -1 when the user asked to quit. */
static int controls(player_t *p) {
  for (;;) {
    int want = atomic_load(&p->paused_cmd);
    if (want != p->paused) {
      p->paused = want;
      if (p->sink) sink_pause(p->sink, want);
      if (p->progress) fprintf(stderr, want ? "PAUSED\n" : "RESUMED\n");
    }
    if (atomic_load(&p->quit)) return -1;
    if (atomic_load(&p->seek_ms) >= 0) return 0; /* let the caller seek */
    if (!p->paused) return 0;
    usleep(10000);
  }
}

/* A pending seek in seconds, if any. */
static int take_seek(player_t *p, double *t) {
  int ms = atomic_exchange(&p->seek_ms, -1);
  if (ms < 0) return 0;
  *t = ms / 1000.0;
  return 1;
}

/* ---- decoder ------------------------------------------------------------- */

/* A fresh decoder with the requested output options. */
static int decoder_make(player_t *p, const args_t *a) {
  if (p->dec) IAMF_decoder_close(p->dec);
  p->dec = IAMF_decoder_open();
  if (!p->dec) return -1;
  if (a->mix >= 0) IAMF_decoder_set_mix_presentation_id(p->dec, (uint64_t)a->mix);
  IAMF_decoder_set_bit_depth(p->dec, a->bits);
  IAMF_decoder_set_sampling_rate(p->dec, p->rate);
  if (a->ss < 0) {
    IAMF_decoder_output_layout_set_binaural(p->dec);
    p->channels = IAMF_layout_binaural_channels_count();
  } else {
    IAMF_decoder_output_layout_set_sound_system(p->dec, (IAMF_SoundSystem)a->ss);
    p->channels =
        IAMF_layout_sound_system_channels_count((IAMF_SoundSystem)a->ss);
  }
  if (p->channels <= 0) {
    fprintf(stderr, "bad output layout\n");
    return -1;
  }
  return 0;
}

/* Configure the decoder from descriptor OBUs. Allocates the PCM buffer and
 * opens the sink the first time; a seek just replaces the decoder. */
static int player_start(player_t *p, const args_t *a, const uint8_t *desc,
                        uint32_t size, uint32_t *rsize) {
  if (decoder_make(p, a) < 0) return -1;
  int ret = IAMF_decoder_configure(p->dec, desc, size, rsize);
  if (ret != IAMF_OK) return ret;

  IAMF_StreamInfo *info = IAMF_decoder_get_stream_info(p->dec);
  if (!info) {
    fprintf(stderr, "no stream info\n");
    return -1;
  }
  p->spf = info->iamf_stream_info.samples_per_channel_in_frame;
  p->stream_rate = (uint32_t)info->iamf_stream_info.sampling_rate;
  if (!p->pcm) {
    uint32_t max_frame = info->max_frame_size;
    uint32_t elements = info->iamf_stream_info.audio_element_count;
    p->pcm = malloc((size_t)a->bits / 8 * max_frame * p->channels);
    IAMF_decoder_free_stream_info(info);
    if (!p->pcm) return -1;
    fprintf(stderr, "iamf: %u Hz, %d ch, %u samples/frame, %u elements\n",
            p->rate, p->channels, p->spf, elements);
    p->sink = sink_open_target(a->out ? SINK_WAV : SINK_PW, a->out, p->rate,
                               p->channels, a->bits, a->target);
    return p->sink ? IAMF_OK : -1;
  }
  IAMF_decoder_free_stream_info(info);
  return IAMF_OK;
}

static void report_pos(player_t *p) {
  if (!p->progress || !p->rate) return;
  double t = (double)p->frames / p->rate;
  fprintf(stderr, "POS %.3f\n", t);
  p->next_report = t + 0.25;
}

static int player_decode(player_t *p, const uint8_t *data, int32_t size,
                         uint32_t *rsize) {
  int ret = IAMF_decoder_decode(p->dec, data, size, rsize, p->pcm);
  if (ret > 0) {
    p->frames += ret;
    if (sink_write(p->sink, p->pcm, (uint32_t)ret) < 0) return -1;
    if (p->progress && p->rate) {
      double t = (double)p->frames / p->rate;
      if (t >= p->next_report) report_pos(p);
    }
  }
  return ret;
}

/* ---- raw .iamf ----------------------------------------------------------- */

typedef struct {
  uint64_t *off;
  uint32_t n, cap;
  uint32_t trim0; /* samples trimmed off the stream start (Opus pre-skip) */
} idx_t;

/* Buffered forward reader that knows its file offset. */
typedef struct {
  FILE *f;
  uint8_t buf[65536];
  size_t len, pos;
  int64_t at;
} rd_t;

static int rd_byte(rd_t *r) {
  if (r->pos == r->len) {
    r->len = fread(r->buf, 1, sizeof r->buf, r->f);
    r->pos = 0;
    if (!r->len) return -1;
  }
  r->at++;
  return r->buf[r->pos++];
}

static int rd_leb(rd_t *r, uint32_t *v) {
  *v = 0;
  for (int i = 0; i < 5; i++) {
    int b = rd_byte(r);
    if (b < 0) return -1;
    *v |= (uint32_t)(b & 0x7f) << (7 * i);
    if (!(b & 0x80)) return 0;
  }
  return -1;
}

static int rd_skip(rd_t *r, uint64_t n) {
  int64_t to = r->at + (int64_t)n;
  if (n <= (uint64_t)(r->len - r->pos)) {
    r->pos += n;
    r->at = to;
    return 0;
  }
  if (fseek(r->f, (long)to, SEEK_SET) < 0) return -1;
  r->pos = r->len = 0;
  r->at = to;
  return 0;
}

/* OBU header: type(5) flags(3) then a leb128 size covering everything after
 * the size field (trim fields, extension block, payload) - the same split
 * libiamf's own parser uses. Leaves r->at at the payload and the header byte
 * in *b0. */
static int rd_obu(rd_t *r, int *type, uint32_t *size, int *b0) {
  int v = rd_byte(r);
  if (v < 0) return -1;
  *b0 = v;
  *type = (v >> 3) & 0x1f;
  return rd_leb(r, size);
}

static void idx_push(idx_t *ix, int64_t off) {
  if (ix->n == ix->cap) {
    ix->cap = ix->cap ? ix->cap * 2 : 1024;
    ix->off = realloc(ix->off, ix->cap * sizeof *ix->off);
    if (!ix->off) return;
  }
  ix->off[ix->n++] = (uint64_t)off;
}

/* Collect the offset of every frame (temporal unit). Raw IAMF has no index, so
 * this scan is the only way to seek or to know the duration. A frame is a
 * temporal delimiter plus the audio-frame OBUs after it; streams without
 * delimiters group frames by OBU type (one OBU per audio element per frame). */
static int raw_index(const char *path, idx_t *ix) {
  memset(ix, 0, sizeof *ix);
  FILE *f = fopen(path, "rb");
  if (!f) return -1;
  rd_t r = {.f = f};
  int64_t unit = -1;
  uint32_t seen = 0; /* OBU types 5..23 already seen in this frame */
  uint32_t frame = 0;
  for (;;) {
    int64_t start = r.at;
    int type, b0;
    uint32_t size, consumed = 0;
    if (rd_obu(&r, &type, &size, &b0)) break;
    if (type == 4) { /* temporal delimiter */
      if (unit >= 0) idx_push(ix, unit);
      unit = start;
      seen = 0;
    } else if (type >= 5 && type <= 23) { /* audio frame OBU */
      uint32_t bit = 1u << (type - 5);
      if (unit < 0) {
        unit = start;
        frame = 0;
      } else if (seen & bit) { /* next frame starts here */
        idx_push(ix, unit);
        unit = start;
        seen = 0;
        frame++;
      }
      seen |= bit;
      /* The stream's first audio frames carry the codec pre-skip. */
      if (frame == 0 && ix->n == 0 && (b0 & 2)) {
        int64_t before = r.at;
        uint32_t te, ts;
        if (!rd_leb(&r, &te) && !rd_leb(&r, &ts)) ix->trim0 = ts;
        consumed = (uint32_t)(r.at - before);
      }
    }
    if (consumed > size || rd_skip(&r, size - consumed)) break;
  }
  if (unit >= 0) idx_push(ix, unit);
  fclose(f);
  return 0;
}

/* Frame index for a position in seconds, clamped to the index. */
static uint32_t raw_target(const player_t *p, const idx_t *ix, double t) {
  if (!p->spf || !p->stream_rate) return 0;
  double n = (t * p->stream_rate + ix->trim0) / p->spf + 0.5;
  if (n < 0) n = 0;
  if (n > ix->n) n = ix->n;
  return (uint32_t)n;
}

static int play_raw(const char *path, player_t *p, const args_t *a) {
  FILE *f = fopen(path, "rb");
  if (!f) {
    perror(path);
    return 1;
  }

  /* Head: descriptor OBUs, grown until the decoder accepts them. */
  uint8_t *head = malloc(BLOCK_SIZE);
  uint32_t hcap = BLOCK_SIZE, hlen = 0, dlen = 0;
  int ret;
  for (;;) {
    size_t got = fread(head + hlen, 1, hcap - hlen, f);
    hlen += (uint32_t)got;
    ret = player_start(p, a, head, hlen, &dlen);
    if (ret == IAMF_OK) break;
    if (ret != IAMF_ERR_BUFFER_TOO_SMALL || !got) {
      fprintf(stderr, "configure failed: %d\n", ret);
      fclose(f);
      return 1;
    }
    hcap *= 2;
    head = realloc(head, hcap);
  }

  idx_t ix;
  raw_index(path, &ix);
  if (p->progress && ix.n && p->spf && p->stream_rate) {
    double dur = ((double)ix.n * p->spf - ix.trim0) / p->stream_rate;
    fprintf(stderr, "DUR %.3f\n", dur > 0 ? dur : 0);
  }

  uint8_t *block = malloc(BLOCK_SIZE);
  uint32_t used = 0;
  int eof = 0, flushing = 0;
  double seek_to = a->start >= 0 ? a->start : 0;

  for (;;) {
    if (seek_to >= 0) {
      double t = seek_to;
      seek_to = -1;
      if (!ix.n && t > 0) continue; /* no index: nothing to seek to */
      uint32_t n = raw_target(p, &ix, t);
      if (ix.n && n < ix.n) {
        fseek(f, (long)ix.off[n], SEEK_SET);
        eof = 0;
      } else {
        eof = 1; /* at or past the end */
      }
      p->frames = (int)(((double)n * p->spf - (double)ix.trim0) * p->rate /
                            (p->stream_rate ? p->stream_rate : 1) +
                        0.5);
      if (p->frames < 0) p->frames = 0;
      ret = player_start(p, a, head, dlen, NULL);
      if (ret != IAMF_OK) {
        fprintf(stderr, "seek configure failed: %d\n", ret);
        break;
      }
      sink_flush(p->sink, p->paused);
      used = 0;
      flushing = 0;
      p->next_report = 0;
      report_pos(p);
      continue;
    }

    if (controls(p) < 0) break; /* quit */
    if (take_seek(p, &seek_to)) continue;

    if (flushing) { /* drain the decoder, then done (as before seek/pause) */
      player_decode(p, NULL, 0, NULL);
      break;
    }
    if (eof) {
      flushing = 1;
      continue;
    }

    size_t got = fread(block + used, 1, BLOCK_SIZE - used, f);
    if (!got) {
      eof = 1;
      continue;
    }
    uint32_t size = used + got;
    used = 0;
    int restart = 0;
    for (;;) {
      if (controls(p) < 0 || take_seek(p, &seek_to)) {
        restart = 1;
        break;
      }
      uint32_t rsize = 0;
      ret = player_decode(p, block + used, (int32_t)(size - used), &rsize);
      if (ret < 0) break;
      used += rsize;
      if (used >= size || !rsize) break;
    }
    if (restart) continue; /* drop the rest of the block; the seek restarts */
    memmove(block, block + used, size - used);
    used = size - used;
  }
  free(block);
  return 0;
}

/* ---- MP4 ----------------------------------------------------------------- */

/* Read the track's descriptor OBUs and (re)configure the decoder from them. */
static int mp4_configure(MP4IAMFParser *par, IAMFHeader *header, player_t *p,
                         const args_t *a) {
  uint8_t *buf = NULL;
  uint32_t dsize = 0;
  int n = iamf_header_read_description_OBUs(header, &buf, &dsize);
  if (n <= 0) {
    fprintf(stderr, "no descriptor OBUs\n");
    return -1;
  }
  int ret = player_start(p, a, buf, (uint32_t)n, NULL);
  free(buf);
  if (ret != IAMF_OK) {
    fprintf(stderr, "configure failed: %d\n", ret);
    return -1;
  }
  return 0;
}

static int mp4_open(const char *path, player_t *p, const args_t *a,
                    MP4IAMFParser *par, IAMFHeader **header) {
  memset(par, 0, sizeof *par);
  mp4_iamf_parser_init(par);
  mp4_iamf_parser_set_logger(par, NULL);
  if (mp4_iamf_parser_open_audio_track(par, path, header) <= 0) {
    fprintf(stderr, "cannot open IAMF track in %s\n", path);
    return -1;
  }
  if (mp4_configure(par, *header, p, a) < 0) {
    mp4_iamf_parser_close(par);
    return -1;
  }
  return 0;
}

/* Read and drop whole packets until target seconds; returns the output frame
 * position there. Works for fragmented files too, where there is no index. */
static int mp4_skip(MP4IAMFParser *par, player_t *p, double target) {
  audio_rtr_t *atr = &par->m_mp4r->a_trak[0];
  double ts = atr->samplerate ? (double)atr->samplerate : (double)p->stream_rate;
  uint8_t *buf = NULL;
  uint32_t len = 0;
  int64_t offs = 0;
  int entno = 0;
  double acc = 0;
  while (acc < target) {
    int d = mp4_iamf_parser_read_packet(par, 0, &buf, &len, &offs, &entno);
    free(buf);
    buf = NULL;
    if (d < 0) break; /* ran off the end */
    /* Fragmented files may have no per-sample deltas: one packet is one
     * IAMF frame. */
    acc += (d > 0 && ts > 0) ? d / ts
                             : (double)p->spf / (double)p->stream_rate;
  }
  return (int)(acc * p->rate + 0.5);
}

static int play_mp4(const char *path, player_t *p, const args_t *a) {
  MP4IAMFParser par;
  IAMFHeader *header = NULL;
  uint8_t *buf = NULL;
  uint32_t len = 0;
  int64_t offs = 0;
  int entno = 0, ret;

  if (mp4_open(path, p, a, &par, &header) < 0) return 1;

  audio_rtr_t *atr = &par.m_mp4r->a_trak[0];
  if (p->progress && atr->samplerate && atr->samples)
    fprintf(stderr, "DUR %.3f\n", (double)atr->samples / atr->samplerate);

  double seek_to = a->start >= 0 ? a->start : 0;
  int started = 0;
  for (;;) {
    if (seek_to >= 0) {
      double t = seek_to;
      seek_to = -1;
      if (started) { /* rebuild the demuxer; the decoder is configured below */
        mp4_iamf_parser_close(&par);
        memset(&par, 0, sizeof par);
        mp4_iamf_parser_init(&par);
        mp4_iamf_parser_set_logger(&par, NULL);
        if (mp4_iamf_parser_open_audio_track(&par, path, &header) <= 0) {
          fprintf(stderr, "cannot open IAMF track in %s\n", path);
          break;
        }
        if (mp4_configure(&par, header, p, a) < 0) break;
        started = 1;
        p->frames = t > 0 ? mp4_skip(&par, p, t) : 0;
      } else {
        started = 1;
        if (t > 0) p->frames = mp4_skip(&par, p, t);
      }
      sink_flush(p->sink, p->paused);
      p->next_report = 0;
      report_pos(p);
      continue;
    }

    if (controls(p) < 0) break;
    if (take_seek(p, &seek_to)) continue;

    int end = mp4_iamf_parser_read_packet(&par, 0, &buf, &len, &offs,
                                          &entno) < 0;
    ret = end ? player_decode(p, NULL, 0, NULL)
              : player_decode(p, buf, (int32_t)len, NULL);
    free(buf);
    buf = NULL;
    if (ret < 0) break;
    if (end) break;
  }
  mp4_iamf_parser_close(&par);
  return 0;
}

static int is_mp4(const char *path) {
  char hdr[12];
  FILE *f = fopen(path, "rb");
  if (!f) return 0;
  size_t n = fread(hdr, 1, sizeof(hdr), f);
  fclose(f);
  return n == sizeof(hdr) && !memcmp(hdr + 4, "ftyp", 4);
}

int main(int argc, char **argv) {
  args_t a;
  if (parse_args(argc, argv, &a) < 0) {
    usage();
    return 2;
  }

  player_t p;
  memset(&p, 0, sizeof p);
  p.rate = (uint32_t)a.rate;
  p.progress = a.progress;
  atomic_init(&p.paused_cmd, 0);
  atomic_init(&p.seek_ms, -1);
  atomic_init(&p.quit, 0);

  pthread_t th;
  if (pthread_create(&th, NULL, control_thread, &p) == 0)
    pthread_detach(th);

  int rc;
  if (is_mp4(a.in)) {
    rc = play_mp4(a.in, &p, &a);
  } else {
    rc = play_raw(a.in, &p, &a);
  }

  if (p.sink) {
    if (atomic_load(&p.quit)) {
      sink_pause(p.sink, 0);
      sink_flush(p.sink, 0); /* drop what was queued: the user asked to quit */
    }
    sink_drain(p.sink);
    sink_close(p.sink);
  }
  fprintf(stderr, "decoded %d frames (%.2f s)\n", p.frames,
          p.rate ? (double)p.frames / p.rate : 0.0);
  free(p.pcm);
  if (p.dec) IAMF_decoder_close(p.dec);
  return rc;
}
