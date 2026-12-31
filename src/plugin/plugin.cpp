#include <cstring>
#include <string>
#include "DistrhoPlugin.hpp"
#include "cm.h"

START_NAMESPACE_DISTRHO

enum { kBypass, kReduction, kStrength, kLearn, kMode, kGain, kLimiter, kParameterCount };

static const uint32_t kChunk = 512;
static const int kLookahead = 48;

class CleanMusicPlugin : public Plugin
{
public:
    CleanMusicPlugin()
        : Plugin(kParameterCount, 0, 1),
          denoiser(new cm_denoiser),
          limiter(new cm_limiter)
    {
        values[kBypass] = 0.0f;
        values[kReduction] = 18.0f;
        values[kStrength] = 1.0f;
        values[kLearn] = 0.0f;
        values[kMode] = 0.0f;
        values[kGain] = 0.0f;
        values[kLimiter] = 0.0f;
        prepare(getSampleRate());
    }

    ~CleanMusicPlugin() override
    {
        delete denoiser;
        delete limiter;
    }

protected:
    const char* getLabel() const override { return "cleanmusic"; }
    const char* getDescription() const override { return "Low-latency noise removal learned from a noise sample"; }
    const char* getMaker() const override { return "lanmower"; }
    const char* getLicense() const override { return "MIT"; }
    uint32_t getVersion() const override { return d_version(0, 1, 0); }
    int64_t getUniqueId() const override { return d_cconst('C', 'l', 'M', 'u'); }

    void initParameter(uint32_t index, Parameter& p) override
    {
        p.hints = kParameterIsAutomatable;
        switch (index)
        {
        case kBypass:
            p.initDesignation(kParameterDesignationBypass);
            break;
        case kReduction:
            set(p, "Reduction", "reduction", "dB", 18.0f, 0.0f, 30.0f);
            break;
        case kStrength:
            set(p, "Strength", "strength", "", 1.0f, 0.5f, 3.0f);
            break;
        case kLearn:
            p.hints |= kParameterIsBoolean | kParameterIsInteger;
            set(p, "Learn noise", "learn", "", 0.0f, 0.0f, 1.0f);
            break;
        case kMode:
            p.hints |= kParameterIsBoolean | kParameterIsInteger;
            set(p, "Studio quality (85 ms)", "studio", "", 0.0f, 0.0f, 1.0f);
            break;
        case kGain:
            set(p, "Gain", "gain", "dB", 0.0f, 0.0f, 24.0f);
            break;
        case kLimiter:
            p.hints |= kParameterIsBoolean | kParameterIsInteger;
            set(p, "Limiter (+1 ms)", "limiter", "", 0.0f, 0.0f, 1.0f);
            break;
        }
    }

    void initState(uint32_t, State& state) override
    {
        state.key = "noise";
        state.defaultValue = "";
    }

    String getState(const char*) const override
    {
        float noise[CM_BINS];
        cm_get_noise(denoiser, noise);
        static const char digits[] = "0123456789abcdef";
        std::string out;
        out.reserve(CM_BINS * 8);
        const unsigned char* bytes = reinterpret_cast<const unsigned char*>(noise);
        for (size_t i = 0; i < sizeof(noise); ++i)
        {
            out += digits[bytes[i] >> 4];
            out += digits[bytes[i] & 15];
        }
        return String(out.c_str());
    }

    void setState(const char* key, const char* value) override
    {
        float noise[CM_BINS];
        if (std::strcmp(key, "noise") != 0 || std::strlen(value) != sizeof(noise) * 2)
            return;
        unsigned char* bytes = reinterpret_cast<unsigned char*>(noise);
        for (size_t i = 0; i < sizeof(noise); ++i)
            bytes[i] = static_cast<unsigned char>(nibble(value[2 * i]) << 4 | nibble(value[2 * i + 1]));
        cm_set_noise(denoiser, noise);
    }

    float getParameterValue(uint32_t index) const override { return values[index]; }

    void setParameterValue(uint32_t index, float value) override { values[index] = value; }

    void activate() override
    {
        cm_reset(denoiser);
        apply();
    }

    void sampleRateChanged(double rate) override
    {
        float noise[CM_BINS];
        cm_get_noise(denoiser, noise);
        prepare(rate);
        cm_set_noise(denoiser, noise);
    }

    void run(const float** inputs, float** outputs, uint32_t frames) override
    {
        apply();
        float left[kChunk], right[kChunk];
        for (uint32_t done = 0; done < frames; done += kChunk)
        {
            const uint32_t n = frames - done < kChunk ? frames - done : kChunk;
            cm_process(denoiser, inputs[0] + done, inputs[1] + done, left, right, static_cast<int>(n));
            if (values[kBypass] > 0.5f)
            {
                std::memmove(outputs[0] + done, inputs[0] + done, n * sizeof(float));
                std::memmove(outputs[1] + done, inputs[1] + done, n * sizeof(float));
                continue;
            }
            if (values[kLimiter] > 0.5f || values[kGain] > 0.0f)
                cm_limit(limiter, left, right, static_cast<int>(n));
            std::memcpy(outputs[0] + done, left, n * sizeof(float));
            std::memcpy(outputs[1] + done, right, n * sizeof(float));
        }
    }

private:
    cm_denoiser* const denoiser;
    cm_limiter* const limiter;
    float values[kParameterCount];
    bool learning = false;
    uint32_t reported = 0xffffffffu;

    static void set(Parameter& p, const char* name, const char* symbol, const char* unit, float def, float min, float max)
    {
        p.name = name;
        p.symbol = symbol;
        p.unit = unit;
        p.ranges.def = def;
        p.ranges.min = min;
        p.ranges.max = max;
    }

    static int nibble(char c) { return c <= '9' ? c - '0' : c - 'a' + 10; }

    void prepare(double rate)
    {
        cm_init(denoiser, static_cast<float>(rate), CM_MODE_ZERO);
        cm_limiter_init(limiter, static_cast<float>(rate), kLookahead);
        learning = false;
        apply();
    }

    void apply()
    {
        cm_set_mode(denoiser, values[kMode] > 0.5f ? CM_MODE_EXACT : CM_MODE_ZERO);
        cm_set_reduction(denoiser, values[kReduction]);
        cm_set_strength(denoiser, values[kStrength]);
        cm_limiter_set(limiter, values[kGain], 0.84f, values[kLimiter] > 0.5f);
        const bool wanted = values[kLearn] > 0.5f;
        if (wanted && !learning)
            cm_learn_start(denoiser);
        if (!wanted && learning)
            cm_learn_stop(denoiser);
        learning = wanted;
        const uint32_t latency = static_cast<uint32_t>(cm_latency(denoiser) + cm_limiter_latency(limiter));
        if (latency != reported)
        {
            reported = latency;
            setLatency(latency);
        }
    }

    DISTRHO_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(CleanMusicPlugin)
};

Plugin* createPlugin() { return new CleanMusicPlugin(); }

END_NAMESPACE_DISTRHO
