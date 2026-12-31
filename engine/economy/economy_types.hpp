#ifndef ENGINE_ECONOMY_ECONOMY_TYPES_HPP
#define ENGINE_ECONOMY_ECONOMY_TYPES_HPP

#include <array>
#include <cstddef>
#include <cstdint>

#include "engine/localization/localization.hpp"
#include "engine/simulation/simulation_event.hpp"
#include "engine/simulation/world_clock.hpp"

namespace engine::economy {

/// Identificador único del subsistema económico dentro de SimulationScheduler.
constexpr std::uint16_t kEconomySubsystemId = 200U;

/// Tipo de evento discreto para el ciclo económico diario (balance, moral, déficit, historial).
constexpr simulation::EventType kEconomyCycleEventType =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 1U);

/// Tipo de evento discreto para la acumulación/descuento horario de recursos (Supremacy 1914).
constexpr simulation::EventType kEconomyHourlyEventType =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 2U);

/// Número fijo de recursos económicos independientes:
/// [Grano, Pesca, Madera, Hierro, Carbón, Petróleo, Gas, Dinero].
constexpr std::size_t kResourceCount = 8U;

/// Capacidad del historial económico circular por nación (sin asignaciones frecuentes).
constexpr std::size_t kEconomyHistoryCapacity = 16U;

/// Capacidad del registro circular de transacciones y advertencias de escasez.
constexpr std::size_t kTransactionLogCapacity = 192U;
constexpr std::size_t kShortageLogCapacity = 32U;
constexpr std::size_t kRecentEventIdGuardCapacity = 32U;

/// Identificadores de los 8 recursos económicos independientes.
enum class ResourceId : std::uint8_t {
    Grain = 0, // Grano (infantería, cuarteles, base alimentaria)
    Fish  = 1, // Pesca (costa, caballería, sustituto alimentario)
    Wood  = 2, // Madera (construcción, buques, aviación temprana)
    Iron  = 3, // Hierro (industria, fortalezas, artillería, acorazados)
    Coal  = 4, // Carbón (ferrocarriles, fábricas, energía base)
    Oil   = 5, // Petróleo (mecanización, aviación, acorazados, aeródromos)
    Gas   = 6, // Gas (industria avanzada, hornos/alumbrado, artillería, sustituto energético)
    Money = 7, // Dinero (tesorería fiscal, salarios, obras y mantenimiento)
    Food  = Grain // Alias compatible para código heredado
};

/// Metadatos estáticos de un recurso (nombre en español vía localización y unidad).
struct ResourceMetadata {
    ResourceId id = ResourceId::Grain;
    localization::StringId name_id = localization::StringId::ResGrain;
    localization::StringId unit_id = localization::StringId::UnitTon;
    const char* short_code = "GRA";
};

inline const ResourceMetadata& get_resource_metadata(ResourceId id) noexcept {
    static constexpr ResourceMetadata kMeta[kResourceCount] = {
        {ResourceId::Grain, localization::StringId::ResGrain,       localization::StringId::UnitTon,        "GRA"},
        {ResourceId::Fish,  localization::StringId::ResFish,        localization::StringId::UnitTon,        "PES"},
        {ResourceId::Wood,  localization::StringId::ResWood,        localization::StringId::UnitTon,        "MAD"},
        {ResourceId::Iron,  localization::StringId::ResIron,        localization::StringId::UnitTon,        "HIE"},
        {ResourceId::Coal,  localization::StringId::ResCoal,        localization::StringId::UnitTon,        "CAR"},
        {ResourceId::Oil,   localization::StringId::ResOil,         localization::StringId::UnitBarrel,     "PET"},
        {ResourceId::Gas,   localization::StringId::ResGas,         localization::StringId::UnitCubicMeter, "GAS"},
        {ResourceId::Money, localization::StringId::ResMoney,       localization::StringId::UnitCurrency,   "DIN"},
    };
    const auto idx = static_cast<std::size_t>(id);
    return (idx < kResourceCount) ? kMeta[idx] : kMeta[0];
}

inline const char* resource_name_es(ResourceId id) noexcept {
    return localization::tr(get_resource_metadata(id).name_id);
}

inline const char* resource_unit_es(ResourceId id) noexcept {
    return localization::tr(get_resource_metadata(id).unit_id);
}

inline bool is_food_resource(ResourceId id) noexcept {
    return id == ResourceId::Grain || id == ResourceId::Fish;
}

inline bool is_energy_resource(ResourceId id) noexcept {
    return id == ResourceId::Coal || id == ResourceId::Oil || id == ResourceId::Gas;
}

