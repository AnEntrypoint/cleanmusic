#include <math.h>
#include <string.h>
#include "cm.h"

#define PI 3.14159265358979323846
#define V_LOW 1e-6f
#define V_HIGH 50.0f
#define TAIL_FALL 128
#define ZERO_ALPHA 0.92
#define GUARD_SPAN 512
#define GUARD 4.0f

static double exp_integral(double x)
{
    if (x < 1.0) {
        double sum = 0.0, term = 1.0;
        for (int k = 1; k < 40; k++) {
            term *= -x / k;
            sum -= term / k;
        }
        return -0.57721566490153286 - log(x) + sum;
    }
    double tail = 0.0;
    for (int k = 120; k > 0; k--)
        tail = k / (1.0 + k / (x + tail));
    return exp(-x) / (x + tail);
}

static void fft(const cm_denoiser *d, float *re, float *im)
{
    for (int i = 0; i < CM_N; i++) {
        int j = d->reverse[i];
        if (i < j) {
            float t = re[i];
            re[i] = re[j];
            re[j] = t;
            t = im[i];
            im[i] = im[j];
            im[j] = t;
        }
    }
    for (int len = 2; len <= CM_N; len <<= 1) {
        int step = CM_N / len;
        for (int i = 0; i < CM_N; i += len)
            for (int k = 0; k < len / 2; k++) {
                int a = i + k, b = a + len / 2;
                float wr = d->twiddle_re[k * step], wi = d->twiddle_im[k * step];
                float xr = re[b] * wr - im[b] * wi, xi = re[b] * wi + im[b] * wr;
                re[b] = re[a] - xr;
                im[b] = im[a] - xi;
                re[a] += xr;
                im[a] += xi;
            }
    }
}

static float median_of(float *v, int n)
{
    int low = 0, high = n - 1, want = (n - 1) / 2;
    while (low < high) {
        float pivot = v[(low + high) / 2];
        int i = low, j = high;
        while (i <= j) {
            while (v[i] < pivot)
                i++;
            while (v[j] > pivot)
                j--;
            if (i <= j) {
                float t = v[i];
                v[i] = v[j];
                v[j] = t;
                i++;
                j--;
            }
        }
        if (want <= j)
            high = j;
        else if (want >= i)
            low = i;
        else
            break;
    }
    return v[want];
}

void cm_set_reduction(cm_denoiser *d, float reduction_db)
{
    d->floor_gain = powf(10.0f, -reduction_db / 20.0f);
}

void cm_set_strength(cm_denoiser *d, float strength)
{
    d->strength = strength;
}

void cm_reset(cm_denoiser *d)
{
    memset(d->ring, 0, sizeof d->ring);
    memset(d->ola, 0, sizeof d->ola);
    memset(d->out, 0, sizeof d->out);
    memset(d->line, 0, sizeof d->line);
    memset(d->taps_now, 0, sizeof d->taps_now);
    memset(d->taps_before, 0, sizeof d->taps_before);
    d->taps_now[CM_TAPS - 1] = 1.0f;
    d->taps_before[CM_TAPS - 1] = 1.0f;
    for (int k = 0; k < CM_BINS; k++)
        d->previous[k] = 1.0f;
    d->write = d->fill = d->line_at = 0;
    d->fade = CM_HOP_ZERO;
    d->learn_fill = 0;
}

