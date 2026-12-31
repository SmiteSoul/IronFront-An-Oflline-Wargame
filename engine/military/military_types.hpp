#ifndef ENGINE_MILITARY_MILITARY_TYPES_HPP
#define ENGINE_MILITARY_MILITARY_TYPES_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "engine/economy/economy_types.hpp"
#include "engine/military/naval_graph.hpp"
#include "engine/simulation/simulation_event.hpp"
#include "engine/simulation/world_clock.hpp"
#include "engine/world/world_types.hpp"

namespace engine::military {

/// Identificador único del subsistema militar dentro de SimulationScheduler.
constexpr std::uint16_t kMilitarySubsystemId = 300U;

/// Tipos de evento discretos del sistema militar (rango CustomStart + 10..20).
constexpr simulation::EventType kMilitaryProdCompleteEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 10U);
constexpr simulation::EventType kMilitaryMoveArriveEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 11U);
constexpr simulation::EventType kMilitaryCombatTickEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 12U);
constexpr simulation::EventType kMilitaryUpkeepCycleEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 13U);
constexpr simulation::EventType kMilitaryEmbarkCompleteEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 14U);
constexpr simulation::EventType kMilitaryDisembarkCompleteEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 15U);
constexpr simulation::EventType kMilitaryForcedMarchTickEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 16U);
constexpr simulation::EventType kMilitaryInfraCompleteEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 17U);
constexpr simulation::EventType kMilitaryAirOpsTickEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 18U);
constexpr simulation::EventType kMilitaryDelayStartEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 19U);
constexpr simulation::EventType kMilitaryBombardTickEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 20U);
constexpr simulation::EventType kMilitaryBorderCrossEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 80U);
constexpr simulation::EventType kMilitaryRoadContactEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 81U);
constexpr simulation::EventType kMilitaryGeneralReadyEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 82U);
constexpr simulation::EventType kMilitaryGeneralRecoverEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 83U);

/// Tipo de infraestructura militar/logística provincial (anti pay-to-win).
enum class InfrastructureType : std::uint8_t {
    Railroad = 0, // Ferrocarril provincial (acelera tránsito si hay carbón)
    Harbor = 1    // Puerto costero (reduce a la mitad el tiempo de embarque/desembarco)
};

constexpr std::uint32_t kInvalidMilitaryId = 0U;
constexpr std::uint16_t kInvalidGeneralId = 0xFFFFU;
constexpr std::size_t kUnitTypeCount = 13U;
constexpr std::size_t kTerrainTypeCount = 7U;
constexpr std::size_t kBattleLogCapacity = 32U;
constexpr std::size_t kTerritoryHistoryCapacity = 48U;

/// Dominio operativo principal de una unidad o ejército.
enum class UnitDomain : std::uint8_t {
    Land = 0,  // Terrestre
    Naval = 1, // Naval
    Air = 2    // Aéreo
};

/// Catálogo inicial de las 11 categorías obligatorias de unidades.
enum class UnitType : std::uint8_t {
    // Terrestres (0..4)
    Infantry = 0,   // Infantería
    Cavalry = 1,    // Caballería
    Artillery = 2,  // Artillería
    ArmoredCar = 3, // Vehículos blindados
    Tank = 4,       // Tanques
    // Navales (5..8)
    Transport = 5,  // Transportes
    Submarine = 6,  // Submarinos
    Cruiser = 7,    // Cruceros
    Battleship = 8, // Acorazados
    // Aéreas (9..10)
    Fighter = 9,            // Cazas (Día 10+)
    Bomber = 10,            // Bombarderos (Día 16+)
    // Especializadas históricas (11..12)
    RailroadGun = 11,       // Cañón ferroviario de asedio (Día 22+, solo sobre ferrocarril)
    ObservationBalloon = 12 // Globo cautivo de observación y reconocimiento (Día 4+)
};

/// Postura táctica de combate de un ejército.
enum class CombatPosture : std::uint8_t {
    Passive = 0,   // Pasiva: evita iniciar combates ofensivos y se retira antes
    Defensive = 1, // Defensiva: mantiene posición (+10 % defensa)
    Offensive = 2  // Ofensiva: busca combate (+10 % ataque, -8 % defensa)
};

/// Misión aérea activa para alas de cazas y globos de observación.
enum class AirMission : std::uint8_t {
    None = 0,      // Sin misión aérea asignada
    Patrol = 1,    // Patrulla de reconocimiento y cobertura aérea
    Intercept = 2  // Intercepción dedicada contra aeronaves enemigas
};

inline const char* combat_posture_es(CombatPosture p) noexcept {
    switch (p) {
        case CombatPosture::Passive:   return "Pasiva";
        case CombatPosture::Defensive: return "Defensiva";
        case CombatPosture::Offensive: return "Ofensiva";
        default:                       return "Defensiva";
    }
}

inline const char* air_mission_es(AirMission m) noexcept {
    switch (m) {
        case AirMission::None:      return "Ninguna";
        case AirMission::Patrol:    return "Patrulla";
        case AirMission::Intercept: return "Intercepción";
        default:                    return "Ninguna";
    }
}