/// Nivel de riesgo fiscal / insolvencia nacional.
enum class InsolvencyRisk : std::uint8_t {
    Healthy = 0,   // Reservas por encima del mínimo y balance sostenible
    Warning = 1,   // Balance negativo o reservas por debajo del mínimo
    Critical = 2,  // Déficit persistente y reservas próximas a agotarse
    Insolvent = 3  // Tesorería agotada en déficit o escasez fiscal aguda
};

inline const char* insolvency_risk_es(InsolvencyRisk r) noexcept {
    switch (r) {
        case InsolvencyRisk::Healthy:   return "SOLVENTE";
        case InsolvencyRisk::Warning:   return "AVISO";
        case InsolvencyRisk::Critical:  return "CRÍTICO";
        case InsolvencyRisk::Insolvent: return "INSOLVENTE";
        default:                        return "DESCONOCIDO";
    }
}

/// Categorías de distribución de Capacidad Industrial (CI) inspiradas en Darkest Hour,
/// adaptadas estrictamente a las mecánicas reales de IRON FRONT.
constexpr std::size_t kIcCategoryCount = 5U;

enum class IcCategory : std::uint8_t {
    ConsumerGoods = 0, // Bienes de consumo (demanda civil, ingresos fiscales, reduce disenso)
    Production = 1,    // Producción de instalaciones, equipamiento y unidades en cola
    Supplies = 2,      // Suministros y abastecimiento militar diario
    Reinforcements = 3,// Refuerzos y reemplazos para unidades dañadas
    Upgrades = 4       // Modernización y mejoras de tropas/infraestructura
};

inline const char* ic_category_name_es(IcCategory cat) noexcept {
    switch (cat) {
        case IcCategory::ConsumerGoods:  return "Bienes de consumo";
        case IcCategory::Production:     return "Producción / obras";
        case IcCategory::Supplies:       return "Suministros";
        case IcCategory::Reinforcements: return "Refuerzos";
        case IcCategory::Upgrades:       return "Mejoras";
        default:                         return "Otros";
    }
}

/// Estado cualitativo de las reservas de un recurso frente a sus 3 umbrales dinámicos.
enum class ReserveStatus : std::uint8_t {
    Critical = 0, // Por debajo de la reserva crítica (crisis económica/productiva)
    Low = 1,      // Entre crítica y deseada (conviene reponer o priorizar)
    Optimal = 2,  // Entre deseada y máxima (equilibrio)
    Excess = 3    // Por encima de la reserva máxima (no requiere acumular más)
};

inline const char* reserve_status_es(ReserveStatus s) noexcept {
    switch (s) {
        case ReserveStatus::Critical: return "CRÍT.";
        case ReserveStatus::Low:      return "BAJA";
        case ReserveStatus::Optimal:  return "ÓPTIMA";
        case ReserveStatus::Excess:   return "EXCESO";
        default:                      return "?";
    }
}

/// Etapas progresivas de gestión de crisis fiscal/económica (sin borrar unidades ni crear dinero gratis).
enum class CrisisStage : std::uint8_t {
    Normal = 0,                    // Economía equilibrada
    Caution = 1,                   // Aviso preventivo (margen bajo)
    HaltNonEssential = 2,          // 1: Detiene inversiones no esenciales
    ThrottleConstruction = 3,      // 2: Reduce construcciones no prioritarias
    SuspendOptionalExpenses = 4,   // 3: Suspende gastos opcionales y prioriza bienes de consumo
    ReviewHighUpkeepBuildings = 5, // 4: Marca/suspende edificios de alto mantenimiento no esenciales
    ReduceMilitarySpending = 6,    // 5: Reduce gastos militares opcionales (refuerzos/mejoras)
    FiscalRecoveryProtocol = 7     // 6-7: Bloquea compromisos inviables y prioriza recuperación fiscal
};

inline const char* crisis_stage_es(CrisisStage st) noexcept {
    switch (st) {
        case CrisisStage::Normal:                    return "Normal";
        case CrisisStage::Caution:                   return "Preventiva";
        case CrisisStage::HaltNonEssential:          return "Frenar inversiones";
        case CrisisStage::ThrottleConstruction:      return "Reducir obras";
        case CrisisStage::SuspendOptionalExpenses:   return "Recortar opcionales";
        case CrisisStage::ReviewHighUpkeepBuildings: return "Revisar mantenimiento";
        case CrisisStage::ReduceMilitarySpending:    return "Ajuste militar";
        case CrisisStage::FiscalRecoveryProtocol:    return "Recuperación fiscal";
        default:                                     return "Normal";
    }
}

