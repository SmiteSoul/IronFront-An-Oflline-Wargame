#ifndef ENGINE_MILITARY_MILITARY_SYSTEM_HPP
#define ENGINE_MILITARY_MILITARY_SYSTEM_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "engine/core/error.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/geo/geo_projector.hpp"
#include "engine/geo/geo_scale.hpp"
#include "engine/geo/geo_types.hpp"
#include "engine/military/generals_data.hpp"
#include "engine/military/military_data.hpp"
#include "engine/military/military_types.hpp"
#include "engine/military/naval_graph.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/world/world_types.hpp"

namespace engine::military {

/// Sistema militar determinista y monohilo controlado exclusivamente por eventos
/// discretos de `SimulationManager`. Gestiona unidades, ejércitos, movimiento por
/// grafo, combate terrestre/naval/aéreo/a distancia, moral, ocupación y mantenimiento.
class MilitarySystem final : public simulation::ISimulationSubsystem {
public:
    MilitarySystem() = default;

    std::uint16_t subsystem_id() const noexcept override { return kMilitarySubsystemId; }
    const char* subsystem_name() const noexcept override { return "Sistema Militar"; }

    /// Inicializa el sistema militar acoplado al mundo, la simulación y la economía.
    /// Si `spawn_initial_garrisons` es true, despliega guarniciones iniciales modestas
    /// para inspección y prueba inmediata sin alterar las reservas económicas iniciales.
    core::Error initialize(
        world::WorldMap& world,
        simulation::SimulationManager& sim,
        economy::EconomySystem& econ,
        const MilitaryConfig& config = make_default_military_config(),
        const geo::RealScenarioPeriod* real_period = nullptr,
        const geo::RealMapContext* real_ctx = nullptr,
        bool spawn_initial_garrisons = true) noexcept;

    void reset() noexcept;

    /// Despachado exclusivamente por SimulationScheduler al dispararse un evento militar.
    void on_simulation_event(
        const simulation::SimulationEvent& event,
        const simulation::SimulationTick& tick) override;

    // --- Consultas de configuración, terreno y escala geográfica unificada ---
    const MilitaryConfig& config() const noexcept { return config_; }
    MilitaryConfig& mutable_config() noexcept { return config_; }
    void set_geo_scale(const geo::GeoScaleEngine& scale) noexcept;
    const geo::GeoScaleEngine& geo_scale() const noexcept { return geo_scale_; }
    double province_dist_km(std::uint16_t a, std::uint16_t b) const noexcept;
    const ProvinceTerrainInfo* province_terrain(std::uint16_t province_id) const noexcept;
    TerrainModifier terrain_modifier_for_province(std::uint16_t province_id) const noexcept;

    /// Comprueba si el mapa visual requiere volver a hornearse tras una ocupación.
    bool consume_map_dirty_flag() noexcept {
        const bool dirty = map_dirty_;
        map_dirty_ = false;
        return dirty;
    }

    // --- Economía y producción de unidades ---
    std::array<std::int64_t, economy::kResourceCount> calculate_unit_cost(
        UnitType type,
        std::int32_t quantity) const noexcept;

    bool can_afford_units(
        std::uint8_t nation_id,
        UnitType type,
        std::int32_t quantity) const noexcept;

    /// Ordena reclutar/fabricar unidades comprobando propiedad, costa (navales) y fondos.
    /// Nunca gasta recursos inexistentes. Programa evento de finalización.
    core::Error order_unit_production(
        std::uint8_t nation_id,
        std::uint16_t province_id,
        UnitType type,
        std::int32_t quantity,
        std::uint32_t* out_order_id = nullptr) noexcept;

    /// Cancela una orden de producción militar pendiente, cancela su evento y reembolsa un porcentaje real.
    core::Error cancel_production_order(
        std::uint32_t order_id,
        std::int32_t refund_pct = 75) noexcept;

    /// Crea unidades directamente (uso para pruebas automatizadas o guarnición inicial).
    core::Error spawn_units_direct(
        std::uint8_t nation_id,
        std::uint16_t province_id,
        UnitType type,
        std::int32_t quantity,
        std::uint32_t* out_army_id = nullptr,
        const char* custom_name = nullptr) noexcept;

    // --- Gestión de ejércitos ---
    core::Error create_empty_army(
        std::uint8_t nation_id,
        std::uint16_t province_id,
        UnitDomain domain,
        const char* name,
        std::uint32_t& out_army_id) noexcept;

    core::Error split_army(
        std::uint32_t source_army_id,
        UnitType type_to_split,
        std::int32_t quantity_to_split,
        std::uint32_t& out_new_army_id) noexcept;

    core::Error split_army_batch(
        std::uint32_t source_army_id,
        const std::vector<std::pair<UnitType, std::int32_t>>& items,
        const char* new_name,
        std::uint32_t& out_new_army_id) noexcept;

    core::Error merge_armies(
        std::uint32_t target_army_id,
        std::uint32_t source_army_id) noexcept;

    bool destroy_army(std::uint32_t army_id) noexcept;

    /// Compacta armies_ eliminando los ejércitos Destroyed (basura acumulada
    /// que no se vaciaba y desbordaba el vector con el tiempo).
    void compact_destroyed_armies() noexcept;

    ArmyStrengthBreakdown evaluate_army_strength(
        std::uint32_t army_id,
        bool is_attacking,
        std::uint16_t battle_province = world::kNoProvince) const noexcept;

    /// Desglose de potencia exclusivamente a distancia para unidades con alcance > 0 en rango del objetivo.
    ArmyStrengthBreakdown evaluate_ranged_bombard_strength(
        std::uint32_t army_id,
        float target_dist_px,
        std::uint16_t target_province = world::kNoProvince) const noexcept;

