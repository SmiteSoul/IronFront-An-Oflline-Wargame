#ifndef ENGINE_RUNTIME_TOOLTIP_SYSTEM_HPP
#define ENGINE_RUNTIME_TOOLTIP_SYSTEM_HPP

#include <SDL.h>

#include <array>
#include <cstddef>
#include <cstdint>

#include "engine/economy/economy_types.hpp"
#include "engine/economy/world_market_types.hpp"
#include "engine/military/military_types.hpp"
#include "engine/province/province_types.hpp"
#include "engine/simulation/world_clock.hpp"
#include "engine/world/world_types.hpp"

namespace engine::economy {
class EconomySystem;
class WorldMarket;
}

namespace engine::province {
class ProvinceManager;
}

namespace engine::military {
class MilitarySystem;
}

namespace engine::ai {
class DiplomaticSystem;
class IntelligenceSystem;
}

namespace engine::victory {
class CoalitionVictorySystem;
}

namespace engine::runtime {

// Categoría visual de una tarjeta de tooltip (estilo Paradox: básico, desglose, concepto, acción).
enum class TooltipCardKind : std::uint8_t {
    Info = 0,       // Información general / contextual
    Breakdown = 1,  // Desglose numérico de cálculo (estilo Victoria 3)
    Concept = 2,    // Concepto vinculado / regla del motor (estilo EU V)
    Action = 3      // Vista previa de costes, efectos o bloqueo de una acción
};

// Estilo semántico de cada línea dentro de una tarjeta de tooltip.
enum class TooltipTone : std::uint8_t {
    Text = 0,
    Muted = 1,
    Good = 2,
    Bad = 3,
    Warn = 4,
    Cyan = 5,
    Brass = 6
};

enum class TooltipLineKind : std::uint8_t {
    Text = 0,       // Línea normal a la izquierda
    Pair = 1,       // Etiqueta izquierda + valor alineado a la derecha
    Wrap = 2,       // Párrafo ajustado automáticamente al ancho
    Section = 3,    // Cabecera compacta de sección
    Separator = 4   // Línea divisoria horizontal
};

struct TooltipLine {
    TooltipLineKind kind = TooltipLineKind::Text;
    TooltipTone label_tone = TooltipTone::Text;
    TooltipTone value_tone = TooltipTone::Text;
    char label[136] = {};
    char value[40] = {};
};

// Conceptos vinculados de IRON FRONT (explicaciones reales del motor en español).
enum class ConceptId : std::uint8_t {
    MoraleProvincial = 0,
    RevoltRisk = 1,
    IndustrialCapacity = 2,
    Dissent = 3,
    Supplies = 4,
    CriticalReserve = 5,
    Shortage = 6,
    Rationing = 7,
    Taxation = 8,
    Corruption = 9,
    FiscalCrisis = 10,
    NavalBlockade = 11,
    TradeEmbargo = 12,
    TradeEfficiency = 13,
    DiplomaticOpinion = 14,
    DiplomaticTrust = 15,
    BorderFriction = 16,
    ForcedMarch = 17,
    MoveDelay = 18,
    CombatPosture = 19,
    Fortress = 20,
    Railroad = 21,
    Harbor = 22,
    FogOfWar = 23,
    CounterIntel = 24,
    PowerIndex = 25,
    VictoryPoints = 26,
    StackingPenalty = 27,
    Count = 28
};

// Desglose dinámico invocable al abrir un enlace anidado desde otro tooltip.
enum class TooltipDrillKind : std::uint8_t {
    None = 0,
    Concept = 1,
    Resource = 2,            // a = nation_id, b = ResourceId
    ResourceConsumption = 3, // a = nation_id, b = ResourceId
    IndustrialCapacity = 4,  // a = nation_id
    FiscalBudget = 5,        // a = nation_id
    FiscalCrisis = 6,        // a = nation_id
    ProvinceMorale = 7,      // a = province_id
    ProvinceRevolt = 8,      // a = province_id
    ArmyStrength = 9,        // a = army_id
    ArmySupply = 10,         // a = army_id
    DiploOpinion = 11,       // a = player_nation, b = other_nation
    DiploTrust = 12,         // a = player_nation, b = other_nation
    DiploFriction = 13,      // a = player_nation, b = other_nation
    PowerIndex = 14,         // a = nation_id
    MarketEfficiency = 15,   // a = player_nation, b = partner_actor_id
    ResourceIncome = 16      // a = nation_id, b = ResourceId
};

struct TooltipLink {
    char label[28] = {};
    TooltipDrillKind kind = TooltipDrillKind::None;
    std::uint32_t a = 0;
    std::uint32_t b = 0;
};

constexpr std::size_t kMaxTooltipLines = 18U;
constexpr std::size_t kMaxTooltipLinks = 4U;
constexpr std::size_t kMaxTooltipDepth = 4U;

struct TooltipCard {
    TooltipCardKind kind = TooltipCardKind::Info;
    char title[64] = {};
    char subtitle[64] = {};
    std::array<TooltipLine, kMaxTooltipLines> lines = {};
    std::size_t line_count = 0;
    std::array<TooltipLink, kMaxTooltipLinks> links = {};
    std::size_t link_count = 0;