/// Sliders de prioridad de Capacidad Industrial (estilo Darkest Hour).
/// `share_pct` siempre suma exactamente 100%.
struct IcAllocationSliders {
    std::array<std::int32_t, kIcCategoryCount> share_pct = {30, 25, 25, 10, 10};
    std::array<bool, kIcCategoryCount> locked = {};
    bool auto_manage = true;
    bool prioritize_consumer_goods = true;
    bool prioritize_reinforcements = false;
};

/// Configuración configurable de días de reserva (por escenario o por nación).
struct ReservePolicyDays {
    std::int32_t critical_days = 3;
    std::int32_t desired_days = 10;
    std::int32_t max_days = 30;
};

/// Estado completo de la Capacidad Industrial (CI) nacional y sus efectos reales.
struct IndustrialCapacityState {
    std::int32_t base_ic = 0;                       // CI base = provincias + fábricas operativas
    std::int32_t factory_levels = 0;                // Niveles operativos de fábricas reales
    std::int32_t effective_ic = 0;                  // CI efectiva tras materias primas, disenso y escasez
    std::int32_t raw_material_throttle_pct = 100;   // 0..100 % límite por falta de materias primas
    ResourceId limiting_resource = ResourceId::Coal;// Materia prima que actúa como cuello de botella

    std::int32_t dissent_pct = 0;                   // 0..100 % disenso civil (sube si falta Bienes de consumo)
    std::int32_t dissent_delta_day = 0;             // Cambio diario estimado de disenso
    std::int32_t ic_dissent_penalty_pct = 0;        // Penalización a CI efectiva por disenso

    /// Demanda diaria real de materias primas para operar la CI base.
    std::array<std::int64_t, kResourceCount> raw_input_demand = {};
    /// Demanda diaria efectivamente consumida tras estrangulamiento (nunca produce gratis).
    std::array<std::int64_t, kResourceCount> raw_input_used = {};

    std::array<std::int32_t, kIcCategoryCount> needed_ic = {};
    std::array<std::int32_t, kIcCategoryCount> allocated_ic = {};
    std::array<std::int32_t, kIcCategoryCount> deficit_ic = {};

    // Salidas reales acopladas al motor
    std::int64_t consumer_goods_revenue = 0;        // Dinero real generado por Bienes de consumo
    std::int64_t supplies_stock = 0;                // Reserva nacional de suministros militares
    std::int64_t supplies_produced = 0;             // Producción diaria de suministros
    std::int64_t supplies_consumed = 0;             // Consumo diario de suministros militares
    std::int32_t supply_efficiency_pct = 100;       // 25..100 % eficiencia real de abastecimiento militar
    std::int32_t production_speed_pct = 100;        // 15..125 % velocidad real de obras/producción
    std::int32_t reinforcement_rate_pct = 100;      // 0..100 % tasa real de refuerzo de unidades dañadas
    std::int32_t upgrade_progress_pct = 0;          // 0..100 % progreso acumulado de modernización

    // Cargas reportadas por ProvinceManager / MilitarySystem / DiplomaticSystem
    std::int32_t active_construction_count = 0;
    std::int32_t active_unit_order_count = 0;
    std::int32_t damaged_army_hp_missing = 0;
    std::int32_t upgrade_backlog_units = 0;
    std::int64_t committed_construction_money = 0;
    bool at_war = false;
};

/// Estado y medidas activas de recuperación ante crisis económica/fiscal.
struct CrisisMeasuresState {
    CrisisStage stage = CrisisStage::Normal;
    bool blocks_non_essential_investments = false;
    bool throttles_low_priority_constructions = false;
    bool suspends_optional_expenses = false;
    bool review_high_upkeep_buildings = false;
    bool reduces_military_spending = false;
    bool blocks_new_commitments = false;
    std::int32_t military_spending_cap_pct = 100;   // 50..100 % tope sobre gasto opcional (refuerzos/mejoras)
    std::int32_t construction_speed_cap_pct = 100;  // 35..100 % tope sobre obras no prioritarias

    // Deuda de emergencia acotada (no es dinero gratis: genera intereses y límites reales).
    std::int64_t debt_balance = 0;
    std::int64_t max_debt_limit = 0;
    std::int64_t debt_interest_expense = 0;
    std::uint32_t buildings_flagged_for_review = 0;
};

/// Controles/sliders reales de distribución de consumo y política fiscal.
/// Todo cambio conserva estrictamente el total (sin crear recursos gratis).
struct ConsumptionSliders {
    /// Porcentaje del consumo alimentario base cubierto con Grano (0..100).
    /// El complemento (100 - grain_share_pct) se cubre automáticamente con Pesca.
    std::int32_t grain_share_pct = 50;