/// Estado operativo explícito de unidades y ejércitos.
enum class OperationalState : std::uint8_t {
    Active = 0,       // Activa / disponible
    InTransit = 1,    // En tránsito entre provincias
    InCombat = 2,     // En combate activo
    Retreating = 3,   // En retirada
    LowSupply = 4,    // Suministro bajo por escasez económica
    OutOfCombat = 5,  // Fuera de combate (recuperación/deshabilitada)
    Destroyed = 6     // Destruida
};

/// Estado explícito de una operación anfibia (embarque / transporte / desembarco).
enum class AmphibiousState : std::uint8_t {
    None = 0,              // Sin operación anfibia
    PreparingEmbark = 1,   // Preparando embarque en costa
    Embarked = 2,          // Embarcada en buque de transporte
    PreparingLanding = 3,  // Preparando desembarco
    Landing = 4,           // Desembarcando en costa
    Interrupted = 5,       // Desembarco o embarque interrumpido
    Completed = 6          // Desembarco completado
};

/// Tipos de terreno y condición geográfica que modifican movimiento y combate.
enum class TerrainType : std::uint8_t {
    Plains = 0,        // Llanuras
    Forest = 1,        // Bosques
    Mountains = 2,     // Montañas
    RiverCrossing = 3, // Ríos / paso fluvial
    Coast = 4,         // Costas
    Urban = 5,         // Territorios urbanos
    Island = 6         // Territorios insulares
};

/// Banderas compactas de terreno por provincia (bitmask uint8_t).
enum TerrainFlag : std::uint8_t {
    kTerrainNone = 0U,
    kTerrainPlains = 1U << 0U,
    kTerrainForest = 1U << 1U,
    kTerrainMountains = 1U << 2U,
    kTerrainRiver = 1U << 3U,
    kTerrainCoast = 1U << 4U,
    kTerrainUrban = 1U << 5U,
    kTerrainIsland = 1U << 6U
};

/// Política configurable ante incapacidad económica de cubrir mantenimiento militar.
enum class UpkeepShortagePolicy : std::uint8_t {
    MoralePenalty = 0,         // Penaliza moral y organización diaria
    MoraleAndHpAttrition = 1,  // Penaliza moral y aplica desgaste gradual de salud
    ReduceEfficiency = 2       // Reduce eficacia y marca estado LowSupply
};

/// Resultado posible de un enfrentamiento o bombardeo.
enum class BattleOutcome : std::uint8_t {
    Ongoing = 0,
    AttackerVictory = 1,
    DefenderVictory = 2,
    AttackerRetreat = 3,
    DefenderRetreat = 4,
    RangedBombardment = 5,
    MutualExhaustion = 6
};

inline const char* domain_name_es(UnitDomain d) noexcept {
    switch (d) {
        case UnitDomain::Land:  return "Terrestre";
        case UnitDomain::Naval: return "Naval";
        case UnitDomain::Air:   return "Aéreo";
        default:                return "Desconocido";
    }
}

inline const char* operational_state_es(OperationalState st) noexcept {
    switch (st) {
        case OperationalState::Active:      return "Activa";
        case OperationalState::InTransit:   return "En tránsito";
        case OperationalState::InCombat:    return "En combate";
        case OperationalState::Retreating:  return "En retirada";
        case OperationalState::LowSupply:   return "Suministro bajo";
        case OperationalState::OutOfCombat: return "Fuera de combate";
        case OperationalState::Destroyed:   return "Destruida";
        default:                            return "Desconocido";
    }
}

inline const char* amphibious_state_es(AmphibiousState st) noexcept {
    switch (st) {
        case AmphibiousState::None:             return "Ninguna";
        case AmphibiousState::PreparingEmbark:  return "Preparando embarque";
        case AmphibiousState::Embarked:         return "Embarcada";
        case AmphibiousState::PreparingLanding: return "Preparando desembarco";
        case AmphibiousState::Landing:          return "Desembarcando";
        case AmphibiousState::Interrupted:      return "Desembarco interrumpido";
        case AmphibiousState::Completed:        return "Desembarco completado";
        default:                                return "Desconocido";
    }
}

inline const char* terrain_name_es(TerrainType t) noexcept {
    switch (t) {
        case TerrainType::Plains:        return "Llanura";
        case TerrainType::Forest:        return "Bosque";
        case TerrainType::Mountains:     return "Montaña";
        case TerrainType::RiverCrossing: return "Río";
        case TerrainType::Coast:         return "Costa";
        case TerrainType::Urban:         return "Urbano";
        case TerrainType::Island:        return "Insular";
        default:                         return "Desconocido";
    }
}

inline const char* battle_outcome_es(BattleOutcome out) noexcept {
    switch (out) {
        case BattleOutcome::Ongoing:           return "En curso";
        case BattleOutcome::AttackerVictory:   return "Victoria atacante";
        case BattleOutcome::DefenderVictory:   return "Victoria defensora";
        case BattleOutcome::AttackerRetreat:   return "Retirada atacante";
        case BattleOutcome::DefenderRetreat:   return "Retirada defensora";
        case BattleOutcome::RangedBombardment: return "Bombardeo a distancia";
        case BattleOutcome::MutualExhaustion:  return "Desgaste mutuo";
        default:                               return "Desconocido";
    }
}