    /// Alcance real de bombardeo en píxeles de mapa y en kilómetros reales (motor geográfico unificado).
    float unit_bombard_range_px(UnitType type) const noexcept;
    float army_bombard_range_px(std::uint32_t army_id) const noexcept;
    float unit_bombard_range_km(UnitType type) const noexcept;
    float army_bombard_range_km(std::uint32_t army_id) const noexcept;

    /// Alcance visual (radio exterior de detección / radio interior de identificación en km)
    /// y detección de ejércitos respetando niebla de guerra y sigilo submarino (Supremacy 1914).
    float unit_view_range_km(UnitType type) const noexcept;
    float army_view_range_km(std::uint32_t army_id) const noexcept;
    float army_identify_range_km(std::uint32_t army_id) const noexcept;
    float air_operational_range_km(UnitType type) const noexcept;
    bool is_army_detected_by_nation(
        std::uint32_t target_army_id,
        std::uint8_t observer_nation,
        bool* out_identified = nullptr) const noexcept;

    /// Consulta el coste de mantenimiento diario total de una nación.
    std::array<std::int64_t, economy::kResourceCount> nation_upkeep(
        std::uint8_t nation_id) const noexcept;

    // --- Movimiento y rutas por grafo ---
    core::Error find_route(
        std::uint32_t army_id,
        std::uint16_t destination_province,
        std::vector<std::uint16_t>& out_route,
        float& out_distance_px,
        std::int64_t& out_travel_seconds) const noexcept;

    core::Error issue_move_order(
        std::uint32_t army_id,
        std::uint16_t destination_province) noexcept;

    /// Orden de movimiento libre a un tramo exacto de conexión, nodo ciudad o agua con auto-embarque.
    core::Error issue_move_order_to_point(
        std::uint32_t army_id,
        float world_x,
        float world_y,
        float max_road_snap_px = 28.0f) noexcept;

    /// Proyecta una coordenada del mapa sobre la conexión de carretera o nodo más cercano para el ejército.
    RoadPointPick snap_world_point_for_army(
        std::uint32_t army_id,
        float world_x,
        float world_y,
        float max_road_snap_px = 28.0f) const noexcept;

    /// Previsualiza la ruta exacta hacia una coordenada (tramo de carretera, nodo o agua).
    core::Error preview_move_to_point(
        std::uint32_t army_id,
        float world_x,
        float world_y,
        float max_road_snap_px,
        RoadPointPick& out_pick,
        std::vector<std::pair<float, float>>& out_polyline,
        std::int64_t& out_travel_seconds,
        float& out_distance_px) const;

    core::Error change_move_destination(
        std::uint32_t army_id,
        std::uint16_t new_destination_province) noexcept;

    bool cancel_move_order(std::uint32_t army_id) noexcept;

    /// Cancela marchas en tránsito cuyo destino o tramo siguiente pasó a un dueño neutral sin permiso.
    void cancel_invalid_neutral_transits_to(
        std::uint16_t province_id,
        std::uint8_t new_owner) noexcept;

    /// Cancela todas las órdenes activas del ejército (ruta, waypoints, misión aérea, marcha forzada, anfibia).
    bool cancel_all_orders(std::uint32_t army_id) noexcept;

    /// Activa o desactiva la marcha forzada (+50 % velocidad con -5 % moral/hora).
    core::Error set_forced_march(std::uint32_t army_id, bool enabled) noexcept;

    /// Postura de combate (Pasiva, Defensiva, Ofensiva).
    core::Error set_combat_posture(std::uint32_t army_id, CombatPosture posture) noexcept;

    /// Gestión de guarnición estacionaria (bonificación de atrincheramiento al permanecer en la provincia).
    core::Error set_garrison_mode(
        std::uint32_t army_id,
        bool enabled,
        std::uint16_t assigned_province = world::kNoProvince) noexcept;

    /// Reorganización y reasignación de ejércitos.
    core::Error rename_army(std::uint32_t army_id, const char* new_name) noexcept;
    core::Error reassign_army_base(std::uint32_t army_id, std::uint16_t base_province) noexcept;
    core::Error transfer_units_between_armies(
        std::uint32_t source_army_id,
        std::uint32_t target_army_id,
        UnitType type,
        std::int32_t quantity) noexcept;

    /// Movimiento con ataque (ataca enemigos encontrados y reanuda la ruta/waypoints).
    core::Error issue_attack_move_order(
        std::uint32_t army_id,
        std::uint16_t destination_province) noexcept;

    /// Orden de marcha diferida (comando Delay de Supremacy 1914).
    core::Error issue_delayed_move_order(
        std::uint32_t army_id,
        std::uint16_t destination_province,
        std::int64_t delay_seconds,
        bool attack_move = false) noexcept;

    /// Pospone o reprograma la marcha actual / pendiente para partir en `delay_seconds`.
    core::Error set_move_delay(
        std::uint32_t army_id,
        std::int64_t delay_seconds) noexcept;

    /// Sincroniza múltiples ejércitos para llegar simultáneamente al mismo destino calculando sus Delays.
    core::Error synchronize_armies_arrival(
        const std::vector<std::uint32_t>& army_ids,
        std::uint16_t destination_province,
        bool attack_move = false) noexcept;

    /// Waypoints y rutas encadenadas terrestres/aéreas.
    core::Error append_waypoint(std::uint32_t army_id, std::uint16_t province_id) noexcept;
    bool clear_waypoints(std::uint32_t army_id) noexcept;
    core::Error issue_waypoint_route(
        std::uint32_t army_id,
        const std::vector<std::uint16_t>& waypoints,
        bool attack_move = false) noexcept;

