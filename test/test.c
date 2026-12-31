#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "cm.h"

#define SR 48000
#define LENGTH (SR * 12)
#define NOISE_END (SR * 4)

static int failures;

static void check(int ok, const char *what, double value)
{
    printf("%s %s %.3f\n", ok ? "pass" : "FAIL", what, value);
    failures += !ok;
}

static double db(const float *x, int from, int to)
{
    double sum = 0.0;
    for (int i = from; i < to; i++)
        sum += (double)x[i] * x[i];
    return 10.0 * log10(sum / (to - from) + 1e-30);
}

static float uniform(void)
{
    static unsigned s = 12345;
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return (float)(s / 4294967296.0) - 0.5f;
}

int main(void)
{
    static cm_denoiser d;
    static cm_limiter limiter;
    float *x = calloc(LENGTH, sizeof *x), *y = calloc(LENGTH, sizeof *y), *z = calloc(LENGTH, sizeof *z);
    for (int i = 0; i < LENGTH; i++) {
        x[i] = 0.05f * uniform();
        if (i >= NOISE_END)
            x[i] += 0.3f * (float)sin(2.0 * 3.14159265358979 * 440.0 * i / SR);
    }
    for (int mode = CM_MODE_ZERO; mode <= CM_MODE_EXACT; mode++) {
        for (int live = 0; live < 2; live++) {
            cm_init(&d, SR, (cm_mode)mode);
            if (live) {
                cm_learn_start(&d);
                cm_process(&d, x, x, y, z, NOISE_END - SR);
                cm_learn_stop(&d);
                cm_process(&d, x, x, y, z, SR);
                check(!cm_learn_busy(&d), "learn finished", mode);
                cm_reset(&d);
            } else {
                cm_learn_buffer(&d, x, x, SR * 2);
            }
            cm_process(&d, x, x, y, z, LENGTH);
            int lag = cm_latency(&d);
            double reduced = db(y, SR * 2 + lag, NOISE_END) - db(x, SR * 2, NOISE_END - lag);
            double kept = db(y, SR * 6 + lag, LENGTH) - db(x, SR * 6, LENGTH - lag);
            check(reduced < -12.0, mode ? "exact noise change dB" : "zero noise change dB", reduced);
            check(fabs(kept) < 1.0, mode ? "exact tone change dB" : "zero tone change dB", kept);
        }
        cm_init(&d, SR, (cm_mode)mode);
        float impulse[8192] = {0}, a[8192], b[8192];
        impulse[100] = 1.0f;
        cm_process(&d, impulse, impulse, a, b, 8192);
        int best = 0;
        for (int i = 1; i < 8192; i++)
            if (fabsf(a[i]) > fabsf(a[best]))
                best = i;
        check(best - 100 == cm_latency(&d), "measured latency samples", best - 100);
    }
    cm_limiter_init(&limiter, SR, 48);
    cm_limiter_set(&limiter, 18.0f, 0.84f, 1);
    for (int i = 0; i < LENGTH; i++)
        y[i] = z[i] = x[i];
    cm_limit(&limiter, y, z, LENGTH);
    float peak = 0.0f;
    for (int i = 0; i < LENGTH; i++)
        peak = fmaxf(peak, fabsf(y[i]));
    check(peak <= 0.8401f, "limiter peak", peak);
    check(cm_limiter_latency(&limiter) == 53, "limiter latency samples", cm_limiter_latency(&limiter));
    cm_limiter_init(&limiter, SR, 0);
    cm_limiter_set(&limiter, 18.0f, 0.84f, 1);
    for (int i = 0; i < LENGTH; i++)
        y[i] = z[i] = x[i];
    cm_limit(&limiter, y, z, LENGTH);
    peak = 0.0f;
    for (int i = 0; i < LENGTH; i++)
        peak = fmaxf(peak, fabsf(y[i]));
    check(peak <= 0.8401f, "zero-latency limiter peak", peak);
    check(cm_limiter_latency(&limiter) == 0, "zero-latency limiter latency", cm_limiter_latency(&limiter));
    free(x);
    free(y);
    free(z);
    return failures != 0;
}
