#ifndef ENGINE_PROVINCE_PROVINCE_TYPES_HPP
#define ENGINE_PROVINCE_PROVINCE_TYPES_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "engine/economy/economy_types.hpp"
#include "engine/military/military_types.hpp"
#include "engine/simulation/simulation_event.hpp"
#include "engine/simulation/world_clock.hpp"
#include "engine/world/world_types.hpp"

namespace engine::province {

/// Identificador único del subsistema provincial/urbano en SimulationScheduler.
constexpr std::uint16_t kProvinceSubsystemId = 250U;

/// Tipos de evento discretos del sistema provincial (rango CustomStart + 20..29).
constexpr simulation::EventType kProvinceMoraleCycleEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 20U);
constexpr simulation::EventType kProvinceBuildCompleteEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 21U);
constexpr simulation::EventType kProvinceMoraleHourlyEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 22U);

constexpr std::size_t kBuildingTypeCount = 7U;
constexpr std::size_t kMaxProvinceParcels = 8U;
constexpr std::size_t kMaxConstructionQueuePerProvince = 6U;
constexpr std::size_t kMoraleEventLogCapacity = 48U;

/// Provincias costeras en las que la construcción de Puerto (Harbor) está
/// INHABILITADA, aunque tengan muelle costero (parcela 6) y costa válida.
///
/// Estas provincias spawnean barcos en cuencas marítimas AISLADAS, sin ruta
/// naval (graph de NavalGraph) hacia las masas marítimas principales del
/// escenario (Báltico, Atlántico, Mediterráneo, Mar Negro, Canal de Suez).
/// Construir un puerto allí daría una apariencia falsa de capacidad naval:
/// los barcos queden atrapados en la cuenca cerrada. Por eso se bloquea la
/// obra desde la validación de ProvinceManager y de MilitarySystem.
///
/// Detalle del análisis (ver docs/navegacion_maritima.md, sección
/// "Provincias con puertos inhabilitados"):
///   - id 53  Moscovia central (auxiliar)           -> cuenca 6 (mar cerrado)
///   - id 72  Mesopotamia / Frontera árabe (auxiliar) -> cuenca 31
///   - id 143 Hiyaz septentrional (auxiliar)        -> cuenca 32
/// Todas las demás provincias costeras (94 de 97) accede a la cuenca
/// principal conectada (water_component = 1).
constexpr std::array<std::uint16_t, 3> kHarborDisabledProvinces = {
    53U,  // Moscovia central (auxiliar) - cuenca aislada 6 (mar cerrado)
    72U,  // Mesopotamia / Frontera árabe (auxiliar) - cuenca aislada 31
    143U, // Hiyaz septentrional (auxiliar) - cuenca aislada 32
};

/// true si la provincia tiene prohibida la construcción de Puerto.
/// Ubicada en el header para que ProvinceManager y MilitarySystem la usen
/// desde los puntos de validación (can_build_in_parcel y order_harbor_construction).
constexpr bool harbor_disabled_for_province(std::uint16_t province_id) noexcept {
    for (std::uint16_t pid : kHarborDisabledProvinces) {
        if (pid == province_id) return true;
    }
    return false;
}

/// true si la unidad es naval (requiere costa/puerto): Transport, Submarine,
/// Cruiser y Battleship. Se usa junto a harbor_disabled_for_province para
/// bloquear la producción/aparición de buques en provincias con cuenca aislada.
constexpr bool is_naval_unit_type(military::UnitType t) noexcept {
    switch (t) {
        case military::UnitType::Transport:
        case military::UnitType::Submarine:
        case military::UnitType::Cruiser:
        case military::UnitType::Battleship:
            return true;
        default:
            return false;
    }
}

