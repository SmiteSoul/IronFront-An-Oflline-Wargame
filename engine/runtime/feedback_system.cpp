#include "engine/runtime/feedback_system.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#ifdef ENGINE_HAS_SDL2
#include <SDL.h>
#include "engine/runtime/hud_theme.hpp"
#endif

namespace engine::runtime {

namespace {

constexpr int kSampleRate = 22050;
constexpr float kTwoPi = 6.283185307179586f;

#ifdef ENGINE_HAS_SDL2
struct SynthTone {
    float freq_hz = 440.0f;
    float freq_end_hz = 440.0f;
    float start_s = 0.0f;
    float duration_s = 0.12f;
    float gain = 0.25f;
    int waveform = 0; // 0 = sine, 1 = triangle, 2 = soft square
};

struct ActiveVoice {
    std::array<SynthTone, 4> tones = {};
    std::size_t tone_count = 0U;
    std::size_t sample_pos = 0U;
    std::size_t total_samples = 0U;
    float master_gain = 1.0f;
    bool active = false;
};

struct AudioEngineState {
    std::array<ActiveVoice, 6> voices = {};
};

AudioEngineState g_audio_state{};

float eval_wave(int wf, float phase) noexcept {
    const float p = phase - std::floor(phase);
    if (wf == 1) {
        return (p < 0.5f) ? (4.0f * p - 1.0f) : (3.0f - 4.0f * p);
    }
    if (wf == 2) {
        const float s = std::sin(p * kTwoPi);
        return (s >= 0.0f) ? 0.55f : -0.55f;
    }
    return std::sin(p * kTwoPi);
}

void sdl_audio_callback(void* /*userdata*/, Uint8* stream, int len) noexcept {
    auto* out = reinterpret_cast<std::int16_t*>(stream);
    const std::size_t frames = static_cast<std::size_t>(len) / sizeof(std::int16_t);
    for (std::size_t i = 0U; i < frames; ++i) {
        float mix = 0.0f;
        for (auto& v : g_audio_state.voices) {
            if (!v.active) continue;
            const float t = static_cast<float>(v.sample_pos) / static_cast<float>(kSampleRate);
            for (std::size_t k = 0U; k < v.tone_count; ++k) {
                const auto& tn = v.tones[k];
                if (t < tn.start_s || t >= (tn.start_s + tn.duration_s)) continue;
                const float local_t = t - tn.start_s;
                const float u = (tn.duration_s > 0.0001f) ? (local_t / tn.duration_s) : 1.0f;
                const float freq = tn.freq_hz + (tn.freq_end_hz - tn.freq_hz) * u;
                const float atk = std::min(1.0f, local_t / 0.008f);
                const float rel = std::min(1.0f, (tn.duration_s - local_t) / std::max(0.020f, tn.duration_s * 0.45f));
                const float env = atk * rel;
                mix += eval_wave(tn.waveform, freq * local_t) * tn.gain * env * v.master_gain;
            }
            ++v.sample_pos;
            if (v.sample_pos >= v.total_samples) {
                v.active = false;
            }
        }
        mix = std::clamp(mix, -0.92f, 0.92f);
        out[i] = static_cast<std::int16_t>(std::lround(mix * 30000.0f));
    }
}

void build_recipe(AudioEventKind kind, ActiveVoice& v) noexcept {
    v = ActiveVoice{};
    auto add = [&](float f0, float f1, float st, float dur, float gain, int wf) {
        if (v.tone_count >= v.tones.size()) return;
        v.tones[v.tone_count++] = SynthTone{f0, f1, st, dur, gain, wf};
        const auto end_samp = static_cast<std::size_t>((st + dur) * static_cast<float>(kSampleRate)) + 16U;
        if (end_samp > v.total_samples) v.total_samples = end_samp;
    };

    switch (kind) {
        case AudioEventKind::Select:
            add(560.0f, 680.0f, 0.00f, 0.045f, 0.14f, 0);
            break;
        case AudioEventKind::Confirm:
            add(440.0f, 554.0f, 0.00f, 0.065f, 0.18f, 1);
            add(660.0f, 660.0f, 0.05f, 0.075f, 0.15f, 0);
            break;
        case AudioEventKind::Success:
            add(523.0f, 523.0f, 0.00f, 0.085f, 0.20f, 0);
            add(659.0f, 659.0f, 0.07f, 0.095f, 0.20f, 0);
            add(784.0f, 784.0f, 0.14f, 0.160f, 0.18f, 1);
            break;
        case AudioEventKind::Warning:
            add(392.0f, 349.0f, 0.00f, 0.110f, 0.20f, 1);
            add(392.0f, 349.0f, 0.13f, 0.130f, 0.18f, 1);
            break;
        case AudioEventKind::Error:
            add(195.0f, 165.0f, 0.00f, 0.100f, 0.26f, 2);
            add(160.0f, 130.0f, 0.11f, 0.140f, 0.24f, 2);
            break;
        case AudioEventKind::MilitaryOrderAccepted:
            add(145.0f, 110.0f, 0.00f, 0.095f, 0.28f, 1);
            add(330.0f, 392.0f, 0.03f, 0.090f, 0.15f, 0);
            break;
        case AudioEventKind::MilitaryOrderRejected:
            add(185.0f, 125.0f, 0.00f, 0.090f, 0.25f, 2);
            break;
        case AudioEventKind::ConstructionStarted:
            add(260.0f, 220.0f, 0.00f, 0.070f, 0.22f, 2);
            add(520.0f, 440.0f, 0.08f, 0.090f, 0.16f, 1);
            break;
        case AudioEventKind::ConstructionCompleted:
            add(587.0f, 587.0f, 0.00f, 0.110f, 0.18f, 0);
            add(784.0f, 784.0f, 0.09f, 0.130f, 0.18f, 0);
            add(1046.0f, 1046.0f, 0.18f, 0.220f, 0.15f, 0);
            break;
        case AudioEventKind::TradeAccepted:
            add(698.0f, 698.0f, 0.00f, 0.070f, 0.18f, 0);
            add(1046.0f, 1046.0f, 0.06f, 0.180f, 0.17f, 0);
            break;
        case AudioEventKind::TradeSuspended:
            add(349.0f, 261.0f, 0.00f, 0.140f, 0.20f, 1);
            add(246.0f, 196.0f, 0.14f, 0.180f, 0.20f, 1);
            break;
        case AudioEventKind::CriticalAlert:
            add(440.0f, 466.0f, 0.00f, 0.120f, 0.24f, 2);
            add(440.0f, 466.0f, 0.15f, 0.120f, 0.24f, 2);
            add(311.0f, 294.0f, 0.30f, 0.240f, 0.22f, 1);
            break;
        case AudioEventKind::TerritoryLost:
            add(293.0f, 261.0f, 0.00f, 0.220f, 0.24f, 1);
            add(220.0f, 174.0f, 0.16f, 0.300f, 0.26f, 0);
            break;
        case AudioEventKind::TerritoryConquered:
            add(392.0f, 392.0f, 0.00f, 0.100f, 0.20f, 1);
            add(523.0f, 523.0f, 0.09f, 0.120f, 0.20f, 1);
            add(659.0f, 659.0f, 0.18f, 0.260f, 0.22f, 0);
            break;
        case AudioEventKind::NewspaperEvent:
            add(720.0f, 480.0f, 0.00f, 0.055f, 0.16f, 1);
            add(520.0f, 620.0f, 0.06f, 0.085f, 0.14f, 0);
            break;
        case AudioEventKind::None:
        default:
            break;
    }
}

hud::Color tone_color(FeedbackTone t) noexcept {
    switch (t) {
        case FeedbackTone::Success:  return hud::kGood;
        case FeedbackTone::Warning:  return hud::kWarn;
        case FeedbackTone::Error:
        case FeedbackTone::Critical: return hud::kBad;
        case FeedbackTone::Info:     return hud::kCyan;
        case FeedbackTone::Neutral:
        default:                     return hud::kCream;
    }
}
#endif

} // namespace

void AudioSettings::clamp() noexcept {
    master_volume = std::clamp(master_volume, 0.0f, 1.0f);
    sfx_volume = std::clamp(sfx_volume, 0.0f, 1.0f);
    alerts_volume = std::clamp(alerts_volume, 0.0f, 1.0f);
}

float AudioSettings::effective_volume_for(AudioEventKind kind) const noexcept {
    if (!enabled || silent_mode || kind == AudioEventKind::None) return 0.0f;
    const float ch = FeedbackManager::audio_event_is_alert(kind) ? alerts_volume : sfx_volume;
    return std::clamp(master_volume * ch, 0.0f, 1.0f);
}

FeedbackManager::~FeedbackManager() {
    shutdown_audio();
}

int FeedbackManager::audio_event_priority(AudioEventKind kind) noexcept {
    switch (kind) {
        case AudioEventKind::CriticalAlert:         return 100;
        case AudioEventKind::TerritoryLost:         return 95;
        case AudioEventKind::TerritoryConquered:    return 85;
        case AudioEventKind::Error:                 return 80;
        case AudioEventKind::MilitaryOrderRejected: return 75;
        case AudioEventKind::TradeSuspended:        return 70;
        case AudioEventKind::Warning:               return 65;
        case AudioEventKind::ConstructionCompleted: return 60;
        case AudioEventKind::Success:               return 55;
        case AudioEventKind::NewspaperEvent:        return 52;
        case AudioEventKind::TradeAccepted:         return 50;
        case AudioEventKind::MilitaryOrderAccepted: return 45;
        case AudioEventKind::ConstructionStarted:   return 42;
        case AudioEventKind::Confirm:               return 25;
        case AudioEventKind::Select:                return 10;
        case AudioEventKind::None:
        default:                                    return 0;
    }
}

double FeedbackManager::audio_event_cooldown(AudioEventKind kind) noexcept {
    switch (kind) {
        case AudioEventKind::Select:                return 0.06;
        case AudioEventKind::Confirm:               return 0.08;
        case AudioEventKind::CriticalAlert:         return 0.90;
        case AudioEventKind::NewspaperEvent:        return 0.85;
        case AudioEventKind::TerritoryLost:
        case AudioEventKind::TerritoryConquered:    return 0.65;
        case AudioEventKind::Error:
        case AudioEventKind::MilitaryOrderRejected: return 0.22;
        case AudioEventKind::Warning:               return 0.35;
        default:                                    return 0.16;
    }
}

bool FeedbackManager::audio_event_is_alert(AudioEventKind kind) noexcept {
    switch (kind) {
        case AudioEventKind::CriticalAlert:
        case AudioEventKind::TerritoryLost:
        case AudioEventKind::TerritoryConquered:
        case AudioEventKind::Warning:
        case AudioEventKind::TradeSuspended:
        case AudioEventKind::NewspaperEvent:
        case AudioEventKind::ConstructionCompleted:
            return true;
        default:
            return false;
    }
}

void FeedbackManager::unlock_audio() noexcept {
#ifdef ENGINE_HAS_SDL2
    if (audio_open_) return;
    if ((SDL_WasInit(SDL_INIT_AUDIO) & SDL_INIT_AUDIO) == 0U) {
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
            return;
        }
    }
    SDL_AudioSpec want{};
    SDL_AudioSpec have{};
    want.freq = kSampleRate;
    want.format = AUDIO_S16LSB;
    want.channels = 1;
    want.samples = 1024;
    want.callback = sdl_audio_callback;
    const SDL_AudioDeviceID dev = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    if (dev != 0U) {
        audio_device_id_ = static_cast<std::uint32_t>(dev);
        audio_open_ = true;
        SDL_PauseAudioDevice(dev, 0);
    }
#else
    (void)kSampleRate;
    (void)kTwoPi;
#endif
}

