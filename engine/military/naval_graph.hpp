#ifndef ENGINE_MILITARY_NAVAL_GRAPH_HPP
#define ENGINE_MILITARY_NAVAL_GRAPH_HPP

#include <cstddef>
#include <cstdint>
#include <vector>

#include "engine/world/world_types.hpp"

namespace engine::military {

constexpr std::uint32_t kInvalidNavalNode = 0xFFFFFFFFU;

/// Tipo explícito de vértice dentro del grafo marítimo (separado del grafo terrestre).
enum class NavalNodeKind : std::uint8_t {
    SeaZone = 0, // Zona marítima navegable o estrecho
    Port = 1     // Punto de acceso portuario sobre agua adyacente a costa válida
};

/// Arista navegable verificada píxel a píxel sobre agua (nunca atraviesa tierra).
struct NavalEdge {
    std::uint32_t to = kInvalidNavalNode;
    float distance_px = 0.0f;
    bool is_strait = false;
};

/// Nodo del grafo de navegación marítima.
struct NavalNode {
    std::uint32_t id = kInvalidNavalNode;
    NavalNodeKind kind = NavalNodeKind::SeaZone;
    float x = 0.0f; // Coordenada X sobre agua navegable (fuente única de verdad)
    float y = 0.0f; // Coordenada Y sobre agua navegable
    float land_x = 0.0f; // Anclaje costero de referencia si es Puerto
    float land_y = 0.0f;
    std::uint16_t province_id = world::kNoProvince; // Solo válido para kind == Port
    std::uint32_t water_component = 0; // Cuenca/cuerpo de agua conexo por píxeles
    std::uint16_t sea_zone_id = 0;     // Agrupación legible de zona marítima
    std::uint8_t water_distance = 0;   // Distancia mínima en píxeles a la tierra
    bool is_strait = false;            // Verdadero en pasos/estrechos costeros
    bool is_closed_sea = false;        // Verdadero en mares cerrados o lagos aislados
    std::vector<NavalEdge> edges;
};

/// Estadísticas de diagnóstico del grafo marítimo generado.
struct NavalGraphStats {
    std::uint32_t sea_nodes = 0;
    std::uint32_t port_nodes = 0;
    std::uint32_t total_edges = 0;
    std::uint32_t strait_edges = 0;
    std::uint32_t water_basins = 0;
    std::uint32_t closed_seas = 0;
    std::uint32_t largest_basin_pixels = 0;
    std::uint32_t rejected_land_edges = 0;
};

/// Resultado de proyección exacta sobre un tramo navegable entre dos nodos navales (o nodo directo).
struct NavalEdgePointPick {
    bool valid = false;
    bool on_edge = false;
    float world_x = 0.0f;
    float world_y = 0.0f;
    std::uint32_t edge_u = kInvalidNavalNode;
    std::uint32_t edge_v = kInvalidNavalNode;
    std::uint32_t nearest_node = kInvalidNavalNode;
    std::int32_t edge_progress_pct = 0; // 0..100 desde edge_u hacia edge_v
};

/// Grafo exclusivo de navegación marítima construido directamente desde la máscara
/// de agua del mundo (`world.land_mask` y opcionalmente `neighbor_land_mask` en mapas reales).
/// Garantiza que ninguna ruta naval atraviese masas terrestres, penínsulas o islas.
class NavalGraph {
public:
    NavalGraph() = default;

    void clear() noexcept;

    /// Construye el grafo marítimo a partir del mapa actual.
    /// `extra_land_mask` opcional bloquea países vecinos en mapas reales (ej. Alemania).
    void build(
        const world::WorldMap& world,
        const std::vector<std::uint8_t>* extra_land_mask = nullptr,
        int cell_size = 16);

    bool is_built() const noexcept { return width_ > 0 && height_ > 0 && !water_mask_.empty(); }
    int width() const noexcept { return width_; }
    int height() const noexcept { return height_; }
    const NavalGraphStats& stats() const noexcept { return stats_; }
    const std::vector<NavalNode>& nodes() const noexcept { return nodes_; }

