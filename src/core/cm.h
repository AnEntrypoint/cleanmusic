#ifndef CM_H
#define CM_H

#ifdef __cplusplus
extern "C" {
#endif

#define CM_N 4096
#define CM_BINS (CM_N / 2 + 1)
#define CM_HOP_EXACT 1024
#define CM_HOP_ZERO 256
#define CM_TAPS 1024
#define CM_TABLE 4096
#define CM_LEARN_FRAMES 256
#define CM_LOOK_MAX 240
#define CM_PEAK_TAPS 12
#define CM_PEAK_PHASES 4

typedef enum { CM_MODE_ZERO = 0, CM_MODE_EXACT = 1 } cm_mode;

typedef struct {
    float window_exact[CM_N];
    float window_zero[CM_N];
    float twiddle_re[CM_N / 2], twiddle_im[CM_N / 2];
    unsigned short reverse[CM_N];
    float gain_table[CM_TABLE];
    float noise[CM_BINS];
    float previous[CM_BINS], raw[CM_BINS], gain[CM_BINS];
    float ring[2][2 * CM_N];
    float ola[2][CM_N], out[2][CM_HOP_EXACT];
    float re[CM_N], im[CM_N];
    float line[2][2 * CM_TAPS];
    float taps_now[CM_TAPS], taps_before[CM_TAPS];
    float learn[CM_BINS][CM_LEARN_FRAMES];
    float scratch[CM_LEARN_FRAMES];
    float pending[CM_BINS];
    float floor_gain, strength, sample_rate, zero_scale, alpha_zero, alpha_exact;
    cm_mode mode;
    int write, fill, line_at, fade;
    int learning, learn_count, learn_seen, learn_fill, solve_bin, solve_count;
} cm_denoiser;

typedef struct {
    float fir[CM_PEAK_PHASES][CM_PEAK_TAPS];
    float history[2][CM_PEAK_TAPS];
    float delay[2][CM_LOOK_MAX + CM_PEAK_TAPS];
    float queue_value[CM_LOOK_MAX];
    unsigned queue_time[CM_LOOK_MAX];
    float envelope_line[CM_LOOK_MAX];
    float gain, ceiling, release, envelope, sum;
    unsigned time;
    int head, count, line_at, delay_at, look, delay_length, enabled;
} cm_limiter;

void cm_init(cm_denoiser *d, float sample_rate, cm_mode mode);
void cm_reset(cm_denoiser *d);
void cm_set_mode(cm_denoiser *d, cm_mode mode);
void cm_set_reduction(cm_denoiser *d, float reduction_db);
void cm_set_strength(cm_denoiser *d, float strength);
int cm_latency(const cm_denoiser *d);
void cm_learn_start(cm_denoiser *d);
void cm_learn_stop(cm_denoiser *d);
int cm_learn_busy(const cm_denoiser *d);
void cm_learn_buffer(cm_denoiser *d, const float *left, const float *right, int length);
void cm_get_noise(const cm_denoiser *d, float *noise);
void cm_set_noise(cm_denoiser *d, const float *noise);
void cm_process(cm_denoiser *d, const float *left, const float *right, float *out_left, float *out_right, int length);

void cm_limiter_init(cm_limiter *l, float sample_rate, int lookahead);
void cm_limiter_set(cm_limiter *l, float gain_db, float ceiling, int enabled);
int cm_limiter_latency(const cm_limiter *l);
void cm_limit(cm_limiter *l, float *left, float *right, int length);

#ifdef __cplusplus
}
#endif

#endif
