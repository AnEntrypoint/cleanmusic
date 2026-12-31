#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_DEVICE_IO
#include "miniaudio.h"
#include "cm.h"

static int usage(void)
{
    fprintf(stderr, "usage: cleanmusic-cli IN.wav OUT.wav --noise START END [--studio] [--reduction DB] [--strength X] [--gain DB]\n");
    return 2;
}

int main(int argc, char **argv)
{
    static cm_denoiser d;
    static cm_limiter limiter;
    double start = -1.0, end = -1.0;
    float reduction = 18.0f, strength = 1.0f, gain = 0.0f;
    cm_mode mode = CM_MODE_ZERO;
    if (argc < 3)
        return usage();
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "--noise") && i + 2 < argc) {
            start = atof(argv[++i]);
            end = atof(argv[++i]);
        } else if (!strcmp(argv[i], "--studio"))
            mode = CM_MODE_EXACT;
        else if (!strcmp(argv[i], "--reduction") && i + 1 < argc)
            reduction = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--strength") && i + 1 < argc)
            strength = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--gain") && i + 1 < argc)
            gain = (float)atof(argv[++i]);
        else
            return usage();
    }
    if (start < 0.0 || end <= start)
        return usage();

    ma_decoder_config in_config = ma_decoder_config_init(ma_format_f32, 2, 0);
    ma_decoder decoder;
    if (ma_decoder_init_file(argv[1], &in_config, &decoder) != MA_SUCCESS) {
        fprintf(stderr, "cannot read %s\n", argv[1]);
        return 1;
    }
    ma_uint32 rate = decoder.outputSampleRate;
    ma_uint64 total = 0, got = 0;
    ma_decoder_get_length_in_pcm_frames(&decoder, &total);
    float *audio = malloc((size_t)(total + 1) * 2 * sizeof *audio);
    if (!audio || !total) {
        fprintf(stderr, "cannot load %s\n", argv[1]);
        return 1;
    }
    ma_decoder_read_pcm_frames(&decoder, audio, total, &got);
    ma_decoder_uninit(&decoder);

    ma_uint64 from = (ma_uint64)(start * rate), to = (ma_uint64)(end * rate);
    if (to > got)
        to = got;
    if (from + CM_N > to) {
        fprintf(stderr, "noise sample must be at least %.2f s inside the file\n", (double)CM_N / rate);
        return 1;
    }
    int length = (int)(to - from);
    float *left = malloc((size_t)length * sizeof *left), *right = malloc((size_t)length * sizeof *right);
    for (int i = 0; i < length; i++) {
        left[i] = audio[2 * (from + i)];
        right[i] = audio[2 * (from + i) + 1];
    }
    cm_init(&d, (float)rate, mode);
    cm_set_reduction(&d, reduction);
    cm_set_strength(&d, strength);
    cm_learn_buffer(&d, left, right, length);
    cm_limiter_init(&limiter, (float)rate, 48);
    cm_limiter_set(&limiter, gain, 0.84f, gain > 0.0f);

    ma_encoder_config out_config = ma_encoder_config_init(ma_encoding_format_wav, ma_format_f32, 2, rate);
    ma_encoder encoder;
    if (ma_encoder_init_file(argv[2], &out_config, &encoder) != MA_SUCCESS) {
        fprintf(stderr, "cannot write %s\n", argv[2]);
        return 1;
    }
    ma_uint64 skip = (ma_uint64)(cm_latency(&d) + cm_limiter_latency(&limiter));
    for (ma_uint64 done = 0; done < got + skip; done += 512) {
        float l[512], r[512], ol[512], or_[512], mixed[1024];
        int n = got + skip - done < 512 ? (int)(got + skip - done) : 512;
        for (int i = 0; i < n; i++) {
            l[i] = done + i < got ? audio[2 * (done + i)] : 0.0f;
            r[i] = done + i < got ? audio[2 * (done + i) + 1] : 0.0f;
        }
        cm_process(&d, l, r, ol, or_, n);
        cm_limit(&limiter, ol, or_, n);
        int count = 0;
        for (int i = 0; i < n; i++)
            if (done + i >= skip) {
                mixed[2 * count] = ol[i];
                mixed[2 * count + 1] = or_[i];
                count++;
            }
        if (count)
            ma_encoder_write_pcm_frames(&encoder, mixed, (ma_uint64)count, NULL);
    }
    ma_encoder_uninit(&encoder);
    free(audio);
    free(left);
    free(right);
    return 0;
}