void FeedbackManager::shutdown_audio() noexcept {
#ifdef ENGINE_HAS_SDL2
    if (audio_open_ && audio_device_id_ != 0U) {
        SDL_CloseAudioDevice(static_cast<SDL_AudioDeviceID>(audio_device_id_));
    }
#endif
    audio_open_ = false;
    audio_device_id_ = 0U;
}

void FeedbackManager::set_audio_settings(const AudioSettings& s) noexcept {
    audio_ = s;
    audio_.clamp();
}

void FeedbackManager::enqueue_synth_voice(AudioEventKind kind, float volume) noexcept {
#ifdef ENGINE_HAS_SDL2
    if (!audio_open_ || audio_device_id_ == 0U || volume <= 0.001f) return;
    const auto dev = static_cast<SDL_AudioDeviceID>(audio_device_id_);
    SDL_LockAudioDevice(dev);
    ActiveVoice* slot = nullptr;
    for (auto& v : g_audio_state.voices) {
        if (!v.active) {
            slot = &v;
            break;
        }
    }
    if (slot == nullptr) {
        slot = &g_audio_state.voices[0];
    }
    build_recipe(kind, *slot);
    slot->master_gain = volume;
    slot->sample_pos = 0U;
    slot->active = (slot->total_samples > 0U);
    SDL_UnlockAudioDevice(dev);
#else
    (void)kind;
    (void)volume;
#endif
}