    /// Porcentaje del consumo energético base cubierto con Carbón (0..100).
    std::int32_t coal_share_pct = 50;

    /// Porcentaje del consumo energético base cubierto con Petróleo (0..100).
    /// El complemento (100 - coal_share_pct - oil_share_pct) se cubre con Gas.
    std::int32_t oil_share_pct = 0;

    /// Tipo impositivo nacional en % (50..150, 100 = estándar).
    /// Valores >100 aumentan ingresos fiscales pero presionan la moral; <100 alivian moral.
    std::int32_t tax_rate_pct = 100;

    /// Nivel de racionamiento civil de alimentos y energía en % (50..125, 100 = normal).
    /// Valores <100 reducen demanda base real pero penalizan moral y productividad.
    std::int32_t rationing_pct = 100;

    std::int32_t fish_share_pct() const noexcept {
        return 100 - grain_share_pct;
    }

    std::int32_t gas_share_pct() const noexcept {
        const std::int32_t rem = 100 - coal_share_pct - oil_share_pct;
        return (rem > 0) ? rem : 0;
    }
};

/// Desglose explícito del presupuesto fiscal de una nación por ciclo económico.
struct NationalBudget {
    // Ingresos
    std::int64_t tax_revenue = 0;             // Recaudación fiscal provincial escalada por tipo impositivo
    std::int64_t commerce_revenue = 0;        // Ingresos comerciales de provincias productoras de Dinero
    std::int64_t consumer_goods_revenue = 0;  // Ingresos reales generados por CI en Bienes de consumo (DH)
    std::int64_t gross_income = 0;            // tax_revenue + commerce_revenue + consumer_goods_revenue

    // Penalizaciones fiscales / corrupción
    std::int32_t corruption_pct = 0;          // % total (sobreexpansión + factor externo + recargo déficit)
    std::int64_t corruption_loss = 0;         // Pérdida fiscal exacta descontada de gross_income
    std::int64_t net_income = 0;              // gross_income - corruption_loss

    // Gastos recurrentes por ciclo
    std::int64_t admin_expense = 0;           // Coste administrativo provincial base
    std::int64_t military_expense = 0;        // Mantenimiento diario militar (Dinero)
    std::int64_t building_expense = 0;        // Mantenimiento diario de edificios (Dinero)
    std::int64_t debt_interest_expense = 0;   // Intereses diarios reales sobre deuda pública
    std::int64_t total_recurring_expenses = 0;

    // Obligaciones / compromisos financieros activos
    std::int64_t obligations_committed = 0;   // Compromisos en obras + deuda

    // Gastos extraordinarios realmente ejecutados durante el ciclo en curso
    std::int64_t construction_spent_cycle = 0;
    std::int64_t military_spent_cycle = 0;
    std::int64_t production_spent_cycle = 0;
    std::int64_t trade_spent_cycle = 0;

    // Acumulados históricos auditables
    std::int64_t total_construction_spent = 0;
    std::int64_t total_military_spent = 0;
    std::int64_t total_production_spent = 0;
    std::int64_t total_trade_spent = 0;
    std::int64_t total_debt_interest_paid = 0;
    std::int64_t total_corruption_lost = 0;

    // Balance
    std::int64_t daily_balance = 0;           // net_income - total_recurring_expenses
    std::int64_t total_cycle_outflow = 0;     // gastos recurrentes + extraordinarios del ciclo
};

/// Previsión determinista de tesorería y reservas físicas con 3 umbrales dinámicos.
struct FiscalForecast {
    std::int64_t daily_balance = 0;
    std::int64_t forecast_7d_balance = 0;
    std::int64_t forecast_30d_balance = 0;
    std::int64_t forecast_7d_money = 0;
    std::int64_t forecast_30d_money = 0;

    std::array<std::int64_t, kResourceCount> forecast_7d_stock = {};
    std::array<std::int64_t, kResourceCount> forecast_30d_stock = {};
    /// Días estimados hasta agotamiento (-1 si flujo neto >= 0, 0 si stock==0 y flujo<0).
    std::array<std::int32_t, kResourceCount> days_until_depletion = {};

    /// Umbral 1 (CRÍTICA): mínimo para evitar crisis económica/productiva.
    std::array<std::int64_t, kResourceCount> critical_reserve = {};
    /// Umbral 2 (DESEADA): objetivo económico dinámico.
    std::array<std::int64_t, kResourceCount> desired_reserve = {};
    /// Umbral 3 (MÁXIMA): techo de acumulación innecesaria.
    std::array<std::int64_t, kResourceCount> max_reserve = {};
    std::array<ReserveStatus, kResourceCount> reserve_status = {};