/// Definición parametrizable de una categoría de unidad (basada en datos).
struct UnitDefinition {
    UnitType type = UnitType::Infantry;
    UnitDomain domain = UnitDomain::Land;
    const char* name_es = "";
    const char* short_code = "";
    const char* description_es = "";
    bool is_mechanical = false;
    bool requires_coast = false;
    std::int32_t max_hp = 100;
    std::int32_t attack = 10;
    std::int32_t defense = 10;
    float speed_px_per_hour = 3.0f;      // Píxeles de mapa por hora mundial (~11 km/px en Europa)
    std::uint8_t range_hops = 0;         // 0 = cuerpo a cuerpo; 1+ = ataque a distancia por saltos
    std::int32_t air_attack_bonus_pct = 0;
    std::int32_t anti_sub_bonus_pct = 0;
    std::int32_t production_time_seconds = 3600;
    /// Capacidad de carga anfibia que aporta cada unidad (ej.: Transporte = 8).
    std::int32_t transport_capacity = 0;
    /// Espacio de carga que ocupa cada unidad al embarcarse (0 = no embarcable).
    std::int32_t cargo_weight = 0;
    /// Coste de reclutamiento/fabricación por unidad [ALI, MAD, HIE, CAR, PET, DIN].
    std::array<std::int64_t, economy::kResourceCount> build_cost = {};
    /// Mantenimiento diario por unidad [ALI, MAD, HIE, CAR, PET, DIN].
    std::array<std::int64_t, economy::kResourceCount> upkeep_per_cycle = {};
};

/// Modificadores porcentuales enteros (100 = 1.00x) por tipo de terreno.
struct TerrainModifier {
    TerrainType type = TerrainType::Plains;
    std::int32_t land_speed_pct = 100;
    std::int32_t attacker_power_pct = 100;
    std::int32_t defender_power_pct = 100;
    std::int32_t ranged_defense_pct = 100;
};

/// Información geográfica y militar asociada a cada provincia del mundo activo.
struct ProvinceTerrainInfo {
    std::uint16_t province_id = world::kNoProvince;
    TerrainType primary_terrain = TerrainType::Plains;
    std::uint8_t flags = kTerrainPlains;
    bool has_verified_relief = false; // False en mapas reales si no hay DEM verificado
    bool has_verified_forest = false;
    bool has_verified_urban = false;
};

/// Infraestructura provincial construida con recursos y tiempo reales (cero aceleración de pago).
struct ProvinceInfrastructure {
    std::uint16_t province_id = world::kNoProvince;
    bool has_railroad = false;
    bool railroad_building = false;
    simulation::WorldTime railroad_complete_time = 0;
    simulation::EventId railroad_event_id = simulation::kInvalidEventId;
    std::int64_t railroad_token = 0;

    bool has_harbor = false;
    bool harbor_building = false;
    simulation::WorldTime harbor_complete_time = 0;
    simulation::EventId harbor_event_id = simulation::kInvalidEventId;
    std::int64_t harbor_token = 0;
};

/// Configuración integral y editable del sistema militar (sin números mágicos dispersos).
struct MilitaryConfig {
    std::array<UnitDefinition, kUnitTypeCount> units = {};
    std::array<TerrainModifier, kTerrainTypeCount> terrains = {};

    // Reglas de eficiencia de pila (inspiradas en doctrina estratégica 20/50)
    std::int32_t stack_full_efficiency_units = 20;
    std::int32_t stack_zero_efficiency_units = 50;

    // Parámetros de combate determinista
    std::int64_t combat_round_seconds = simulation::kSecondsPerHour; // 1 hora mundial por ronda
    std::int32_t combat_variance_pct = 10;     // Variación aleatoria controlada +/-10%
    std::int32_t damage_scale_pct = 24;        // Escala de daño por ronda (evita batallas instantáneas o eternas)
    std::int32_t combined_arms_bonus_pct = 12; // Bono por combinar infantería con apoyo blindado/artillería
    std::int32_t unscreened_artillery_penalty_pct = 25;
    std::int32_t amphibious_penalty_pct = 50;  // Penalización si ataca isla/costa sin ventaja naval

    // Moral y organización
    std::int32_t initial_morale = 80;
    std::int32_t initial_organization = 85;
    std::int32_t retreat_morale_threshold = 22;
    std::int32_t morale_loss_per_round = 3;
    std::int32_t isolation_morale_penalty = 8; // Rodeo real: castigo de moral por ronda de combate
    std::int32_t victory_morale_gain = 6;
    std::int32_t defeat_morale_loss = 12;
    std::int32_t org_recovery_per_day = 12;
    std::int32_t morale_recovery_per_day = 8;
    std::int32_t hp_recovery_pct_per_day = 5; // Curación al 100% del slider de Refuerzos; aplicada cada hora
    std::int32_t isolated_combat_power_pct = 65; // Rodeo real: -35% potencia (antes -18%)
    std::int32_t isolated_daily_morale_penalty = 6; // Rodeo real: desgaste diario de moral
    std::int32_t isolated_daily_supply_penalty = 15; // Rodeo real: caída diaria de suministro

    // Economía y mantenimiento
    std::int64_t upkeep_cycle_seconds = simulation::kSecondsPerDay;
    UpkeepShortagePolicy shortage_policy = UpkeepShortagePolicy::MoraleAndHpAttrition;
    std::int32_t shortage_morale_penalty = 10;
    std::int32_t shortage_hp_attrition_pct = 5;