    /// Waypoints estrictamente marítimos para flotas.
    core::Error append_naval_waypoint(std::uint32_t army_id, std::uint32_t node_id) noexcept;

    /// Operaciones aéreas: patrulla, intercepción, autonomía y alcance de reabastecimiento.
    core::Error issue_air_patrol_order(
        std::uint32_t army_id,
        std::uint16_t target_province,
        std::int32_t radius_px = 120) noexcept;
    core::Error issue_air_intercept_order(
        std::uint32_t army_id,
        std::uint16_t target_province) noexcept;
    bool cancel_air_mission(std::uint32_t army_id) noexcept;
    bool is_province_in_air_range(std::uint32_t army_id, std::uint16_t target_province) const noexcept;
    bool is_railroad_gun_army(const Army& army) const noexcept;
    bool is_observation_balloon_only(const Army& army) const noexcept;
    void run_air_ops_tick_now(simulation::WorldTime now) noexcept;

    /// Velocidad efectiva actual (px/h) considerando salud (<80 %), marcha forzada, territorio y ferrocarril.
    float effective_army_speed_px_h(
        std::uint32_t army_id,
        std::uint16_t in_province = world::kNoProvince) const noexcept;
    /// Velocidad efectiva aproximada en km/h según la escala del mapa.
    std::int32_t effective_army_speed_kmh(
        std::uint32_t army_id,
        std::uint16_t in_province = world::kNoProvince) const noexcept;
    /// Tiempo restante total estimado (segundos) hasta el destino actual del ejército o flota.
    std::int64_t remaining_route_seconds(
        std::uint32_t army_id,
        simulation::WorldTime now) const noexcept;

    /// Consulta el punto de cruce fronterizo y distancia de carretera entre dos provincias vecinas.
    bool land_hop_crossing_point(
        std::uint16_t from_pid,
        std::uint16_t to_pid,
        float& out_bx,
        float& out_by) const noexcept;
    float land_hop_distance_px(std::uint16_t from_pid, std::uint16_t to_pid) const noexcept;

    /// Devuelve los puntos discretos de la ruta terrestre/aérea activa pasando por sub-nodos fronterizos.
    void army_route_polyline(
        std::uint32_t army_id,
        simulation::WorldTime now,
        std::vector<std::pair<float, float>>& out_pts) const;

    // --- Infraestructura provincial anti pay-to-win (ferrocarriles y puertos) ---
    const ProvinceInfrastructure* province_infrastructure(std::uint16_t province_id) const noexcept;
    bool nation_has_coal_for_rail(std::uint8_t nation_id) const noexcept;
    bool is_railroad_operational_for(std::uint16_t province_id, std::uint8_t army_nation) const noexcept;
    bool is_harbor_operational_for(std::uint16_t province_id, std::uint8_t army_nation) const noexcept;
    core::Error order_railroad_construction(std::uint8_t nation_id, std::uint16_t province_id) noexcept;
    core::Error order_harbor_construction(std::uint8_t nation_id, std::uint16_t province_id) noexcept;
    core::Error cancel_railroad_construction(
        std::uint8_t nation_id,
        std::uint16_t province_id,
        std::int32_t refund_pct = 75) noexcept;
    core::Error cancel_harbor_construction(
        std::uint8_t nation_id,
        std::uint16_t province_id,
        std::int32_t refund_pct = 75) noexcept;
    core::Error demolish_railroad(
        std::uint8_t nation_id,
        std::uint16_t province_id,
        std::int32_t refund_pct = 40) noexcept;
    core::Error demolish_harbor(
        std::uint8_t nation_id,
        std::uint16_t province_id,
        std::int32_t refund_pct = 40) noexcept;
    void grant_infrastructure_direct(
        std::uint16_t province_id,
        bool has_railroad,
        bool has_harbor) noexcept;
    core::Error start_delegated_infra_from_queue(
        std::uint8_t nation_id,
        std::uint16_t province_id,
        InfrastructureType kind,
        std::int64_t duration_seconds) noexcept;

    // --- Navegación exclusivamente marítima (grafo naval independiente) ---
    const NavalGraph& naval_graph() const noexcept { return naval_graph_; }

    core::Error find_naval_route_to_province(
        std::uint32_t army_id,
        std::uint16_t destination_province,
        std::vector<std::uint32_t>& out_nodes,
        float& out_distance_px,
        std::int64_t& out_travel_seconds) const noexcept;

    core::Error find_naval_route_to_point(
        std::uint32_t army_id,
        float world_x,
        float world_y,
        std::vector<std::uint32_t>& out_nodes,
        float& out_distance_px,
        std::int64_t& out_travel_seconds) const noexcept;

    /// Previsualización completa de ruta naval continua (sobre aristas entre nodos o nodos directos).
    core::Error preview_naval_move_to_point(
        std::uint32_t army_id,
        float world_x,
        float world_y,
        float max_edge_snap_px,
        NavalEdgePointPick& out_pick,
        std::vector<std::pair<float, float>>& out_polyline,
        std::int64_t& out_travel_seconds,
        float& out_distance_px) const;

    core::Error issue_naval_move_to_node(
        std::uint32_t army_id,
        std::uint32_t goal_node_id) noexcept;

    core::Error issue_naval_move_to_point(
        std::uint32_t army_id,
        float world_x,
        float world_y,
        float max_edge_snap_px = 40.0f) noexcept;

    /// Posición real (interpolada sobre el segmento activo de la simulación) en píxeles de mapa.
    /// Para unidades navales garantiza permanecer siempre sobre agua navegable o puerto.
    void army_world_position(
        const Army& army,
        simulation::WorldTime now,
        float& out_x,
        float& out_y) const noexcept;