    void reset(TooltipCardKind k, const char* title_str, const char* sub_str = nullptr) noexcept;
    void add_text(const char* text, TooltipTone tone = TooltipTone::Text) noexcept;
    void add_wrap(const char* text, TooltipTone tone = TooltipTone::Muted) noexcept;
    void add_section(const char* text, TooltipTone tone = TooltipTone::Brass) noexcept;
    void add_separator() noexcept;
    void add_pair(
        const char* label,
        const char* value,
        TooltipTone val_tone = TooltipTone::Text,
        TooltipTone lbl_tone = TooltipTone::Muted) noexcept;
    void add_signed_pair(
        const char* label,
        std::int64_t value,
        const char* suffix = "",
        TooltipTone lbl_tone = TooltipTone::Muted) noexcept;
    void add_concept_link(const char* label, ConceptId concept_id) noexcept;
    void add_drill_link(
        const char* label,
        TooltipDrillKind drill_kind,
        std::uint32_t a,
        std::uint32_t b = 0) noexcept;
    bool empty() const noexcept { return title[0] == '\0'; }
};

struct TooltipDataContext {
    const economy::EconomySystem* economy = nullptr;
    const economy::WorldMarket* market = nullptr;
    const province::ProvinceManager* province = nullptr;
    const military::MilitarySystem* military = nullptr;
    const ai::DiplomaticSystem* diplomacy = nullptr;
    const ai::IntelligenceSystem* intel = nullptr;
    const victory::CoalitionVictorySystem* victory = nullptr;
    const world::WorldMap* world_map = nullptr;
    std::uint8_t player_nation = world::kNoNation;
    simulation::WorldTime world_time = 0;
    std::int32_t current_year = 1908;
};

const char* concept_title_es(ConceptId id) noexcept;
TooltipCard build_concept_card(ConceptId id) noexcept;

// Constructores de desglose con datos reales del motor C++ (Victoria 3 + enlaces CK3/EU V).
TooltipCard build_resource_card(
    const TooltipDataContext& ctx,
    std::uint8_t nation_id,
    economy::ResourceId res) noexcept;
TooltipCard build_resource_income_card(
    const TooltipDataContext& ctx,
    std::uint8_t nation_id,
    economy::ResourceId res) noexcept;
TooltipCard build_resource_consumption_card(
    const TooltipDataContext& ctx,
    std::uint8_t nation_id,
    economy::ResourceId res) noexcept;
TooltipCard build_ic_card(
    const TooltipDataContext& ctx,
    std::uint8_t nation_id) noexcept;
TooltipCard build_fiscal_budget_card(
    const TooltipDataContext& ctx,
    std::uint8_t nation_id) noexcept;
TooltipCard build_fiscal_crisis_card(
    const TooltipDataContext& ctx,
    std::uint8_t nation_id) noexcept;
TooltipCard build_province_morale_card(
    const TooltipDataContext& ctx,
    std::uint16_t province_id) noexcept;
TooltipCard build_province_revolt_card(
    const TooltipDataContext& ctx,
    std::uint16_t province_id) noexcept;
TooltipCard build_army_strength_card(
    const TooltipDataContext& ctx,
    std::uint32_t army_id) noexcept;
TooltipCard build_army_supply_card(
    const TooltipDataContext& ctx,
    std::uint32_t army_id) noexcept;
TooltipCard build_diplo_opinion_card(
    const TooltipDataContext& ctx,
    std::uint8_t from_nation,
    std::uint8_t to_nation) noexcept;
TooltipCard build_diplo_trust_card(
    const TooltipDataContext& ctx,
    std::uint8_t from_nation,
    std::uint8_t to_nation) noexcept;
TooltipCard build_diplo_friction_card(
    const TooltipDataContext& ctx,
    std::uint8_t from_nation,
    std::uint8_t to_nation) noexcept;
TooltipCard build_power_index_card(
    const TooltipDataContext& ctx,
    std::uint8_t nation_id) noexcept;
TooltipCard build_market_efficiency_card(
    const TooltipDataContext& ctx,
    std::uint8_t nation_id,
    std::uint16_t partner_actor_id) noexcept;

TooltipCard build_drill_card(
    const TooltipDataContext& ctx,
    const TooltipLink& link) noexcept;

// Formateador compacto español para valores enteros grandes (12.4k, -1.2M, etc.).
void format_int_es(std::int64_t val, char* buf, std::size_t buf_size, bool force_sign = false) noexcept;

// Gestor global de tooltips multinivel (hover vivo + pila bloqueada CK3 de hasta 4 niveles).
class TooltipManager {
public:
    void set_context(const TooltipDataContext& ctx) noexcept { ctx_ = ctx; }
    const TooltipDataContext& context() const noexcept { return ctx_; }

