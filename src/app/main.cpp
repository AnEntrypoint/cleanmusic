#ifdef _WIN32
#define NOMINMAX
#endif
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#include "miniaudio.h"

#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include <GLFW/glfw3.h>

#include "cm.h"

#include <csignal>

#ifdef __linux__
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#ifdef _WIN32
#include <direct.h>
#define MAKE_DIR(p) _mkdir(p)
#else
#include <sys/stat.h>
#define MAKE_DIR(p) mkdir(p, 0755)
#endif

static const int kChunk = 512;

struct Engine
{
    cm_denoiser denoiser;
    cm_limiter limiter;
    std::atomic<float> reduction{18.0f}, strength{1.0f}, gain{0.0f}, inPeak{0.0f}, outPeak{0.0f};
    std::atomic<bool> studio{false}, useLimiter{false}, bypass{false}, learn{false}, profileReady{false};
    bool learning = false, solving = false;
    float shared[CM_BINS] = {};
};

static void callback(ma_device* device, void* output, const void* input, ma_uint32 frames)
{
    Engine* e = static_cast<Engine*>(device->pUserData);
    float* out = static_cast<float*>(output);
    const float* in = static_cast<const float*>(input);

    cm_set_mode(&e->denoiser, e->studio ? CM_MODE_EXACT : CM_MODE_ZERO);
    cm_set_reduction(&e->denoiser, e->reduction);
    cm_set_strength(&e->denoiser, e->strength);
    cm_limiter_set(&e->limiter, e->gain, 0.84f, e->useLimiter);
    const bool wanted = e->learn;
    if (wanted && !e->learning)
        cm_learn_start(&e->denoiser);
    if (!wanted && e->learning)
    {
        cm_learn_stop(&e->denoiser);
        e->solving = true;
    }
    e->learning = wanted;

    float inPeak = 0.0f, outPeak = 0.0f;
    for (ma_uint32 done = 0; done < frames; done += kChunk)
    {
        const int n = static_cast<int>(frames - done < static_cast<ma_uint32>(kChunk) ? frames - done : kChunk);
        float l[kChunk], r[kChunk], ol[kChunk], orr[kChunk];
        for (int i = 0; i < n; ++i)
        {
            l[i] = in[2 * (done + i)];
            r[i] = in[2 * (done + i) + 1];
            inPeak = std::max(inPeak, std::max(std::fabs(l[i]), std::fabs(r[i])));
        }
        cm_process(&e->denoiser, l, r, ol, orr, n);
        if (e->bypass)
        {
            std::memcpy(ol, l, n * sizeof(float));
            std::memcpy(orr, r, n * sizeof(float));
        }
        else
            cm_limit(&e->limiter, ol, orr, n);
        for (int i = 0; i < n; ++i)
        {
            out[2 * (done + i)] = ol[i];
            out[2 * (done + i) + 1] = orr[i];
            outPeak = std::max(outPeak, std::max(std::fabs(ol[i]), std::fabs(orr[i])));
        }
    }
    e->inPeak = inPeak;
    e->outPeak = outPeak;
    if (e->solving && !cm_learn_busy(&e->denoiser))
    {
        e->solving = false;
        cm_get_noise(&e->denoiser, e->shared);
        e->profileReady = true;
    }
}

static std::string profilePath()
{
#ifdef _WIN32
    const char* base = std::getenv("APPDATA");
    std::string dir = std::string(base ? base : ".") + "/cleanmusic";
#elif defined(__APPLE__)
    const char* base = std::getenv("HOME");
    std::string dir = std::string(base ? base : ".") + "/Library/Application Support/cleanmusic";
#else
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    const char* home = std::getenv("HOME");
    std::string parent = xdg ? std::string(xdg) : std::string(home ? home : ".") + "/.config";
    MAKE_DIR(parent.c_str());
    std::string dir = parent + "/cleanmusic";
#endif
    MAKE_DIR(dir.c_str());
    return dir + "/noise.bin";
}

static bool saveProfile(const float* noise)
{
    FILE* f = std::fopen(profilePath().c_str(), "wb");
    if (!f)
        return false;
    const bool ok = std::fwrite(noise, sizeof(float), CM_BINS, f) == CM_BINS;
    std::fclose(f);
    return ok;
}