    // Límite operativo aéreo en píxeles de mapa para un salto directo
    std::int32_t max_air_hop_distance_px = 260;
    // Límite de alcance de navegación costera directa en píxeles si no son adyacentes
    std::int32_t max_naval_hop_distance_px = 180;

    // Parámetros configurables de transporte y desembarco anfibio (Supremacy 1914 canónico)
    std::int64_t embark_time_seconds = 10800;             // 3 h para embarcar tropas en costa abierta
    std::int64_t disembark_time_seconds = 10800;          // 3 h para desembarcar en costa amiga sin puerto
    std::int32_t hostile_landing_extra_time_pct = 50;     // +50 % de tiempo si la costa es enemiga (4.5 h)
    std::int32_t landing_defender_vulnerability_pct = 35; // +35 % daño recibido por buques/tropas al desembarcar
    std::int32_t landing_attacker_power_pct = 75;         // 75 % potencia ofensiva en asalto anfibio
    std::int32_t sinking_cargo_loss_pct = 75;             // 75 % bajas de tropas embarcadas si se hunde el transporte
    std::int32_t sinking_morale_penalty = 30;             // Penalización moral para supervivientes de un hundimiento
    std::int32_t embark_damage_spill_pct = 25;            // 25 % del daño recibido por un transporte afecta a su carga
    std::int32_t sea_morale_loss_per_day = 4;             // Pérdida diaria de moral en el mar para transportes/tropas embarcadas
    std::int32_t sea_morale_min_floor = 10;               // Suelo mínimo de moral por desgaste de travesía marítima

    // Reglas de movimiento entre regiones, daño, marcha forzada e infraestructura anti-P2W
    std::int32_t own_territory_speed_pct = 100;
    std::int32_t allied_territory_speed_pct = 100;
    std::int32_t enemy_territory_speed_pct = 35; // 12.5/36 km/h ≈ 35 % en territorio enemigo o sin paso
    std::int32_t low_hp_slowdown_threshold_pct = 80;
    std::int32_t low_hp_min_speed_pct = 50;

    std::int32_t forced_march_speed_bonus_pct = 50; // +50 % velocidad en marchas terrestres sin ferrocarril
    std::int64_t forced_march_tick_seconds = simulation::kSecondsPerHour;
    std::int32_t forced_march_hp_attrition_pct = 0;  // Supremacy 1914: sin desgaste de HP en marcha forzada
    std::int32_t forced_march_org_loss_per_hour = 0; // Supremacy 1914: sin pérdida de org en marcha forzada
    std::int32_t forced_march_min_hp_pct = 0;
    std::int32_t forced_march_morale_loss_per_hour = 5; // 5 % moral por hora en marcha forzada
    std::int32_t forced_march_min_morale_pct = 15;      // Se detiene automáticamente al <= 15 % moral

    std::int32_t railroad_speed_pct = 250;           // 90/36 km/h = 250 % en ferrocarril operativo (Supremacy 1914)
    std::int32_t connected_railroad_speed_pct = 250; // 250 % en corredor ferroviario continuo (Supremacy 1914)
    std::int32_t railroad_terrain_mitigation_pct = 75; // El ferrocarril mitiga el 75 % de la penalización por terreno
    float railroad_max_base_speed_px_h = 16.4f;      // Tope ~180 km/h (Blindado 72 km/h × 2.5)
    std::int64_t railroad_build_time_seconds = 129600; // 36 h / 1.5 d (mitad del tiempo canónico)
    std::array<std::int64_t, economy::kResourceCount> railroad_build_cost = {0, 0, 18, 24, 16, 0, 0, 120};
    std::array<std::int64_t, economy::kResourceCount> railroad_upkeep_per_day = {0, 0, 0, 0, 2, 0, 0, 1};

    std::int32_t harbor_amphibious_time_pct = 50;     // -50 % tiempo de embarque y desembarco (1.5 h / 2.25 h)
    std::int32_t harbor_naval_departure_bonus_pct = 20; // +20 % velocidad de salida/llegada en puertos operativos
    float map_km_per_px = 11.0f;                      // Escala geográfica de referencia (~11 km/px en Europa 1914)
    std::int64_t harbor_build_time_seconds = 129600; // 36 h / 1.5 d (mitad del tiempo canónico)
    std::array<std::int64_t, economy::kResourceCount> harbor_build_cost = {0, 0, 24, 16, 6, 0, 0, 100};

    // Posturas de combate, guarniciones y bonos tácticos
    std::int32_t posture_offensive_atk_pct = 10;
    std::int32_t posture_offensive_def_pct = -8;
    std::int32_t posture_defensive_def_pct = 10;
    std::int32_t posture_passive_retreat_bonus = 18;
    std::int32_t garrison_max_def_bonus_pct = 12;

    // Operaciones aéreas, autonomía y reabastecimiento
    std::int64_t air_ops_tick_seconds = simulation::kSecondsPerHour;
    std::int32_t air_fuel_burn_patrol_per_h = 8;
    std::int32_t air_fuel_burn_intercept_per_h = 10;
    std::int32_t air_fuel_burn_strike = 12;
    std::int32_t air_fuel_refuel_per_h = 20;
    std::int32_t air_rtb_threshold_pct = 20;
    std::int32_t air_resupply_range_px = 280;
    std::int32_t land_resupply_max_hops = 6;
    std::int32_t interceptor_damage_reduction_pct = 35;
    std::int32_t balloon_spotter_bonus_pct = 12;