    // --- Combate, bombardeo y retirada ---
    core::Error issue_ranged_attack(
        std::uint32_t attacker_army_id,
        std::uint16_t target_province,
        std::uint32_t* out_battle_id = nullptr) noexcept;

    core::Error issue_ranged_attack_army(
        std::uint32_t attacker_army_id,
        std::uint32_t target_army_id,
        std::uint32_t* out_battle_id = nullptr) noexcept;

    bool stop_bombardment(std::uint32_t army_id) noexcept;

    core::Error order_retreat(
        std::uint32_t army_id,
        std::uint16_t retreat_province = world::kNoProvince) noexcept;

    // --- Transporte y desembarco anfibio ---
    /// Inicia el embarque completo (`quantity == 0`) o parcial (`quantity > 0`)
    /// de unidades terrestres desde una provincia costera hacia una flota con transportes.
    core::Error order_embark(
        std::uint32_t land_army_id,
        std::uint32_t transport_army_id,
        UnitType type = UnitType::Infantry,
        std::int32_t quantity = 0,
        std::uint32_t* out_op_id = nullptr) noexcept;

    /// Inicia el desembarco completo (`quantity == 0`) o parcial (`quantity > 0`)
    /// de tropas embarcadas en una provincia costera válida mediante evento discreto.
    core::Error order_disembark(
        std::uint32_t transport_army_id,
        std::uint16_t target_province = world::kNoProvince,
        std::uint32_t embarked_army_id = kInvalidMilitaryId,
        UnitType type = UnitType::Infantry,
        std::int32_t quantity = 0,
        std::uint32_t* out_op_id = nullptr) noexcept;

    /// Ordena a una flota con tropas embarcadas navegar hasta la costa más cercana a
    /// `destination_province` y desembarcar automáticamente al atracar (marchando tierra
    /// adentro si la provincia destino es interior).
    core::Error order_naval_disembark_at_province(
        std::uint32_t army_id,
        std::uint16_t destination_province) noexcept;

    /// Calcula la vista previa completa (ruta marítima + tramo costero/terrestre y ETA total)
    /// para desembarcar una flota con tropas sobre `destination_province`.
    core::Error preview_naval_disembark(
        std::uint32_t army_id,
        std::uint16_t destination_province,
        std::vector<std::uint32_t>& out_sea_nodes,
        std::uint16_t& out_disembark_province,
        std::uint16_t& out_final_province,
        std::int64_t& out_total_seconds,
        float& out_distance_px) const noexcept;

    /// Planifica un cruce automático por mar (tierra -> embarque -> ruta naval -> desembarco -> tierra)
    /// para ejércitos terrestres sin flota previa de transporte.
    bool plan_auto_sea_crossing(
        const Army& army,
        std::uint16_t dest_pid,
        std::uint16_t& out_embark_pid,
        std::uint32_t& out_embark_node,
        std::uint32_t& out_land_node,
        std::uint16_t& out_disembark_pid,
        std::uint16_t& out_final_land_pid,
        std::vector<std::uint16_t>& out_land_route,
        std::int64_t& out_total_sec) const noexcept;

    /// Cancela o interrumpe de forma segura un embarque o desembarco activo sin perder tropas.
    bool cancel_amphibious_operation(std::uint32_t army_id) noexcept;

    /// Devuelve true si el identificador corresponde a un ejército actualmente embarcado.
    bool is_army_embarked(std::uint32_t army_id) const noexcept;

    /// Busca una flota compatible (misma nación, con capacidad libre) en la misma costa.
    std::uint32_t find_available_transport_in_province(
        std::uint8_t nation_id,
        std::uint16_t province_id) const noexcept;

    /// Captura/restaura las relaciones de carga embarcada para compatibilidad con guardados.
    std::vector<MilitaryTransportSnapshot> capture_transport_snapshots() const;
    bool restore_transport_snapshots(const std::vector<MilitaryTransportSnapshot>& snapshots) noexcept;

    /// Serializa el estado militar completo (ejércitos, unidades, movimientos, rutas navales,
    /// transportes embarcados, órdenes, batallas, operaciones anfibias, infraestructura y logs).
    bool export_binary(std::vector<std::uint8_t>& out) const noexcept;
    /// Restaura el estado militar completo desde binario little-endian.
    bool import_binary(const std::uint8_t* data, std::size_t size) noexcept;

    // --- Consultas de estado ---
    const std::vector<Army>& armies() const noexcept { return armies_; }
    const Army* find_army(std::uint32_t army_id) const noexcept;
    Army* find_army_mut(std::uint32_t army_id) noexcept;
    std::vector<std::uint32_t> armies_in_province(std::uint16_t province_id) const noexcept;
    std::vector<std::uint32_t> armies_of_nation(std::uint8_t nation_id) const noexcept;
    const std::vector<ProductionOrder>& production_orders() const noexcept { return production_orders_; }
    const std::vector<ActiveBattle>& active_battles() const noexcept { return active_battles_; }
    const std::vector<AmphibiousOperation>& amphibious_operations() const noexcept { return amphibious_ops_; }
    const AmphibiousOperation* find_amphibious_op_for_army(std::uint32_t army_id) const noexcept;

    const BattleReport* recent_battle(std::size_t reverse_index) const noexcept;
    std::size_t battle_report_count() const noexcept { return battle_log_count_; }

    const TerritoryChangeRecord* recent_territory_change(std::size_t reverse_index) const noexcept;
    std::size_t territory_history_count() const noexcept { return territory_log_count_; }