bool FeedbackManager::play_sound(AudioEventKind kind) noexcept {
    if (kind == AudioEventKind::None) return false;
    const float vol = audio_.effective_volume_for(kind);
    if (vol <= 0.001f) {
        ++sounds_suppressed_;
        return false;
    }

    const auto idx = static_cast<std::size_t>(kind);
    if (idx >= kAudioEventKindCount) return false;

    const double cd = audio_event_cooldown(kind);
    if (last_played_time_[idx] >= 0.0 && (clock_s_ - last_played_time_[idx]) < cd) {
        ++sounds_suppressed_;
        return false;
    }

    const int prio = audio_event_priority(kind);
    if (clock_s_ < active_sound_until_s_ && prio < active_sound_priority_) {
        ++sounds_suppressed_;
        return false;
    }

    last_played_time_[idx] = clock_s_;
    active_sound_priority_ = prio;
    active_sound_until_s_ = clock_s_ + (prio >= 80 ? 0.24 : 0.12);
    last_sound_played_ = kind;
    ++sounds_played_;

    enqueue_synth_voice(kind, vol);
    return true;
}

std::uint32_t FeedbackManager::push(
    FeedbackLifecycle lifecycle,
    FeedbackTone tone,
    FeedbackCategory category,
    const std::string& title,
    const std::string& detail,
    AudioEventKind audio,
    const std::string& delta_text,
    const std::string& hint,
    std::uint16_t province_id,
    bool immediate_effect) {
    const std::uint32_t id = next_id_++;

    FeedbackHistoryEntry he;
    he.id = id;
    he.lifecycle = lifecycle;
    he.tone = tone;
    he.category = category;
    he.title = title;
    he.detail = detail;
    he.delta_text = delta_text;
    he.hint = hint;
    he.province_id = province_id;
    history_.push_back(std::move(he));
    if (history_.size() > kMaxHistoryEntries) {
        history_.erase(history_.begin());
    }

    FeedbackToast t;
    t.id = id;
    t.lifecycle = lifecycle;
    t.tone = tone;
    t.category = category;
    t.audio = audio;
    t.province_id = province_id;
    t.immediate_effect = immediate_effect;
    t.title = title;
    t.detail = detail;
    t.delta_text = delta_text;
    t.hint = hint;

    if (tone == FeedbackTone::Critical) {
        t.persistent = true;
        t.total_s = 10.0;
    } else if (tone == FeedbackTone::Error || lifecycle == FeedbackLifecycle::Rejected) {
        t.persistent = true;
        t.total_s = 7.5;
    } else if (tone == FeedbackTone::Warning) {
        t.persistent = false;
        t.total_s = 4.6;
    } else {
        t.persistent = false;
        t.total_s = 3.2;
    }
    t.remaining_s = t.total_s;

    toasts_.push_back(std::move(t));
    if (toasts_.size() > kMaxActiveToasts) {
        // Priorizar conservar el error/crítico más reciente.
        auto it = std::find_if(toasts_.begin(), toasts_.end(), [](const FeedbackToast& item) {
            return !item.persistent;
        });
        if (it != toasts_.end()) {
            toasts_.erase(it);
        } else {
            toasts_.erase(toasts_.begin());
        }
    }

    if (audio != AudioEventKind::None) {
        (void)play_sound(audio);
    }
    return id;
}