    /// Alias compatible con sistemas existentes (igual a critical_reserve).
    std::array<std::int64_t, kResourceCount> minimum_reserve_target = {};
    std::array<bool, kResourceCount> below_minimum_reserve = {};

    std::uint8_t low_reserve_count = 0;
    std::uint8_t critical_reserve_count = 0;
    std::uint8_t excess_reserve_count = 0;
    std::int32_t insolvency_risk_score = 0; // 0..100
    InsolvencyRisk insolvency_risk = InsolvencyRisk::Healthy;
};

/// Estado contable entero de un recurso dentro de una nación.
/// Evita punto flotante para garantizar exactitud y determinismo multiplataforma.
struct ResourceLedger {
    std::int64_t stock = 0;                  // Cantidad disponible actual (>= 0)
    std::int64_t production = 0;             // Producción efectiva por ciclo (tras penalizaciones)
    std::int64_t gross_production = 0;       // Producción bruta antes de corrupción/escasez/racionamiento
    std::int64_t consumption = 0;            // Consumo previsto por ciclo
    std::int64_t base_consumption = 0;       // Consumo civil/base tras sliders y racionamiento
    std::int64_t net_variation = 0;          // Variación neta real del ciclo (prod - cons o ingresos - gastos)
    std::uint32_t shortage_count = 0;        // Ciclos históricos totales en escasez
    std::uint32_t consecutive_shortages = 0; // Racha actual de ciclos consecutivos en escasez
    std::int64_t last_deficit = 0;           // Déficit exacto del último ciclo (0 si no hubo)
};

/// Subtipo descriptivo del recurso.
enum class ResourceSubtype : std::uint8_t {
    General = 0,
    Grain = 1,    // Grano
    Fish = 2,     // Pesca
    Timber = 3,   // Madera
    IronOre = 4,  // Hierro
    Coal = 5,     // Carbón
    Oil = 6,      // Petróleo
    Commerce = 7, // Comercio / Fiscal
    Gas = 8       // Gas natural / hulla
};

inline const char* resource_subtype_name_es(ResourceSubtype st, ResourceId fallback) noexcept {
    switch (st) {
        case ResourceSubtype::Grain:    return "Grano";
        case ResourceSubtype::Fish:     return "Pesca";
        case ResourceSubtype::Timber:   return "Madera";
        case ResourceSubtype::IronOre:  return "Hierro";
        case ResourceSubtype::Coal:     return "Carbón";
        case ResourceSubtype::Oil:      return "Petróleo";
        case ResourceSubtype::Gas:      return "Gas";
        case ResourceSubtype::Commerce: return "Comercio";
        case ResourceSubtype::General:
        default:                        return resource_name_es(fallback);
    }
}

inline const char* resource_importance_es(std::uint8_t tier) noexcept {
    if (tier >= 3U) return "CRÍTICO";
    if (tier == 2U) return "ALTO";
    return "MEDIO";
}

/// Producción territorial asociada a una provincia existente del mapa.
/// Soporta provincias de recurso simple y provincias de DOBLE RECURSO.
struct ProvinceEconomy {
    std::uint16_t province_id = 0;
    std::uint8_t nation_id = 0;
    ResourceId primary_resource = ResourceId::Grain;
    ResourceSubtype primary_subtype = ResourceSubtype::Grain;
    std::int64_t base_production = 0;
    std::int32_t modifier_pct = 100;      // Porcentaje entero (100 = 1.00x)
    std::int64_t effective_production = 0;
    bool has_secondary_resource = false;  // true = provincia de doble recurso
    ResourceId secondary_resource = ResourceId::Grain;
    ResourceSubtype secondary_subtype = ResourceSubtype::General;
    std::int64_t secondary_base_production = 0;
    std::int64_t secondary_production = 0;
    std::uint8_t strategic_importance = 1; // 1=MEDIO, 2=ALTO, 3=CRÍTICO
    std::int64_t tax_income = 0;           // Aporte fiscal base (Dinero) por ciclo
    std::int32_t tax_modifier_pct = 100;   // Modificador entero (%) aplicado a impuestos por moral/edificios
};

/// Registro histórico compacto de un ciclo económico para una nación.
struct EconomyHistoryEntry {
    std::uint64_t cycle_number = 0;
    simulation::WorldTime world_time = 0;
    std::int64_t balance = 0;
    std::int64_t corruption_loss = 0;
    std::int64_t net[kResourceCount] = {};
    bool had_shortage = false;
    InsolvencyRisk risk = InsolvencyRisk::Healthy;
};