static bool loadProfile(cm_denoiser* d)
{
    FILE* f = std::fopen(profilePath().c_str(), "rb");
    if (!f)
        return false;
    float noise[CM_BINS];
    const bool ok = std::fread(noise, sizeof(float), CM_BINS, f) == CM_BINS;
    std::fclose(f);
    if (ok)
        cm_set_noise(d, noise);
    return ok;
}

#ifdef __linux__
static std::string shell(const char* command)
{
    std::string out;
    if (FILE* p = popen(command, "r"))
    {
        char buffer[128];
        while (std::fgets(buffer, sizeof buffer, p))
            out += buffer;
        pclose(p);
    }
    while (!out.empty() && (out.back() == '\n' || out.back() == ' '))
        out.pop_back();
    return out;
}

struct VirtualMic
{
    pid_t loopback = 0;
    std::string sink, source;

    bool active() const { return loopback > 0 || !sink.empty(); }

    bool create()
    {
        const pid_t parent = getpid();
        loopback = fork();
        if (loopback == 0)
        {
            prctl(PR_SET_PDEATHSIG, SIGTERM);
            if (getppid() != parent)
                _exit(1);
            execlp("pw-loopback", "pw-loopback",
                   "--capture-props=media.class=Audio/Sink node.name=cleanmusic_sink node.description=CleanMusicSink",
                   "--playback-props=media.class=Audio/Source node.name=cleanmusic_mic node.description=CleanMusicMic",
                   static_cast<char*>(nullptr));
            _exit(127);
        }
        usleep(400000);
        if (loopback > 0 && waitpid(loopback, nullptr, WNOHANG) == 0)
            return true;
        loopback = 0;
        sink = shell("pactl load-module module-null-sink sink_name=cleanmusic_sink sink_properties=device.description=CleanMusicSink");
        if (sink.empty())
            return false;
        source = shell("pactl load-module module-remap-source source_name=cleanmusic_mic master=cleanmusic_sink.monitor source_properties=device.description=CleanMusicMic");
        return !source.empty();
    }

    void destroy()
    {
        if (loopback > 0)
        {
            kill(loopback, SIGTERM);
            waitpid(loopback, nullptr, 0);
            loopback = 0;
        }
        for (std::string* id : {&source, &sink})
        {
            if (!id->empty())
                shell(("pactl unload-module " + *id).c_str());
            id->clear();
        }
    }
};
#endif

struct Devices
{
    std::vector<ma_device_info> capture, playback;
    void refresh(ma_context* context)
    {
        ma_device_info* p = nullptr;
        ma_device_info* c = nullptr;
        ma_uint32 pn = 0, cn = 0;
        if (ma_context_get_devices(context, &p, &pn, &c, &cn) != MA_SUCCESS)
            return;
        playback.assign(p, p + pn);
        capture.assign(c, c + cn);
    }
};

static int findVirtual(const std::vector<ma_device_info>& list)
{
    for (const char* want : {"CleanMusic", "BlackHole", "CABLE Input", "Virtual"})
        for (size_t i = 0; i < list.size(); ++i)
            if (std::strstr(list[i].name, want))
                return static_cast<int>(i);
    return -1;
}

static int findDefault(const std::vector<ma_device_info>& list)
{
    for (size_t i = 0; i < list.size(); ++i)
        if (list[i].isDefault && !std::strstr(list[i].name, "CleanMusic"))
            return static_cast<int>(i);
    for (size_t i = 0; i < list.size(); ++i)
        if (!std::strstr(list[i].name, "CleanMusic"))
            return static_cast<int>(i);
    return -1;
}