    void begin_frame(int base_ox, int base_oy) noexcept;

    // Establece el tooltip vivo de hover (coordenadas lógicas 0..960, 0..540).
    // Si varios elementos coinciden, gana el último (los modales tienen prioridad sobre el mapa).
    void set_hover(int anchor_lx, int anchor_ly, const TooltipCard& card) noexcept;

    // Helper para compatibilidad con tooltips simples de una o varias líneas.
    void set_hover_simple(
        int anchor_lx,
        int anchor_ly,
        const char* title,
        const char* line1 = nullptr,
        const char* line2 = nullptr,
        const char* line3 = nullptr,
        const char* line4 = nullptr,
        TooltipCardKind kind = TooltipCardKind::Info) noexcept;

    void set_hover_concept(int anchor_lx, int anchor_ly, ConceptId id) noexcept;

    void update(float dt_seconds, int mouse_lx, int mouse_ly) noexcept;

    // Fija el tooltip actual de hover como nivel 1 (tecla F2/TAB o permanencia del cursor).
    bool lock_current() noexcept;

    // Maneja clic izquierdo. Devuelve true SOLO si el clic cayó dentro de un tooltip bloqueado.
    // Si el clic fue fuera de todos los tooltips bloqueados, cierra la pila y devuelve false
    // para no interferir nunca con la selección de provincias, ejércitos o botones.
    bool try_click(int mouse_lx, int mouse_ly) noexcept;

    // Para tecla ESC: cierra el tooltip superior bloqueado antes de cerrar paneles.
    bool pop_or_clear() noexcept;

    void clear_all() noexcept;

    bool has_locked() const noexcept { return locked_count_ > 0; }
    bool point_in_locked(int lx, int ly) const noexcept;
    std::size_t locked_count() const noexcept { return locked_count_; }

    void render(SDL_Renderer* r) noexcept;

private:
    struct LayoutRect {
        int x = 0;
        int y = 0;
        int w = 0;
        int h = 0;
        bool contains(int px, int py) const noexcept {
            return px >= x && px < x + w && py >= y && py < y + h;
        }
    };

    struct LockedEntry {
        TooltipCard card;
        int anchor_x = 0;
        int anchor_y = 0;
        LayoutRect rect;
        LayoutRect close_rect;
        std::array<LayoutRect, kMaxTooltipLinks> link_rects = {};
        std::size_t link_rect_count = 0;
    };

    TooltipDataContext ctx_{};
    int base_ox_ = 0;
    int base_oy_ = 0;

    bool has_hover_ = false;
    int hover_anchor_x_ = 0;
    int hover_anchor_y_ = 0;
    TooltipCard hover_card_{};

    // Dwell auto-lock (CK3): al mantener el ratón quieto sobre un tooltip con enlaces.
    int last_mouse_x_ = -1;
    int last_mouse_y_ = -1;
    int dwell_origin_x_ = -1;
    int dwell_origin_y_ = -1;
    float dwell_seconds_ = 0.0f;
    char dwell_title_[64] = {};

    std::array<LockedEntry, kMaxTooltipDepth> locked_ = {};
    std::size_t locked_count_ = 0;

    static void measure_card(
        const TooltipCard& card,
        bool is_locked,
        int depth_1based,
        int& out_w,
        int& out_h,
        std::array<int, kMaxTooltipLines>& out_line_h,
        std::array<int, kMaxTooltipLinks>& out_link_w) noexcept;

    void place_rect(
        int anchor_x,
        int anchor_y,
        int w,
        int h,
        const LayoutRect* avoid_parent,
        LayoutRect& out_rect) const noexcept;

    void draw_card(
        SDL_Renderer* r,
        const TooltipCard& card,
        const LayoutRect& rc,
        bool is_locked,
        int depth_1based,
        float lock_progress,
        int mouse_lx,
        int mouse_ly,
        LayoutRect* out_close_rect,
        std::array<LayoutRect, kMaxTooltipLinks>* out_link_rects,
        std::size_t* out_link_count) const noexcept;
};

} // namespace engine::runtime

#endif // ENGINE_RUNTIME_TOOLTIP_SYSTEM_HPP