/// Edificios e infraestructuras provinciales construibles (arquitectura ampliable basada en datos).
enum class BuildingType : std::uint8_t {
    RecruitingOffice = 0, // Oficina de reclutamiento
    Barracks = 1,         // Cuartel (Nv 1..2)
    Factory = 2,          // Fábrica industrial (Nv 1..4)
    Fortress = 3,         // Fortaleza poligonal (Nv 1..5)
    Railroad = 4,         // Ferrocarril (Nv 1, sincronizado con MilitarySystem::infra_)
    Harbor = 5,           // Puerto marítimo (Nv 1, solo costa, sincronizado con MilitarySystem::infra_)
    Aerodrome = 6         // Aeródromo (Nv 1, desbloqueado >= Día 8)
};

/// Estado operativo o de obra de un edificio en una parcela.
enum class BuildingState : std::uint8_t {
    Empty = 0,         // Parcela libre
    UnderConstruction, // Construcción inicial o mejora en curso
    Operational,       // Edificio operativo
    Damaged,           // Operativo pero dañado por combate/bombardeo (reparable)
    Repairing,         // Reparación en curso
    Disabled,          // Apagado manualmente (sin beneficios ni mantenimiento activo)
    Suspended,         // Suspendido temporalmente por escasez de mantenimiento
    Destroyed          // Destruido por combate/sabotaje (conserva registro hasta reconstruir/limpiar)
};

/// Tipos de orden en cola de construcción provincial.
enum class ConstructionOrderKind : std::uint8_t {
    BuildNew = 0,
    Upgrade = 1,
    Repair = 2
};

/// Categorías de incidentes y transiciones operativas persistentes sobre edificios.
enum class BuildingIncidentKind : std::uint8_t {
    BattleDamage = 0,
    Sabotage = 1,
    Destroyed = 2,
    Repaired = 3,
    Disabled = 4,
    Enabled = 5,
    Suspended = 6,
    Reactivated = 7,
    Rebuilt = 8
};

constexpr std::size_t kBuildingIncidentLogCapacity = 64U;

inline const char* building_name_es(BuildingType t) noexcept {
    switch (t) {
        case BuildingType::RecruitingOffice: return "Oficina de reclutamiento";
        case BuildingType::Barracks:         return "Cuartel";
        case BuildingType::Factory:          return "Fábrica";
        case BuildingType::Fortress:         return "Fortaleza";
        case BuildingType::Railroad:         return "Ferrocarril";
        case BuildingType::Harbor:           return "Puerto";
        case BuildingType::Aerodrome:        return "Aeródromo";
        default:                             return "Estructura";
    }
}

inline const char* building_short_es(BuildingType t) noexcept {
    switch (t) {
        case BuildingType::RecruitingOffice: return "OF.RECL";
        case BuildingType::Barracks:         return "CUARTEL";
        case BuildingType::Factory:          return "FÁBRICA";
        case BuildingType::Fortress:         return "FORTAL.";
        case BuildingType::Railroad:         return "FERROC.";
        case BuildingType::Harbor:           return "PUERTO";
        case BuildingType::Aerodrome:        return "AERÓDR.";
        default:                             return "EDIF.";
    }
}

inline const char* building_state_es(BuildingState s) noexcept {
    switch (s) {
        case BuildingState::Empty:             return "Libre";
        case BuildingState::UnderConstruction: return "En construcción";
        case BuildingState::Operational:       return "Operativo";
        case BuildingState::Damaged:           return "Dañado";
        case BuildingState::Repairing:         return "En reparación";
        case BuildingState::Disabled:          return "Apagado";
        case BuildingState::Suspended:         return "Suspendido";
        case BuildingState::Destroyed:         return "Destruido";
        default:                               return "Desconocido";
    }
}

inline const char* building_incident_es(BuildingIncidentKind k) noexcept {
    switch (k) {
        case BuildingIncidentKind::BattleDamage: return "Daño bélico";
        case BuildingIncidentKind::Sabotage:     return "Sabotaje";
        case BuildingIncidentKind::Destroyed:    return "Destruido";
        case BuildingIncidentKind::Repaired:     return "Reparado";
        case BuildingIncidentKind::Disabled:     return "Apagado";
        case BuildingIncidentKind::Enabled:      return "Encendido";
        case BuildingIncidentKind::Suspended:    return "Suspendido";
        case BuildingIncidentKind::Reactivated:  return "Reactivado";
        case BuildingIncidentKind::Rebuilt:      return "Reconstruido";
        default:                                 return "Evento";
    }
}