    // Combate por contacto en carretera y mecánica de artillería (Supremacy 1914)
    float road_contact_radius_px = 4.0f; // contacto medido (~4 px), sin burbuja de intercepcion de ~200 km
    float merge_max_distance_px = 10.0f; // Fusión estricta solo si las fuerzas están muy cerca
    float artillery_range_px = 0.0f;     // <=0: calibrado según distancia media entre provincias
    float railroad_gun_range_px = 0.0f;  // <=0: 2.1x artillería estándar
    float naval_bombard_range_px = 0.0f; // <=0: calibrado según flota/costa
    float bombard_splash_radius_px = 10.0f;
    std::int32_t bombard_splash_pct = 30;
    std::int64_t bombard_kill_reset_seconds = 60;
};

/// Resultado de selección exacta sobre un tramo de conexión (carretera/vía) o nodo ciudad.
struct RoadPointPick {
    bool valid = false;
    bool on_road = false;
    bool is_water = false;
    float world_x = 0.0f;
    float world_y = 0.0f;
    std::uint16_t edge_u = world::kNoProvince;
    std::uint16_t edge_v = world::kNoProvince;
    std::uint16_t province_id = world::kNoProvince;
    std::int32_t edge_progress_pct = 0; // 0..100 desde edge_u hacia edge_v
    std::uint32_t naval_edge_u = kInvalidNavalNode;
    std::uint32_t naval_edge_v = kInvalidNavalNode;
    std::uint32_t naval_node_id = kInvalidNavalNode;
};

/// Grupo de unidades del mismo tipo agrupadas dentro de un ejército.
struct UnitGroup {
    std::uint32_t unit_id = kInvalidMilitaryId;
    std::uint8_t owner_nation = world::kNoNation;
    UnitType type = UnitType::Infantry;
    std::int32_t quantity = 0;
    std::int32_t hp_total = 0;
    std::int32_t experience = 0; // 0..100 (se conserva durante embarque y desembarco)
    OperationalState state = OperationalState::Active;
    std::int32_t hp_recovery_rem = 0; // Acumulador transitorio de curación horaria (0..9999), no serializado
};

/// Fuerza terrestre embarcada dentro de una flota de transporte.
/// Mientras permanece aquí, sus unidades no existen duplicadas en tierra.
struct EmbarkedForce {
    std::uint32_t army_id = kInvalidMilitaryId; // ID estable de la fuerza terrestre transportada
    std::string name;
    std::uint8_t owner_nation = world::kNoNation;
    std::int32_t morale = 80;
    std::int32_t organization = 85;
    std::int32_t experience = 0;
    std::int32_t supply_pct = 100;
    AmphibiousState amphibious_state = AmphibiousState::Embarked;
    std::vector<UnitGroup> units;

    std::int32_t total_quantity() const noexcept {
        std::int32_t sum = 0;
        for (const UnitGroup& g : units) sum += g.quantity;
        return sum;
    }

    std::int32_t total_hp() const noexcept {
        std::int32_t sum = 0;
        for (const UnitGroup& g : units) sum += g.hp_total;
        return sum;
    }

    std::int32_t cargo_weight_used(const MilitaryConfig& cfg) const noexcept {
        std::int32_t sum = 0;
        for (const UnitGroup& g : units) {
            if (g.quantity > 0 && g.hp_total > 0) {
                sum += g.quantity * cfg.units[static_cast<std::size_t>(g.type)].cargo_weight;
            }
        }
        return sum;
    }
};

/// Operación anfibia activa programada por evento discreto.
struct AmphibiousOperation {
    std::uint32_t op_id = kInvalidMilitaryId;
    bool is_disembark = false; // false = embarque, true = desembarco
    std::uint32_t transport_army_id = kInvalidMilitaryId;
    std::uint32_t land_army_id = kInvalidMilitaryId;
    std::uint16_t province_id = world::kNoProvince;
    UnitType unit_type = UnitType::Infantry;
    std::int32_t requested_quantity = 0; // 0 = fuerza completa
    bool hostile_landing = false;
    AmphibiousState state = AmphibiousState::None;
    simulation::WorldTime start_time = 0;
    simulation::WorldTime eta_time = 0;
    std::int64_t token = 0;
    simulation::EventId event_id = simulation::kInvalidEventId;
};

/// Ejército compuesto por uno o varios grupos de unidades del mismo dominio.
struct Army {
    std::uint32_t id = kInvalidMilitaryId;
    std::string name;
    std::uint8_t owner_nation = world::kNoNation;
    UnitDomain domain = UnitDomain::Land;