void cm_init(cm_denoiser *d, float sample_rate, cm_mode mode)
{
    memset(d, 0, sizeof *d);
    double exact_energy = 0.0, zero_energy = 0.0;
    for (int i = 0; i < CM_N; i++) {
        d->window_exact[i] = (float)sqrt(0.5 - 0.5 * cos(2.0 * PI * i / CM_N));
        int rise = CM_N - TAIL_FALL;
        double w = i < rise ? sin(0.5 * PI * i / rise) : cos(0.5 * PI * (i - rise) / TAIL_FALL);
        d->window_zero[i] = (float)w;
        exact_energy += (double)d->window_exact[i] * d->window_exact[i];
        zero_energy += w * w;
        unsigned r = 0;
        for (int bit = 1, rbit = CM_N / 2; bit < CM_N; bit <<= 1, rbit >>= 1)
            if (i & bit)
                r |= (unsigned)rbit;
        d->reverse[i] = (unsigned short)r;
    }
    d->zero_scale = (float)(zero_energy / exact_energy);
    for (int i = 0; i < CM_N / 2; i++) {
        d->twiddle_re[i] = (float)cos(2.0 * PI * i / CM_N);
        d->twiddle_im[i] = (float)-sin(2.0 * PI * i / CM_N);
    }
    for (int i = 0; i < CM_TABLE; i++) {
        double v = exp(log((double)V_LOW) + (log((double)V_HIGH) - log((double)V_LOW)) * i / (CM_TABLE - 1));
        d->gain_table[i] = (float)exp(0.5 * exp_integral(v));
    }
    d->sample_rate = sample_rate;
    d->alpha_exact = (float)pow(0.98, 48000.0 / sample_rate);
    d->alpha_zero = (float)pow(ZERO_ALPHA, 48000.0 / sample_rate * CM_HOP_ZERO / CM_HOP_EXACT);
    d->mode = mode;
    cm_set_reduction(d, 18.0f);
    cm_set_strength(d, 1.0f);
    cm_reset(d);
}

void cm_set_mode(cm_denoiser *d, cm_mode mode)
{
    if (mode != d->mode) {
        d->mode = mode;
        cm_reset(d);
    }
}

int cm_latency(const cm_denoiser *d)
{
    return d->mode == CM_MODE_EXACT ? CM_N : 0;
}

static void spectrum(cm_denoiser *d, const float *window)
{
    const float *l = d->ring[0] + d->write, *r = d->ring[1] + d->write;
    for (int i = 0; i < CM_N; i++) {
        d->re[i] = l[i] * window[i];
        d->im[i] = r[i] * window[i];
    }
    fft(d, d->re, d->im);
}

static float joint_power(const cm_denoiser *d, int k)
{
    int m = (CM_N - k) % CM_N;
    return 0.25f * (d->re[k] * d->re[k] + d->im[k] * d->im[k] + d->re[m] * d->re[m] + d->im[m] * d->im[m]);
}

static void gains(cm_denoiser *d, float scale, float alpha)
{
    float low = logf(V_LOW), span = logf(V_HIGH) - low;
    for (int k = 0; k < CM_BINS; k++) {
        float post = fminf(joint_power(d, k) / (d->noise[k] * scale * d->strength + 1e-12f), 1e4f);
        float prior = fmaxf(alpha * d->previous[k] + (1.0f - alpha) * fmaxf(post - 1.0f, 0.0f), 0.0031622776f);
        float ratio = prior / (1.0f + prior);
        float v = fminf(fmaxf(ratio * post, V_LOW), V_HIGH);
        int index = (int)((logf(v) - low) / span * (CM_TABLE - 1));
        index = index < 0 ? 0 : index >= CM_TABLE ? CM_TABLE - 1 : index;
        float g = fminf(ratio * d->gain_table[index], 1.0f);
        d->raw[k] = g;
        d->previous[k] = g * g * post;
    }
    d->gain[0] = fmaxf(0.5f * (d->raw[0] + d->raw[1]), d->floor_gain);
    d->gain[CM_BINS - 1] = fmaxf(0.5f * (d->raw[CM_BINS - 2] + d->raw[CM_BINS - 1]), d->floor_gain);
    for (int k = 1; k < CM_BINS - 1; k++)
        d->gain[k] = fmaxf((d->raw[k - 1] + d->raw[k] + d->raw[k + 1]) / 3.0f, d->floor_gain);
}

static void frame_exact(cm_denoiser *d)
{
    spectrum(d, d->window_exact);
    gains(d, 1.0f, d->alpha_exact);
    for (int i = 0; i < CM_N; i++) {
        float g = d->gain[i < CM_BINS ? i : CM_N - i];
        d->re[i] *= g;
        d->im[i] *= -g;
    }
    fft(d, d->re, d->im);
    float scale = 0.5f / CM_N;
    for (int i = 0; i < CM_N; i++) {
        d->ola[0][i] += d->re[i] * scale * d->window_exact[i];
        d->ola[1][i] -= d->im[i] * scale * d->window_exact[i];
    }
    for (int c = 0; c < 2; c++) {
        memcpy(d->out[c], d->ola[c], sizeof d->out[c]);
        memmove(d->ola[c], d->ola[c] + CM_HOP_EXACT, (CM_N - CM_HOP_EXACT) * sizeof(float));
        memset(d->ola[c] + CM_N - CM_HOP_EXACT, 0, CM_HOP_EXACT * sizeof(float));
    }
}