/// Posición fija isométrica de una parcela dentro de la ciudad provincial.
/// La parcela 0 está reservada al Centro Urbano / Ayuntamiento (no demolible).
struct ParcelLayoutPoint {
    std::uint8_t parcel_index = 0;
    std::int32_t gx = 0;          // Coordenada lógica en rejilla isométrica
    std::int32_t gy = 0;
    bool is_civic_core = false;   // Parcela 0: Ayuntamiento / Capital
    bool is_rail_corridor = false;// Parcela 5: exclusiva para Ferrocarril
    bool is_coastal_dock = false; // Parcela 6: exclusiva para Puerto (provincias costeras)
    const char* zone_label_es = "";
};

/// Especificación configurable de un edificio por tipo y nivel.
struct BuildingSpec {
    BuildingType type = BuildingType::RecruitingOffice;
    std::uint8_t max_level = 1;
    std::int32_t unlock_day = 1; // Día de campaña de desbloqueo (progresión Días 1–30)
    bool requires_coast = false;
    bool delegates_to_military_infra = false;
    std::int32_t min_morale_to_build = 0;

    // Coste de nivel 1 y multiplicador por niveles siguientes (+50% lineal: 100%, 150%, 200%...)
    std::array<std::int64_t, economy::kResourceCount> base_cost = {};
    std::array<std::int64_t, economy::kResourceCount> upkeep_per_level = {};
    std::int64_t base_build_seconds = 14400; // 4h base (mitad del valor anterior)

    // Efectos configurables por nivel
    std::int32_t infantry_speed_bonus_pct_per_level = 0; // Reducción (%) tiempo reclutamiento inf/cab
    std::int32_t heavy_speed_bonus_pct_per_level = 0;    // Reducción (%) tiempo artillería/mecánicos
    std::int32_t production_bonus_pct_per_level = 0;     // Bono de producción provincial (%)
    std::int32_t tax_bonus_pct_per_level = 0;            // Bono fiscal provincial (%)
    std::int32_t damage_reduction_pct_per_level = 0;     // Reducción de daño recibido en defensa (%)
    std::int32_t target_morale_bonus_per_level = 0;      // Bono a moral objetivo provincial
    std::int32_t flat_morale_on_complete = 0;            // Impulso inmediato de moral al terminar
    std::uint8_t concealment_min_level = 0;              // Nivel >= N oculta guarnición en reconocimiento
    const char* summary_es = "";
};

/// Instancia única de un edificio dentro de una parcela provincial.
struct ProvinceBuildingSlot {
    std::uint32_t unique_id = 0;          // Identificador estable (province_id * 16 + parcel_index + 1)
    std::uint16_t province_id = world::kNoProvince;
    std::uint8_t parcel_index = 0;        // 1..7 (0 reservado a Ayuntamiento)
    bool occupied = false;
    BuildingType type = BuildingType::RecruitingOffice;
    std::uint8_t level = 0;               // Nivel operativo consolidado (0 si aún construye Nv 1)
    std::uint8_t target_level = 0;        // Nivel objetivo mientras está en obra
    std::int32_t integrity_pct = 100;     // 0..100
    BuildingState state = BuildingState::Empty;

    // Gestión operativa y registro persistente de incidentes
    bool enabled = true;                  // false => apagado manualmente (0 beneficios, 0 mantenimiento)
    bool auto_suspended = false;          // true => suspendido temporalmente por falta de recursos
    std::uint16_t damage_events = 0;      // Acumulado de impactos bélicos
    std::uint16_t sabotage_events = 0;    // Acumulado de sabotajes exitosos
    std::uint16_t times_destroyed = 0;    // Veces destruido en esta parcela
    simulation::WorldTime last_incident_time = 0;
    char last_incident_reason[48] = {};