    /// Derrota total de naciones enemigas y selección individual de botín naval/aéreo.
    void set_player_nation_id(std::uint8_t nation_id) noexcept { player_nation_id_ = nation_id; }
    std::uint8_t player_nation_id() const noexcept { return player_nation_id_; }
    bool is_nation_eliminated(std::uint8_t nation_id) const noexcept;
    const std::vector<ConflictDefeatRecord>& conflict_defeats() const noexcept { return conflict_defeats_; }
    const ConflictDefeatRecord* find_conflict_defeat(std::uint32_t defeat_id) const noexcept;
    const ConflictDefeatRecord* pending_conflict_defeat_for(std::uint8_t victor_nation) const noexcept;
    core::Error resolve_conflict_spoils(
        std::uint32_t defeat_id,
        const std::vector<bool>& keep_flags) noexcept;

    void force_eliminate_nation(
        std::uint8_t defeated_nation,
        std::uint8_t victor_nation,
        std::uint16_t last_province_id,
        simulation::WorldTime now) noexcept {
        eliminate_defeated_nation(defeated_nation, victor_nation, last_province_id, now);
    }

    // --- Sistema de Generales históricos por nación ---
    const std::vector<GeneralState>& all_generals() const noexcept { return generals_; }
    std::vector<const GeneralState*> generals_for_nation(std::uint8_t nation_id) const noexcept;
    const GeneralState* find_general_state(std::uint8_t nation_id, std::uint16_t general_id) const noexcept;
    std::int32_t active_general_count(std::uint8_t nation_id) const noexcept;
    std::int32_t ready_general_count(std::uint8_t nation_id) const noexcept;
    void update_general_unlocks(std::int32_t campaign_day) noexcept;
    bool can_deploy_general(
        std::uint8_t nation_id,
        std::uint16_t general_id,
        std::uint16_t province_id,
        const char** out_reason_es = nullptr) const noexcept;
    core::Error deploy_general(
        std::uint8_t nation_id,
        std::uint16_t general_id,
        std::uint16_t province_id,
        std::uint32_t* out_army_id = nullptr) noexcept;
    core::Error recall_general(std::uint8_t nation_id, std::uint16_t general_id) noexcept;
    std::int32_t army_general_skill_pct(const Army& army, GeneralSkillType skill) const noexcept;

    const MilitaryDiagnostics& diagnostics() const noexcept { return diagnostics_; }
    std::uint64_t compute_checksum() const noexcept;

    /// Comprueba si la provincia está rodeada: sin ruta terrestre/marítima continua
    /// hasta la capital (o a una posición propia si la capital cayó) a través de
    /// territorio transitable. Un vecino amigo aislado NO basta para evitar el rodeo.
    bool is_province_isolated(std::uint16_t province_id, std::uint8_t nation_id) const noexcept;

    /// BFS de conectividad real a la capital (terrestre + enlaces marítimos entre costas propias).
    bool has_capital_supply_route(std::uint16_t province_id, std::uint8_t nation_id) const noexcept;

    /// Recalcula el mantenimiento militar por nación y lo sincroniza con EconomySystem.
    void sync_all_nation_upkeep() noexcept;

    /// Mensaje breve legible del último suceso militar ocurrido (en español).
    const char* last_status_message() const noexcept { return last_message_; }

    /// Predicado opcional de hostilidad diplomática (si es nullptr, toda nación distinta es hostil).
    using HostilityPredicate = bool (*)(void* ctx, std::uint8_t nation_a, std::uint8_t nation_b) noexcept;
    void set_hostility_predicate(HostilityPredicate fn, void* ctx) noexcept {
        hostility_fn_ = fn;
        hostility_ctx_ = ctx;
    }
    bool are_nations_hostile(std::uint8_t nation_a, std::uint8_t nation_b) const noexcept {
        if (nation_a == nation_b) return false;
        if (hostility_fn_ != nullptr) {
            return hostility_fn_(hostility_ctx_, nation_a, nation_b);
        }
        return true;
    }

    /// Predicado opcional de tránsito diplomático (misma nación, aliado, derecho de paso o guerra).
    /// Si es nullptr, todas las provincias son transitables (modo militar autónomo).
    using TransitPredicate = bool (*)(void* ctx, std::uint8_t army_nation, std::uint8_t province_nation) noexcept;
    void set_transit_predicate(TransitPredicate fn, void* ctx) noexcept {
        transit_fn_ = fn;
        transit_ctx_ = ctx;
    }
    bool can_nation_transit(std::uint8_t army_nation, std::uint8_t province_nation) const noexcept {
        if (army_nation == province_nation || province_nation == world::kNoNation) return true;
        if (transit_fn_ != nullptr) {
            return transit_fn_(transit_ctx_, army_nation, province_nation);
        }
        return true;
    }

    /// Callback opcional al invadir una provincia neutral sin permiso de tránsito (guerra sorpresa).
    using NeutralTrespassCallback = void (*)(
        void* ctx,
        std::uint8_t aggressor,
        std::uint8_t victim,
        std::uint16_t province_id) noexcept;
    void set_neutral_trespass_callback(NeutralTrespassCallback fn, void* ctx) noexcept {
        trespass_fn_ = fn;
        trespass_ctx_ = ctx;
    }

    /// Ganchos opcionales hacia ProvinceManager (requisitos/velocidad de reclutamiento,
    /// mitigación por Fortaleza, daño colateral en combate y captura de provincia).
    using RecruitRulePredicate = bool (*)(
        void* ctx,
        std::uint8_t nation_id,
        std::uint16_t province_id,
        UnitType type,
        std::int64_t base_time_seconds,
        std::int64_t& out_effective_time_seconds,
        const char** out_reason_es) noexcept;
    void set_recruit_rule_predicate(RecruitRulePredicate fn, void* ctx) noexcept {
        recruit_rule_fn_ = fn;
        recruit_rule_ctx_ = ctx;
    }