static void guard_transients(cm_denoiser *d)
{
    const float *l = d->ring[0] + d->write, *r = d->ring[1] + d->write;
    float energy = 0.0f;
    for (int i = 0; i < CM_N; i++) {
        int at = i - (CM_N - GUARD_SPAN);
        float w = at < 0 ? 0.0f : sinf((float)PI * (at + 0.5f) / GUARD_SPAN);
        d->re[i] = l[i] * w;
        d->im[i] = r[i] * w;
        energy += w * w;
    }
    fft(d, d->re, d->im);
    float scale = energy / (CM_N / 2);
    for (int k = 0; k < CM_BINS; k++) {
        float post = joint_power(d, k) / (d->noise[k] * scale * d->strength + 1e-12f);
        d->gain[k] = fmaxf(d->gain[k], 1.0f - GUARD / (post + 1e-12f));
    }
}

static void frame_zero(cm_denoiser *d)
{
    spectrum(d, d->window_zero);
    gains(d, d->zero_scale, d->alpha_zero);
    guard_transients(d);
    for (int i = 0; i < CM_N; i++) {
        d->re[i] = logf(d->gain[i < CM_BINS ? i : CM_N - i]);
        d->im[i] = 0.0f;
    }
    fft(d, d->re, d->im);
    float inverse = 1.0f / CM_N;
    for (int i = 0; i < CM_N; i++) {
        float fold = i == 0 || i == CM_N / 2 ? 1.0f : i < CM_N / 2 ? 2.0f : 0.0f;
        d->re[i] *= inverse * fold;
        d->im[i] = 0.0f;
    }
    fft(d, d->re, d->im);
    for (int i = 0; i < CM_N; i++) {
        float magnitude = expf(d->re[i]), phase = d->im[i];
        d->re[i] = magnitude * cosf(phase);
        d->im[i] = -magnitude * sinf(phase);
    }
    fft(d, d->re, d->im);
    memcpy(d->taps_before, d->taps_now, sizeof d->taps_now);
    for (int i = 0; i < CM_TAPS; i++) {
        float taper = i < 3 * CM_TAPS / 4 ? 1.0f : 0.5f + 0.5f * cosf((float)PI * (i - 3 * CM_TAPS / 4) / (CM_TAPS / 4));
        d->taps_now[CM_TAPS - 1 - i] = d->re[i] * inverse * taper;
    }
    d->fade = 0;
}

static void learn_frame(cm_denoiser *d)
{
    spectrum(d, d->window_exact);
    int slot = d->learn_count % CM_LEARN_FRAMES;
    for (int k = 0; k < CM_BINS; k++)
        d->learn[k][slot] = joint_power(d, k);
    d->learn_count++;
}

void cm_learn_start(cm_denoiser *d)
{
    d->learning = 1;
    d->learn_count = 0;
    d->learn_seen = 0;
    d->learn_fill = 0;
    d->solve_count = 0;
}

void cm_learn_stop(cm_denoiser *d)
{
    if (!d->learning)
        return;
    d->learning = 0;
    d->solve_count = d->learn_count < CM_LEARN_FRAMES ? d->learn_count : CM_LEARN_FRAMES;
    d->solve_bin = 0;
}

int cm_learn_busy(const cm_denoiser *d)
{
    return d->learning || d->solve_count > 0;
}

static void solve_some(cm_denoiser *d, int bins)
{
    while (bins-- > 0 && d->solve_count > 0) {
        int k = d->solve_bin++;
        memcpy(d->scratch, d->learn[k], (size_t)d->solve_count * sizeof(float));
        d->pending[k] = median_of(d->scratch, d->solve_count) / 0.69314718f;
        if (d->solve_bin == CM_BINS) {
            memcpy(d->noise, d->pending, sizeof d->noise);
            d->solve_count = 0;
        }
    }
}

static int reflect(int i, int length)
{
    if (i < 0)
        i = -i;
    if (i >= length)
        i = 2 * length - 2 - i;
    return i < 0 ? 0 : i;
}