    simulation::WorldTime build_start_time = 0;
    simulation::WorldTime build_complete_time = 0;
    simulation::EventId active_event_id = simulation::kInvalidEventId;
    std::int64_t event_token = 0;
    std::array<std::int64_t, economy::kResourceCount> paid_cost = {};

    bool is_busy() const noexcept {
        return state == BuildingState::UnderConstruction || state == BuildingState::Repairing;
    }

    bool is_destroyed() const noexcept {
        return state == BuildingState::Destroyed;
    }

    /// Devuelve true si el edificio está realmente operativo (produce efectos y consume mantenimiento).
    bool is_active() const noexcept {
        return occupied && level > 0U && integrity_pct > 0 && enabled && !auto_suspended &&
               state != BuildingState::Empty && state != BuildingState::Disabled &&
               state != BuildingState::Suspended && state != BuildingState::Destroyed;
    }
};

/// Resumen real de mantenimiento activo frente a ahorro logrado por edificios apagados/suspendidos.
struct BuildingMaintenanceReport {
    std::array<std::int64_t, economy::kResourceCount> active_upkeep = {};
    std::array<std::int64_t, economy::kResourceCount> saved_upkeep = {};
    std::array<std::int64_t, economy::kResourceCount> potential_full_upkeep = {};
    std::int32_t active_count = 0;
    std::int32_t disabled_count = 0;
    std::int32_t suspended_count = 0;
    std::int32_t damaged_count = 0;
    std::int32_t destroyed_count = 0;
};

/// Registro persistente de un incidente o transición operativa en un edificio.
struct BuildingIncidentRecord {
    simulation::WorldTime world_time = 0;
    std::uint16_t province_id = world::kNoProvince;
    std::uint8_t parcel_index = 0;
    BuildingType building_type = BuildingType::RecruitingOffice;
    BuildingIncidentKind kind = BuildingIncidentKind::BattleDamage;
    std::int32_t integrity_after_pct = 100;
    char reason[48] = {};
};

/// Trabajo pendiente en la cola de construcción provincial (FIFO tras la obra activa).
struct QueuedConstruction {
    std::uint32_t queue_id = 0;
    std::uint16_t province_id = world::kNoProvince;
    std::uint8_t parcel_index = 0;
    BuildingType type = BuildingType::RecruitingOffice;
    ConstructionOrderKind kind = ConstructionOrderKind::BuildNew;
    std::uint8_t target_level = 1;
    std::int64_t duration_seconds = 0;
    std::array<std::int64_t, economy::kResourceCount> paid_cost = {};
};

/// Desglose transparente de los factores que determinan la moral provincial objetivo (0..100).
struct MoraleBreakdown {
    std::int32_t base_core_or_occupied = 85;
    std::int32_t capital_distance_penalty = 0;  // Negativo según saltos hasta capital (mitigado por ferrocarril)
    std::int32_t food_shortage_penalty = 0;     // Negativo si la nación sufre escasez alimentaria
    std::int32_t energy_money_penalty = 0;      // Negativo si hay escasez de carbón/petróleo/dinero
    std::int32_t war_weariness_penalty = 0;     // Negativo por guerras activas
    std::int32_t occupation_shock_penalty = 0;  // Negativo reciente tras captura o capital caída
    std::int32_t garrison_effect = 0;           // +Estabilización en baja moral o -resistencia hostil
    std::int32_t building_bonus = 0;            // Fortaleza / Ferrocarril / Puerto
    std::int32_t neighbor_pull = 0;             // Influencia positiva/negativa de provincias vecinas
    std::int32_t clamped_target = 85;
};

/// Reglas tecnológicas y cronológicas para producción militar en cada provincia.
struct UnitTechRequirement {
    military::UnitType type = military::UnitType::Infantry;
    std::uint8_t min_factory_level = 0;
    bool requires_recruiting_or_barracks = false;
    bool requires_harbor = false;
    bool requires_aerodrome = false;
    bool requires_railroad = false;
    std::int32_t min_day = 1;
    const char* requirement_label_es = "Sin requisitos";
};