static bool combo(const char* label, const std::vector<ma_device_info>& list, int& index)
{
    bool changed = false;
    if (ImGui::BeginCombo(label, index >= 0 && index < static_cast<int>(list.size()) ? list[index].name : "choose a device"))
    {
        for (int i = 0; i < static_cast<int>(list.size()); ++i)
        {
            ImGui::PushID(i);
            if (ImGui::Selectable(list[i].name, i == index))
            {
                index = i;
                changed = true;
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    return changed;
}

static void meter(const char* label, float peak)
{
    const float db = 20.0f * std::log10(peak + 1e-6f);
    char text[32];
    std::snprintf(text, sizeof text, "%.0f dB", db);
    ImGui::ProgressBar(std::min(std::max((db + 60.0f) / 60.0f, 0.0f), 1.0f), ImVec2(-90.0f, 0.0f), text);
    ImGui::SameLine();
    ImGui::TextUnformatted(label);
}

static int findNamed(const std::vector<ma_device_info>& list, const char* part)
{
    for (size_t i = 0; i < list.size(); ++i)
        if (std::strstr(list[i].name, part))
            return static_cast<int>(i);
    return -1;
}

static std::atomic<bool> interrupted{false};

static void onInterrupt(int) { interrupted = true; }

struct Options
{
    bool headless = false, studio = false, virtualMic = false;
    const char* input = nullptr;
    const char* output = nullptr;
    double learnSeconds = 0.0, seconds = 0.0;
};

static int headless(const Options& options, Engine& engine)
{
    std::signal(SIGINT, onInterrupt);
    std::signal(SIGTERM, onInterrupt);
#ifdef __linux__
    VirtualMic mic;
    if (options.virtualMic && !mic.create())
    {
        std::fprintf(stderr, "could not create the virtual microphone\n");
        return 1;
    }
    ma_sleep(600);
#endif
    ma_context context;
    if (ma_context_init(nullptr, 0, nullptr, &context) != MA_SUCCESS)
        return 1;
    Devices devices;
    devices.refresh(&context);
    const int in = options.input ? findNamed(devices.capture, options.input) : findDefault(devices.capture);
    const int out = options.output ? findNamed(devices.playback, options.output) : findVirtual(devices.playback);
    int result = 1;
    ma_device device;
    ma_device_config config = ma_device_config_init(ma_device_type_duplex);
    if (in < 0 || out < 0)
    {
        std::fprintf(stderr, "device not found. inputs:\n");
        for (const auto& d : devices.capture)
            std::fprintf(stderr, "  %s\n", d.name);
        std::fprintf(stderr, "outputs:\n");
        for (const auto& d : devices.playback)
            std::fprintf(stderr, "  %s\n", d.name);
    }
    else
    {
        config.capture.pDeviceID = &devices.capture[in].id;
        config.capture.format = ma_format_f32;
        config.capture.channels = 2;
        config.playback.pDeviceID = &devices.playback[out].id;
        config.playback.format = ma_format_f32;
        config.playback.channels = 2;
        config.sampleRate = 48000;
        config.periodSizeInFrames = 128;
        config.performanceProfile = ma_performance_profile_low_latency;
        config.dataCallback = callback;
        config.pUserData = &engine;
        engine.studio = options.studio;
        if (ma_device_init(&context, &config, &device) == MA_SUCCESS && ma_device_start(&device) == MA_SUCCESS)
        {
            std::printf("running: %s -> %s\n", devices.capture[in].name, devices.playback[out].name);
            std::fflush(stdout);
            double elapsed = 0.0;
            engine.learn = options.learnSeconds > 0.0;
            while (!interrupted && (options.seconds <= 0.0 || elapsed < options.seconds))
            {
                ma_sleep(100);
                elapsed += 0.1;
                if (engine.learn && elapsed >= options.learnSeconds)
                    engine.learn = false;
                if (engine.profileReady.exchange(false))
                {
                    saveProfile(engine.shared);
                    std::printf("noise profile saved\n");
                    std::fflush(stdout);
                }
            }
            ma_device_uninit(&device);
            result = 0;
        }
        else
            std::fprintf(stderr, "could not open the devices\n");
    }
    ma_context_uninit(&context);
#ifdef __linux__
    mic.destroy();
#endif
    return result;
}

static void writeScreenshot(const char* path, int width, int height)
{
    std::vector<unsigned char> pixels(static_cast<size_t>(width) * height * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
    if (FILE* f = std::fopen(path, "wb"))
    {
        std::fprintf(f, "P6\n%d %d\n255\n", width, height);
        for (int y = height - 1; y >= 0; --y)
            std::fwrite(&pixels[static_cast<size_t>(y) * width * 3], 1, static_cast<size_t>(width) * 3, f);
        std::fclose(f);
    }
}

int main(int argc, char** argv)
{
    bool smoke = false;
    const char* screenshot = nullptr;
    Options options;
    for (int i = 1; i < argc; ++i)
    {
        const bool more = i + 1 < argc;
        if (!std::strcmp(argv[i], "--smoke"))
            smoke = true;
        else if (!std::strcmp(argv[i], "--screenshot") && more)
            screenshot = argv[++i];
        else if (!std::strcmp(argv[i], "--headless"))
            options.headless = true;
        else if (!std::strcmp(argv[i], "--studio"))
            options.studio = true;
        else if (!std::strcmp(argv[i], "--virtual-mic"))
            options.virtualMic = true;
        else if (!std::strcmp(argv[i], "--input") && more)
            options.input = argv[++i];
        else if (!std::strcmp(argv[i], "--output") && more)
            options.output = argv[++i];
        else if (!std::strcmp(argv[i], "--learn") && more)
            options.learnSeconds = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--seconds") && more)
            options.seconds = std::atof(argv[++i]);
    }

    static Engine engine;
    cm_init(&engine.denoiser, 48000.0f, CM_MODE_ZERO);
    cm_limiter_init(&engine.limiter, 48000.0f, 48);
    bool haveProfile = loadProfile(&engine.denoiser);

    if (options.headless)
        return headless(options, engine);

    ma_context context;
    ma_backend nullBackend = ma_backend_null;
    if (ma_context_init(smoke ? &nullBackend : nullptr, smoke ? 1 : 0, nullptr, &context) != MA_SUCCESS)
    {
        std::fprintf(stderr, "no audio system\n");
        return 1;
    }

    Devices devices;
    devices.refresh(&context);
    int captureIndex = findDefault(devices.capture);
    int playbackIndex = findVirtual(devices.playback);
    int period = 128;
    bool exclusive = false, running = false;
    std::string status = "Stopped";
    ma_device device;

    auto stop = [&] {
        if (running)
            ma_device_uninit(&device);
        running = false;
        status = "Stopped";
    };
    auto start = [&] {
        stop();
        if (captureIndex < 0 || playbackIndex < 0)
        {
            status = "Choose an input and an output";
            return;
        }
        ma_device_config config = ma_device_config_init(ma_device_type_duplex);
        config.capture.pDeviceID = &devices.capture[captureIndex].id;
        config.capture.format = ma_format_f32;
        config.capture.channels = 2;
        config.playback.pDeviceID = &devices.playback[playbackIndex].id;
        config.playback.format = ma_format_f32;
        config.playback.channels = 2;
        config.sampleRate = 48000;
        config.periodSizeInFrames = static_cast<ma_uint32>(period);
        config.performanceProfile = ma_performance_profile_low_latency;
        config.dataCallback = callback;
        config.pUserData = &engine;
        if (exclusive)
        {
            config.capture.shareMode = ma_share_mode_exclusive;
            config.playback.shareMode = ma_share_mode_exclusive;
        }
        if (ma_device_init(&context, &config, &device) != MA_SUCCESS)
        {
            status = exclusive ? "Exclusive mode refused, turn it off" : "Could not open the devices";
            return;
        }
        if (ma_device_start(&device) != MA_SUCCESS)
        {
            ma_device_uninit(&device);
            status = "Could not start the devices";
            return;
        }
        running = true;
        const double ms = 1000.0 * (device.capture.internalPeriodSizeInFrames + device.playback.internalPeriodSizeInFrames * device.playback.internalPeriods) / 48000.0;
        char text[96];
        std::snprintf(text, sizeof text, "Running, device buffering about %.1f ms", ms);
        status = text;
    };

    if (smoke)
    {
        playbackIndex = findDefault(devices.playback);
        start();
        ma_sleep(500);
        const bool ok = running;
        stop();
        ma_context_uninit(&context);
        std::printf("%s\n", ok ? "smoke ok" : "smoke failed");
        return ok ? 0 : 1;
    }

    if (!glfwInit())
        return 1;
#ifdef __APPLE__
    const char* glsl = "#version 150";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 2);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
#else
    const char* glsl = "#version 130";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
#endif
    GLFWwindow* window = glfwCreateWindow(640, 460, "CleanMusic", nullptr, nullptr);
    if (!window)
        return 1;
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init(glsl);

#ifdef __linux__
    VirtualMic mic;
#endif
    double learnUntil = 0.0;
    int frame = 0;

    while (!glfwWindowShouldClose(window))
    {
        glfwWaitEventsTimeout(0.03);
        if (engine.learn && glfwGetTime() >= learnUntil)
            engine.learn = false;
        if (engine.profileReady.exchange(false))
            haveProfile = saveProfile(engine.shared);

        int width, height;
        glfwGetFramebufferSize(window, &width, &height);
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
        ImGui::Begin("CleanMusic", nullptr, ImGuiWindowFlags_NoDecoration);
        ImGui::PushItemWidth(-140.0f);

        bool restart = combo("Input", devices.capture, captureIndex);
        restart |= combo("Output", devices.playback, playbackIndex);
        if (ImGui::Button("Rescan devices"))
        {
            stop();
            devices.refresh(&context);
            captureIndex = findDefault(devices.capture);
            playbackIndex = findVirtual(devices.playback);
        }
#ifdef __linux__
        ImGui::SameLine();
        if (!mic.active() && ImGui::Button("Create virtual mic"))
        {
            stop();
            if (mic.create())
            {
                ma_sleep(600);
                devices.refresh(&context);
                captureIndex = findDefault(devices.capture);
                playbackIndex = findVirtual(devices.playback);
                status = "Pick CleanMusicMic as the microphone in your other app, then Start";
            }
            else
                status = "Could not create it, is PipeWire or PulseAudio running?";
        }
#else
        ImGui::TextWrapped("For a virtual mic send the output to %s, then pick it as the microphone in your other app.",
#ifdef __APPLE__
            "the CleanMusic driver"
#else
            "VB-CABLE (CABLE Input)"
#endif
        );
#endif
        static const int periods[] = {32, 64, 128, 256, 512, 1024};
        if (ImGui::BeginCombo("Buffer (samples)", std::to_string(period).c_str()))
        {
            for (int p : periods)
                if (ImGui::Selectable(std::to_string(p).c_str(), p == period))
                {
                    period = p;
                    restart = running;
                }
            ImGui::EndCombo();
        }
#ifdef _WIN32
        restart |= ImGui::Checkbox("Exclusive mode (lowest latency)", &exclusive) && running;
#endif
        if (ImGui::Button(running ? "Stop" : "Start", ImVec2(120.0f, 0.0f)))
        {
            if (running)
                stop();
            else
                start();
        }
        else if (restart && running)
            start();
        ImGui::SameLine();
        ImGui::TextUnformatted(status.c_str());
        ImGui::Separator();

        if (engine.learn)
            ImGui::Text("Learning, stay silent: %.1f s", std::max(learnUntil - glfwGetTime(), 0.0));
        else if (ImGui::Button("Learn noise (3 s)") && running)
        {
            learnUntil = glfwGetTime() + 3.0;
            engine.learn = true;
        }
        ImGui::SameLine();
        ImGui::TextUnformatted(haveProfile ? "Noise profile saved" : "No noise profile yet: Start, stay silent, Learn");

        float reduction = engine.reduction, strength = engine.strength, gain = engine.gain;
        bool studio = engine.studio, limiter = engine.useLimiter, bypass = engine.bypass;
        if (ImGui::SliderFloat("Reduction", &reduction, 0.0f, 30.0f, "%.0f dB"))
            engine.reduction = reduction;
        if (ImGui::SliderFloat("Strength", &strength, 0.5f, 3.0f, "%.2f"))
            engine.strength = strength;
        if (ImGui::SliderFloat("Gain", &gain, 0.0f, 24.0f, "%.1f dB"))
            engine.gain = gain;
        if (ImGui::Checkbox("Limiter (+1 ms)", &limiter))
            engine.useLimiter = limiter;
        if (ImGui::Checkbox("Studio quality (+85 ms)", &studio))
            engine.studio = studio;
        if (ImGui::Checkbox("Bypass", &bypass))
            engine.bypass = bypass;
        meter("input", running ? engine.inPeak.load() : 0.0f);
        meter("output", running ? engine.outPeak.load() : 0.0f);

        ImGui::PopItemWidth();
        ImGui::End();
        ImGui::Render();
        glViewport(0, 0, width, height);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        if (screenshot && ++frame == 10)
        {
            writeScreenshot(screenshot, width, height);
            glfwSetWindowShouldClose(window, 1);
        }
        glfwSwapBuffers(window);
    }

    stop();
#ifdef __linux__
    mic.destroy();
#endif
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    ma_context_uninit(&context);
    return 0;
}