/// Economía completa perteneciente a una nación.
struct NationalEconomy {
    std::uint8_t nation_id = 0;
    std::uint16_t province_count = 0;
    std::array<ResourceLedger, kResourceCount> resources = {};

    std::int64_t income = 0;    // Ingresos monetarios netos por ciclo (tras corrupción)
    std::int64_t expenses = 0;  // Gastos monetarios recurrentes totales por ciclo
    std::int64_t balance = 0;   // Balance fiscal recurrente (income - expenses)
    bool any_shortage = false;

    /// Mantenimiento militar diario por recurso (gestionado por MilitarySystem).
    std::array<std::int64_t, kResourceCount> military_upkeep = {};

    /// Mantenimiento diario de edificios provinciales por recurso (gestionado por ProvinceManager).
    std::array<std::int64_t, kResourceCount> building_upkeep = {};

    /// Sliders reales de sustitución alimentaria/energética, impuestos y racionamiento.
    ConsumptionSliders sliders = {};

    /// Sliders y estado de Capacidad Industrial (modelo Darkest Hour).
    IcAllocationSliders ic_sliders = {};
    IndustrialCapacityState ic = {};

    /// Política configurable de días para reservas crítica/deseada/máxima (por nación).
    ReservePolicyDays reserve_policy = {};
    bool has_custom_reserve_policy = false;

    /// Medidas activas de gestión y recuperación ante crisis fiscal/deuda.
    CrisisMeasuresState crisis = {};

    /// Desglose presupuestario completo y acumulado fiscal.
    NationalBudget budget = {};

    /// Previsiones a 7/30 días, días hasta agotamiento, 3 umbrales y riesgo de insolvencia.
    FiscalForecast forecast = {};

    /// Factor de corrupción adicional externo (%) (p. ej. distancia media a capital).
    std::int32_t extra_corruption_pct = 0;

    /// Consecuencias económicas reales derivadas de escasez prolongada, corrupción y racionamiento.
    std::int32_t shortage_prod_penalty_pct = 0;     // 0..50 % reducción de producción efectiva
    std::int32_t corruption_prod_penalty_pct = 0;   // 0..25 % merma industrial por corrupción
    std::int32_t rationing_prod_penalty_pct = 0;    // 0..20 % merma por racionamiento < 100%
    std::int32_t total_prod_efficiency_pct = 100;   // 40..100 % aplicado a producción agregada
    std::int32_t shortage_morale_penalty_day = 0;   // Penalización diaria de moral sugerida (<= 0)
    std::int32_t tax_morale_delta_day = 0;          // Ajuste diario de moral por impuestos (+ o -)
    std::int32_t rationing_morale_delta_day = 0;    // Ajuste diario de moral por racionamiento (<= 0)
    std::int32_t shortage_combat_penalty_pct = 0;   // 0..35 % penalización de combate sugerida
    std::uint32_t money_deficit_streak = 0;         // Ciclos seguidos con déficit/tesorería agotada
    std::uint32_t recovery_cycles = 0;              // Ciclos seguidos saludables sin escasez ni déficit
    std::int32_t economic_health_pct = 100;         // 0..100 indicador global determinista

    std::array<EconomyHistoryEntry, kEconomyHistoryCapacity> history = {};
    std::size_t history_count = 0;
    std::size_t history_head = 0;

    void push_history(const EconomyHistoryEntry& entry) noexcept {
        history[history_head] = entry;
        history_head = (history_head + 1U) % kEconomyHistoryCapacity;
        if (history_count < kEconomyHistoryCapacity) {
            ++history_count;
        }
    }

    /// Devuelve la entrada histórica en orden inverso (0 = ciclo más reciente).
    const EconomyHistoryEntry* history_at(std::size_t reverse_index) const noexcept {
        if (reverse_index >= history_count) {
            return nullptr;
        }
        const std::size_t idx =
            (history_head + kEconomyHistoryCapacity - 1U - reverse_index) %
            kEconomyHistoryCapacity;
        return &history[idx];
    }
};

/// Tipos de operaciones registradas en el libro contable de diagnóstico.
enum class TransactionKind : std::uint8_t {
    Production = 0,
    Consumption = 1,
    Income = 2,
    Expense = 3,
    ShortageClamp = 4,
    DuplicateBlocked = 5,
    OverflowBlocked = 6,
    MilitaryPurchase = 7,
    ProvinceTransfer = 8,
    Construction = 9,
    UnitProduction = 10,
    Corruption = 11,
    ShortagePenalty = 12,
    Trade = 13,
    DebtInterest = 14,
    DebtRepayment = 15,
    CrisisAction = 16
};

