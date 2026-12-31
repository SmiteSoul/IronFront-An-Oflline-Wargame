#ifndef ENGINE_RUNTIME_FEEDBACK_SYSTEM_HPP
#define ENGINE_RUNTIME_FEEDBACK_SYSTEM_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "engine/world/world_types.hpp"

struct SDL_Renderer;

namespace engine::runtime {

/// Estado verificable del ciclo de vida de una interacción o evento.
enum class FeedbackLifecycle : std::uint8_t {
    Requested = 0, // Solicitada por el usuario
    Accepted = 1,  // Aceptada y en cola / en curso
    Executed = 2,  // Aplicada de inmediato en el motor
    Completed = 3, // Proceso finalizado con éxito
    Rejected = 4,  // Rechazada por requisitos o validación (nunca finge éxito)
    Suspended = 5  // Suspendida o interrumpida
};

inline const char* feedback_lifecycle_es(FeedbackLifecycle lc) noexcept {
    switch (lc) {
        case FeedbackLifecycle::Requested: return "SOLICITADA";
        case FeedbackLifecycle::Accepted:  return "ACEPTADA";
        case FeedbackLifecycle::Executed:  return "EJECUTADA";
        case FeedbackLifecycle::Completed: return "COMPLETADA";
        case FeedbackLifecycle::Rejected:  return "RECHAZADA";
        case FeedbackLifecycle::Suspended: return "SUSPENDIDA";
        default:                           return "ESTADO";
    }
}

enum class FeedbackTone : std::uint8_t {
    Neutral = 0,
    Info = 1,
    Success = 2,
    Warning = 3,
    Error = 4,
    Critical = 5
};

enum class FeedbackCategory : std::uint8_t {
    UI = 0,
    Construction = 1,
    Economy = 2,
    Trade = 3,
    Military = 4,
    Diplomacy = 5,
    Alert = 6,
    Newspaper = 7,
    System = 8
};

inline const char* feedback_category_short_es(FeedbackCategory cat) noexcept {
    switch (cat) {
        case FeedbackCategory::UI:           return "UI";
        case FeedbackCategory::Construction: return "OBRA";
        case FeedbackCategory::Economy:      return "ECON";
        case FeedbackCategory::Trade:        return "COM";
        case FeedbackCategory::Military:     return "MIL";
        case FeedbackCategory::Diplomacy:    return "DIP";
        case FeedbackCategory::Alert:        return "ALR";
        case FeedbackCategory::Newspaper:    return "PRE";
        case FeedbackCategory::System:       return "SYS";
        default:                             return "GEN";
    }
}

/// Tipos diferenciados de señal sonora funcional (sintetizados de forma procedural).
enum class AudioEventKind : std::uint8_t {
    None = 0,
    Select = 1,
    Confirm = 2,
    Success = 3,
    Warning = 4,
    Error = 5,
    MilitaryOrderAccepted = 6,
    MilitaryOrderRejected = 7,
    ConstructionStarted = 8,
    ConstructionCompleted = 9,
    TradeAccepted = 10,
    TradeSuspended = 11,
    CriticalAlert = 12,
    TerritoryLost = 13,
    TerritoryConquered = 14,
    NewspaperEvent = 15
};

constexpr std::size_t kAudioEventKindCount = 16U;

/// Preferencias configurables de audio (separación efectos vs alertas y modo silencioso).
struct AudioSettings {
    bool enabled = true;
    bool silent_mode = false;
    float master_volume = 0.70f;  // 0..1
    float sfx_volume = 0.75f;     // 0..1
    float alerts_volume = 0.85f;  // 0..1

    float effective_volume_for(AudioEventKind kind) const noexcept;
    void clamp() noexcept;
};

struct FeedbackToast {
    std::uint32_t id = 0;
    FeedbackLifecycle lifecycle = FeedbackLifecycle::Executed;
    FeedbackTone tone = FeedbackTone::Info;
    FeedbackCategory category = FeedbackCategory::UI;
    AudioEventKind audio = AudioEventKind::None;
    std::uint16_t province_id = world::kNoProvince;
    bool persistent = false;      // Los errores críticos no se ocultan de inmediato
    bool immediate_effect = true; // true = inmediato, false = próximo ciclo económico
    double remaining_s = 3.5;
    double total_s = 3.5;
    std::string title;
    std::string detail;
    std::string delta_text;
    std::string hint;
};

struct FeedbackHistoryEntry {
    std::uint32_t id = 0;
    FeedbackLifecycle lifecycle = FeedbackLifecycle::Executed;
    FeedbackTone tone = FeedbackTone::Info;
    FeedbackCategory category = FeedbackCategory::UI;
    std::string title;
    std::string detail;
    std::string delta_text;
    std::string hint;
    std::uint16_t province_id = world::kNoProvince;
};

struct ProvincePulse {
    std::uint16_t province_id = world::kNoProvince;
    FeedbackTone tone = FeedbackTone::Success;
    double elapsed_s = 0.0;
    double duration_s = 1.6;
};

struct ValueDeltaFlash {
    int screen_x = 0;
    int screen_y = 0;
    FeedbackTone tone = FeedbackTone::Success;
    double elapsed_s = 0.0;
    double duration_s = 1.8;
    std::string text;
};

/// Gestor centralizado de feedback visual (toasts, historial, deltas, pulsos)
/// y feedback auditivo procedural (SDL2 audio con prioridad, enfriamiento y control de volumen).
class FeedbackManager {
public:
    FeedbackManager() = default;
    ~FeedbackManager();

    FeedbackManager(const FeedbackManager&) = delete;
    FeedbackManager& operator=(const FeedbackManager&) = delete;