    using FortressDefenseProvider = std::int32_t (*)(void* ctx, std::uint16_t province_id) noexcept;
    void set_fortress_defense_provider(FortressDefenseProvider fn, void* ctx) noexcept {
        fortress_def_fn_ = fn;
        fortress_def_ctx_ = ctx;
    }

    using ProvinceBattleDamageCallback = void (*)(
        void* ctx,
        std::uint16_t province_id,
        std::int32_t battle_damage,
        simulation::WorldTime now) noexcept;
    void set_province_damage_callback(ProvinceBattleDamageCallback fn, void* ctx) noexcept {
        province_dmg_fn_ = fn;
        province_dmg_ctx_ = ctx;
    }

    using ProvinceCaptureCallback = void (*)(
        void* ctx,
        std::uint16_t province_id,
        std::uint8_t previous_owner,
        std::uint8_t new_owner,
        simulation::WorldTime now) noexcept;
    void set_province_capture_callback(ProvinceCaptureCallback fn, void* ctx) noexcept {
        province_capture_fn_ = fn;
        province_capture_ctx_ = ctx;
    }

    /// Predicado opcional para saber si un ferrocarril/puerto está operativo (no apagado/suspendido/destruido).
    using InfrastructureActivePredicate = bool (*)(void* ctx, std::uint16_t province_id) noexcept;
    void set_railroad_active_predicate(InfrastructureActivePredicate fn, void* ctx) noexcept {
        rail_active_fn_ = fn;
        rail_active_ctx_ = ctx;
    }
    void set_harbor_active_predicate(InfrastructureActivePredicate fn, void* ctx) noexcept {
        harbor_active_fn_ = fn;
        harbor_active_ctx_ = ctx;
    }

    using InfraCompleteCallback = void (*)(
        void* ctx,
        std::uint16_t province_id,
        InfrastructureType kind,
        simulation::WorldTime now) noexcept;
    void set_infra_complete_callback(InfraCompleteCallback fn, void* ctx) noexcept {
        infra_complete_fn_ = fn;
        infra_complete_ctx_ = ctx;
    }

    /// Callback opcional para entregar informes de reconocimiento (globos cautivos y patrullas aéreas) a Inteligencia.
    using ReconReportCallback = void (*)(
        void* ctx,
        std::uint8_t observer_nation,
        std::uint16_t province_id,
        std::uint8_t owner_nation,
        std::int32_t unit_count,
        std::int32_t estimated_strength,
        simulation::WorldTime now) noexcept;
    void set_recon_callback(ReconReportCallback fn, void* ctx) noexcept {
        recon_fn_ = fn;
        recon_ctx_ = ctx;
    }

    /// Predicado opcional para saber si una provincia cuenta con aeródromo operativo (reabastecimiento aéreo).
    using AirbasePredicate = bool (*)(void* ctx, std::uint16_t province_id) noexcept;
    void set_airbase_predicate(AirbasePredicate fn, void* ctx) noexcept {
        airbase_fn_ = fn;
        airbase_ctx_ = ctx;
    }

    /// Callback opcional emitido cuando una nación pierde su última provincia y queda eliminada.
    using NationEliminatedCallback = void (*)(
        void* ctx,
        std::uint8_t defeated_nation,
        std::uint8_t victor_nation,
        std::uint16_t last_province_id,
        simulation::WorldTime now) noexcept;
    void set_nation_eliminated_callback(NationEliminatedCallback fn, void* ctx) noexcept {
        nation_eliminated_fn_ = fn;
        nation_eliminated_ctx_ = ctx;
    }

    /// Consulta opcional de moral provincial para validar el despliegue de generales (mín. 65%).
    using ProvinceMoraleQuery = std::int32_t (*)(void* ctx, std::uint16_t province_id) noexcept;
    void set_province_morale_query(ProvinceMoraleQuery fn, void* ctx) noexcept {
        province_morale_fn_ = fn;
        province_morale_ctx_ = ctx;
    }

private:
    std::int32_t territory_speed_modifier_pct(
        std::uint8_t army_nation,
        std::uint16_t province_id) const noexcept;

    std::int32_t army_hp_speed_modifier_pct(const Army& army) const noexcept;

    void compute_land_hop_segments(
        const Army& army,
        std::uint16_t from_pid,
        std::uint16_t to_pid,
        float& out_d1,
        float& out_d2,
        std::int64_t& out_sec1,
        std::int64_t& out_sec2) const noexcept;

    std::int64_t compute_hop_seconds(
        const Army& army,
        std::uint16_t from_pid,
        std::uint16_t to_pid,
        float& out_dist_px) const noexcept;

    bool can_step_between(
        UnitDomain domain,
        std::uint16_t from_pid,
        std::uint16_t to_pid,
        float& out_dist_px) const noexcept;
    bool can_step_between_for_army(
        const Army& army,
        std::uint16_t from_pid,
        std::uint16_t to_pid,
        float& out_dist_px) const noexcept;