inline const char* transaction_kind_es(TransactionKind kind) noexcept {
    switch (kind) {
        case TransactionKind::Production:       return "PRODUCCIÓN";
        case TransactionKind::Consumption:      return "CONSUMO";
        case TransactionKind::Income:           return "INGRESO";
        case TransactionKind::Expense:          return "GASTO";
        case TransactionKind::ShortageClamp:    return "ESCASEZ";
        case TransactionKind::DuplicateBlocked: return "DUPLICADO";
        case TransactionKind::OverflowBlocked:  return "DESBORDE";
        case TransactionKind::MilitaryPurchase: return "MILITAR";
        case TransactionKind::ProvinceTransfer: return "OCUPACIÓN";
        case TransactionKind::Construction:     return "CONSTRUCC";
        case TransactionKind::UnitProduction:   return "PROD UNID";
        case TransactionKind::Corruption:       return "CORRUPCIÓN";
        case TransactionKind::ShortagePenalty:  return "PENALIZAC";
        case TransactionKind::Trade:            return "COMERCIO";
        case TransactionKind::DebtInterest:     return "INTERÉS";
        case TransactionKind::DebtRepayment:    return "PAGO DEUDA";
        case TransactionKind::CrisisAction:     return "CRISIS";
        default:                                return "OTRO";
    }
}

/// Entrada compacta del registro real de transacciones económicas.
struct EconomicTransaction {
    std::uint64_t tx_id = 0;
    simulation::EventId event_id = 0;
    simulation::WorldTime world_time = 0;
    std::uint8_t nation_id = 0;
    ResourceId resource = ResourceId::Grain;
    std::int64_t delta = 0;
    std::int64_t resulting_stock = 0;
    TransactionKind kind = TransactionKind::Production;
    bool error_flag = false;
};

/// Advertencia real generada cuando una nación no cubre su consumo de un recurso.
struct ShortageWarning {
    std::uint64_t cycle_number = 0;
    simulation::WorldTime world_time = 0;
    std::uint8_t nation_id = 0;
    ResourceId resource = ResourceId::Grain;
    std::int64_t deficit = 0;
};

/// Estadísticas reales de rendimiento e integridad del sistema económico.
struct EconomyDiagnostics {
    std::uint64_t cycles_processed = 0;
    std::uint64_t hourly_ticks_processed = 0;
    std::uint64_t transactions_recorded = 0;
    std::uint64_t duplicates_blocked = 0;
    std::uint64_t overflows_blocked = 0;
    std::uint64_t shortage_events = 0;
    std::uint64_t validation_errors = 0;
    std::uint64_t last_cycle_us = 0;
    simulation::EventId next_cycle_event_id = simulation::kInvalidEventId;
    simulation::WorldTime next_cycle_time = 0;
    simulation::EventId next_hourly_event_id = simulation::kInvalidEventId;
    simulation::WorldTime next_hourly_time = 0;
    std::uint64_t economy_checksum = 0;
};

/// Reglas económicas explícitas y configurables (sin valores mágicos dispersos).
struct EconomyConfig {
    /// Intervalo entre ciclos económicos diarios (balance fiscal, historial y evaluación de escasez).
    std::int64_t cycle_interval_seconds = simulation::kSecondsPerDay;

    /// Acumulación y descuento horario progresivo de recursos (canónico de Supremacy 1914).
    /// 24 ticks horarios con acumuladores enteros de resto suman exactamente 1 ciclo diario sin deriva.
    bool enable_hourly_flows = true;
    std::int64_t hourly_interval_seconds = simulation::kSecondsPerHour;

    /// Reservas iniciales por nación (escala proporcional a Supremacy 1914):
    /// [Grano, Pesca, Madera, Hierro, Carbón, Petróleo, Gas, Dinero].
    std::array<std::int64_t, kResourceCount> initial_stock = {
        220, // Grano (TON)
        150, // Pesca (TON)
        200, // Madera (TON)
        140, // Hierro (TON)
        180, // Carbón (TON)
        60,  // Petróleo (BAR)
        80,  // Gas (m3)
        600  // Dinero ($)
    };

    /// Producción base por provincia cuando ese recurso es su producción principal.
    std::array<std::int64_t, kResourceCount> base_production_by_resource = {
        22, // Grano
        18, // Pesca
        18, // Madera
        12, // Hierro
        14, // Carbón
        8,  // Petróleo
        12, // Gas
        16  // Dinero (aporte comercial extra)
    };