    std::uint16_t location_province = world::kNoProvince;
    std::uint16_t origin_province = world::kNoProvince;
    std::uint16_t destination_province = world::kNoProvince;
    std::vector<std::uint16_t> route;
    std::size_t route_index = 0;
    /// Sub-nodos discretos del tramo terrestre actual (centro -> medio A -> frontera -> medio B -> centro B).
    struct LandSubNode {
        float x = 0.0f;
        float y = 0.0f;
        std::uint16_t province_id = world::kNoProvince;
        bool is_border_cross = false;
    };
    std::vector<LandSubNode> sub_nodes;
    std::size_t sub_node_index = 0;
    // Estado de navegación estrictamente marítima (solo unidades navales)
    std::uint32_t naval_node_id = kInvalidNavalNode;
    float nav_x = 0.0f;
    float nav_y = 0.0f;
    std::vector<std::uint32_t> naval_route;
    std::size_t naval_route_index = 0;
    float hop_start_x = 0.0f;
    float hop_start_y = 0.0f;
    float hop_end_x = 0.0f;
    float hop_end_y = 0.0f;
    // Posición continua sobre tramo marítimo (análogo a road_hold / road_goal en tierra)
    bool has_naval_hold_pos = false;
    std::uint32_t naval_edge_u = kInvalidNavalNode;
    std::uint32_t naval_edge_v = kInvalidNavalNode;
    bool has_naval_goal_pos = false;
    float naval_goal_x = 0.0f;
    float naval_goal_y = 0.0f;
    std::uint32_t naval_goal_edge_u = kInvalidNavalNode;
    std::uint32_t naval_goal_edge_v = kInvalidNavalNode;
    simulation::WorldTime move_start_time = 0;
    simulation::WorldTime move_eta_time = 0;
    std::int64_t move_token = 0;
    simulation::EventId move_event_id = simulation::kInvalidEventId;
    // Cruce fronterizo discreto dentro del salto (A -> frontera -> B sin anticipar ocupación de ciudad)
    float border_cross_x = 0.0f;
    float border_cross_y = 0.0f;
    bool has_border_cross = false;
    simulation::WorldTime hop_border_time = 0;
    std::int64_t border_token = 0;
    simulation::EventId border_event_id = simulation::kInvalidEventId;
    // Posición real en carretera tras combate por contacto o cancelación en tránsito
    float road_hold_x = 0.0f;
    float road_hold_y = 0.0f;
    bool has_road_hold_pos = false;
    std::uint16_t road_edge_u = world::kNoProvince;
    std::uint16_t road_edge_v = world::kNoProvince;
    // Destino libre en carretera o punto exacto dentro de provincia (desacople unidad-ciudad)
    bool has_road_goal_pos = false;
    float road_goal_x = 0.0f;
    float road_goal_y = 0.0f;
    std::uint16_t road_goal_province = world::kNoProvince;
    std::uint16_t road_goal_edge_u = world::kNoProvince;
    std::uint16_t road_goal_edge_v = world::kNoProvince;
    // Embarque / desembarco automático (estilo Supremacy 1914)
    bool is_auto_transport = false;
    bool auto_embark_pending = false;
    std::uint16_t auto_embark_dest_province = world::kNoProvince;
    std::uint16_t auto_embark_final_province = world::kNoProvince;
    std::uint32_t auto_embark_from_node = kInvalidNavalNode;
    std::uint32_t auto_embark_to_node = kInvalidNavalNode;
    bool auto_disembark_pending = false;
    std::uint16_t auto_disembark_province = world::kNoProvince;
    std::uint16_t auto_disembark_final_province = world::kNoProvince;
    // Intercepción analítica predictiva por contacto en carretera
    std::int64_t contact_token = 0;
    simulation::EventId contact_event_id = simulation::kInvalidEventId;
    std::uint32_t contact_target_army_id = kInvalidMilitaryId;
    // Comando Delay (Supremacy 1914): salida diferida y sincronización de llegadas
    simulation::WorldTime delay_until_time = 0;
    std::uint16_t delayed_destination_province = world::kNoProvince;
    bool delayed_attack_move = false;
    std::int64_t delay_token = 0;
    simulation::EventId delay_event_id = simulation::kInvalidEventId;
    // Bombardeo horario continuo sin entrada en cuerpo a cuerpo
    bool bombard_active = false;
    std::uint16_t bombard_target_province = world::kNoProvince;
    std::uint32_t bombard_target_army_id = kInvalidMilitaryId;
    float bombard_target_x = 0.0f;
    float bombard_target_y = 0.0f;
    simulation::WorldTime bombard_next_fire_time = 0;
    std::int64_t bombard_token = 0;
    simulation::EventId bombard_event_id = simulation::kInvalidEventId;
    std::int32_t bombard_rounds_fired = 0;

    std::int32_t morale = 80;       // 0..100
    std::int32_t organization = 85; // 0..100
    std::int32_t experience = 0;    // 0..100
    std::int32_t supply_pct = 100;  // 0..100
    bool isolated = false;
    bool in_supply_range = true;
    bool forced_march = false;
    std::int64_t forced_march_token = 0;
    simulation::EventId forced_march_event_id = simulation::kInvalidEventId;
    OperationalState state = OperationalState::Active;
    AmphibiousState amphibious_state = AmphibiousState::None;
    CombatPosture posture = CombatPosture::Defensive;
    bool attack_move = false;
    bool garrison_mode = false;
    std::uint16_t garrison_province = world::kNoProvince;
    std::int32_t garrison_entrench_hours = 0;
    std::vector<std::uint16_t> waypoints;
    std::vector<std::uint32_t> naval_waypoints;
    AirMission air_mission = AirMission::None;
    std::uint16_t air_mission_province = world::kNoProvince;
    std::uint16_t home_airbase_province = world::kNoProvince;
    std::int32_t air_autonomy_pct = 100;
    std::int32_t patrol_radius_px = 120;
    std::uint32_t active_battle_id = kInvalidMilitaryId;
    std::uint32_t linked_transport_id = kInvalidMilitaryId; // Solo si prepara embarque