    void recompute_map_metrics() noexcept;
    void cancel_border_and_contact_events(Army& army) noexcept;
    void schedule_road_contact_checks(Army& army, simulation::WorldTime now);
    void merge_units_into_army(Army& dst, Army& src) noexcept;
    bool join_active_battle_or_engage(Army& army, std::uint16_t final_pid, simulation::WorldTime now) noexcept;
    void schedule_next_move_hop(Army& army, simulation::WorldTime now);
    void schedule_current_subnode(Army& army, simulation::WorldTime now);
    std::int64_t compute_land_subnode_seconds(
        const Army& army,
        std::uint16_t province_id,
        std::uint16_t other_province_id,
        float dist_px,
        double override_dist_km = -1.0) const noexcept;
    void rescale_active_land_hop(Army& army, simulation::WorldTime now);
    void rescale_active_hop(Army& army, simulation::WorldTime now);
    void stop_forced_march_internal(Army& army) noexcept;
    bool cancel_pending_delay(Army& army) noexcept;
    bool execute_bombard_salvo(
        Army& atk,
        std::uint16_t target_province,
        std::uint32_t preferred_target_army_id,
        bool is_initial_salvo,
        simulation::WorldTime now,
        std::uint32_t* out_battle_id = nullptr,
        core::Error* out_err = nullptr) noexcept;
    void resolve_post_battle_province_control(
        Army* winner,
        std::uint16_t province_id,
        std::uint32_t battle_id,
        simulation::WorldTime now,
        bool& out_captured,
        bool is_road_skirmish = false,
        float battle_x = 0.0f,
        float battle_y = 0.0f) noexcept;
    void handle_production_complete(const simulation::SimulationEvent& ev, simulation::WorldTime now);
    void handle_move_arrive(const simulation::SimulationEvent& ev, simulation::WorldTime now);
    void handle_border_cross(const simulation::SimulationEvent& ev, simulation::WorldTime now);
    void handle_road_contact(const simulation::SimulationEvent& ev, simulation::WorldTime now);
    void handle_delay_start(const simulation::SimulationEvent& ev, simulation::WorldTime now);
    void handle_bombard_tick(const simulation::SimulationEvent& ev, simulation::WorldTime now);
    void handle_combat_tick(const simulation::SimulationEvent& ev, simulation::WorldTime now);
    void handle_upkeep_cycle(const simulation::SimulationEvent& ev, simulation::WorldTime now);
    void handle_embark_complete(const simulation::SimulationEvent& ev, simulation::WorldTime now);
    void handle_disembark_complete(const simulation::SimulationEvent& ev, simulation::WorldTime now);
    void handle_forced_march_tick(const simulation::SimulationEvent& ev, simulation::WorldTime now);
    void handle_infra_complete(const simulation::SimulationEvent& ev, simulation::WorldTime now);
    void handle_air_ops_tick(const simulation::SimulationEvent& ev, simulation::WorldTime now);
    void handle_general_ready(const simulation::SimulationEvent& ev, simulation::WorldTime now);
    void handle_general_recover(const simulation::SimulationEvent& ev, simulation::WorldTime now);
    void init_nation_generals(simulation::WorldTime now);
    GeneralState* find_general_state_mut(std::uint8_t nation_id, std::uint16_t general_id) noexcept;
    void handle_general_on_army_lost(Army& army, simulation::WorldTime now) noexcept;
    void award_general_xp(std::uint32_t army_id, std::int32_t xp_gain, bool battle_won) noexcept;
    void schedule_air_ops_tick(simulation::WorldTime from_time);
    void run_auto_artillery_fire(simulation::WorldTime now) noexcept;
    bool chain_next_waypoint_if_any(Army& army, simulation::WorldTime now) noexcept;
    void update_supply_range_flags() noexcept;
    void emit_recon_from_province(std::uint8_t observer_nation, std::uint16_t target_pid, simulation::WorldTime now) noexcept;
    std::int32_t try_air_intercept_strike(
        Army& attacker,
        std::uint16_t target_province,
        simulation::WorldTime now) noexcept;
    bool has_friendly_observation_balloon_near(
        std::uint8_t nation_id,
        std::uint16_t province_id) const noexcept;
    std::uint16_t find_nearest_friendly_airbase(
        std::uint8_t nation_id,
        std::uint16_t from_province) const noexcept;
    void trigger_neutral_trespass_if_needed(
        std::uint8_t invader_nation,
        std::uint16_t province_id) noexcept;
    void schedule_upkeep_cycle(simulation::WorldTime from_time);
    void execute_embark_transfer(const AmphibiousOperation& op, simulation::WorldTime now) noexcept;
    void execute_disembark_transfer(const AmphibiousOperation& op, simulation::WorldTime now) noexcept;
    core::Error start_auto_embark(
        Army& land,
        std::uint16_t embark_pid,
        std::uint32_t embark_node,
        std::uint32_t to_naval_node,
        std::uint16_t disembark_pid,
        std::uint16_t final_land_pid) noexcept;
    bool plan_auto_embark_to_water(
        const Army& army,
        std::uint32_t goal_naval_node,
        std::uint16_t& out_embark_pid,
        std::uint32_t& out_embark_node,
        std::vector<std::uint16_t>& out_land_route,
        std::int64_t& out_total_sec) const noexcept;
    bool plan_naval_auto_disembark(
        const Army& fleet,
        std::uint16_t dest_pid,
        std::uint32_t& out_land_node,
        std::uint16_t& out_disembark_pid,
        std::uint16_t& out_final_land_pid,
        std::vector<std::uint32_t>& out_sea_path,
        std::int64_t& out_total_sec) const noexcept;
    void clear_auto_embark_pending(Army& army) noexcept;
    void destroy_empty_auto_transport(Army& fleet) noexcept;
    std::int32_t apply_sinking_casualties(Army& fleet, std::int32_t loss_pct, std::uint16_t survivor_pid) noexcept;
    void apply_damage_to_embarked_cargo(Army& fleet, std::int32_t hull_damage) noexcept;
    void cancel_ops_for_fleet(std::uint32_t fleet_id) noexcept;

    void start_battle(
        std::uint32_t attacker_army_id,
        std::uint32_t defender_army_id,
        std::uint16_t province_id,
        simulation::WorldTime now,
        bool is_amphibious_assault = false,
        bool is_road_skirmish = false,
        float battle_x = 0.0f,
        float battle_y = 0.0f);

    void apply_damage_to_army(
        Army& army,
        std::int32_t total_damage,
        std::array<std::int32_t, kUnitTypeCount>& out_losses) noexcept;