    /// Consumo base por provincia y ciclo (proporción ~25% por categoría, estilo Supremacy 1914).
    /// Nota: Grano/Pesca se redistribuyen desde el pool alimentario según el slider alimentario;
    /// Carbón/Petróleo/Gas se redistribuyen desde el pool energético según el slider energético.
    std::array<std::int64_t, kResourceCount> base_consumption_per_province = {
        1, // Grano (pool alimentario=2 -> 50/50 = 1 Grano, 1 Pesca)
        1, // Pesca (pool alimentario=2)
        1, // Madera
        1, // Hierro
        1, // Carbón (pool energético=2 -> 50/0/50 = 1 Carbón, 0 Petróleo, 1 Gas)
        0, // Petróleo (pool energético=2)
        1, // Gas (pool energético=2)
        0  // Dinero (usa base_admin_expense_per_province)
    };

    /// Parámetros fiscales enteros por provincia y ciclo.
    std::int64_t base_tax_per_province = 18;
    std::int64_t coastal_tax_bonus = 6;
    std::int64_t base_admin_expense_per_province = 16;

    /// Modificadores enteros de producción según geografía (100 = 100%).
    std::int32_t coastal_modifier_pct = 110;
    std::int32_t inland_modifier_pct = 100;
    std::int32_t large_area_bonus_pct = 15;

    /// Corrupción / sobreexpansión configurable.
    std::uint16_t overexpansion_free_provinces = 8U;
    std::int32_t corruption_per_extra_province_pct = 2;
    std::int32_t corruption_deficit_surcharge_pct = 5;
    std::int32_t corruption_max_pct = 50;
    /// Divisor para traducir corrupción (%) en merma industrial (%) (0 = desactivada).
    std::int32_t corruption_prod_penalty_divisor = 2;

    /// Reservas mínimas/deseadas/máximas (días de consumo) y consecuencias de escasez prolongada.
    std::int32_t min_reserve_days = 3;      // Alias / umbral crítico por defecto
    std::int32_t desired_reserve_days = 10; // Umbral deseado por defecto
    std::int32_t max_reserve_days = 30;     // Umbral máximo por defecto
    std::int32_t war_reserve_bonus_pct = 50;// +% margen en reservas crítica/deseada en guerra
    std::int32_t shortage_prod_penalty_per_cycle_pct = 2;
    std::int32_t shortage_prod_penalty_max_pct = 20;
    std::int32_t shortage_combat_penalty_per_cycle_pct = 2;
    std::int32_t shortage_combat_penalty_max_pct = 20;

    /// Parámetros de Capacidad Industrial (CI) inspirados en Darkest Hour.
    bool ic_consume_raw_materials = false;  // Activo en escenarios reales 1908+; exige materias primas reales
    bool cg_generates_money = false;        // Activo en escenarios reales 1908+; Bienes de consumo generan Dinero
    std::int32_t base_ic_per_province = 1;  // CI base artesanal/administrativa por provincia
    std::int32_t ic_per_factory_level = 3;  // CI aportada por cada nivel operativo de Fábrica
    /// Consumo diario de materias primas por cada 10 unidades de CI base.
    std::int32_t ic_coal_per_10 = 10;       // 1.0 Carbón / CI
    std::int32_t ic_iron_per_10 = 5;        // 0.5 Hierro / CI
    std::int32_t ic_wood_per_10 = 3;        // 0.3 Madera / CI
    std::int32_t ic_oil_per_10 = 1;         // 0.1 Petróleo / CI
    std::int32_t ic_gas_per_10 = 2;         // 0.2 Gas / CI
    std::int64_t cg_money_per_ic = 4;       // Dinero generado por cada CI asignado a Bienes de consumo
    std::int64_t supplies_per_ic = 6;       // Suministros generados por cada CI asignado a Suministros
    std::int64_t initial_supplies_stock = 120;
    std::int32_t cg_peace_demand_pct = 26;  // Demanda civil de Bienes de consumo en paz (% CI efectiva)
    std::int32_t cg_war_demand_pct = 14;    // Demanda civil reducida en guerra (% CI efectiva)

    /// Gestión de deuda de emergencia y recuperación fiscal.
    bool enable_emergency_debt = false;     // Si es true, déficit sin caja registra deuda con interés (con tope)
    std::int32_t debt_daily_interest_pct = 2; // Interés diario (%) sobre saldo de deuda
    std::int32_t max_debt_income_days = 15; // Tope = max(500, gross_income * max_debt_income_days)

    /// Tope superior seguro para evitar desbordamiento numérico int64_t.
    std::int64_t max_stock_cap = 1000000000000LL;
};

} // namespace engine::economy

#endif // ENGINE_ECONOMY_ECONOMY_TYPES_HPP