std::uint32_t FeedbackManager::push_rejection(
    FeedbackCategory category,
    const std::string& title,
    const std::string& cause,
    const std::string& remediation_hint,
    bool military,
    std::uint16_t province_id) {
    return push(
        FeedbackLifecycle::Rejected,
        FeedbackTone::Error,
        category,
        title,
        cause,
        military ? AudioEventKind::MilitaryOrderRejected : AudioEventKind::Error,
        "",
        remediation_hint,
        province_id,
        true);
}

std::uint32_t FeedbackManager::push_value_change(
    FeedbackCategory category,
    const std::string& label,
    const std::string& old_val,
    const std::string& new_val,
    bool immediate_effect,
    AudioEventKind audio) {
    const std::string delta = old_val + " -> " + new_val;
    const std::string detail = immediate_effect
        ? "Cambio aplicado de inmediato."
        : "Efecto reflejado en el próximo ciclo económico.";
    return push(
        FeedbackLifecycle::Executed,
        FeedbackTone::Success,
        category,
        label,
        detail,
        audio,
        delta,
        "",
        world::kNoProvince,
        immediate_effect);
}

void FeedbackManager::trigger_province_pulse(
    std::uint16_t province_id,
    FeedbackTone tone,
    double duration_s) {
    if (province_id == world::kNoProvince) return;
    ProvincePulse p;
    p.province_id = province_id;
    p.tone = tone;
    p.elapsed_s = 0.0;
    p.duration_s = std::max(0.4, duration_s);
    pulses_.push_back(p);
    if (pulses_.size() > 24U) {
        pulses_.erase(pulses_.begin());
    }
}

void FeedbackManager::push_value_flash(
    int screen_x,
    int screen_y,
    const std::string& text,
    FeedbackTone tone,
    double duration_s) {
    if (text.empty()) return;
    ValueDeltaFlash f;
    f.screen_x = screen_x;
    f.screen_y = screen_y;
    f.tone = tone;
    f.elapsed_s = 0.0;
    f.duration_s = std::max(0.5, duration_s);
    f.text = text;
    flashes_.push_back(std::move(f));
    if (flashes_.size() > 16U) {
        flashes_.erase(flashes_.begin());
    }
}