    void occupy_province(
        std::uint16_t province_id,
        std::uint8_t new_owner,
        std::uint32_t army_id,
        std::uint32_t battle_id,
        simulation::WorldTime now) noexcept;
    void eliminate_defeated_nation(
        std::uint8_t defeated_nation,
        std::uint8_t victor_nation,
        std::uint16_t last_province_id,
        simulation::WorldTime now) noexcept;

    void record_battle_report(const BattleReport& report) noexcept;
    void record_territory_change(const TerritoryChangeRecord& rec) noexcept;
    void set_status_message(const char* fmt, ...) noexcept;
    std::uint16_t find_friendly_retreat_province(const Army& army) const noexcept;
    void cleanup_destroyed_units(Army& army) noexcept;
    bool infer_road_edge_for_point(
        const Army& army,
        float wx,
        float wy,
        std::uint16_t& out_u,
        std::uint16_t& out_v) const noexcept;
    core::Error plan_road_point_route(
        const Army& army,
        float world_x,
        float world_y,
        float max_road_snap_px,
        RoadPointPick& out_pick,
        std::vector<std::uint16_t>& out_route,
        std::uint16_t& out_final_goal_pid) const noexcept;
    core::Error plan_naval_point_route(
        const Army& army,
        const NavalEdgePointPick& pick,
        std::vector<std::uint32_t>& out_nodes,
        float& out_distance_px,
        std::int64_t& out_travel_seconds,
        bool& out_has_start_hold,
        std::uint32_t& out_start_edge_u,
        std::uint32_t& out_start_edge_v,
        float& out_start_x,
        float& out_start_y,
        bool& out_same_edge) const noexcept;
    void schedule_naval_contact_checks(Army& army, simulation::WorldTime now);

    MilitaryConfig config_ = {};
    geo::GeoScaleEngine geo_scale_ = {};
    world::WorldMap* world_ = nullptr;
    simulation::SimulationManager* sim_ = nullptr;
    economy::EconomySystem* econ_ = nullptr;
    float avg_neighbor_dist_px_ = 52.0f;

    std::vector<ProvinceTerrainInfo> terrain_profile_;
    std::vector<ProvinceInfrastructure> infra_;
    NavalGraph naval_graph_;
    std::vector<Army> armies_;
    std::vector<ProductionOrder> production_orders_;
    std::vector<ActiveBattle> active_battles_;
    std::vector<AmphibiousOperation> amphibious_ops_;

    std::array<BattleReport, kBattleLogCapacity> battle_log_ = {};
    std::size_t battle_log_head_ = 0;
    std::size_t battle_log_count_ = 0;

    std::array<TerritoryChangeRecord, kTerritoryHistoryCapacity> territory_log_ = {};
    std::size_t territory_log_head_ = 0;
    std::size_t territory_log_count_ = 0;

    std::uint32_t next_army_id_ = 1U;
    std::uint32_t next_unit_id_ = 1U;
    std::uint32_t next_order_id_ = 1U;
    std::uint32_t next_battle_id_ = 1U;
    std::uint32_t next_change_id_ = 1U;
    std::uint32_t next_amph_op_id_ = 1U;
    std::uint64_t next_upkeep_cycle_ = 1ULL;
    std::uint64_t last_upkeep_cycle_ = 0ULL;
    std::int32_t hourly_morale_rem_ = 0;
    std::int32_t hourly_org_rem_ = 0;
    std::uint32_t hourly_morale_ticks_in_cycle_ = 0U;
    bool map_dirty_ = false;
    char last_message_[128] = {};
    MilitaryDiagnostics diagnostics_ = {};
    HostilityPredicate hostility_fn_ = nullptr;
    void* hostility_ctx_ = nullptr;
    TransitPredicate transit_fn_ = nullptr;
    void* transit_ctx_ = nullptr;
    NeutralTrespassCallback trespass_fn_ = nullptr;
    void* trespass_ctx_ = nullptr;
    RecruitRulePredicate recruit_rule_fn_ = nullptr;
    void* recruit_rule_ctx_ = nullptr;
    FortressDefenseProvider fortress_def_fn_ = nullptr;
    void* fortress_def_ctx_ = nullptr;
    ProvinceBattleDamageCallback province_dmg_fn_ = nullptr;
    void* province_dmg_ctx_ = nullptr;
    ProvinceCaptureCallback province_capture_fn_ = nullptr;
    void* province_capture_ctx_ = nullptr;
    InfrastructureActivePredicate rail_active_fn_ = nullptr;
    void* rail_active_ctx_ = nullptr;
    InfrastructureActivePredicate harbor_active_fn_ = nullptr;
    void* harbor_active_ctx_ = nullptr;
    InfraCompleteCallback infra_complete_fn_ = nullptr;
    void* infra_complete_ctx_ = nullptr;
    ReconReportCallback recon_fn_ = nullptr;
    void* recon_ctx_ = nullptr;
    AirbasePredicate airbase_fn_ = nullptr;
    void* airbase_ctx_ = nullptr;
    NationEliminatedCallback nation_eliminated_fn_ = nullptr;
    void* nation_eliminated_ctx_ = nullptr;
    ProvinceMoraleQuery province_morale_fn_ = nullptr;
    void* province_morale_ctx_ = nullptr;
    std::uint8_t player_nation_id_ = world::kNoNation;
    std::uint32_t next_defeat_id_ = 1U;
    std::uint32_t next_spoil_item_id_ = 1U;
    std::vector<ConflictDefeatRecord> conflict_defeats_;
    std::vector<GeneralState> generals_;
    std::int64_t next_general_token_ = 1LL;
};

} // namespace engine::military

#endif // ENGINE_MILITARY_MILITARY_SYSTEM_HPP
