#include "vis_canyon.h"
#include "vis_audio.h"
#include "vis/canyon.h"
#include "vis/earth.h"
#include "vis/firmware.h"
#include "vis/gl.h"
#include "vis/spectrum.h"

using namespace visgl;

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace {

struct State {
    bool tried = false;
    bool ready = false;
    bool earthTried = false;
    bool earthReady = false;
    bool earthPresetsScanned = false;
    bool glLoaded = false;
    bool audioActive = false;
    bool presetsScanned = false;
    Canyon canyon;
    Earth earth;
    std::vector<std::string> cachedPresets;
    std::vector<std::string> cachedEarthPresets;
    Ps3Feed feed;
    GLuint fbo = 0;
    GLuint tex = 0;
    int texW = 0;
    int texH = 0;
    double accum = 0.0;
    std::string wantedPreset;
    std::string wantedEarthPreset;
};

/* Intentionally leaked at process exit so GL calls don't hit an unloaded driver. */
State &S = *new State;

bool hasCanyonQrc(const fs::path &dir)
{
    std::error_code ec;
    return fs::is_regular_file(dir / "vsh" / "resource" / "qgl" / "canyon.qrc", ec);
}

std::optional<fs::path> locateDevFlash()
{
    std::vector<fs::path> candidates;
    auto push = [&](const char *raw) {
        if (!raw || !*raw)
            return;
        fs::path p = pathFromUtf8(raw);
        candidates.push_back(p);
        candidates.push_back(p / "dev_flash");
    };
    push(std::getenv("ZRN_XMB_DEV_FLASH"));
    push(std::getenv("PS3VIS_FIRMWARE"));
    if (const char *xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg)
        candidates.push_back(pathFromUtf8(xdg) / "zrn-xmb" / "dev_flash");
    if (const char *home = std::getenv("HOME"); home && *home) {
        fs::path h = pathFromUtf8(home);
        candidates.push_back(h / ".local" / "share" / "zrn-xmb" / "dev_flash");
        candidates.push_back(h / ".config" / "rpcs3" / "dev_flash");
        candidates.push_back(h / ".var" / "app" / "net.rpcs3.RPCS3" / "config" / "rpcs3" / "dev_flash");
    }
    candidates.push_back("/usr/share/zrn-xmb/dev_flash");

    for (const auto &c : candidates)
        if (hasCanyonQrc(c))
            return c;

    return findDevFlash({}, fs::current_path());
}

bool ensureTarget(int w, int h)
{
    if (S.tex && S.texW == w && S.texH == h)
        return true;
    if (!S.tex) {
        glGenTextures(1, &S.tex);
        glGenFramebuffers(1, &S.fbo);
    }
    glBindTexture(GL_TEXTURE_2D, S.tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindFramebuffer(GL_FRAMEBUFFER, S.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, S.tex, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        std::fprintf(stderr, "canyon: incomplete output framebuffer\n");
        return false;
    }
    S.texW = w;
    S.texH = h;
    return true;
}

void applyWantedPreset()
{
    if (S.wantedPreset.empty() || !S.ready)
        return;
    const auto &names = S.canyon.presets();
    for (int i = 0; i < int(names.size()); i++) {
        if (names[i] == S.wantedPreset) {
            S.canyon.setPreset(i, 1.5f);
            return;
        }
    }
}

void sampleColumns(float out[128])
{
    float left[Ps3Feed::kSamples] = {};
    float right[Ps3Feed::kSamples] = {};
    vis_audio_read(left, right, Ps3Feed::kSamples);
    float specL[Ps3Feed::kOut] = {};
    float specR[Ps3Feed::kOut] = {};
    S.feed.analyse(left, 3.0f, specL);
    S.feed.analyse(right, 3.0f, specR);
    Ps3Feed::toColumns(specL, specR, out);
}

} // namespace

bool vis_canyon_init(void)
{
    if (S.tried)
        return S.ready;
    S.tried = true;

    if (!S.glLoaded) {
        if (!gl::load()) {
            std::fprintf(stderr, "canyon: failed to load OpenGL 3.3+ functions\n");
            return false;
        }
        S.glLoaded = true;
    }

    auto devFlash = locateDevFlash();
    if (!devFlash) {
        std::fprintf(stderr,
                     "canyon: dev_flash with vsh/resource/qgl/canyon.qrc not found "
                     "(set ZRN_XMB_DEV_FLASH or install PS3 firmware in RPCS3)\n");
        return false;
    }

    std::string err;
    if (!S.canyon.init(*devFlash, err)) {
        std::fprintf(stderr, "canyon: init failed: %s\n", err.c_str());
        return false;
    }
    S.canyon.tweaks.spectrumMode = 1; // PS3 feed with smoothed bass
    S.ready = true;
    applyWantedPreset();
    std::fprintf(stderr, "canyon: ready (%zu presets from %s)\n",
                 S.canyon.presets().size(), utf8(*devFlash).c_str());
    return true;
}

bool vis_canyon_ready(void) { return S.ready; }
bool vis_canyon_failed(void) { return S.tried && !S.ready; }

void vis_canyon_audio_active(bool active)
{
    if (S.audioActive == active)
        return;
    S.audioActive = active;
    if (active)
        vis_audio_start();
    else
        vis_audio_stop();
}

void ensurePresetNames()
{
    if (S.ready || S.presetsScanned)
        return;
    S.presetsScanned = true;
    auto devFlash = locateDevFlash();
    if (!devFlash)
        return;
    QrcArchive qrc;
    if (!qrc.load(*devFlash / "vsh" / "resource" / "qgl" / "canyon.qrc"))
        return;
    std::set<std::string> names;
    for (const auto &f : qrc.list("override/")) {
        const auto slash = f.find('/', 9);
        if (slash != std::string::npos)
            names.insert(f.substr(9, slash - 9));
    }
    S.cachedPresets.assign(names.begin(), names.end());
}

int vis_canyon_preset_count(void)
{
    if (S.ready)
        return int(S.canyon.presets().size());
    ensurePresetNames();
    return int(S.cachedPresets.size());
}

const char *vis_canyon_preset_name(int index)
{
    if (S.ready) {
        if (index < 0 || index >= int(S.canyon.presets().size()))
            return NULL;
        return S.canyon.presets()[index].c_str();
    }
    ensurePresetNames();
    if (index < 0 || index >= int(S.cachedPresets.size()))
        return NULL;
    return S.cachedPresets[index].c_str();
}

int vis_canyon_preset_current(void)
{
    return S.ready ? S.canyon.preset() : -1;
}

void vis_canyon_set_preset(const char *name)
{
    if (!name || !*name)
        return;
    S.wantedPreset = name;
    applyWantedPreset();
}

unsigned vis_canyon_draw(int w, int h, double dt)
{
    if (!S.ready)
        return 0;
    if (!ensureTarget(w, h))
        return 0;

    vis_canyon_audio_active(true);

    // Canyon expects a fixed 60 Hz simulation step (feedback effects are tuned per frame).
    constexpr double step = 1.0 / 60.0;
    S.accum = std::min(S.accum + std::max(dt, 0.0), 0.1);
    float cols[128] = {};
    sampleColumns(cols);
    int steps = 0;
    while (S.accum >= step && steps < 4) {
        S.canyon.update(float(step), cols);
        S.accum -= step;
        steps++;
    }
    if (steps == 0)
        S.canyon.update(0.0f, cols);

    S.canyon.render(w, h);
    S.canyon.present(w, h, S.fbo, 0.0f);
    return S.tex;
}

/* ---- Earth (Gaia) visualizer ---- */

static void applyWantedEarthPreset()
{
    if (S.wantedEarthPreset.empty() || !S.earthReady)
        return;
    const auto &names = S.earth.presets();
    for (int i = 0; i < int(names.size()); i++) {
        if (names[i] == S.wantedEarthPreset) {
            S.earth.setPreset(i);
            return;
        }
    }
}

static void ensureEarthPresetNames()
{
    if (S.earthReady || S.earthPresetsScanned)
        return;
    S.earthPresetsScanned = true;
    auto devFlash = locateDevFlash();
    if (!devFlash)
        return;
    QrcArchive qrc;
    if (!qrc.load(*devFlash / "vsh" / "resource" / "qgl" / "earth.qrc"))
        return;
    const std::string suffix = "/earth/camera.path";
    std::set<std::string> names;
    for (const auto &file : qrc.list("earth/presets/")) {
        if (file.size() <= suffix.size() ||
            file.compare(file.size() - suffix.size(), suffix.size(), suffix) != 0)
            continue;
        const std::string dir = file.substr(0, file.size() - suffix.size());
        names.insert(dir.substr(dir.rfind('/') + 1));
    }
    S.cachedEarthPresets.assign(names.begin(), names.end());
}

bool vis_earth_init(void)
{
    if (S.earthTried)
        return S.earthReady;
    S.earthTried = true;

    if (!S.glLoaded) {
        if (!gl::load()) {
            std::fprintf(stderr, "earth: failed to load OpenGL 3.3+ functions\n");
            return false;
        }
        S.glLoaded = true;
    }

    auto devFlash = locateDevFlash();
    if (!devFlash) {
        std::fprintf(stderr, "earth: dev_flash with vsh/resource/qgl/earth.qrc not found\n");
        return false;
    }

    std::string err;
    if (!S.earth.init(*devFlash, err)) {
        std::fprintf(stderr, "earth: init failed: %s\n", err.c_str());
        return false;
    }
    S.earth.tweaks.music = 2; // strong bass reactivity
    S.earth.tweaks.realTime = 1; // real-time day/night rotation
    S.earth.tweaks.nextAfterFlight = true;
    S.earthReady = true;
    applyWantedEarthPreset();
    std::fprintf(stderr, "earth: ready (%zu views from %s)\n",
                 S.earth.presets().size(), utf8(*devFlash).c_str());
    return true;
}

bool vis_earth_ready(void) { return S.earthReady; }
bool vis_earth_failed(void) { return S.earthTried && !S.earthReady; }

int vis_earth_preset_count(void)
{
    if (S.earthReady)
        return int(S.earth.presets().size());
    ensureEarthPresetNames();
    return int(S.cachedEarthPresets.size());
}

const char *vis_earth_preset_name(int index)
{
    if (S.earthReady) {
        if (index < 0 || index >= int(S.earth.presets().size()))
            return NULL;
        return S.earth.presets()[index].c_str();
    }
    ensureEarthPresetNames();
    if (index < 0 || index >= int(S.cachedEarthPresets.size()))
        return NULL;
    return S.cachedEarthPresets[index].c_str();
}

void vis_earth_set_preset(const char *name)
{
    if (!name || !*name)
        return;
    S.wantedEarthPreset = name;
    applyWantedEarthPreset();
}

unsigned vis_earth_draw(int w, int h, double dt)
{
    if (!S.earthReady)
        return 0;
    if (!ensureTarget(w, h))
        return 0;

    vis_canyon_audio_active(true);

    float cols[128] = {};
    sampleColumns(cols);
    float level = 0.0f;
    for (int i = 0; i < 128; i++)
        level += cols[i];
    level = std::clamp(level / 64.0f, 0.0f, 1.0f);

    float clamped = float(std::clamp(dt, 0.0, 0.1));
    S.earth.update(clamped, level, cols);
    S.earth.render(w, h);
    S.earth.present(w, h, S.fbo, 0.0f);
    return S.tex;
}