    std::vector<UnitGroup> units;
    std::vector<EmbarkedForce> embarked_forces; // Carga embarcada en flotas con transportes
    std::int32_t total_losses = 0;
    bool awaiting_spoil_decision = false;
    std::uint16_t general_id = kInvalidGeneralId;

    std::int32_t transport_capacity_total(const MilitaryConfig& cfg) const noexcept {
        std::int32_t sum = 0;
        for (const UnitGroup& g : units) {
            if (g.quantity > 0 && g.hp_total > 0) {
                sum += g.quantity * cfg.units[static_cast<std::size_t>(g.type)].transport_capacity;
            }
        }
        return sum;
    }

    std::int32_t cargo_used(const MilitaryConfig& cfg) const noexcept {
        std::int32_t sum = 0;
        for (const EmbarkedForce& ef : embarked_forces) {
            sum += ef.cargo_weight_used(cfg);
        }
        return sum;
    }

    std::int32_t embarked_unit_count() const noexcept {
        std::int32_t sum = 0;
        for (const EmbarkedForce& ef : embarked_forces) {
            sum += ef.total_quantity();
        }
        return sum;
    }

    bool is_carrying_troops() const noexcept {
        return embarked_unit_count() > 0;
    }

    std::int32_t total_quantity() const noexcept {
        std::int32_t sum = 0;
        for (const UnitGroup& g : units) {
            sum += g.quantity;
        }
        return sum;
    }

    std::int32_t total_hp() const noexcept {
        std::int32_t sum = 0;
        for (const UnitGroup& g : units) {
            sum += g.hp_total;
        }
        return sum;
    }

    std::int32_t max_hp_total(const MilitaryConfig& cfg) const noexcept {
        std::int32_t sum = 0;
        for (const UnitGroup& g : units) {
            sum += g.quantity * cfg.units[static_cast<std::size_t>(g.type)].max_hp;
        }
        return sum;
    }

    bool is_alive() const noexcept {
        return state != OperationalState::Destroyed && !awaiting_spoil_decision && total_quantity() > 0;
    }
};

/// Orden activa de reclutamiento o fabricación en curso.
struct ProductionOrder {
    std::uint32_t order_id = kInvalidMilitaryId;
    std::uint8_t nation_id = world::kNoNation;
    std::uint16_t province_id = world::kNoProvince;
    UnitType unit_type = UnitType::Infantry;
    std::int32_t quantity = 0;
    simulation::WorldTime start_time = 0;
    simulation::WorldTime completion_time = 0;
    simulation::EventId event_id = simulation::kInvalidEventId;
    std::array<std::int64_t, economy::kResourceCount> paid_cost = {};
};

/// Enfrentamiento activo procesado por eventos discretos.
struct ActiveBattle {
    std::uint32_t battle_id = kInvalidMilitaryId;
    std::uint16_t province_id = world::kNoProvince;
    std::uint32_t attacker_army_id = kInvalidMilitaryId;
    std::uint32_t defender_army_id = kInvalidMilitaryId;
    std::uint8_t attacker_nation = world::kNoNation;
    std::uint8_t defender_nation = world::kNoNation;
    UnitDomain domain = UnitDomain::Land;
    TerrainType terrain = TerrainType::Plains;
    std::int32_t defender_bonus_pct = 0;
    std::int32_t rounds = 0;
    std::int64_t round_token = 0;
    simulation::WorldTime start_time = 0;
    std::int32_t attacker_morale_start = 0;
    std::int32_t defender_morale_start = 0;
    std::array<std::int32_t, kUnitTypeCount> attacker_losses = {};
    std::array<std::int32_t, kUnitTypeCount> defender_losses = {};
    bool is_amphibious_assault = false;
    bool target_is_landing = false;
    bool is_road_skirmish = false;
    float battle_x = 0.0f;
    float battle_y = 0.0f;
    simulation::EventId next_event_id = simulation::kInvalidEventId;
};

/// Informe histórico compacto de batalla o bombardeo.
struct BattleReport {
    std::uint32_t battle_id = kInvalidMilitaryId;
    std::uint16_t province_id = world::kNoProvince;
    std::uint16_t target_province_id = world::kNoProvince;
    UnitDomain domain = UnitDomain::Land;
    bool is_ranged_strike = false;
    std::uint8_t attacker_nation = world::kNoNation;
    std::uint8_t defender_nation = world::kNoNation;
    std::uint32_t attacker_army_id = kInvalidMilitaryId;
    std::uint32_t defender_army_id = kInvalidMilitaryId;
    simulation::WorldTime start_time = 0;
    simulation::WorldTime end_time = 0;
    std::int32_t rounds = 0;
    TerrainType terrain = TerrainType::Plains;
    std::int32_t defender_bonus_pct = 0;
    std::int32_t attacker_morale_start = 0;
    std::int32_t defender_morale_start = 0;
    std::array<std::int32_t, kUnitTypeCount> attacker_losses = {};
    std::array<std::int32_t, kUnitTypeCount> defender_losses = {};
    std::int32_t attacker_total_lost = 0;
    std::int32_t defender_total_lost = 0;
    BattleOutcome outcome = BattleOutcome::Ongoing;
    bool province_captured = false;
    bool is_amphibious_assault = false;
    std::int32_t embarked_casualties = 0;
    float impact_x = 0.0f;
    float impact_y = 0.0f;
};