void FeedbackManager::update(double dt_seconds) noexcept {
    const double dt = std::max(0.0, std::min(dt_seconds, 0.25));
    clock_s_ += dt;

    for (auto& t : toasts_) {
        t.remaining_s -= dt;
    }
    toasts_.erase(
        std::remove_if(toasts_.begin(), toasts_.end(), [](const FeedbackToast& t) {
            return t.remaining_s <= 0.0;
        }),
        toasts_.end());

    for (auto& p : pulses_) {
        p.elapsed_s += dt;
    }
    pulses_.erase(
        std::remove_if(pulses_.begin(), pulses_.end(), [](const ProvincePulse& p) {
            return p.elapsed_s >= p.duration_s;
        }),
        pulses_.end());

    for (auto& f : flashes_) {
        f.elapsed_s += dt;
    }
    flashes_.erase(
        std::remove_if(flashes_.begin(), flashes_.end(), [](const ValueDeltaFlash& f) {
            return f.elapsed_s >= f.duration_s;
        }),
        flashes_.end());
}

bool FeedbackManager::dismiss_toast(std::uint32_t toast_id) noexcept {
    const auto it = std::find_if(toasts_.begin(), toasts_.end(), [toast_id](const FeedbackToast& t) {
        return t.id == toast_id;
    });
    if (it == toasts_.end()) return false;
    toasts_.erase(it);
    return true;
}

void FeedbackManager::clear_toasts() noexcept {
    toasts_.clear();
}

namespace {
constexpr int kAudioPanelX = 674;
constexpr int kAudioPanelY = 38;
constexpr int kAudioPanelW = 278;
constexpr int kAudioPanelH = 186;

constexpr int kHistPanelX = 564;
constexpr int kHistPanelY = 38;
constexpr int kHistPanelW = 388;
constexpr int kHistPanelH = 272;

constexpr int kToastX = 640;
constexpr int kToastW = 310;
constexpr int kToastBaseY = 472;
} // namespace

bool FeedbackManager::handle_panel_click(
    int lx,
    int ly,
    int /*ox*/,
    int /*oy*/,
    std::uint16_t* focus_province_out) noexcept {
    if (show_audio_panel) {
        if (lx < kAudioPanelX || lx >= kAudioPanelX + kAudioPanelW ||
            ly < kAudioPanelY || ly >= kAudioPanelY + kAudioPanelH) {
            show_audio_panel = false;
            return false;
        }
        // Cerrar X
        if (lx >= kAudioPanelX + kAudioPanelW - 24 && lx < kAudioPanelX + kAudioPanelW - 6 &&
            ly >= kAudioPanelY + 6 && ly < kAudioPanelY + 24) {
            show_audio_panel = false;
            return true;
        }
        // Toggle Audio Activado
        if (ly >= kAudioPanelY + 34 && ly < kAudioPanelY + 56 &&
            lx >= kAudioPanelX + 10 && lx < kAudioPanelX + 136) {
            audio_.enabled = !audio_.enabled;
            if (audio_.enabled) (void)play_sound(AudioEventKind::Confirm);
            return true;
        }
        // Toggle Modo Silencioso
        if (ly >= kAudioPanelY + 34 && ly < kAudioPanelY + 56 &&
            lx >= kAudioPanelX + 142 && lx < kAudioPanelX + kAudioPanelW - 10) {
            audio_.silent_mode = !audio_.silent_mode;
            if (!audio_.silent_mode && audio_.enabled) (void)play_sound(AudioEventKind::Select);
            return true;
        }
        // 3 barras de volumen (General, Efectos, Alertas)
        auto handle_bar = [&](int by, float& val, AudioEventKind preview) -> bool {
            const int bx = kAudioPanelX + 102;
            const int bw = 132;
            if (ly >= by && ly < by + 18) {
                if (lx >= bx - 22 && lx < bx - 2) {
                    val = std::clamp(val - 0.10f, 0.0f, 1.0f);
                    (void)play_sound(preview);
                    return true;
                }
                if (lx >= bx && lx < bx + bw) {
                    val = std::clamp(static_cast<float>(lx - bx) / static_cast<float>(bw), 0.0f, 1.0f);
                    (void)play_sound(preview);
                    return true;
                }
                if (lx >= bx + bw + 2 && lx < bx + bw + 22) {
                    val = std::clamp(val + 0.10f, 0.0f, 1.0f);
                    (void)play_sound(preview);
                    return true;
                }
            }
            return false;
        };
        if (handle_bar(kAudioPanelY + 74, audio_.master_volume, AudioEventKind::Confirm)) return true;
        if (handle_bar(kAudioPanelY + 104, audio_.sfx_volume, AudioEventKind::MilitaryOrderAccepted)) return true;
        if (handle_bar(kAudioPanelY + 134, audio_.alerts_volume, AudioEventKind::CriticalAlert)) return true;
        // Probar sonido
        if (ly >= kAudioPanelY + 158 && ly < kAudioPanelY + 178 &&
            lx >= kAudioPanelX + 10 && lx < kAudioPanelX + 136) {
            (void)play_sound(AudioEventKind::Success);
            return true;
        }
        if (ly >= kAudioPanelY + 158 && ly < kAudioPanelY + 178 &&
            lx >= kAudioPanelX + 142 && lx < kAudioPanelX + kAudioPanelW - 10) {
            (void)play_sound(AudioEventKind::CriticalAlert);
            return true;
        }
        return true;
    }

    if (show_history_panel) {
        if (lx < kHistPanelX || lx >= kHistPanelX + kHistPanelW ||
            ly < kHistPanelY || ly >= kHistPanelY + kHistPanelH) {
            show_history_panel = false;
            return false;
        }
        if (lx >= kHistPanelX + kHistPanelW - 24 && lx < kHistPanelX + kHistPanelW - 6 &&
            ly >= kHistPanelY + 6 && ly < kHistPanelY + 24) {
            show_history_panel = false;
            return true;
        }
        const int list_y = kHistPanelY + 32;
        const int row_h = 33;
        const int max_vis = 7;
        if (ly >= list_y && ly < list_y + max_vis * row_h) {
            const int row = (ly - list_y) / row_h;
            const std::size_t total = history_.size();
            if (static_cast<std::size_t>(row) < total) {
                const auto& he = history_[total - 1U - static_cast<std::size_t>(row)];
                if (focus_province_out != nullptr && he.province_id != world::kNoProvince) {
                    *focus_province_out = he.province_id;
                    show_history_panel = false;
                }
            }
        }
        return true;
    }

    return false;
}