    const NavalNode* node(std::uint32_t node_id) const noexcept {
        if (node_id >= nodes_.size()) return nullptr;
        return &nodes_[node_id];
    }

    /// Devuelve true si existe una arista navegable directa entre `a` y `b`.
    bool is_edge(std::uint32_t a, std::uint32_t b) const noexcept { return has_edge(a, b); }

    /// Devuelve true estrictamente si el píxel (x, y) es agua navegable.
    bool is_water(int x, int y) const noexcept;

    /// Devuelve la cuenca de agua conexa en (x, y), o 0 si es tierra o fuera de rango.
    std::uint32_t water_component_at(int x, int y) const noexcept;

    /// Comprobación exacta supercover (Bresenham con esquinas) de que todo el segmento
    /// (x0, y0) -> (x1, y1) discurre exclusivamente por agua navegable.
    bool segment_is_pure_water(
        int x0,
        int y0,
        int x1,
        int y1,
        std::uint8_t* out_min_water_dist = nullptr) const noexcept;

    /// Devuelve los nodos de puerto (sobre agua) asociados a una provincia costera.
    const std::vector<std::uint32_t>& ports_for_province(std::uint16_t province_id) const noexcept;

    /// Devuelve el puerto principal (mayor acceso marítimo) para una provincia costera.
    std::uint32_t primary_port_for_province(std::uint16_t province_id) const noexcept;

    /// Busca el nodo navegable más cercano a un punto en el agua (respetando cuenca).
    std::uint32_t nearest_node_to_water(float wx, float wy, float max_dist_px = 48.0f) const noexcept;

    /// Proyecta una coordenada sobre agua al tramo navegable (u, v) o nodo más cercano
    /// dentro de la misma cuenca conexa, verificando que el segmento sea agua pura.
    NavalEdgePointPick pick_water_point(
        float wx,
        float wy,
        float max_edge_snap_px = 40.0f,
        float node_snap_px = 2.5f) const noexcept;

    /// Búsqueda A* estrictamente sobre aristas marítimas entre dos nodos.
    bool find_path_nodes(
        std::uint32_t start_node,
        std::uint32_t goal_node,
        std::vector<std::uint32_t>& out_path,
        float& out_distance_px) const;

    /// Búsqueda A* multi-destino desde un nodo actual hacia cualquier puerto alcanzable
    /// de la provincia costera destino.
    bool find_path_to_province(
        std::uint32_t start_node,
        std::uint16_t dest_province,
        std::vector<std::uint32_t>& out_path,
        float& out_distance_px) const;

    /// Búsqueda A* entre puertos de dos provincias costeras.
    bool find_path_between_provinces(
        std::uint16_t from_province,
        std::uint16_t to_province,
        std::vector<std::uint32_t>& out_path,
        float& out_distance_px) const;

    /// Verifica que todos los vértices y segmentos de una ruta estén sobre agua navegable.
    bool validate_path(const std::vector<std::uint32_t>& path) const noexcept;

    /// Checksum determinista de la topología naval.
    std::uint64_t compute_checksum() const noexcept;

private:
    void add_undirected_edge(std::uint32_t a, std::uint32_t b, float dist, bool is_strait) noexcept;
    bool has_edge(std::uint32_t a, std::uint32_t b) const noexcept;

    int width_ = 0;
    int height_ = 0;
    int cell_size_ = 16;

    std::vector<std::uint8_t> water_mask_;       // 1 = agua navegable, 0 = tierra/bloqueado
    std::vector<std::uint32_t> water_component_; // 0 = tierra, 1+ = cuenca conexa
    std::vector<std::uint8_t> water_distance_;   // Distancia BFS a tierra más cercana

    std::vector<NavalNode> nodes_;
    std::vector<std::vector<std::uint32_t>> province_ports_;
    std::vector<std::uint32_t> empty_ports_;
    NavalGraphStats stats_ = {};
};

} // namespace engine::military

#endif // ENGINE_MILITARY_NAVAL_GRAPH_HPP