/// Estado territorial completo de una provincia (moral, capital, parcelas y cola de obra).
struct ProvinceState {
    std::uint16_t province_id = world::kNoProvince;
    std::uint8_t core_nation_id = world::kNoNation; // Nación de origen histórico
    bool is_capital = false;
    std::int32_t capital_distance_hops = 0; // -1 = incomunicada sin ruta terrestre ni costera
    bool capital_link_by_rail = false;

    std::int32_t morale = 85;               // 0..100 actual
    std::int32_t target_morale = 85;        // 0..100 hacia el que converge por ciclo diario
    std::int32_t morale_delta = 0;          // Cambio neto en el último ciclo
    std::int32_t low_morale_days = 0;       // Días seguidos por debajo del umbral de revuelta
    std::int32_t recent_occupation_days = 0;// Días restantes de conmoción post-conquista
    std::int32_t revolt_risk_pct = 0;       // 0..100 riesgo calculado
    MoraleBreakdown morale_factors = {};

    std::array<ProvinceBuildingSlot, kMaxProvinceParcels> slots = {};
    std::vector<QueuedConstruction> construction_queue;
};

/// Registro reciente de sucesos provinciales (obras terminadas, revueltas, cambio de capital).
struct ProvinceEventRecord {
    simulation::WorldTime world_time = 0;
    std::uint16_t province_id = world::kNoProvince;
    std::uint8_t nation_id = world::kNoNation;
    bool is_warning = false;
    char text[96] = {};
};

/// Parámetros configurables globales del módulo provincial.
struct ProvinceConfig {
    std::int64_t morale_cycle_seconds = simulation::kSecondsPerDay;
    std::int32_t initial_core_morale = 85;
    std::int32_t initial_occupied_morale = 66; // Shock de ocupación reducido ~50% (brecha a 80: 28 -> 14)
    std::int32_t revolt_morale_threshold = 33; // <33% abre riesgo de revuelta (estilo Supremacy 1914)
    std::int32_t revolt_min_consecutive_days = 2;
    std::int32_t capital_distance_penalty_per_hop = 4; // -4 moral por salto terrestre/naval
    std::int32_t capital_distance_max_penalty = 28;
    std::int32_t disconnected_capital_penalty = 24; // Rodeo total sin ruta a capital sigue castigando con fuerza
    std::int32_t railroad_distance_mitigation_pct = 50; // Ferrocarril reduce a la mitad la distancia efectiva
    std::int32_t capital_fall_morale_shock = 9; // Reducido 50% para frenar bola de nieve en conquistas en cadena
    std::int32_t capital_fall_stock_plunder_pct = 30;
    std::int32_t max_morale_step_per_day = 30; // Recuperación provincial en 2-3 días en vez de 4-6
    bool enable_hourly_morale = true;
    std::int64_t hourly_morale_interval_seconds = simulation::kSecondsPerHour;
    std::int32_t cancel_refund_pct = 75;
    std::int32_t demolish_refund_pct = 40;
    std::int32_t demolish_min_morale = 25;
    std::int32_t repair_cost_scale_pct = 25; // Coste de reparar al 100% = 25% del precio base
    bool enforce_unit_chronology_and_buildings = true;
    bool auto_suspend_on_shortage = true;
    bool auto_reactivate_when_affordable = true;
};

/// Diagnóstico de integridad y estado agregado del subsistema provincial.
struct ProvinceDiagnostics {
    std::uint64_t morale_cycles_processed = 0;
    std::uint64_t buildings_completed = 0;
    std::uint64_t buildings_cancelled = 0;
    std::uint64_t buildings_repaired = 0;
    std::uint64_t buildings_demolished = 0;
    std::uint64_t buildings_disabled = 0;
    std::uint64_t buildings_suspended = 0;
    std::uint64_t buildings_reactivated = 0;
    std::uint64_t buildings_destroyed = 0;
    std::uint64_t buildings_sabotaged = 0;
    std::uint64_t revolts_triggered = 0;
    std::uint64_t capitals_moved = 0;
    std::uint64_t battle_damages_applied = 0;
    simulation::EventId next_morale_event_id = simulation::kInvalidEventId;
    simulation::WorldTime next_morale_time = 0;
};