bool FeedbackManager::handle_toast_click(
    int lx,
    int ly,
    int /*ox*/,
    int /*oy*/,
    std::uint16_t* focus_province_out) noexcept {
    if (toasts_.empty()) return false;
    int cy = kToastBaseY;
    for (std::size_t i = toasts_.size(); i > 0U; --i) {
        const auto& t = toasts_[i - 1U];
        const int h = (t.hint.empty() && t.detail.empty()) ? 28 : (t.hint.empty() ? 40 : 50);
        const int ty = cy - h;
        if (lx >= kToastX && lx < kToastX + kToastW && ly >= ty && ly < ty + h) {
            // Botón cerrar
            if (lx >= kToastX + kToastW - 20) {
                (void)dismiss_toast(t.id);
                return true;
            }
            if (focus_province_out != nullptr && t.province_id != world::kNoProvince) {
                *focus_province_out = t.province_id;
            }
            (void)dismiss_toast(t.id);
            return true;
        }
        cy = ty - 5;
        if (cy < 60) break;
    }
    return false;
}

void FeedbackManager::render_toasts(
    SDL_Renderer* renderer,
    int ox,
    int oy,
    int mouse_lx,
    int mouse_ly) const noexcept {
#ifdef ENGINE_HAS_SDL2
    if (renderer == nullptr || toasts_.empty()) return;
    int cy = kToastBaseY;
    for (std::size_t i = toasts_.size(); i > 0U; --i) {
        const auto& t = toasts_[i - 1U];
        const int h = (t.hint.empty() && t.detail.empty()) ? 28 : (t.hint.empty() ? 40 : 50);
        const int ty = cy - h;
        const int px = ox + kToastX;
        const int py = oy + ty;
        const bool hov = (mouse_lx >= kToastX && mouse_lx < kToastX + kToastW &&
                          mouse_ly >= ty && mouse_ly < ty + h);

        hud::Color accent = tone_color(t.tone);
        std::uint8_t alpha = 235U;
        if (!t.persistent && t.remaining_s < 0.7) {
            alpha = static_cast<std::uint8_t>(std::clamp(t.remaining_s / 0.7, 0.15, 1.0) * 235.0);
        }

        hud::fill_rc(renderer, px, py, kToastW, h, hud::Color{14, 20, 26, alpha});
        hud::draw_rc(renderer, px, py, kToastW, h, hov ? hud::kBrass : accent);
        hud::fill_rc(renderer, px, py, 4, h, accent);

        char hdr[140];
        if (!t.delta_text.empty()) {
            std::snprintf(hdr, sizeof(hdr), "[%s] %s  (%s)",
                          feedback_lifecycle_es(t.lifecycle), t.title.c_str(), t.delta_text.c_str());
        } else {
            std::snprintf(hdr, sizeof(hdr), "[%s] %s",
                          feedback_lifecycle_es(t.lifecycle), t.title.c_str());
        }
        hud::draw_text(renderer, px + 10, py + 5, hdr, accent, kToastW - 32);
        hud::draw_text(renderer, px + kToastW - 14, py + 5, "x", hud::kMuted, 12);

        if (!t.detail.empty()) {
            hud::draw_text(renderer, px + 10, py + 17, t.detail.c_str(), hud::kCream, kToastW - 18);
        }
        if (!t.hint.empty()) {
            std::string hline = "Sugerencia: " + t.hint;
            hud::draw_text(renderer, px + 10, py + 31, hline.c_str(), hud::kBrass, kToastW - 18);
        }

        // Barra sutil de tiempo restante para avisos temporales
        if (!t.persistent && t.total_s > 0.01) {
            const int bw = static_cast<int>(std::clamp(t.remaining_s / t.total_s, 0.0, 1.0) * static_cast<double>(kToastW - 4));
            hud::fill_rc(renderer, px + 4, py + h - 2, bw, 2, accent);
        }

        cy = ty - 5;
        if (cy < 60) break;
    }
#else
    (void)renderer; (void)ox; (void)oy; (void)mouse_lx; (void)mouse_ly;
#endif
}