void cm_learn_buffer(cm_denoiser *d, const float *left, const float *right, int length)
{
    int frames = 1 + length / CM_HOP_EXACT;
    if (frames > CM_LEARN_FRAMES)
        frames = CM_LEARN_FRAMES;
    memset(d->pending, 0, sizeof d->pending);
    for (int channel = 0; channel < 2; channel++) {
        const float *x = channel ? right : left;
        for (int t = 0; t < frames; t++) {
            for (int i = 0; i < CM_N; i++) {
                d->re[i] = x[reflect(t * CM_HOP_EXACT - CM_N / 2 + i, length)] * d->window_exact[i];
                d->im[i] = 0.0f;
            }
            fft(d, d->re, d->im);
            for (int k = 0; k < CM_BINS; k++)
                d->learn[k][t] = d->re[k] * d->re[k] + d->im[k] * d->im[k];
        }
        for (int k = 0; k < CM_BINS; k++) {
            memcpy(d->scratch, d->learn[k], (size_t)frames * sizeof(float));
            d->pending[k] += 0.5f * median_of(d->scratch, frames) / 0.69314718f;
        }
    }
    memcpy(d->noise, d->pending, sizeof d->noise);
}

void cm_get_noise(const cm_denoiser *d, float *noise)
{
    memcpy(noise, d->noise, sizeof d->noise);
}

void cm_set_noise(cm_denoiser *d, const float *noise)
{
    memcpy(d->noise, noise, sizeof d->noise);
}

static void push(cm_denoiser *d, float l, float r)
{
    d->ring[0][d->write] = d->ring[0][d->write + CM_N] = l;
    d->ring[1][d->write] = d->ring[1][d->write + CM_N] = r;
    d->write = (d->write + 1) % CM_N;
    if (d->learning && ++d->learn_fill == CM_HOP_EXACT) {
        d->learn_fill = 0;
        d->learn_seen++;
        if (d->learn_seen >= CM_N / CM_HOP_EXACT)
            learn_frame(d);
    }
}

void cm_process(cm_denoiser *d, const float *left, const float *right, float *out_left, float *out_right, int length)
{
    for (int i = 0; i < length; i++) {
        float l = left[i], r = right[i];
        if (d->mode == CM_MODE_EXACT) {
            out_left[i] = d->out[0][d->fill];
            out_right[i] = d->out[1][d->fill];
            push(d, l, r);
            if (++d->fill == CM_HOP_EXACT) {
                frame_exact(d);
                solve_some(d, 64);
                d->fill = 0;
            }
            continue;
        }
        push(d, l, r);
        d->line[0][d->line_at] = d->line[0][d->line_at + CM_TAPS] = l;
        d->line[1][d->line_at] = d->line[1][d->line_at + CM_TAPS] = r;
        d->line_at = (d->line_at + 1) % CM_TAPS;
        const float *xl = d->line[0] + d->line_at, *xr = d->line[1] + d->line_at;
        float al = 0.0f, ar = 0.0f;
        for (int k = 0; k < CM_TAPS; k++) {
            al += d->taps_now[k] * xl[k];
            ar += d->taps_now[k] * xr[k];
        }
        if (d->fade < CM_HOP_ZERO) {
            float bl = 0.0f, br = 0.0f;
            for (int k = 0; k < CM_TAPS; k++) {
                bl += d->taps_before[k] * xl[k];
                br += d->taps_before[k] * xr[k];
            }
            float t = (float)++d->fade / CM_HOP_ZERO;
            al = bl + t * (al - bl);
            ar = br + t * (ar - br);
        }
        out_left[i] = al;
        out_right[i] = ar;
        if (++d->fill == CM_HOP_ZERO) {
            frame_zero(d);
            solve_some(d, 16);
            d->fill = 0;
        }
    }
}