inline const std::array<ParcelLayoutPoint, kMaxProvinceParcels>& default_parcel_layout() noexcept {
    static constexpr std::array<ParcelLayoutPoint, kMaxProvinceParcels> kLayout = {{
        {0, 2, 2, true,  false, false, "Centro cívico / Ayuntamiento"},
        {1, 1, 1, false, false, false, "Sector norte (reclutamiento / defensa)"},
        {2, 3, 1, false, false, false, "Sector noreste (acuartelamiento)"},
        {3, 1, 3, false, false, false, "Distrito industrial oeste"},
        {4, 3, 3, false, false, false, "Zona defensiva / militar"},
        {5, 0, 2, false, true,  false, "Corredor ferroviario"},
        {6, 4, 2, false, false, true,  "Muelle portuario (solo costa)"},
        {7, 2, 0, false, false, false, "Explanada exterior / aeródromo"}
    }};
    return kLayout;
}

inline const BuildingSpec& building_spec(BuildingType t) noexcept {
    static constexpr std::array<BuildingSpec, kBuildingTypeCount> kSpecs = {{
        // 0: Oficina de reclutamiento
        {
            BuildingType::RecruitingOffice,
            1,
            1,
            false,
            false,
            0,
            {10, 0, 20, 10, 0, 0, 0, 75},
            {0, 0, 0, 0, 0, 0, 0, 2},
            30, // 30 s (mitad del tiempo canónico)
            0, 0, 0, 5, 0, 2, 0, 0,
            "Habilita el reclutamiento base de infantería (32 h simple / 16 h doble; moral escalada)."
        },
        // 1: Cuartel (Nv 1..2)
        {
            BuildingType::Barracks,
            2,
            1,
            false,
            false,
            0,
            {14, 4, 28, 16, 0, 0, 0, 110},
            {2, 0, 0, 0, 0, 0, 0, 1}, // Mantenimiento reducido en Grano + Dinero
            43200, // 12 h / 0.5 d por nivel (mitad del canónico)
            50, 0, 0, 0, 0, 1, 0, 0,
            "Acelera el reclutamiento de infantería y caballería (+50 % Nv 1 / +150 % Nv 2); consume 2 Grano."
        },
        // 2: Fábrica (Nv 1..4)
        {
            BuildingType::Factory,
            4,
            1,
            false,
            false,
            0,
            {0, 0, 22, 34, 18, 0, 6, 160},
            {0, 0, 0, 0, 0, 0, 0, 0}, // Sin coste de mantenimiento por nivel (Supremacy 1914)
            86400, // 24 h / 1 d por nivel (mitad del canónico)
            0, 20, 16, 8, 0, 2, 0, 0,
            "Sin mantenimiento. Aumenta prod. (+20 %/nv), desbloquea artillería, blindados, buques y acelera hasta 4x."
        },
        // 3: Fortaleza (Nv 1..5)
        {
            BuildingType::Fortress,
            5,
            1,
            false,
            false,
            0,
            {0, 0, 14, 28, 0, 0, 0, 130},
            {0, 0, 0, 0, 0, 0, 0, 3},
            43200, // 12 h / 0.5 d por nivel (mitad del canónico)
            0, 0, 0, 0, 67, 4, 3, 2,
            "Reduce daño en combate (67/80/86/89/91 % según nv), eleva moral y oculta guarnición (Nv 2+)."
        },
        // 4: Ferrocarril (Nv 1, sincronizado con MilitarySystem)
        {
            BuildingType::Railroad,
            1,
            2,
            false,
            true,
            0,
            {0, 0, 18, 24, 16, 0, 0, 120},
            {0, 0, 0, 0, 0, 0, 0, 0}, // Upkeep ya lo aplica MilitarySystem::nation_upkeep
            129600, // 36 h / 1.5 d (mitad del canónico)
            0, 0, 33, 0, 0, 4, 2, 0,
            "Tránsito ferroviario (250 % vel., mitiga terreno), +33 % prod. y menos lejanía (2 Carbón/día)."
        },
        // 5: Puerto (Nv 1, costa, sincronizado con MilitarySystem)
        {
            BuildingType::Harbor,
            1,
            2,
            true,
            true,
            0,
            {0, 0, 24, 16, 6, 0, 0, 100},
            {0, 0, 0, 0, 0, 0, 0, 2},
            129600, // 36 h / 1.5 d (mitad del canónico)
            0, 0, 0, 20, 0, 4, 2, 0,
            "Obligatorio para buques; -50 % tiempos anfibios, +20 % salida portuaria y +20 % fiscal."
        },
        // 6: Aeródromo (Nv 1, desbloqueado >= Día 8)
        {
            BuildingType::Aerodrome,
            1,
            8,
            false,
            false,
            0,
            {0, 0, 26, 20, 8, 12, 4, 180},
            {0, 0, 0, 0, 0, 2, 1, 5}, // Petróleo + Gas + Dinero
            43200, // 12 h (mitad del canónico)
            0, 0, 0, 0, 0, 1, 0, 0,
            "Desbloqueado desde el Día 8. Requisito para cazas (Día 10+) y bombarderos (Día 16+)."
        }
    }};
    const std::size_t idx = static_cast<std::size_t>(t);
    return (idx < kBuildingTypeCount) ? kSpecs[idx] : kSpecs[0];
}