void FeedbackManager::render_value_flashes(SDL_Renderer* renderer, int ox, int oy) const noexcept {
#ifdef ENGINE_HAS_SDL2
    if (renderer == nullptr || flashes_.empty()) return;
    for (const auto& f : flashes_) {
        const double u = std::clamp(f.elapsed_s / f.duration_s, 0.0, 1.0);
        const int fy = oy + f.screen_y - static_cast<int>(u * 18.0);
        const int fx = ox + f.screen_x;
        hud::fill_rc(renderer, fx - 2, fy - 2, 118, 12, hud::Color{10, 16, 22, 195});
        hud::draw_text(renderer, fx, fy, f.text.c_str(), tone_color(f.tone), 114);
    }
#else
    (void)renderer; (void)ox; (void)oy;
#endif
}

void FeedbackManager::render_audio_panel(
    SDL_Renderer* renderer,
    int ox,
    int oy,
    int mouse_lx,
    int mouse_ly) const noexcept {
#ifdef ENGINE_HAS_SDL2
    if (renderer == nullptr || !show_audio_panel) return;
    const int px = ox + kAudioPanelX;
    const int py = oy + kAudioPanelY;
    hud::fill_rc(renderer, px - 2, py - 2, kAudioPanelW + 4, kAudioPanelH + 4, hud::Color{6, 10, 14, 180});
    hud::draw_panel(renderer, px, py, kAudioPanelW, kAudioPanelH, true);
    hud::fill_rc(renderer, px + 1, py + 1, kAudioPanelW - 2, 24, hud::kBgDeep);
    hud::draw_text(renderer, px + 10, py + 8, "CONFIGURACIÓN DE AUDIO", hud::kBrass, 220);
    hud::draw_button_box(renderer, px + kAudioPanelW - 24, py + 5, 18, 17, "X", false,
                         (mouse_lx >= kAudioPanelX + kAudioPanelW - 24 && mouse_lx < kAudioPanelX + kAudioPanelW - 6 &&
                          mouse_ly >= kAudioPanelY + 5 && mouse_ly < kAudioPanelY + 22), hud::kMuted);

    hud::draw_button_box(renderer, px + 10, py + 34, 126, 22,
                         audio_.enabled ? "AUDIO: ACTIVO" : "AUDIO: APAGADO",
                         audio_.enabled, false, audio_.enabled ? hud::kGood : hud::kBad);
    hud::draw_button_box(renderer, px + 142, py + 34, 126, 22,
                         audio_.silent_mode ? "SILENCIO: SÍ" : "SILENCIO: NO",
                         audio_.silent_mode, false, audio_.silent_mode ? hud::kWarn : hud::kCream);

    auto draw_bar = [&](int by_rel, const char* label, float val, hud::Color fill_c) {
        const int by = py + by_rel;
        const int bx = px + 102;
        const int bw = 132;
        hud::draw_text(renderer, px + 10, by + 5, label, hud::kCream, 74);
        hud::draw_button_box(renderer, bx - 22, by, 18, 18, "-", false, false, hud::kCream);
        hud::fill_rc(renderer, bx, by + 2, bw, 14, hud::kBgDeep);
        hud::draw_rc(renderer, bx, by + 2, bw, 14, hud::kBorder);
        const int fw = static_cast<int>(std::clamp(val, 0.0f, 1.0f) * static_cast<float>(bw - 2));
        if (fw > 0) hud::fill_rc(renderer, bx + 1, by + 3, fw, 12, audio_.silent_mode || !audio_.enabled ? hud::kMuted : fill_c);
        char pct[16];
        std::snprintf(pct, sizeof(pct), "%d%%", static_cast<int>(std::lround(val * 100.0f)));
        hud::draw_text(renderer, bx + bw / 2 - 12, by + 5, pct, hud::kCream, 40);
        hud::draw_button_box(renderer, bx + bw + 4, by, 18, 18, "+", false, false, hud::kCream);
    };

    draw_bar(74,  "GENERAL", audio_.master_volume, hud::kBrass);
    draw_bar(104, "EFECTOS", audio_.sfx_volume,    hud::kCyan);
    draw_bar(134, "ALERTAS", audio_.alerts_volume, hud::kWarn);

    hud::draw_button_box(renderer, px + 10, py + 158, 126, 20, "PROBAR EFECTO", false, false, hud::kCyan);
    hud::draw_button_box(renderer, px + 142, py + 158, 126, 20, "PROBAR ALERTA", false, false, hud::kWarn);
#else
    (void)renderer; (void)ox; (void)oy; (void)mouse_lx; (void)mouse_ly;
#endif
}