void cm_limiter_init(cm_limiter *l, float sample_rate, int lookahead)
{
    memset(l, 0, sizeof *l);
    for (int p = 0; p < CM_PEAK_PHASES; p++) {
        double total = 0.0, taps[CM_PEAK_TAPS];
        for (int t = 0; t < CM_PEAK_TAPS; t++) {
            double x = t - (CM_PEAK_TAPS / 2 - 1) - (double)p / CM_PEAK_PHASES;
            double sinc = x == 0.0 ? 1.0 : sin(PI * x) / (PI * x);
            taps[t] = sinc * (0.5 + 0.5 * cos(PI * x / (CM_PEAK_TAPS / 2 + 0.5)));
            total += taps[t];
        }
        for (int t = 0; t < CM_PEAK_TAPS; t++)
            l->fir[p][t] = (float)(taps[t] / total);
    }
    l->look = lookahead < 0 ? 0 : lookahead > CM_LOOK_MAX ? CM_LOOK_MAX : lookahead;
    l->delay_length = l->look ? l->look - 1 + CM_PEAK_TAPS / 2 : 0;
    l->release = 1.0f - expf(-1000.0f / (100.0f * sample_rate));
    l->envelope = 1.0f;
    for (int i = 0; i < CM_LOOK_MAX; i++)
        l->envelope_line[i] = 1.0f;
    l->sum = (float)l->look;
    cm_limiter_set(l, 0.0f, 0.84f, 0);
}

void cm_limiter_set(cm_limiter *l, float gain_db, float ceiling, int enabled)
{
    l->gain = powf(10.0f, gain_db / 20.0f);
    l->ceiling = ceiling;
    l->enabled = enabled;
}

int cm_limiter_latency(const cm_limiter *l)
{
    return l->enabled ? l->delay_length : 0;
}

void cm_limit(cm_limiter *l, float *left, float *right, int length)
{
    float *channel[2] = {left, right};
    if (!l->enabled) {
        for (int c = 0; c < 2; c++)
            for (int i = 0; i < length; i++)
                channel[c][i] = fminf(fmaxf(channel[c][i] * l->gain, -1.0f), 1.0f);
        return;
    }
    if (!l->look) {
        for (int i = 0; i < length; i++) {
            float x = left[i] * l->gain, y = right[i] * l->gain;
            float peak = fmaxf(fabsf(x), fabsf(y));
            float need = peak > l->ceiling ? l->ceiling / peak : 1.0f;
            l->envelope = need < l->envelope ? need : l->envelope + l->release * (need - l->envelope);
            left[i] = x * l->envelope;
            right[i] = y * l->envelope;
        }
        return;
    }
    for (int i = 0; i < length; i++) {
        float peak = 0.0f, delayed[2];
        for (int c = 0; c < 2; c++) {
            float x = channel[c][i] * l->gain;
            memmove(l->history[c], l->history[c] + 1, (CM_PEAK_TAPS - 1) * sizeof(float));
            l->history[c][CM_PEAK_TAPS - 1] = x;
            for (int p = 0; p < CM_PEAK_PHASES; p++) {
                float y = 0.0f;
                for (int t = 0; t < CM_PEAK_TAPS; t++)
                    y += l->fir[p][t] * l->history[c][t];
                peak = fmaxf(peak, fabsf(y));
            }
            delayed[c] = l->delay[c][l->delay_at];
            l->delay[c][l->delay_at] = x;
        }
        l->delay_at = (l->delay_at + 1) % l->delay_length;
        float need = peak > l->ceiling ? l->ceiling / peak : 1.0f;
        if (l->count && l->time - l->queue_time[l->head] >= (unsigned)l->look) {
            l->head = (l->head + 1) % CM_LOOK_MAX;
            l->count--;
        }
        while (l->count && l->queue_value[(l->head + l->count - 1) % CM_LOOK_MAX] >= need)
            l->count--;
        int tail = (l->head + l->count) % CM_LOOK_MAX;
        l->queue_value[tail] = need;
        l->queue_time[tail] = l->time++;
        l->count++;
        float lowest = l->queue_value[l->head];
        l->envelope = lowest < l->envelope ? lowest : l->envelope + l->release * (lowest - l->envelope);
        l->sum += l->envelope - l->envelope_line[l->line_at];
        l->envelope_line[l->line_at] = l->envelope;
        if (++l->line_at == l->look) {
            l->line_at = 0;
            l->sum = 0.0f;
            for (int k = 0; k < l->look; k++)
                l->sum += l->envelope_line[k];
        }
        float g = l->sum / (float)l->look;
        left[i] = delayed[0] * g;
        right[i] = delayed[1] * g;
    }
}