    /// Inicializa audio SDL2 tras el primer gesto del usuario (cumple autoplay de navegadores).
    void unlock_audio() noexcept;
    void shutdown_audio() noexcept;
    bool is_audio_open() const noexcept { return audio_open_; }

    /// Emite notificación visual + entrada de historial + señal sonora opcional.
    std::uint32_t push(
        FeedbackLifecycle lifecycle,
        FeedbackTone tone,
        FeedbackCategory category,
        const std::string& title,
        const std::string& detail = "",
        AudioEventKind audio = AudioEventKind::None,
        const std::string& delta_text = "",
        const std::string& hint = "",
        std::uint16_t province_id = world::kNoProvince,
        bool immediate_effect = true);

    /// Atajo para rechazos/errores con causa concreta y recomendación accionable.
    std::uint32_t push_rejection(
        FeedbackCategory category,
        const std::string& title,
        const std::string& cause,
        const std::string& remediation_hint = "",
        bool military = false,
        std::uint16_t province_id = world::kNoProvince);

    /// Atajo para cambios de valor mostrando explícitamente `anterior -> nuevo`.
    std::uint32_t push_value_change(
        FeedbackCategory category,
        const std::string& label,
        const std::string& old_val,
        const std::string& new_val,
        bool immediate_effect,
        AudioEventKind audio = AudioEventKind::Confirm);

    /// Registra un pulso visual sobre una provincia en el mapa estratégico.
    void trigger_province_pulse(
        std::uint16_t province_id,
        FeedbackTone tone,
        double duration_s = 1.8);

    /// Muestra una pequeña variación numérica flotante (delta).
    void push_value_flash(
        int screen_x,
        int screen_y,
        const std::string& text,
        FeedbackTone tone,
        double duration_s = 1.6);

    /// Solicita reproducir un sonido con arbitraje de prioridad y enfriamiento anti-saturación.
    bool play_sound(AudioEventKind kind) noexcept;

    /// Avanza temporizadores de toasts, pulsos, deltas y enfriamientos de audio.
    void update(double dt_seconds) noexcept;

    bool dismiss_toast(std::uint32_t toast_id) noexcept;
    void clear_toasts() noexcept;

    // --- Consultas de estado ---
    const std::vector<FeedbackToast>& active_toasts() const noexcept { return toasts_; }
    const std::vector<FeedbackHistoryEntry>& history() const noexcept { return history_; }
    const std::vector<ProvincePulse>& province_pulses() const noexcept { return pulses_; }
    const std::vector<ValueDeltaFlash>& value_flashes() const noexcept { return flashes_; }

    AudioSettings& audio_settings() noexcept { return audio_; }
    const AudioSettings& audio_settings() const noexcept { return audio_; }
    void set_audio_settings(const AudioSettings& s) noexcept;

    std::uint64_t sounds_played() const noexcept { return sounds_played_; }
    std::uint64_t sounds_suppressed() const noexcept { return sounds_suppressed_; }
    AudioEventKind last_sound_played() const noexcept { return last_sound_played_; }

    // --- Estado de paneles de UI de Feedback ---
    bool show_audio_panel = false;
    bool show_history_panel = false;

    // --- Renderizado e interacción SDL2 (sin efecto en compilación sin SDL2) ---
    bool handle_panel_click(int lx, int ly, int ox, int oy, std::uint16_t* focus_province_out = nullptr) noexcept;
    bool handle_toast_click(int lx, int ly, int ox, int oy, std::uint16_t* focus_province_out = nullptr) noexcept;
    void render_toasts(SDL_Renderer* renderer, int ox, int oy, int mouse_lx, int mouse_ly) const noexcept;
    void render_value_flashes(SDL_Renderer* renderer, int ox, int oy) const noexcept;
    void render_audio_panel(SDL_Renderer* renderer, int ox, int oy, int mouse_lx, int mouse_ly) const noexcept;
    void render_history_panel(SDL_Renderer* renderer, int ox, int oy, int mouse_lx, int mouse_ly) const noexcept;

    static int audio_event_priority(AudioEventKind kind) noexcept;
    static double audio_event_cooldown(AudioEventKind kind) noexcept;
    static bool audio_event_is_alert(AudioEventKind kind) noexcept;

private:
    static constexpr std::size_t kMaxActiveToasts = 5U;
    static constexpr std::size_t kMaxHistoryEntries = 48U;

    void enqueue_synth_voice(AudioEventKind kind, float volume) noexcept;

    AudioSettings audio_ = {};
    bool audio_open_ = false;
    std::uint32_t audio_device_id_ = 0U;
    std::uint32_t next_id_ = 1U;
    double clock_s_ = 0.0;

    std::array<double, kAudioEventKindCount> last_played_time_ = {
        -1000.0, -1000.0, -1000.0, -1000.0, -1000.0, -1000.0, -1000.0, -1000.0,
        -1000.0, -1000.0, -1000.0, -1000.0, -1000.0, -1000.0, -1000.0, -1000.0
    };
    double active_sound_until_s_ = 0.0;
    int active_sound_priority_ = -1;
    std::uint64_t sounds_played_ = 0U;
    std::uint64_t sounds_suppressed_ = 0U;
    AudioEventKind last_sound_played_ = AudioEventKind::None;

    std::vector<FeedbackToast> toasts_;
    std::vector<FeedbackHistoryEntry> history_;
    std::vector<ProvincePulse> pulses_;
    std::vector<ValueDeltaFlash> flashes_;
};

} // namespace engine::runtime

#endif // ENGINE_RUNTIME_FEEDBACK_SYSTEM_HPP