void FeedbackManager::render_history_panel(
    SDL_Renderer* renderer,
    int ox,
    int oy,
    int mouse_lx,
    int mouse_ly) const noexcept {
#ifdef ENGINE_HAS_SDL2
    if (renderer == nullptr || !show_history_panel) return;
    const int px = ox + kHistPanelX;
    const int py = oy + kHistPanelY;
    hud::fill_rc(renderer, px - 2, py - 2, kHistPanelW + 4, kHistPanelH + 4, hud::Color{6, 10, 14, 180});
    hud::draw_panel(renderer, px, py, kHistPanelW, kHistPanelH, true);
    hud::fill_rc(renderer, px + 1, py + 1, kHistPanelW - 2, 24, hud::kBgDeep);
    char hdr[64];
    std::snprintf(hdr, sizeof(hdr), "HISTORIAL RECIENTE (%zu)", history_.size());
    hud::draw_text(renderer, px + 10, py + 8, hdr, hud::kBrass, 300);
    hud::draw_button_box(renderer, px + kHistPanelW - 24, py + 5, 18, 17, "X", false,
                         (mouse_lx >= kHistPanelX + kHistPanelW - 24 && mouse_lx < kHistPanelX + kHistPanelW - 6 &&
                          mouse_ly >= kHistPanelY + 5 && mouse_ly < kHistPanelY + 22), hud::kMuted);

    const int list_y = py + 32;
    const int row_h = 33;
    const int max_vis = 7;
    if (history_.empty()) {
        hud::draw_text(renderer, px + 14, list_y + 16, "Sin acciones registradas todavía.", hud::kMuted, kHistPanelW - 28);
        return;
    }
    for (int r = 0; r < max_vis; ++r) {
        if (static_cast<std::size_t>(r) >= history_.size()) break;
        const auto& he = history_[history_.size() - 1U - static_cast<std::size_t>(r)];
        const int ry = list_y + r * row_h;
        hud::Color c = tone_color(he.tone);
        hud::fill_rc(renderer, px + 6, ry, kHistPanelW - 12, row_h - 3, (r % 2 == 0) ? hud::kBgDeep : hud::kBgSub);
        hud::fill_rc(renderer, px + 6, ry, 3, row_h - 3, c);
        char line1[160];
        std::snprintf(line1, sizeof(line1), "%s | %s: %s",
                      feedback_category_short_es(he.category),
                      feedback_lifecycle_es(he.lifecycle),
                      he.title.c_str());
        hud::draw_text(renderer, px + 14, ry + 3, line1, c, kHistPanelW - 26);
        const char* line2 = !he.delta_text.empty() ? he.delta_text.c_str()
                          : (!he.detail.empty() ? he.detail.c_str() : he.hint.c_str());
        hud::draw_text(renderer, px + 14, ry + 16, line2, hud::kCream, kHistPanelW - 26);
    }
#else
    (void)renderer; (void)ox; (void)oy; (void)mouse_lx; (void)mouse_ly;
#endif
}

} // namespace engine::runtime