/// Registro histórico de cambio territorial por ocupación militar.
struct TerritoryChangeRecord {
    std::uint32_t change_id = kInvalidMilitaryId;
    simulation::WorldTime world_time = 0;
    std::uint16_t province_id = world::kNoProvince;
    std::uint8_t previous_owner = world::kNoNation;
    std::uint8_t new_owner = world::kNoNation;
    std::uint32_t army_id = kInvalidMilitaryId;
    std::uint32_t battle_id = kInvalidMilitaryId;
};

/// Elemento individual seleccionable (barco o aeronave) capturado tras la derrota total de una nación.
struct ConflictSpoilItem {
    std::uint32_t item_id = kInvalidMilitaryId;
    std::uint32_t source_army_id = kInvalidMilitaryId;
    UnitDomain domain = UnitDomain::Naval;
    UnitType unit_type = UnitType::Cruiser;
    std::int32_t hp = 0;
    std::int32_t experience = 0;
    std::uint16_t location_province = world::kNoProvince;
    std::uint32_t naval_node_id = kInvalidNavalNode;
    float nav_x = 0.0f;
    float nav_y = 0.0f;
    bool keep = true;
    bool resolved = false;
    char unit_label[48] = {};
};

/// Registro histórico y operativo de la derrota total / anexión de una nación en conflicto.
struct ConflictDefeatRecord {
    std::uint32_t defeat_id = kInvalidMilitaryId;
    simulation::WorldTime world_time = 0;
    std::uint8_t defeated_nation = world::kNoNation;
    std::uint8_t victor_nation = world::kNoNation;
    std::uint16_t last_province_id = world::kNoProvince;
    std::int32_t disbanded_land_units = 0;
    std::int32_t disbanded_land_armies = 0;
    std::int32_t cancelled_production_orders = 0;
    bool spoils_resolved = true;
    std::vector<ConflictSpoilItem> spoils;
};

/// Diagnósticos de rendimiento e integridad del sistema militar.
struct MilitaryDiagnostics {
    std::uint64_t total_units_created = 0;
    std::uint64_t total_units_destroyed = 0;
    std::uint64_t armies_created = 0;
    std::uint64_t armies_merged = 0;
    std::uint64_t armies_split = 0;
    std::uint64_t moves_ordered = 0;
    std::uint64_t moves_completed = 0;
    std::uint64_t moves_cancelled = 0;
    std::uint64_t invalid_routes_rejected = 0;
    std::uint64_t battles_started = 0;
    std::uint64_t battles_finished = 0;
    std::uint64_t ranged_strikes = 0;
    std::uint64_t retreats_triggered = 0;
    std::uint64_t occupations_completed = 0;
    std::uint64_t upkeep_cycles = 0;
    std::uint64_t upkeep_shortages = 0;
    std::uint64_t insufficient_funds_rejections = 0;
    std::uint64_t embark_completed = 0;
    std::uint64_t embark_rejected = 0;
    std::uint64_t disembark_completed = 0;
    std::uint64_t amphibious_interrupted = 0;
    std::uint64_t embarked_losses_from_sinking = 0;
    std::uint64_t forced_marches_activated = 0;
    std::uint64_t forced_march_ticks = 0;
    std::uint64_t neutral_trespass_wars = 0;
    std::uint64_t railroads_built = 0;
    std::uint64_t harbors_built = 0;
    std::uint64_t air_interceptions = 0;
    std::uint64_t air_patrol_sweeps = 0;
    std::uint64_t air_rtb_triggered = 0;
    std::uint64_t waypoints_chained = 0;
    std::uint64_t attack_moves_engaged = 0;
    std::uint64_t units_reorganized = 0;
    std::uint64_t garrison_assignments = 0;
    std::uint64_t recon_reports_generated = 0;
    std::uint64_t delays_scheduled = 0;
    std::uint64_t synchronizations_ordered = 0;
    std::uint64_t persistent_bombard_ticks = 0;
    std::uint64_t last_event_us = 0;
    std::uint64_t military_checksum = 0;
};

/// Instantánea compacta serializable del estado de carga y operaciones anfibias
/// preparada para futura integración con el sistema de guardado/carga.
struct MilitaryTransportSnapshot {
    std::uint32_t fleet_army_id = kInvalidMilitaryId;
    std::vector<EmbarkedForce> embarked_forces;
    AmphibiousState fleet_state = AmphibiousState::None;
};

/// Desglose legible de fuerza militar calculada para un ejército.
struct ArmyStrengthBreakdown {
    std::int32_t raw_attack = 0;
    std::int32_t raw_defense = 0;
    std::int32_t effective_attack = 0;
    std::int32_t effective_defense = 0;
    std::int32_t stack_efficiency_pct = 100;
    std::int32_t morale_factor_pct = 100;
    std::int32_t combined_arms_pct = 0;
    std::int32_t terrain_attack_pct = 100;
    std::int32_t terrain_defense_pct = 100;
    std::int32_t general_attack_pct = 0;
    std::int32_t general_defense_pct = 0;
    std::int32_t general_speed_pct = 0;
    std::int32_t max_range_hops = 0;
    float slowest_speed_px_h = 0.0f;
};

} // namespace engine::military

#endif // ENGINE_MILITARY_MILITARY_TYPES_HPP
