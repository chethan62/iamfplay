/* iamfplay - decode an IAMF stream (raw OBU or MP4) and play it through PipeWire.
 *
 *   iamfplay file.iamf                 binaural, default device
 *   iamfplay file.mp4 --ss 9           render to sound system 9 (7.1.4)
 *   iamfplay file.mp4 --out x.wav      write a WAV instead of playing
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
} args_t;

typedef struct {
  IAMF_DecoderHandle dec;
  sink_t *sink;
  void *pcm;
  int frames;
  uint32_t rate;
  int channels;
  int progress;
  double next_report;
} player_t;

static void usage(void) {
  fprintf(stderr,
          "usage: iamfplay <file.iamf|file.mp4> [--binaural|--ss N|--layout NAME]\n"
          "                 [--bits 16|24|32] [--rate HZ] [--mix ID]\n"
          "                 [--target SINK] [--out FILE.wav] [--progress]\n"
          "layouts: mono stereo 5.1 5.1.2 5.1.4 7.1.4\n");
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

/* Configure the decoder from the descriptor OBUs, then open the sink. */
static int player_start(player_t *p, const args_t *a, const uint8_t *desc,
                        uint32_t size, uint32_t *rsize) {
  int ret = IAMF_decoder_configure(p->dec, desc, size, rsize);
  if (ret != IAMF_OK) return ret;

  IAMF_StreamInfo *info = IAMF_decoder_get_stream_info(p->dec);
  if (!info) {
    fprintf(stderr, "no stream info\n");
    return -1;
  }
  p->pcm = malloc((size_t)a->bits / 8 * info->max_frame_size * p->channels);
  fprintf(stderr, "iamf: %u Hz, %d ch, %u samples/frame, %u elements\n", p->rate,
          p->channels, info->iamf_stream_info.samples_per_channel_in_frame,
          info->iamf_stream_info.audio_element_count);
  IAMF_decoder_free_stream_info(info);

  p->sink = sink_open_target(a->out ? SINK_WAV : SINK_PW, a->out, p->rate,
                             p->channels, a->bits, a->target);
  return p->sink ? IAMF_OK : -1;
}

static int player_decode(player_t *p, const uint8_t *data, int32_t size,
                         uint32_t *rsize) {
  int ret = IAMF_decoder_decode(p->dec, data, size, rsize, p->pcm);
  if (ret > 0) {
    p->frames += ret;
    if (sink_write(p->sink, p->pcm, (uint32_t)ret) < 0) return -1;
    if (p->progress && p->rate) {
      double t = (double)p->frames / p->rate;
      if (t >= p->next_report) {
        fprintf(stderr, "POS %.3f\n", t);
        p->next_report = t + 0.25;
      }
    }
  }
  return ret;
}

static int play_raw(FILE *f, player_t *p, const args_t *a) {
  uint8_t *block = malloc(BLOCK_SIZE);
  uint32_t used = 0;
  int configured = 0, end = 0, ret = 0;

  while (!end) {
    size_t got = fread(block + used, 1, BLOCK_SIZE - used, f);
    if (!got) end = 1;
    uint32_t size = used + got;
    used = 0;

    if (!configured) {
      if (end) break;
      uint32_t rsize = 0;
      ret = player_start(p, a, block, size, &rsize);
      if (ret == IAMF_OK) {
        configured = 1;
        used = rsize;
      } else if (ret != IAMF_ERR_BUFFER_TOO_SMALL) {
        fprintf(stderr, "configure failed: %d\n", ret);
        return 1;
      } else {
        used = size;
        if (used >= BLOCK_SIZE) {
          fprintf(stderr, "descriptor OBUs larger than %d bytes\n", BLOCK_SIZE);
          return 1;
        }
        continue;
      }
    }

    for (;;) {
      uint32_t rsize = 0;
      ret = end ? player_decode(p, NULL, 0, &rsize)
                : player_decode(p, block + used, (int32_t)(size - used), &rsize);
      if (ret < 0) break;
      if (end) break;
      used += rsize;
      if (ret == IAMF_ERR_INVALID_STATE) configured = 0;
      if (used >= size || !rsize) break;
    }

    if (end) break;
    memmove(block, block + used, size - used);
    used = size - used;
  }
  free(block);
  return 0;
}

static int play_mp4(const char *path, player_t *p, const args_t *a) {
  MP4IAMFParser par;
  IAMFHeader *header = NULL;
  uint8_t *buf = NULL;
  uint32_t len = 0;
  int64_t offs = 0;
  int entno = 0, ret = 0;

  memset(&par, 0, sizeof(par));
  mp4_iamf_parser_init(&par);
  mp4_iamf_parser_set_logger(&par, NULL);
  if (mp4_iamf_parser_open_audio_track(&par, path, &header) <= 0) {
    fprintf(stderr, "cannot open IAMF track in %s\n", path);
    return 1;
  }

  uint32_t dsize = 0;
  int n = iamf_header_read_description_OBUs(header, &buf, &dsize);
  if (n <= 0) {
    fprintf(stderr, "no descriptor OBUs in %s\n", path);
    mp4_iamf_parser_close(&par);
    return 1;
  }
  ret = player_start(p, a, buf, (uint32_t)n, NULL);
  free(buf);
  buf = NULL;
  if (ret != IAMF_OK) {
    fprintf(stderr, "configure failed: %d\n", ret);
    mp4_iamf_parser_close(&par);
    return 1;
  }

  for (;;) {
    int end = mp4_iamf_parser_read_packet(&par, 0, &buf, &len, &offs, &entno) < 0;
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
  memset(&p, 0, sizeof(p));
  p.rate = (uint32_t)a.rate;
  p.progress = a.progress;
  p.dec = IAMF_decoder_open();
  if (!p.dec) {
    fprintf(stderr, "IAMF_decoder_open failed\n");
    return 1;
  }
  if (a.mix >= 0) IAMF_decoder_set_mix_presentation_id(p.dec, (uint64_t)a.mix);
  IAMF_decoder_set_bit_depth(p.dec, a.bits);
  IAMF_decoder_set_sampling_rate(p.dec, p.rate);

  if (a.ss < 0) {
    IAMF_decoder_output_layout_set_binaural(p.dec);
    p.channels = IAMF_layout_binaural_channels_count();
  } else {
    IAMF_decoder_output_layout_set_sound_system(p.dec, (IAMF_SoundSystem)a.ss);
    p.channels = IAMF_layout_sound_system_channels_count((IAMF_SoundSystem)a.ss);
  }
  if (p.channels <= 0) {
    fprintf(stderr, "bad output layout\n");
    return 1;
  }

  int rc;
  if (is_mp4(a.in)) {
    rc = play_mp4(a.in, &p, &a);
  } else {
    FILE *f = fopen(a.in, "rb");
    if (!f) {
      perror(a.in);
      return 1;
    }
    rc = play_raw(f, &p, &a);
    fclose(f);
  }

  if (p.sink) {
    sink_drain(p.sink);
    sink_close(p.sink);
  }
  fprintf(stderr, "decoded %d frames (%.2f s)\n", p.frames,
          p.rate ? (double)p.frames / p.rate : 0.0);
  free(p.pcm);
  IAMF_decoder_close(p.dec);
  return rc;
}