inline const UnitTechRequirement& unit_tech_requirement(military::UnitType t) noexcept {
    static constexpr std::array<UnitTechRequirement, military::kUnitTypeCount> kReqs = {{
        {military::UnitType::Infantry,   0, false, false, false, false, 1,  "Disponible desde Día 1 (Oficina acelera)"},
        {military::UnitType::Cavalry,    0, false, false, false, false, 1,  "Disponible desde Día 1 (Cuartel acelera)"},
        {military::UnitType::Artillery,  1, false, false, false, false, 6,  "Fábrica Nv 1 + Día 6+"},
        {military::UnitType::ArmoredCar, 2, false, false, false, false, 5,  "Fábrica Nv 2 + Día 5+"},
        {military::UnitType::Tank,       4, false, false, false, false, 12, "Fábrica Nv 4 + Día 12+"},
        {military::UnitType::Transport,  0, false, false, false, false, 1,  "Provincia costera navegable"},
        {military::UnitType::Submarine,  1, false, true,  false, false, 6,  "Puerto + Fábrica Nv 1 + Día 6+"},
        {military::UnitType::Cruiser,    2, false, true,  false, false, 8,  "Puerto + Fábrica Nv 2 + Día 8+"},
        {military::UnitType::Battleship, 3, false, true,  false, false, 14, "Puerto + Fábrica Nv 3 + Día 14+"},
        {military::UnitType::Fighter,            2, false, false, true,  false, 10, "Aeródromo + Fábrica Nv 2 + Día 10+"},
        {military::UnitType::Bomber,             3, false, false, true,  false, 16, "Aeródromo + Fábrica Nv 3 + Día 16+"},
        {military::UnitType::RailroadGun,        3, false, false, false, true,  22, "Ferrocarril + Fábrica Nv 3 + Día 22+"},
        {military::UnitType::ObservationBalloon, 1, false, false, false, false, 4,  "Fábrica Nv 1 + Día 4+"}
    }};
    const std::size_t idx = static_cast<std::size_t>(t);
    return (idx < military::kUnitTypeCount) ? kReqs[idx] : kReqs[0];
}

} // namespace engine::province

#endif // ENGINE_PROVINCE_PROVINCE_TYPES_HPP
