#ifndef ENGINE_RUNTIME_LOD_RENDERER_HPP
#define ENGINE_RUNTIME_LOD_RENDERER_HPP

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include "engine/economy/economy_types.hpp"
#include "engine/graphics/types.hpp"
#include "engine/military/military_types.hpp"
#include "engine/platform/bitmap_font.hpp"
#include "engine/province/province_types.hpp"
#include "engine/runtime/hoi4_serif_atlas.hpp"
#include "engine/world/world_types.hpp"

#if !defined(ENGINE_LOD_NO_SDL)
#include <SDL2/SDL.h>
#include <SDL_version.h>
#include "engine/graphics/camera2d.hpp"
#include "engine/military/unit_sprites_16bit.hpp"
#include "engine/runtime/hud_theme.hpp"
#endif

namespace engine::runtime {

/// Cinco niveles progresivos de detalle visual (LOD) inspirados en Supremacy 1914.
/// Modifican exclusivamente la representación y densidad informativa, nunca la simulación.
enum class LodLevel : std::uint8_t {
    Lod0_VeryClose = 0,  // zoom >= 7: Muy cercano — táctico individual, edificios e infraestructura
    Lod1_Close = 1,      // zoom 5..6: Cercano — regimientos, composición individual, fronteras y terreno
    Lod2_Medium = 2,     // zoom 3..4: Medio — ejércitos compactos, categorías de blindaje y provincias
    Lod3_Far = 3,        // zoom == 2: Lejano — icono de unidad más poderosa, etiqueta mínima, fronteras nacionales
    Lod4_Continental = 4 // zoom <= 1: Continental — distribución general de fuerzas agrupadas y países
};

constexpr int kMinMapZoom = 1;
constexpr int kMaxMapZoom = 12;

inline LodLevel lod_for_zoom(int zoom) noexcept {
    if (zoom >= 7) return LodLevel::Lod0_VeryClose;
    if (zoom >= 5) return LodLevel::Lod1_Close;
    if (zoom >= 3) return LodLevel::Lod2_Medium;
    if (zoom == 2) return LodLevel::Lod3_Far;
    return LodLevel::Lod4_Continental;
}

inline const char* lod_name_es(LodLevel lod) noexcept {
    switch (lod) {
        case LodLevel::Lod0_VeryClose:   return "Muy cercano (Táctico)";
        case LodLevel::Lod1_Close:       return "Cercano (Regimientos)";
        case LodLevel::Lod2_Medium:      return "Medio (Operacional)";
        case LodLevel::Lod3_Far:         return "Lejano (Estratégico)";
        case LodLevel::Lod4_Continental: return "Continental (Global)";
        default:                         return "Estratégico";
    }
}

inline const char* lod_short_tag_es(LodLevel lod) noexcept {
    switch (lod) {
        case LodLevel::Lod0_VeryClose:   return "LOD0 TÁC";
        case LodLevel::Lod1_Close:       return "LOD1 REG";
        case LodLevel::Lod2_Medium:      return "LOD2 OPE";
        case LodLevel::Lod3_Far:         return "LOD3 EST";
        case LodLevel::Lod4_Continental: return "LOD4 CON";
        default:                         return "LOD";
    }
}

inline std::uint8_t clamp_alpha_u8(float t) noexcept {
    const float c = std::max(0.0f, std::min(1.0f, t));
    return static_cast<std::uint8_t>(std::lround(c * 255.0f));
}

/// Opacidad progresiva para nombres de países (se desvanecen rápido al acercar para evitar texto fantasma).
inline std::uint8_t country_label_alpha(float smooth_zoom) noexcept {
    if (smooth_zoom <= 2.2f) return 220U;
    if (smooth_zoom >= 3.4f) return 0U;
    const float t = (3.4f - smooth_zoom) / (3.4f - 2.2f);
    return static_cast<std::uint8_t>(std::lround(t * 220.0f));
}

/// Opacidad progresiva para nombres de provincias.
inline std::uint8_t province_label_alpha(float smooth_zoom) noexcept {
    if (smooth_zoom <= 2.1f) return 0U;
    if (smooth_zoom >= 3.2f) return 255U;
    return clamp_alpha_u8((smooth_zoom - 2.1f) / (3.2f - 2.1f));
}

/// Opacidad progresiva para ciudades secundarias.
inline std::uint8_t secondary_city_alpha(float smooth_zoom) noexcept {
    if (smooth_zoom <= 3.4f) return 0U;
    if (smooth_zoom >= 4.6f) return 255U;
    return clamp_alpha_u8((smooth_zoom - 3.4f) / (4.6f - 3.4f));
}

/// Opacidad progresiva para edificios provinciales sobre el mapa (solo cerca para mantener mapa limpio).
inline std::uint8_t building_detail_alpha(float smooth_zoom) noexcept {
    if (smooth_zoom <= 4.3f) return 0U;
    if (smooth_zoom >= 6.5f) return 255U;
    return clamp_alpha_u8((smooth_zoom - 4.3f) / (6.5f - 4.3f));
}

/// Opacidad progresiva para conexiones entre nodos (sutiles a escala media, nítidas al acercar).
inline std::uint8_t road_network_alpha(float smooth_zoom) noexcept {
    if (smooth_zoom <= 1.8f) return 0U;
    if (smooth_zoom >= 5.0f) return 220U;
    const float t = (smooth_zoom - 1.8f) / (5.0f - 1.8f);
    return static_cast<std::uint8_t>(std::lround(36.0f + t * 184.0f));
}

/// Traduce (ResourceId, ResourceSubtype) al icono exacto usado en HUD y estadísticas.
inline economy::ResourceId effective_map_resource(
    economy::ResourceId rid,
    economy::ResourceSubtype st) noexcept {
    switch (st) {
        case economy::ResourceSubtype::Grain:    return economy::ResourceId::Grain;
        case economy::ResourceSubtype::Fish:     return economy::ResourceId::Fish;
        case economy::ResourceSubtype::Timber:   return economy::ResourceId::Wood;
        case economy::ResourceSubtype::IronOre:  return economy::ResourceId::Iron;
        case economy::ResourceSubtype::Coal:     return economy::ResourceId::Coal;
        case economy::ResourceSubtype::Oil:      return economy::ResourceId::Oil;
        case economy::ResourceSubtype::Gas:      return economy::ResourceId::Gas;
        case economy::ResourceSubtype::Commerce: return economy::ResourceId::Money;
        case economy::ResourceSubtype::General:
        default:                                 return rid;
    }
}

/// Prueba rápida AABB en espacio mundo para frustum culling.
inline bool world_bbox_visible(
    float min_x,
    float min_y,
    float max_x,
    float max_y,
    const graphics::RectF& vis,
    float pad) noexcept {
    return !(max_x < (vis.x - pad) ||
             min_x > (vis.x + vis.w + pad) ||
             max_y < (vis.y - pad) ||
             min_y > (vis.y + vis.h + pad));
}

/// Rango de importancia táctica/estratégica para elegir el icono más poderoso de un ejército (LOD 3/4).
inline int unit_power_rank(military::UnitType type) noexcept {
    switch (type) {
        case military::UnitType::Battleship:         return 130;
        case military::UnitType::RailroadGun:        return 120;
        case military::UnitType::Tank:               return 110;
        case military::UnitType::Cruiser:            return 100;
        case military::UnitType::Bomber:             return 90;
        case military::UnitType::Submarine:          return 80;
        case military::UnitType::Artillery:          return 70;
        case military::UnitType::Fighter:            return 60;
        case military::UnitType::ArmoredCar:         return 50;
        case military::UnitType::Cavalry:            return 40;
        case military::UnitType::ObservationBalloon: return 30;
        case military::UnitType::Transport:          return 20;
        case military::UnitType::Infantry:
        default:                                     return 10;
    }
}

/// Devuelve la categoría de unidad más poderosa dentro del ejército.
inline military::UnitType strongest_unit_type(const military::Army& army) noexcept {
    if (army.units.empty()) {
        return (army.domain == military::UnitDomain::Naval)
                   ? military::UnitType::Cruiser
                   : ((army.domain == military::UnitDomain::Air)
                          ? military::UnitType::Fighter
                          : military::UnitType::Infantry);
    }
    military::UnitType best = army.units[0].type;
    int best_rank = -1;
    std::int32_t best_qty = -1;
    for (const auto& u : army.units) {
        if (u.quantity <= 0) continue;
        const int r = unit_power_rank(u.type);
        if (r > best_rank || (r == best_rank && u.quantity > best_qty)) {
            best_rank = r;
            best_qty = u.quantity;
            best = u.type;
        }
    }
    return best;
}

/// Resumen agrupado por categoría de blindaje/rol para LOD 2 (nivel operacional).
struct ArmorCategorySummary {
    int inf_light = 0;     // Infantería, Caballería, Transporte
    int armored_mech = 0;  // Auto blindado, Tanque
    int heavy_fire = 0;    // Artillería, Cañón ferroviario
    int air = 0;           // Caza, Bombardero, Globo
    int naval = 0;         // Submarino, Crucero, Acorazado
    int total = 0;
};

inline ArmorCategorySummary summarize_armor_categories(const military::Army& army) noexcept {
    ArmorCategorySummary s{};
    for (const auto& u : army.units) {
        if (u.quantity <= 0) continue;
        s.total += u.quantity;
        switch (u.type) {
            case military::UnitType::Infantry:
            case military::UnitType::Cavalry:
            case military::UnitType::Transport:
                s.inf_light += u.quantity;
                break;
            case military::UnitType::ArmoredCar:
            case military::UnitType::Tank:
                s.armored_mech += u.quantity;
                break;
            case military::UnitType::Artillery:
            case military::UnitType::RailroadGun:
                s.heavy_fire += u.quantity;
                break;
            case military::UnitType::Fighter:
            case military::UnitType::Bomber:
            case military::UnitType::ObservationBalloon:
                s.air += u.quantity;
                break;
            case military::UnitType::Submarine:
            case military::UnitType::Cruiser:
            case military::UnitType::Battleship:
                s.naval += u.quantity;
                break;
            default:
                s.inf_light += u.quantity;
                break;
        }
    }
    return s;
}

inline const char* unit_compact_code_es(military::UnitType type) noexcept {
    switch (type) {
        case military::UnitType::Infantry:           return "Inf";
        case military::UnitType::Cavalry:            return "Cab";
        case military::UnitType::Artillery:          return "Art";
        case military::UnitType::ArmoredCar:         return "Bli";
        case military::UnitType::Tank:               return "Tan";
        case military::UnitType::Transport:          return "Trp";
        case military::UnitType::Submarine:          return "Sub";
        case military::UnitType::Cruiser:            return "Cru";
        case military::UnitType::Battleship:         return "Aco";
        case military::UnitType::Fighter:            return "Caz";
        case military::UnitType::Bomber:             return "Bom";
        case military::UnitType::RailroadGun:        return "Fer";
        case military::UnitType::ObservationBalloon: return "Glo";
        default:                                     return "Uni";
    }
}

/// Formatea la etiqueta de mapa de un ejército según el LOD actual.
inline void format_lod_army_label(
    const military::Army& army,
    LodLevel lod,
    char* out,
    std::size_t out_sz) noexcept {
    if (out == nullptr || out_sz == 0U) return;
    out[0] = '\0';
    const int total = army.total_quantity();
    const bool carrying = army.is_carrying_troops();
    const int embarked = carrying ? army.embarked_unit_count() : 0;

    if (lod == LodLevel::Lod4_Continental || lod == LodLevel::Lod3_Far) {
        if (carrying) {
            std::snprintf(out, out_sz, "%d+%d", total, embarked);
        } else {
            std::snprintf(out, out_sz, "%d", total);
        }
        return;
    }

    if (lod == LodLevel::Lod2_Medium) {
        const ArmorCategorySummary sum = summarize_armor_categories(army);
        char cat_buf[48] = {};
        auto append_cat = [&](int val, const char* tag) {
            if (val <= 0) return;
            const std::size_t cur = std::strlen(cat_buf);
            if (cur + 10U >= sizeof(cat_buf)) return;
            std::snprintf(cat_buf + cur, sizeof(cat_buf) - cur,
                          "%s%d%s", (cur > 0U ? " " : ""), val, tag);
        };
        append_cat(sum.inf_light, "L");
        append_cat(sum.armored_mech, "B");
        append_cat(sum.heavy_fire, "P");
        append_cat(sum.air, "A");
        append_cat(sum.naval, "N");
        if (carrying) {
            std::snprintf(out, out_sz, "%d+%d [%s]", total, embarked, cat_buf);
        } else if (cat_buf[0] != '\0') {
            std::snprintf(out, out_sz, "%d [%s]", total, cat_buf);
        } else {
            std::snprintf(out, out_sz, "%d", total);
        }
        return;
    }

    // LOD 1 (Cercano) y LOD 0 (Muy cercano): composición individual detallada por tipo
    struct TypeEntry {
        military::UnitType type;
        int qty;
        int rank;
    };
    std::array<TypeEntry, 13> entries{};
    std::size_t n_ent = 0U;
    for (const auto& u : army.units) {
        if (u.quantity <= 0) continue;
        bool merged = false;
        for (std::size_t i = 0U; i < n_ent; ++i) {
            if (entries[i].type == u.type) {
                entries[i].qty += u.quantity;
                merged = true;
                break;
            }
        }
        if (!merged && n_ent < entries.size()) {
            entries[n_ent++] = TypeEntry{u.type, u.quantity, unit_power_rank(u.type)};
        }
    }
    std::sort(entries.begin(), entries.begin() + static_cast<std::ptrdiff_t>(n_ent),
              [](const TypeEntry& a, const TypeEntry& b) {
                  if (a.qty != b.qty) return a.qty > b.qty;
                  return a.rank > b.rank;
              });
    const std::size_t max_show = (lod == LodLevel::Lod0_VeryClose) ? 4U : 2U;
    char comp[64] = {};
    for (std::size_t i = 0U; i < n_ent && i < max_show; ++i) {
        const std::size_t cur = std::strlen(comp);
        if (cur + 14U >= sizeof(comp)) break;
        std::snprintf(comp + cur, sizeof(comp) - cur, "%s%d%s",
                      (cur > 0U ? " " : ""), entries[i].qty, unit_compact_code_es(entries[i].type));
    }
    if (n_ent > max_show) {
        const std::size_t cur = std::strlen(comp);
        if (cur + 4U < sizeof(comp)) {
            std::snprintf(comp + cur, sizeof(comp) - cur, "+");
        }
    }
    if (carrying) {
        std::snprintf(out, out_sz, "%s (+%d)", comp[0] ? comp : "0", embarked);
    } else if (comp[0] != '\0') {
        std::snprintf(out, out_sz, "%s", comp);
    } else {
        std::snprintf(out, out_sz, "%d", total);
    }
}

/// Elemento de entrada para agrupación visual continental (LOD 4) sin modificar los ejércitos reales.
struct LodArmyInput {
    std::uint32_t army_id = military::kInvalidMilitaryId;
    std::uint8_t owner_nation = 0U;
    military::UnitDomain domain = military::UnitDomain::Land;
    military::UnitType strongest_type = military::UnitType::Infantry;
    int screen_x = 0;
    int screen_y = 0;
    int unit_count = 0;
    int embarked_count = 0;
    bool selected = false;
    bool in_combat = false;
    bool moving = false;
    bool forced_march = false;
};

struct ContinentalArmyCluster {
    std::uint8_t owner_nation = 0U;
    military::UnitDomain domain = military::UnitDomain::Land;
    military::UnitType strongest_type = military::UnitType::Infantry;
    int strongest_rank = -1;
    int center_x = 0;
    int center_y = 0;
    int total_units = 0;
    int total_embarked = 0;
    bool any_selected = false;
    bool any_combat = false;
    bool any_moving = false;
    bool any_forced_march = false;
    std::vector<std::uint32_t> army_ids;
};

/// Agrupa visualmente ejércitos cercanos del mismo país y dominio en vista continental (LOD 4).
/// Garantiza que la simulación subyacente permanezca intacta y permite selección exacta del grupo.
inline void build_continental_army_clusters(
    const std::vector<LodArmyInput>& inputs,
    int radius_px,
    std::vector<ContinentalArmyCluster>& out_clusters) {
    out_clusters.clear();
    if (inputs.empty()) return;
    const int r2 = std::max(1, radius_px) * std::max(1, radius_px);

    std::vector<bool> visited(inputs.size(), false);
    for (std::size_t i = 0U; i < inputs.size(); ++i) {
        if (visited[i]) continue;
        visited[i] = true;
        const LodArmyInput& seed = inputs[i];

        ContinentalArmyCluster cl;
        cl.owner_nation = seed.owner_nation;
        cl.domain = seed.domain;
        cl.strongest_type = seed.strongest_type;
        cl.strongest_rank = unit_power_rank(seed.strongest_type);
        cl.total_units = seed.unit_count;
        cl.total_embarked = seed.embarked_count;
        cl.any_selected = seed.selected;
        cl.any_combat = seed.in_combat;
        cl.any_moving = seed.moving;
        cl.any_forced_march = seed.forced_march;
        cl.army_ids.push_back(seed.army_id);

        long long sum_x = seed.screen_x;
        long long sum_y = seed.screen_y;
        int cnt = 1;

        for (std::size_t j = i + 1U; j < inputs.size(); ++j) {
            if (visited[j]) continue;
            const LodArmyInput& cand = inputs[j];
            if (cand.owner_nation != cl.owner_nation || cand.domain != cl.domain) continue;
            const int avg_x = static_cast<int>(sum_x / cnt);
            const int avg_y = static_cast<int>(sum_y / cnt);
            const int dx = cand.screen_x - avg_x;
            const int dy = cand.screen_y - avg_y;
            if (dx * dx + dy * dy <= r2) {
                visited[j] = true;
                sum_x += cand.screen_x;
                sum_y += cand.screen_y;
                ++cnt;
                cl.total_units += cand.unit_count;
                cl.total_embarked += cand.embarked_count;
                cl.any_selected = cl.any_selected || cand.selected;
                cl.any_combat = cl.any_combat || cand.in_combat;
                cl.any_moving = cl.any_moving || cand.moving;
                cl.any_forced_march = cl.any_forced_march || cand.forced_march;
                const int cr = unit_power_rank(cand.strongest_type);
                if (cr > cl.strongest_rank) {
                    cl.strongest_rank = cr;
                    cl.strongest_type = cand.strongest_type;
                }
                cl.army_ids.push_back(cand.army_id);
            }
        }
        cl.center_x = static_cast<int>(sum_x / cnt);
        cl.center_y = static_cast<int>(sum_y / cnt);
        out_clusters.push_back(std::move(cl));
    }
}

// ============================================================================
// Etiquetas de países estilo HOI4 (interiorizadas, rotadas y curvadas)
// ============================================================================

struct Hoi4LabelGlyphPlacement {
    std::uint32_t codepoint = 0U;
    float cx = 0.0f;        // Posición X en espacio mundo del centro del glifo
    float cy = 0.0f;        // Posición Y en espacio mundo del centro del glifo
    float angle_deg = 0.0f; // Ángulo tangente en grados (sentido horario SDL)
};

struct Hoi4CountryLabelLayout {
    std::uint8_t nation_id = 0U;
    bool valid = false;
    float font_scale = 1.0f;  // Escala continua sobre la fuente bitmap 5x7 (altura = 7 * font_scale)
    float anchor_x = 0.0f;    // Polo de inaccesibilidad / centro en mundo
    float anchor_y = 0.0f;
    float axis_angle_deg = 0.0f;
    int line_count = 1;       // 1 o 2 líneas
    std::vector<Hoi4LabelGlyphPlacement> glyphs;
};

namespace detail {

inline std::string strip_label_suffixes_es(const std::string& raw) {
    std::string s = raw;
    static const char* kSuffixes[] = {
        " (AUXILIAR)", " (Auxiliar)", " (auxiliar)",
        " (APROX.)", " (Aprox.)", " (aprox.)",
        " (AUTÓNOMO)", " (autónomo)",
        " (OCUP. AH)", " (ADM. BRITÁNICA)", " (OCUP. BRITÁNICA)"
    };
    for (const char* suf : kSuffixes) {
        const std::size_t pos = s.find(suf);
        if (pos != std::string::npos) {
            s.erase(pos);
        }
    }
    while (!s.empty() && s.back() == ' ') {
        s.pop_back();
    }
    while (!s.empty() && s.front() == ' ') {
        s.erase(s.begin());
    }

    // Nombres cartográficos concisos estilo HOI4 para que quepan con elegancia dentro de cada frontera
    struct ShortAlias {
        const char* match;
        const char* display;
    };
    static constexpr ShortAlias kAliases[] = {
        {"Imperio austrohúngaro",     "AUSTRIA-HUNGRÍA"},
        {"Imperio alemán",            "ALEMANIA"},
        {"Imperio ruso",              "RUSIA"},
        {"Imperio otomano",           "OTOMANO"},
        {"República francesa",        "FRANCIA"},
        {"Reino de España",           "ESPAÑA"},
        {"Reino de Italia",           "ITALIA"},
        {"Reino de Suecia",           "SUECIA"},
        {"Reino de Noruega",          "NORUEGA"},
        {"Reino de Rumanía",          "RUMANÍA"},
        {"Reino de Grecia",           "GRECIA"},
        {"Reino de Portugal",         "PORTUGAL"},
        {"Reino de Serbia",           "SERBIA"},
        {"Reino de Bélgica",          "BÉLGICA"},
        {"Reino de Dinamarca",        "DINAMARCA"},
        {"Reino Unido",               "REINO UNIDO"},
        {"Principado de Bulgaria",    "BULGARIA"},
        {"Principado de Montenegro",  "MONTENEGRO"},
        {"Gran Ducado de Finlandia",  "FINLANDIA"},
        {"Jedivato de Egipto",        "EGIPTO"},
        {"Sultanato de Marruecos",    "MARRUECOS"},
        {"Argelia francesa",          "ARGELIA"},
        {"Protectorado de Túnez",     "TÚNEZ"},
        {"Bosnia y Herzegovina",      "BOSNIA"},
        {"Países Bajos",              "PAÍSES BAJOS"},
        {"Estado de Creta",           "CRETA"}
    };
    for (const auto& al : kAliases) {
        if (s == al.match) {
            return std::string(al.display);
        }
    }
    return s;
}

inline void decode_utf8_codepoints(
    const std::string& s,
    std::vector<std::uint32_t>& out_cps) {
    out_cps.clear();
    const char* p = s.c_str();
    while (*p != '\0') {
        const std::uint32_t cp = platform::next_utf8_codepoint(p);
        if (cp != 0U && cp != '\n' && cp != '\r') {
            out_cps.push_back(cp);
        }
    }
}

/// Resuelve el sistema lineal 3x3 simétrico para ajustar s(u) = a*u^2 + b*u + c.
inline bool solve_quadratic_fit_3x3(
    const double* u,
    const double* s,
    std::size_t n,
    double& out_a,
    double& out_b,
    double& out_c) noexcept {
    out_a = 0.0;
    out_b = 0.0;
    out_c = 0.0;
    if (n < 3U) return false;
    double su0 = 0.0, su1 = 0.0, su2 = 0.0, su3 = 0.0, su4 = 0.0;
    double sy0 = 0.0, sy1 = 0.0, sy2 = 0.0;
    for (std::size_t i = 0U; i < n; ++i) {
        const double x = u[i];
        const double x2 = x * x;
        const double y = s[i];
        su0 += 1.0;
        su1 += x;
        su2 += x2;
        su3 += x2 * x;
        su4 += x2 * x2;
        sy0 += y;
        sy1 += x * y;
        sy2 += x2 * y;
    }
    double m[3][4] = {
        {su4, su3, su2, sy2},
        {su3, su2, su1, sy1},
        {su2, su1, su0, sy0}
    };
    // Eliminación gaussiana con pivoteo parcial
    for (int col = 0; col < 3; ++col) {
        int piv = col;
        double best = std::fabs(m[col][col]);
        for (int r = col + 1; r < 3; ++r) {
            const double v = std::fabs(m[r][col]);
            if (v > best) {
                best = v;
                piv = r;
            }
        }
        if (best < 1e-9) return false;
        if (piv != col) {
            for (int c = col; c < 4; ++c) {
                std::swap(m[col][c], m[piv][c]);
            }
        }
        const double diag = m[col][col];
        for (int r = col + 1; r < 3; ++r) {
            const double f = m[r][col] / diag;
            for (int c = col; c < 4; ++c) {
                m[r][c] -= f * m[col][c];
            }
        }
    }
    double sol[3] = {0.0, 0.0, 0.0};
    for (int r = 2; r >= 0; --r) {
        double rhs = m[r][3];
        for (int c = r + 1; c < 3; ++c) {
            rhs -= m[r][c] * sol[c];
        }
        sol[r] = rhs / m[r][r];
    }
    out_a = sol[0];
    out_b = sol[1];
    out_c = sol[2];
    return std::isfinite(out_a) && std::isfinite(out_b) && std::isfinite(out_c);
}

} // namespace detail

/// Calcula etiquetas cartográficas estilo HOI4 para cada nación:
/// usa la componente conexa principal, el polo de inaccesibilidad, eje principal PCA,
/// curva suave siguiendo el espinazo del país y ajuste automático 1/2 líneas dentro de la frontera.
inline void compute_hoi4_country_labels(
    const world::WorldMap& world,
    std::vector<Hoi4CountryLabelLayout>& out_labels) {
    out_labels.clear();
    const int w = world.width;
    const int h = world.height;
    if (w <= 0 || h <= 0 || world.nations.empty() || world.province_map.empty()) {
        return;
    }
    const std::size_t total = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    if (world.province_map.size() < total) {
        return;
    }

    constexpr std::uint8_t kNoNat = 0xFFU;
    std::vector<std::uint8_t> nat_map(total, kNoNat);
    for (std::size_t i = 0U; i < total; ++i) {
        const std::uint16_t pid = world.province_map[i];
        if (pid != world::kNoProvince && pid < world.provinces.size()) {
            nat_map[i] = world.provinces[pid].nation_id;
        }
    }

    // Transformada de distancia Chamfer en 2 pasadas (O(W*H)) para encontrar el polo interior.
    std::vector<std::uint16_t> dist(total, 0U);
    constexpr std::uint16_t kMaxDist = 60000U;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const std::size_t i = static_cast<std::size_t>(y) * static_cast<std::size_t>(w) +
                                  static_cast<std::size_t>(x);
            const std::uint8_t n = nat_map[i];
            if (n == kNoNat) continue;
            if (x == 0 || y == 0 || x == w - 1 || y == h - 1 ||
                nat_map[i - 1U] != n ||
                nat_map[i + 1U] != n ||
                nat_map[i - static_cast<std::size_t>(w)] != n ||
                nat_map[i + static_cast<std::size_t>(w)] != n) {
                dist[i] = 1U;
            } else {
                const std::uint16_t dl = dist[i - 1U];
                const std::uint16_t du = dist[i - static_cast<std::size_t>(w)];
                dist[i] = static_cast<std::uint16_t>(std::min<std::uint32_t>(
                    kMaxDist, static_cast<std::uint32_t>(std::min(dl, du)) + 1U));
            }
        }
    }
    for (int y = h - 2; y >= 1; --y) {
        for (int x = w - 2; x >= 1; --x) {
            const std::size_t i = static_cast<std::size_t>(y) * static_cast<std::size_t>(w) +
                                  static_cast<std::size_t>(x);
            const std::uint8_t n = nat_map[i];
            if (n == kNoNat || dist[i] <= 1U) continue;
            const std::uint16_t dr = dist[i + 1U];
            const std::uint16_t dd = dist[i + static_cast<std::size_t>(w)];
            const std::uint16_t cand = static_cast<std::uint16_t>(std::min<std::uint32_t>(
                kMaxDist, static_cast<std::uint32_t>(std::min(dr, dd)) + 1U));
            if (cand < dist[i]) {
                dist[i] = cand;
            }
        }
    }

    // Identificar la componente conexa principal de cada nación (excluyendo islas/colonias pequeñas).
    struct CompStats {
        std::int32_t comp_id = -1;
        std::uint32_t area = 0U;
        double sum_x = 0.0;
        double sum_y = 0.0;
        double sum_xx = 0.0;
        double sum_xy = 0.0;
        double sum_yy = 0.0;
        int pole_x = 0;
        int pole_y = 0;
        std::uint16_t pole_dist = 0U;
    };

    const std::size_t num_nations = world.nations.size();
    std::vector<CompStats> best_comp(num_nations);
    std::vector<std::int32_t> comp_map(total, -1);
    std::vector<std::uint32_t> bfs_q;
    bfs_q.reserve(4096U);
    std::int32_t next_comp_id = 0;

    for (std::size_t i = 0U; i < total; ++i) {
        const std::uint8_t nid = nat_map[i];
        if (nid == kNoNat || nid >= num_nations || comp_map[i] >= 0) continue;

        const std::int32_t cid = next_comp_id++;
        comp_map[i] = cid;
        bfs_q.clear();
        bfs_q.push_back(static_cast<std::uint32_t>(i));

        CompStats cs{};
        cs.comp_id = cid;
        std::size_t head = 0U;
        while (head < bfs_q.size()) {
            const std::uint32_t idx = bfs_q[head++];
            const int x = static_cast<int>(idx % static_cast<std::uint32_t>(w));
            const int y = static_cast<int>(idx / static_cast<std::uint32_t>(w));
            ++cs.area;
            const double fx = static_cast<double>(x);
            const double fy = static_cast<double>(y);
            cs.sum_x += fx;
            cs.sum_y += fy;
            cs.sum_xx += fx * fx;
            cs.sum_xy += fx * fy;
            cs.sum_yy += fy * fy;
            if (dist[idx] > cs.pole_dist) {
                cs.pole_dist = dist[idx];
                cs.pole_x = x;
                cs.pole_y = y;
            }
            if (x > 0) {
                const std::uint32_t nb = idx - 1U;
                if (nat_map[nb] == nid && comp_map[nb] < 0) { comp_map[nb] = cid; bfs_q.push_back(nb); }
            }
            if (x + 1 < w) {
                const std::uint32_t nb = idx + 1U;
                if (nat_map[nb] == nid && comp_map[nb] < 0) { comp_map[nb] = cid; bfs_q.push_back(nb); }
            }
            if (y > 0) {
                const std::uint32_t nb = idx - static_cast<std::uint32_t>(w);
                if (nat_map[nb] == nid && comp_map[nb] < 0) { comp_map[nb] = cid; bfs_q.push_back(nb); }
            }
            if (y + 1 < h) {
                const std::uint32_t nb = idx + static_cast<std::uint32_t>(w);
                if (nat_map[nb] == nid && comp_map[nb] < 0) { comp_map[nb] = cid; bfs_q.push_back(nb); }
            }
        }
        if (cs.area > best_comp[nid].area) {
            best_comp[nid] = cs;
        }
    }

    auto inside_comp = [&](int x, int y, std::int32_t cid) noexcept -> bool {
        if (x < 0 || y < 0 || x >= w || y >= h) return false;
        return comp_map[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) +
                        static_cast<std::size_t>(x)] == cid;
    };

    out_labels.resize(num_nations);
    constexpr double kPi = 3.14159265358979323846;

    for (std::size_t ni = 0U; ni < num_nations; ++ni) {
        Hoi4CountryLabelLayout& lay = out_labels[ni];
        lay.nation_id = static_cast<std::uint8_t>(ni);
        const CompStats& cs = best_comp[ni];
        if (cs.comp_id < 0 || cs.area < 120U || cs.pole_dist < 3U) {
            continue;
        }

        const std::string display = detail::strip_label_suffixes_es(world.nations[ni].name);
        std::vector<std::uint32_t> cps;
        detail::decode_utf8_codepoints(display, cps);
        if (cps.empty()) continue;

        const double n_inv = 1.0 / static_cast<double>(cs.area);
        const double mx = cs.sum_x * n_inv;
        const double my = cs.sum_y * n_inv;
        const double cxx = std::max(0.0, cs.sum_xx * n_inv - mx * mx);
        const double cxy = cs.sum_xy * n_inv - mx * my;
        const double cyy = std::max(0.0, cs.sum_yy * n_inv - my * my);

        const double trace = cxx + cyy;
        const double diff = cxx - cyy;
        const double disc = std::sqrt(diff * diff + 4.0 * cxy * cxy);
        const double lam1 = 0.5 * (trace + disc);
        const double lam2 = std::max(1.0, 0.5 * (trace - disc));
        const double aspect = std::sqrt(std::max(1.0, lam1) / lam2);

        double theta = 0.5 * std::atan2(2.0 * cxy, diff);
        // Mantener lectura izquierda -> derecha
        while (theta > 0.5 * kPi) theta -= kPi;
        while (theta <= -0.5 * kPi) theta += kPi;

        if (aspect < 1.55) {
            theta = 0.0;
        } else {
            const double max_rad = ((aspect > 2.8) ? 62.0 : 48.0) * (kPi / 180.0);
            theta = std::clamp(theta, -max_rad, max_rad);
            if (std::fabs(theta) < 9.0 * (kPi / 180.0)) {
                theta = 0.0;
            }
        }

        const double ux = std::cos(theta);
        const double uy = std::sin(theta);
        const double vx = -uy;
        const double vy = ux;

        // Trazar la cuerda interior más larga paralela al eje principal cerca del polo interior.
        const double base_x = static_cast<double>(cs.pole_x);
        const double base_y = static_cast<double>(cs.pole_y);
        auto measure_chord = [&](double ox, double oy, double& t_neg, double& t_pos) noexcept {
            t_neg = 0.0;
            t_pos = 0.0;
            const int max_step = w + h;
            for (int step = 1; step < max_step; ++step) {
                const int px = static_cast<int>(std::lround(ox + ux * static_cast<double>(step)));
                const int py = static_cast<int>(std::lround(oy + uy * static_cast<double>(step)));
                if (!inside_comp(px, py, cs.comp_id)) break;
                t_pos = static_cast<double>(step);
            }
            for (int step = 1; step < max_step; ++step) {
                const int px = static_cast<int>(std::lround(ox - ux * static_cast<double>(step)));
                const int py = static_cast<int>(std::lround(oy - uy * static_cast<double>(step)));
                if (!inside_comp(px, py, cs.comp_id)) break;
                t_neg = -static_cast<double>(step);
            }
        };

        double best_ox = base_x;
        double best_oy = base_y;
        double best_tneg = 0.0;
        double best_tpos = 0.0;
        double best_score = -1.0;

        // Probar varios desplazamientos perpendiculares dentro del cuerpo principal
        const int max_shift = std::max(0, static_cast<int>(cs.pole_dist) / 2);
        for (int ds = -max_shift; ds <= max_shift; ds += std::max(1, max_shift / 3)) {
            const double ox = base_x + vx * static_cast<double>(ds);
            const double oy = base_y + vy * static_cast<double>(ds);
            if (!inside_comp(static_cast<int>(std::lround(ox)),
                             static_cast<int>(std::lround(oy)), cs.comp_id)) {
                continue;
            }
            double tn = 0.0, tp = 0.0;
            measure_chord(ox, oy, tn, tp);
            const double len = tp - tn;
            const double d_pen = static_cast<double>(std::abs(ds)) * 0.4;
            if (len - d_pen > best_score) {
                best_score = len - d_pen;
                best_ox = ox;
                best_oy = oy;
                best_tneg = tn;
                best_tpos = tp;
            }
        }

        const double chord_len = best_tpos - best_tneg;
        if (chord_len < 12.0) continue;

        const double t_center = 0.5 * (best_tneg + best_tpos);
        const double half_chord = 0.5 * chord_len;
        const double origin_x = best_ox + ux * t_center;
        const double origin_y = best_oy + uy * t_center;

        // Muestrear secciones perpendiculares para ajustar una curva suave interior (espinazo HOI4).
        constexpr std::size_t kSamples = 7U;
        double su[kSamples] = {};
        double smid[kSamples] = {};
        double sthick[kSamples] = {};
        std::size_t valid_samples = 0U;
        const int max_perp = std::max(4, static_cast<int>(chord_len));
        for (std::size_t k = 0U; k < kSamples; ++k) {
            const double frac = -0.72 + 1.44 * (static_cast<double>(k) / static_cast<double>(kSamples - 1U));
            const double t_s = frac * half_chord;
            const double sx = origin_x + ux * t_s;
            const double sy = origin_y + uy * t_s;
            if (!inside_comp(static_cast<int>(std::lround(sx)),
                             static_cast<int>(std::lround(sy)), cs.comp_id)) {
                continue;
            }
            double sn = 0.0, sp = 0.0;
            for (int step = 1; step < max_perp; ++step) {
                if (!inside_comp(static_cast<int>(std::lround(sx + vx * static_cast<double>(step))),
                                 static_cast<int>(std::lround(sy + vy * static_cast<double>(step))),
                                 cs.comp_id)) {
                    break;
                }
                sp = static_cast<double>(step);
            }
            for (int step = 1; step < max_perp; ++step) {
                if (!inside_comp(static_cast<int>(std::lround(sx - vx * static_cast<double>(step))),
                                 static_cast<int>(std::lround(sy - vy * static_cast<double>(step))),
                                 cs.comp_id)) {
                    break;
                }
                sn = -static_cast<double>(step);
            }
            su[valid_samples] = frac;
            smid[valid_samples] = 0.5 * (sn + sp);
            sthick[valid_samples] = sp - sn;
            ++valid_samples;
        }
        if (valid_samples < 3U) continue;

        double thick_sorted[kSamples] = {};
        for (std::size_t k = 0U; k < valid_samples; ++k) thick_sorted[k] = sthick[k];
        std::sort(thick_sorted, thick_sorted + valid_samples);
        const double median_thick = thick_sorted[valid_samples / 2U];
        const double q25_thick = thick_sorted[valid_samples / 4U];

        double curve_a = 0.0, curve_b = 0.0, curve_c = 0.0;
        if (!detail::solve_quadratic_fit_3x3(su, smid, valid_samples, curve_a, curve_b, curve_c)) {
            curve_a = 0.0;
            curve_b = 0.0;
            curve_c = 0.0;
        }
        // Limitar curvatura y pendiente residual para mantener tipografía editorial armoniosa.
        const double max_a = std::min(half_chord * 0.22, median_thick * 0.30);
        const double max_b = std::min(half_chord * 0.24, median_thick * 0.25);
        curve_a = std::clamp(curve_a, -max_a, max_a);
        curve_b = std::clamp(curve_b, -max_b, max_b);
        curve_c = std::clamp(curve_c, -median_thick * 0.20, median_thick * 0.20);

        // Medir avance proporcional real en unidades de altura de mayúscula (cap_height = 1.0)
        const double inv_cap = 1.0 / static_cast<double>(hoi4_font::kCapHeight);
        auto glyph_adv_norm = [&](std::uint32_t cp) noexcept -> double {
            if (cp == ' ') return static_cast<double>(hoi4_font::kSpaceAdvance) * inv_cap;
            if (const auto* gm = hoi4_font::find_glyph(cp)) {
                return static_cast<double>(gm->advance) * inv_cap;
            }
            return 0.72;
        };
        auto span_adv_norm = [&](std::size_t a, std::size_t b) noexcept -> double {
            double total_adv = 0.0;
            for (std::size_t i = a; i < b; ++i) {
                total_adv += glyph_adv_norm(cps[i]);
            }
            return std::max(0.5, total_adv);
        };

        // Evaluar si conviene 1 línea o 2 líneas (corte en espacio o guion) para maximizar tamaño interior.
        const double margin_len = std::max(4.0, std::min(16.0, chord_len * 0.09));
        const double usable_len = std::max(6.0, chord_len - margin_len * 2.0);
        const double usable_h = std::max(
            4.0,
            std::min(q25_thick * 0.76, static_cast<double>(cs.pole_dist) * 1.44));
        constexpr double kCapWorldPerScale = 7.0;
        constexpr double kLineGapFactor = 0.34;

        std::size_t best_split = cps.size();
        bool include_split_char = false;
        const double full_adv = span_adv_norm(0U, cps.size());
        double best_cap_world = std::min(usable_len / full_adv, usable_h);
        const double one_line_cap = best_cap_world;

        for (std::size_t sp = 1U; sp + 1U < cps.size(); ++sp) {
            if (cps[sp] != ' ' && cps[sp] != '-') continue;
            const bool keep_dash = (cps[sp] == '-');
            const std::size_t end1 = keep_dash ? (sp + 1U) : sp;
            const std::size_t start2 = sp + 1U;
            if (end1 == 0U || start2 >= cps.size()) continue;
            const double w1 = span_adv_norm(0U, end1);
            const double w2 = span_adv_norm(start2, cps.size());
            const double sw = usable_len / std::max(w1, w2);
            const double sh = usable_h / (2.0 + kLineGapFactor);
            const double sc = std::min(sw, sh);
            if (sc > best_cap_world && sc > one_line_cap * 1.12) {
                best_cap_world = sc;
                best_split = sp;
                include_split_char = keep_dash;
            }
        }

        // Limitar altura máxima editorial para que Rusia no domine agresivamente toda la pantalla
        double cap_world = std::min(best_cap_world, 28.0);
        if (cap_world < 3.1) {
            continue;
        }

        const int line_count = (best_split < cps.size()) ? 2 : 1;
        std::vector<Hoi4LabelGlyphPlacement> candidate;
        candidate.reserve(cps.size());

        auto build_candidate = [&](double cap_h) -> bool {
            candidate.clear();
            auto place_line = [&](std::size_t start_idx, std::size_t end_idx, double v_line_off) {
                if (end_idx <= start_idx) return;
                const double base_w = span_adv_norm(start_idx, end_idx) * cap_h;
                // Tracking elegante estilo HOI4 (modesto para evitar huecos entre letras)
                const double extra_max = std::max(0.0, (usable_len - base_w) * 0.36);
                const std::size_t gaps = (end_idx - start_idx > 1U) ? (end_idx - start_idx - 1U) : 0U;
                const double track_per_gap = (gaps > 0U)
                                                 ? std::min(extra_max / static_cast<double>(gaps), cap_h * 0.22)
                                                 : 0.0;
                const double line_w = base_w + track_per_gap * static_cast<double>(gaps);
                double cursor = -0.5 * line_w;
                for (std::size_t i = start_idx; i < end_idx; ++i) {
                    const std::uint32_t cp = cps[i];
                    const double adv = glyph_adv_norm(cp) * cap_h;
                    const double t = cursor + 0.5 * adv;
                    cursor += adv + track_per_gap;
                    if (cp == ' ') continue;

                    const double u_norm = (half_chord > 1e-3) ? std::clamp(t / half_chord, -1.0, 1.0) : 0.0;
                    const double s_off = curve_a * u_norm * u_norm + curve_b * u_norm + curve_c + v_line_off;
                    const double ds_dt = (half_chord > 1e-3)
                                             ? ((2.0 * curve_a * u_norm + curve_b) / half_chord)
                                             : 0.0;
                    const double tx = ux + ds_dt * vx;
                    const double ty = uy + ds_dt * vy;
                    double ang_deg = std::atan2(ty, tx) * (180.0 / kPi);
                    if (ang_deg > 84.0) ang_deg = 84.0;
                    if (ang_deg < -84.0) ang_deg = -84.0;

                    Hoi4LabelGlyphPlacement gp{};
                    gp.codepoint = cp;
                    gp.cx = static_cast<float>(origin_x + ux * t + vx * s_off);
                    gp.cy = static_cast<float>(origin_y + uy * t + vy * s_off);
                    gp.angle_deg = static_cast<float>(ang_deg);
                    candidate.push_back(gp);
                }
            };

            if (line_count == 1) {
                place_line(0U, cps.size(), 0.0);
            } else {
                const std::size_t end1 = include_split_char ? (best_split + 1U) : best_split;
                const double half_step = 0.5 * (1.0 + kLineGapFactor) * cap_h;
                place_line(0U, end1, -half_step);
                place_line(best_split + 1U, cps.size(), +half_step);
            }

            // Validación estricta: las 4 esquinas de cada glifo deben quedar dentro de la frontera
            const double pad_h = std::min(0.85, cap_h * 0.12);
            const double pad_w = std::min(0.65, cap_h * 0.09);
            const double half_h = 0.5 * cap_h + pad_h;
            for (const auto& g : candidate) {
                const double half_w = 0.5 * glyph_adv_norm(g.codepoint) * cap_h + pad_w;
                const double rad = static_cast<double>(g.angle_deg) * (kPi / 180.0);
                const double ca = std::cos(rad);
                const double sa = std::sin(rad);
                const double dx_arr[4] = {-half_w, half_w, -half_w, half_w};
                const double dy_arr[4] = {-half_h, -half_h, half_h, half_h};
                for (int c = 0; c < 4; ++c) {
                    const int px = static_cast<int>(std::lround(static_cast<double>(g.cx) + dx_arr[c] * ca - dy_arr[c] * sa));
                    const int py = static_cast<int>(std::lround(static_cast<double>(g.cy) + dx_arr[c] * sa + dy_arr[c] * ca));
                    if (!inside_comp(px, py, cs.comp_id)) {
                        return false;
                    }
                }
            }
            return !candidate.empty();
        };

        bool fits = false;
        for (int iter = 0; iter < 14; ++iter) {
            if (cap_world < 3.1) break;
            if (build_candidate(cap_world)) {
                fits = true;
                break;
            }
            cap_world *= 0.86;
        }
        if (!fits) continue;

        lay.valid = true;
        lay.font_scale = static_cast<float>(cap_world / kCapWorldPerScale);
        lay.line_count = line_count;
        lay.axis_angle_deg = static_cast<float>(theta * (180.0 / kPi));
        lay.anchor_x = static_cast<float>(origin_x + vx * curve_c);
        lay.anchor_y = static_cast<float>(origin_y + vy * curve_c);
        lay.glyphs = std::move(candidate);
    }
}

#if !defined(ENGINE_LOD_NO_SDL)

inline void set_sdl_scale_nearest(SDL_Texture* tex) noexcept {
#if SDL_VERSION_ATLEAST(2, 0, 12)
    if (tex != nullptr) SDL_SetTextureScaleMode(tex, SDL_ScaleModeNearest);
#else
    (void)tex;
#endif
}

inline void set_sdl_scale_linear(SDL_Texture* tex) noexcept {
#if SDL_VERSION_ATLEAST(2, 0, 12)
    if (tex != nullptr) SDL_SetTextureScaleMode(tex, SDL_ScaleModeLinear);
#else
    (void)tex;
#endif
}

/// Atlas tipográfico serif de alta resolución (Liberation Serif Bold 36px, RLE) para etiquetas HOI4 nítidas.
class CartographicFontAtlas {
public:
    ~CartographicFontAtlas() noexcept { clear(); }

    void clear() noexcept {
        if (tex_ != nullptr) {
            SDL_DestroyTexture(tex_);
            tex_ = nullptr;
        }
    }

    bool ensure_built(SDL_Renderer* r) noexcept {
        if (tex_ != nullptr) return true;
        if (r == nullptr) return false;

        const std::size_t total =
            static_cast<std::size_t>(hoi4_font::kAtlasW) * static_cast<std::size_t>(hoi4_font::kAtlasH);
        std::vector<std::uint32_t> px(total, 0U);
        std::size_t out_idx = 0U;
        for (std::size_t i = 0U; i + 1U < hoi4_font::kAtlasRleSize && out_idx < total; i += 2U) {
            const std::size_t run = hoi4_font::kAtlasRle[i];
            const std::uint32_t alpha = hoi4_font::kAtlasRle[i + 1U];
            const std::uint32_t val = (alpha << 24U) | 0x00FFFFFFU;
            const std::size_t end = std::min(total, out_idx + run);
            while (out_idx < end) {
                px[out_idx++] = val;
            }
        }

        tex_ = SDL_CreateTexture(
            r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, hoi4_font::kAtlasW, hoi4_font::kAtlasH);
        if (tex_ == nullptr) return false;
        if (SDL_UpdateTexture(tex_, nullptr, px.data(), hoi4_font::kAtlasW * 4) != 0) {
            SDL_DestroyTexture(tex_);
            tex_ = nullptr;
            return false;
        }
        SDL_SetTextureBlendMode(tex_, SDL_BLENDMODE_BLEND);
        set_sdl_scale_linear(tex_);
        return true;
    }

    SDL_Texture* texture() const noexcept { return tex_; }

private:
    SDL_Texture* tex_ = nullptr;
};

/// Dibuja un nombre de país estilo HOI4 con fuente serif nítida, rotación tangente y halo sutil legible.
inline void render_hoi4_country_label(
    SDL_Renderer* r,
    CartographicFontAtlas& atlas,
    const Hoi4CountryLabelLayout& lay,
    const graphics::Camera2D& cam,
    int view_ox,
    int view_oy,
    graphics::Color nation_color,
    bool is_selected,
    std::uint8_t alpha = 255U) noexcept {
    if (r == nullptr || !lay.valid || lay.glyphs.empty() || alpha < 12U) return;
    if (!atlas.ensure_built(r)) return;
    SDL_Texture* tex = atlas.texture();
    if (tex == nullptr) return;

    const float lum = 0.299f * static_cast<float>(nation_color.r) +
                      0.587f * static_cast<float>(nation_color.g) +
                      0.114f * static_cast<float>(nation_color.b);
    graphics::Color fg{20U, 17U, 13U, 232U};
    graphics::Color sh{248U, 242U, 224U, 72U};
    if (lum < 118.0f) {
        fg = is_selected ? graphics::Color{248U, 234U, 196U, 244U} : graphics::Color{242U, 234U, 214U, 236U};
        sh = graphics::Color{10U, 12U, 16U, 195U};
    } else if (is_selected) {
        // La frontera dorada marca la nación seleccionada; la tinta oscura editorial mantiene contraste nítido.
        fg = graphics::Color{18U, 14U, 10U, 244U};
        sh = graphics::Color{250U, 238U, 196U, 96U};
    }
    const auto sc_alpha = [&](std::uint8_t a) noexcept -> std::uint8_t {
        return static_cast<std::uint8_t>((static_cast<int>(a) * static_cast<int>(alpha)) / 255);
    };

    const float z = static_cast<float>(std::max(1, cam.zoom()));
    const float cap_px = lay.font_scale * 7.0f * z;
    const float px_scale = cap_px / hoi4_font::kCapHeight;
    constexpr float kDegToRad = 0.0174532925f;

    auto draw_pass = [&](int ox_off, int oy_off, graphics::Color col) {
        SDL_SetTextureColorMod(tex, col.r, col.g, col.b);
        SDL_SetTextureAlphaMod(tex, sc_alpha(col.a));
        for (const auto& g : lay.glyphs) {
            const auto* gm = hoi4_font::find_glyph(g.codepoint);
            if (gm == nullptr) continue;
            int sx = 0, sy = 0;
            cam.world_to_screen(g.cx, g.cy, sx, sy);
            const float dw = std::max(1.0f, static_cast<float>(gm->w) * px_scale);
            const float dh = std::max(1.0f, static_cast<float>(gm->h) * px_scale);
            const float local_x = (static_cast<float>(gm->xoff) + 0.5f * static_cast<float>(gm->w) - 0.5f * gm->advance) * px_scale;
            const float local_y = (static_cast<float>(gm->yoff) + 0.5f * static_cast<float>(gm->h) + 0.5f * hoi4_font::kCapHeight) * px_scale;
            const float rad = g.angle_deg * kDegToRad;
            const float ca = std::cos(rad);
            const float sa = std::sin(rad);
            const float rx = static_cast<float>(view_ox + sx + ox_off) + (local_x * ca - local_y * sa);
            const float ry = static_cast<float>(view_oy + sy + oy_off) + (local_x * sa + local_y * ca);
            const SDL_Rect src{gm->x, gm->y, gm->w, gm->h};
            const SDL_Rect dst{
                static_cast<int>(std::lround(rx - 0.5f * dw)),
                static_cast<int>(std::lround(ry - 0.5f * dh)),
                std::max(1, static_cast<int>(std::lround(dw))),
                std::max(1, static_cast<int>(std::lround(dh)))
            };
            SDL_RenderCopyEx(r, tex, &src, &dst, static_cast<double>(g.angle_deg), nullptr, SDL_FLIP_NONE);
        }
    };

    draw_pass(1, 1, sh);
    draw_pass(-1, 0, graphics::Color{sh.r, sh.g, sh.b, static_cast<std::uint8_t>(sh.a / 2U)});
    draw_pass(0, 0, fg);
    SDL_SetTextureColorMod(tex, 255U, 255U, 255U);
    SDL_SetTextureAlphaMod(tex, 255U);
}

/// Caché VRAM compacta para sprites 16-bit de edificios provinciales (12x12 RGBA32, sin cuadros ni números).
class BuildingSpriteTextureCache {
public:
    static constexpr int kSpriteSize = 12;

    ~BuildingSpriteTextureCache() noexcept { clear(); }

    void clear() noexcept {
        for (auto& kv : cache_) {
            if (kv.second != nullptr) {
                SDL_DestroyTexture(kv.second);
            }
        }
        cache_.clear();
    }

    void draw_building(
        SDL_Renderer* r,
        province::BuildingType type,
        std::uint8_t level,
        bool under_construction,
        int x,
        int y,
        int dst_size,
        std::uint8_t alpha = 255U) noexcept {
        if (r == nullptr || dst_size <= 0 || alpha < 12U) return;
        const std::uint8_t tier = (level >= 4U) ? 3U : ((level >= 2U) ? 2U : 1U);
        const std::uint32_t key =
            (static_cast<std::uint32_t>(static_cast<std::uint8_t>(type)) << 8U) |
            (static_cast<std::uint32_t>(under_construction ? 0U : tier));
        SDL_Texture* tex = get_or_create(r, type, tier, under_construction, key);
        if (tex == nullptr) return;
        // Sombra suave sin caja ni números para destacar la silueta del edificio sobre cualquier terreno
        SDL_SetTextureColorMod(tex, 10U, 12U, 14U);
        SDL_SetTextureAlphaMod(tex, static_cast<std::uint8_t>((static_cast<int>(alpha) * 145) / 255));
        const SDL_Rect sh_dst{x + 1, y + 2, dst_size, dst_size};
        SDL_RenderCopy(r, tex, nullptr, &sh_dst);
        SDL_SetTextureColorMod(tex, 255U, 255U, 255U);
        SDL_SetTextureAlphaMod(tex, alpha);
        const SDL_Rect dst{x, y, dst_size, dst_size};
        SDL_RenderCopy(r, tex, nullptr, &dst);
        SDL_SetTextureAlphaMod(tex, 255U);
    }

private:
    static graphics::Color resolve_px(char ch, bool construction) noexcept {
        auto c = [&](std::uint8_t rr, std::uint8_t gg, std::uint8_t bb, std::uint8_t aa = 255U) noexcept {
            if (construction && ch != 'K' && ch != '.') {
                return graphics::Color{
                    static_cast<std::uint8_t>((static_cast<int>(rr) * 195 + 220 * 60) / 255),
                    static_cast<std::uint8_t>((static_cast<int>(gg) * 185 + 168 * 70) / 255),
                    static_cast<std::uint8_t>((static_cast<int>(bb) * 130 + 68 * 125) / 255),
                    aa
                };
            }
            return graphics::Color{rr, gg, bb, aa};
        };
        switch (ch) {
            case 'K': return graphics::Color{18U, 20U, 24U, 240U}; // Contorno oscuro
            case 'S': return c(182U, 174U, 154U); // Piedra clara
            case 's': return c(128U, 122U, 108U); // Piedra sombreada
            case 'M': return c(138U, 152U, 166U); // Acero / hormigón blindado
            case 'm': return c(84U, 96U, 110U);   // Acero oscuro
            case 'B': return c(188U, 88U, 66U);   // Ladrillo rojo industrial
            case 'b': return c(134U, 58U, 44U);   // Ladrillo sombreado
            case 'G': return c(236U, 200U, 92U);  // Latón / oro / bandera
            case 'W': return c(236U, 228U, 206U); // Crema / lona / humo claro
            case 'w': return c(182U, 186U, 192U); // Humo gris / hierro claro
            case 'R': return c(208U, 68U, 56U);   // Rojo bandera / toldo / manga de viento
            case 'C': return c(92U, 182U, 214U);  // Azul mar / cristal
            case 'T': return c(150U, 108U, 64U);  // Madera / muelle
            case 'E': return c(116U, 168U, 98U);  // Verde guarnición / techo
            case 'Y': return c(242U, 178U, 68U);  // Ventana cálida encendida
            default:  return graphics::Color{0U, 0U, 0U, 0U};
        }
    }

    static const std::array<const char*, kSpriteSize>& rows_for(
        province::BuildingType type,
        std::uint8_t tier,
        bool construction) noexcept {
        // Fortaleza (piedra -> cúpula acero -> ciudadela reforzada)
        static constexpr std::array<const char*, kSpriteSize> kFort1 = {{
            "............",
            ".KK..KK..KK.",
            ".KSKKSSKKsK.",
            ".KSSSSSSSSK.",
            ".KSSKssKSSK.",
            ".KSSSSSSSSK.",
            ".KSSsKKsSSK.",
            ".KssKKKKssK.",
            ".KSSsKKsSSK.",
            ".KSSssssSSK.",
            ".KKKKKKKKKK.",
            "............"
        }};
        static constexpr std::array<const char*, kSpriteSize> kFort2 = {{
            "....KKKK....",
            ".KKKMMMMKKK.",
            ".KMmWWWWmMK.",
            ".KSSMMMMSSK.",
            ".KSSKmmKSSK.",
            ".KSSSSSSSSK.",
            ".KSSsKKsSSK.",
            ".KssKKKKssK.",
            ".KSSsKKsSSK.",
            ".KGSSssSSGK.",
            ".KKKKKKKKKK.",
            "............"
        }};
        static constexpr std::array<const char*, kSpriteSize> kFort3 = {{
            ".KK.KKKK.KK.",
            "KMMKMMMMKMMK",
            "KSSmWWWWmSSK",
            "KSSSMMMMSSSK",
            "KSSmKmmKmSSK",
            "KSSSSSSSSSSK",
            "KSSssKKssSSK",
            "KssKKKKKKssK",
            "KSSssKKssSSK",
            "KGMGGssGGMGK",
            "KKKKKKKKKKKK",
            "............"
        }};
        // Fábrica (1, 2 o 3 chimeneas con ventanas cálidas)
        static constexpr std::array<const char*, kSpriteSize> kFac1 = {{
            "........WW..",
            ".......wWW..",
            ".......KK...",
            ".......KBK..",
            "..KK...KBK..",
            ".KBBKK.KbK..",
            "KBBBBBKBBBK.",
            "KBYBYBKYBYK.",
            "KBBBBBKBBBK.",
            "KbbKbbKbbbK.",
            "KKKKKKKKKKK.",
            "............"
        }};
        static constexpr std::array<const char*, kSpriteSize> kFac2 = {{
            ".....WW..WW.",
            "....wWW.wWW.",
            "....KK..KK..",
            "....KBK.KBK.",
            ".KK.KBK.KBK.",
            "KBBKKbKKKbK.",
            "KBBBBBBBBBK.",
            "KBYBKYBKYBK.",
            "KBBBBBBBBBK.",
            "KbbKbbbbbGK.",
            "KKKKKKKKKKK.",
            "............"
        }};
        static constexpr std::array<const char*, kSpriteSize> kFac3 = {{
            "..WW.WW..WW.",
            ".wWWwWW.wWW.",
            ".KK..KK..KK.",
            ".KBK.KBK.KBK",
            "KBBKKbKKKbKK",
            "KBBBBBBBBBBK",
            "KBYBKYBKYBYK",
            "KBBBBBBBBBBK",
            "KBYBKYBKYBYK",
            "KGbbKbbKbbGK",
            "KKKKKKKKKKKK",
            "............"
        }};
        // Cuartel (Lv1 techo verde-piedra, Lv2 doble ala regimental con estandarte)
        static constexpr std::array<const char*, kSpriteSize> kBar1 = {{
            ".....KKK....",
            ".....KRRK...",
            ".....KWWK...",
            "..KKKKEKK...",
            ".KEEEEEEK...",
            "KSSSSSSSSK..",
            "KSKSSKSSSK..",
            "KSSSSKKSSK..",
            "KSssKKKKsK..",
            "KssSKKKKssK.",
            ".KKKKKKKKKK.",
            "............"
        }};
        static constexpr std::array<const char*, kSpriteSize> kBar2 = {{
            ".....KKK....",
            ".....KRRK...",
            ".....KGGK...",
            ".KKKKEEEEKK.",
            "KEEEEEEEEEEK",
            "KSSSSSSSSSSK",
            "KSYSKSSKYSKK",
            "KSSSSKKSSSSK",
            "KSssKKKKssSK",
            "KGssKKKKssGK",
            "KKKKKKKKKKKK",
            "............"
        }};
        // Oficina de reclutamiento (fachada con frontón y toldo tricolor)
        static constexpr std::array<const char*, kSpriteSize> kRec = {{
            "....KKKK....",
            "..KKWWWWKK..",
            ".KGGGGGGGGK.",
            ".KRRRRRRRRK.",
            ".KSSSSSSSSK.",
            ".KSKSSKSSSK.",
            ".KSSSSKKSSK.",
            ".KSssKTTKsK.",
            ".KSSSSKKSSK.",
            ".KssssssssK.",
            ".KKKKKKKKKK.",
            "............"
        }};
        // Ferrocarril (locomotora a vapor 1908 sobre rieles)
        static constexpr std::array<const char*, kSpriteSize> kRail = {{
            ".......WW...",
            "......wWW...",
            "..KK..KK....",
            ".KmmKKmmK...",
            ".KmmGGmmKK..",
            "KMMMMMMMMMK.",
            "KmMMYMMMMmK.",
            "KmmMMMMMMmK.",
            ".KmKKmKKmK..",
            "KTTTTTTTTTTK",
            "KwKwKwKwKwKw",
            "............"
        }};
        // Puerto (grúa portuaria, muelle y vapor sobre el mar)
        static constexpr std::array<const char*, kSpriteSize> kHarbor = {{
            "..KKKKK.....",
            "..K...K.WW..",
            "..K..K..KK..",
            "..K..K.KRRK.",
            "..K..K.KMMK.",
            ".KKKTTKKKKKK",
            "KTTTTTTTTMMK",
            "KssTTTTTTTTK",
            "KCCCCCCCCCCK",
            "KCwCCwCCwCCK",
            ".KKKKKKKKKK.",
            "............"
        }};
        // Aeródromo (hangar abovedado + biplano crema + manga de viento)
        static constexpr std::array<const char*, kSpriteSize> kAir = {{
            ".........KK.",
            "........KRRK",
            "........KWWK",
            "..KKKK..K...",
            ".KMMMMKKK...",
            "KMMmMMmMMK..",
            "KMKKKKKMMK..",
            "KMK...KMMKK.",
            "KMK..KWWWWWK",
            "KMK...KWWWK.",
            "KKKKKKKTTKK.",
            "............"
        }};

        (void)construction;
        switch (type) {
            case province::BuildingType::Fortress:
                if (tier >= 3U) return kFort3;
                if (tier == 2U) return kFort2;
                return kFort1;
            case province::BuildingType::Factory:
                if (tier >= 3U) return kFac3;
                if (tier == 2U) return kFac2;
                return kFac1;
            case province::BuildingType::Barracks:
                return (tier >= 2U) ? kBar2 : kBar1;
            case province::BuildingType::RecruitingOffice:
                return kRec;
            case province::BuildingType::Railroad:
                return kRail;
            case province::BuildingType::Harbor:
                return kHarbor;
            case province::BuildingType::Aerodrome:
                return kAir;
            default:
                return kFort1;
        }
    }

    SDL_Texture* get_or_create(
        SDL_Renderer* r,
        province::BuildingType type,
        std::uint8_t tier,
        bool construction,
        std::uint32_t key) noexcept {
        auto it = cache_.find(key);
        if (it != cache_.end()) {
            return it->second;
        }
        SDL_Texture* tex = SDL_CreateTexture(
            r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, kSpriteSize, kSpriteSize);
        if (tex == nullptr) return nullptr;

        std::array<std::uint32_t, static_cast<std::size_t>(kSpriteSize) * static_cast<std::size_t>(kSpriteSize)> pixels{};
        const auto& rows = rows_for(type, tier, construction);
        for (int ry = 0; ry < kSpriteSize; ++ry) {
            const char* row = rows[static_cast<std::size_t>(ry)];
            for (int rx = 0; rx < kSpriteSize; ++rx) {
                const char ch = row[rx];
                if (ch == '.') continue;
                const graphics::Color c = resolve_px(ch, construction);
                if (c.a == 0U) continue;
                pixels[static_cast<std::size_t>(ry) * static_cast<std::size_t>(kSpriteSize) +
                       static_cast<std::size_t>(rx)] = graphics::pack_rgba32(c);
            }
        }
        if (SDL_UpdateTexture(tex, nullptr, pixels.data(), kSpriteSize * 4) != 0) {
            SDL_DestroyTexture(tex);
            return nullptr;
        }
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        set_sdl_scale_nearest(tex);
        cache_[key] = tex;
        return tex;
    }

    std::unordered_map<std::uint32_t, SDL_Texture*> cache_;
};

/// Caché VRAM compacta para sprites 16-bit de unidades (24x24 RGBA32, <0.6 MB VRAM máx.).
class UnitSpriteTextureCache {
public:
    static constexpr std::size_t kMaxCachedTextures = 256U;

    ~UnitSpriteTextureCache() noexcept { clear(); }

    void clear() noexcept {
        for (auto& kv : cache_) {
            if (kv.second != nullptr) {
                SDL_DestroyTexture(kv.second);
            }
        }
        cache_.clear();
    }

    SDL_Texture* get_or_create(
        SDL_Renderer* r,
        military::UnitType type,
        std::uint8_t nation_id,
        graphics::Color nation_color) noexcept {
        if (r == nullptr) return nullptr;
        const std::uint32_t key =
            (static_cast<std::uint32_t>(nation_id) << 8U) |
            static_cast<std::uint32_t>(static_cast<std::uint8_t>(type));
        auto it = cache_.find(key);
        if (it != cache_.end()) {
            return it->second;
        }
        if (cache_.size() >= kMaxCachedTextures) {
            clear();
        }
        SDL_Texture* tex = SDL_CreateTexture(
            r,
            SDL_PIXELFORMAT_RGBA32,
            SDL_TEXTUREACCESS_STATIC,
            military::kUnitSprite16Size,
            military::kUnitSprite16Size);
        if (tex == nullptr) return nullptr;

        std::array<std::uint32_t,
                   static_cast<std::size_t>(military::kUnitSprite16Size) *
                       static_cast<std::size_t>(military::kUnitSprite16Size)> pixels{};
        const auto& rows = military::unit_sprite_16bit_rows(type);
        for (int ry = 0; ry < military::kUnitSprite16Size; ++ry) {
            const char* row = rows[static_cast<std::size_t>(ry)];
            for (int rx = 0; rx < military::kUnitSprite16Size; ++rx) {
                const char ch = row[rx];
                if (ch == '.') continue;
                const graphics::Color c = military::resolve_unit_sprite_pixel(ch, nation_color);
                if (c.a == 0U) continue;
                pixels[static_cast<std::size_t>(ry) *
                           static_cast<std::size_t>(military::kUnitSprite16Size) +
                       static_cast<std::size_t>(rx)] = graphics::pack_rgba32(c);
            }
        }
        const int pitch = military::kUnitSprite16Size * 4;
        if (SDL_UpdateTexture(tex, nullptr, pixels.data(), pitch) != 0) {
            SDL_DestroyTexture(tex);
            return nullptr;
        }
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        set_sdl_scale_nearest(tex);
        cache_[key] = tex;
        return tex;
    }

    std::size_t cached_count() const noexcept { return cache_.size(); }

private:
    std::unordered_map<std::uint32_t, SDL_Texture*> cache_;
};

/// Caché VRAM de los 8 iconos de recursos 10x10 idénticos a los menús y estadísticas (3.2 KB total).
class ResourceIconTextureCache {
public:
    ~ResourceIconTextureCache() noexcept { clear(); }

    void clear() noexcept {
        for (SDL_Texture*& tex : icons_) {
            if (tex != nullptr) {
                SDL_DestroyTexture(tex);
                tex = nullptr;
            }
        }
        initialized_ = false;
    }

    void draw_icon(
        SDL_Renderer* r,
        economy::ResourceId res,
        int x,
        int y,
        int dst_size) noexcept {
        if (r == nullptr || dst_size <= 0) return;
        const std::size_t idx = static_cast<std::size_t>(res);
        if (idx >= economy::kResourceCount) return;
        if (!initialized_) {
            build_all(r);
        }
        SDL_Texture* tex = icons_[idx];
        if (tex != nullptr) {
            const SDL_Rect dst{x, y, dst_size, dst_size};
            SDL_RenderCopy(r, tex, nullptr, &dst);
        } else {
            hud::draw_resource_icon(r, x, y, res);
        }
    }

private:
    void build_all(SDL_Renderer* r) noexcept {
        initialized_ = true;
        SDL_Texture* prev_target = SDL_GetRenderTarget(r);
        for (std::size_t i = 0U; i < economy::kResourceCount; ++i) {
            SDL_Texture* tex = SDL_CreateTexture(
                r,
                SDL_PIXELFORMAT_RGBA32,
                SDL_TEXTUREACCESS_TARGET,
                10,
                10);
            if (tex == nullptr) continue;
            SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
            set_sdl_scale_nearest(tex);
            if (SDL_SetRenderTarget(r, tex) == 0) {
                SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
                SDL_SetRenderDrawColor(r, 0, 0, 0, 0);
                SDL_RenderClear(r);
                hud::draw_resource_icon(r, 0, 0, static_cast<economy::ResourceId>(i));
                icons_[i] = tex;
            } else {
                SDL_DestroyTexture(tex);
            }
        }
        SDL_SetRenderTarget(r, prev_target);
    }

    std::array<SDL_Texture*, economy::kResourceCount> icons_{};
    bool initialized_ = false;
};

/// Dibuja una ficha de ejército cacheada en tamaño `box_sz` (24 px LOD0/1, 18 px LOD2).
inline void draw_cached_army_counter(
    SDL_Renderer* r,
    UnitSpriteTextureCache& sprite_cache,
    military::UnitType type,
    std::uint8_t nation_id,
    graphics::Color nation_color,
    int x,
    int y,
    int box_sz,
    bool is_selected,
    bool is_forced_march) noexcept {
    if (r == nullptr || box_sz <= 0) return;
    if (is_selected || is_forced_march) {
        const SDL_Rect outer{x - 1, y - 1, box_sz + 2, box_sz + 2};
        const graphics::Color ring = is_selected
                                         ? graphics::Color{248U, 224U, 128U, 255U}
                                         : graphics::Color{246U, 172U, 64U, 255U};
        SDL_SetRenderDrawColor(r, ring.r, ring.g, ring.b, 255U);
        SDL_RenderDrawRect(r, &outer);
    }
    const SDL_Rect backdrop{x, y + box_sz - std::max(4, box_sz / 4), box_sz, std::max(4, box_sz / 4)};
    SDL_SetRenderDrawColor(r, 16U, 20U, 26U, 120U);
    SDL_RenderFillRect(r, &backdrop);

    SDL_Texture* tex = sprite_cache.get_or_create(r, type, nation_id, nation_color);
    if (tex != nullptr) {
        const SDL_Rect dst{x, y, box_sz, box_sz};
        SDL_RenderCopy(r, tex, nullptr, &dst);
    } else {
        const int sc = std::max(1, box_sz / military::kUnitSprite16Size);
        military::draw_unit_sprite_16bit(r, type, x, y, nation_color, sc, false);
    }
}

/// Dibuja un distintivo estratégico compacto (LOD 3 y LOD 4) con el icono de la unidad más poderosa.
inline void draw_strategic_unit_badge(
    SDL_Renderer* r,
    military::UnitType strongest_type,
    graphics::Color nation_color,
    int x,
    int y,
    int box_sz,
    bool is_selected,
    bool is_forced_march,
    bool is_cluster) noexcept {
    if (r == nullptr || box_sz < 12) return;
    if (is_selected || is_forced_march || is_cluster) {
        const SDL_Rect outer{x - 1, y - 1, box_sz + 2, box_sz + 2};
        const graphics::Color bd = is_selected
                                       ? graphics::Color{248U, 224U, 128U, 255U}
                                       : (is_forced_march ? graphics::Color{246U, 172U, 64U, 255U}
                                                          : graphics::Color{20, 24, 30, 235});
        SDL_SetRenderDrawColor(r, bd.r, bd.g, bd.b, bd.a);
        SDL_RenderDrawRect(r, &outer);
    }
    // Fondo en color nacional con borde oscuro de contraste
    const SDL_Rect bg{x, y, box_sz, box_sz};
    const graphics::Color fill = military::shade_color(nation_color, 82, 6);
    SDL_SetRenderDrawColor(r, fill.r, fill.g, fill.b, 235U);
    SDL_RenderFillRect(r, &bg);
    const graphics::Color edge = is_selected
                                     ? graphics::Color{248U, 224U, 128U, 255U}
                                     : military::shade_color(nation_color, 132, 20);
    SDL_SetRenderDrawColor(r, edge.r, edge.g, edge.b, 255U);
    SDL_RenderDrawRect(r, &bg);

    // Sombra + icono 8x8 de la unidad más poderosa del grupo
    const int icon_scale = (box_sz >= 18) ? 2 : 1;
    const int icon_px = 8 * icon_scale;
    const int ix = x + (box_sz - icon_px) / 2;
    const int iy = y + (box_sz - icon_px) / 2;
    military::draw_unit_icon(r, strongest_type, ix + 1, iy + 1, graphics::Color{12, 16, 20, 220}, icon_scale);
    military::draw_unit_icon(r, strongest_type, ix, iy, graphics::Color{244, 236, 214, 255}, icon_scale);
}

// ============================================================================
// Renderizado por lotes de unidades (batching estilo RTS, sin perder identidad
// visual): todas las fichas de ejército se acumulan como operaciones (quads
// con color de vértice y quads texturizados) y se vuelcan en unas pocas
// llamadas SDL_RenderGeometry sobre texturas/atlas únicos. Si el backend no
// soporta geometría (software renderer, SDL < 2.0.18), las mismas operaciones
// se reproducen con RenderCopy/FillRect inmediatos: la imagen final es la
// misma, cambia solo el número de llamadas. Ver MANUAL_04 §Rendimiento.
// ============================================================================

/// Atlas único con los sprites 24x24 de los 13 tipos horneados con el color de
/// cada nación (filas = naciones). Sustituye a cientos de texturas sueltas de
/// la caché por (nación,tipo) y permite dibujar miles de copias en una llamada.
class UnitSpriteAtlas {
public:
    static constexpr int kTypeCount = 13;
    static constexpr std::size_t kMaxNations = 64;

    ~UnitSpriteAtlas() noexcept { clear(); }

    void clear() noexcept {
        if (tex_ != nullptr) {
            SDL_DestroyTexture(tex_);
            tex_ = nullptr;
        }
        w_ = 0;
        h_ = 0;
    }

    bool build(SDL_Renderer* r, const graphics::Color* nation_colors, std::size_t nation_count) noexcept {
        clear();
        if (r == nullptr || nation_count == 0) return false;
        const int rows = static_cast<int>(std::min(nation_count, kMaxNations));
        const int cell = military::kUnitSprite16Size;
        w_ = kTypeCount * cell;
        h_ = rows * cell;
        std::vector<std::uint32_t> pixels(static_cast<std::size_t>(w_) * static_cast<std::size_t>(h_), 0U);
        const graphics::Color fallback{150, 160, 170, 255};
        for (int row = 0; row < rows; ++row) {
            const graphics::Color ncol =
                nation_colors[std::min<std::size_t>(static_cast<std::size_t>(row), nation_count - 1)];
            const graphics::Color use_col = (ncol.a == 0) ? fallback : ncol;
            for (int ty = 0; ty < kTypeCount; ++ty) {
                const auto& srows =
                    military::unit_sprite_16bit_rows(static_cast<military::UnitType>(ty));
                for (int ry = 0; ry < cell; ++ry) {
                    const char* srow = srows[static_cast<std::size_t>(ry)];
                    std::uint32_t* dst = pixels.data() +
                                         static_cast<std::size_t>(row * cell + ry) * static_cast<std::size_t>(w_) +
                                         static_cast<std::size_t>(ty * cell);
                    for (int rx = 0; rx < cell; ++rx) {
                        const char ch = srow[rx];
                        if (ch == '.') continue;
                        const graphics::Color c = military::resolve_unit_sprite_pixel(ch, use_col);
                        if (c.a == 0U) continue;
                        dst[rx] = graphics::pack_rgba32(c);
                    }
                }
            }
        }
        tex_ = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w_, h_);
        if (tex_ == nullptr) {
            w_ = 0;
            h_ = 0;
            return false;
        }
        if (SDL_UpdateTexture(tex_, nullptr, pixels.data(), w_ * 4) != 0) {
            clear();
            return false;
        }
        SDL_SetTextureBlendMode(tex_, SDL_BLENDMODE_BLEND);
        set_sdl_scale_nearest(tex_);
        return true;
    }

    bool ready() const noexcept { return tex_ != nullptr; }
    SDL_Texture* texture() const noexcept { return tex_; }
    int width() const noexcept { return w_; }
    int height() const noexcept { return h_; }

    bool cell_rect(military::UnitType type, std::uint8_t nation, SDL_Rect& out) const noexcept {
        const int ty = static_cast<int>(type);
        const int rows = (w_ > 0) ? (h_ / military::kUnitSprite16Size) : 0;
        if (tex_ == nullptr || ty < 0 || ty >= kTypeCount || rows == 0) return false;
        const int row = std::min<int>(nation, rows - 1);
        const int cell = military::kUnitSprite16Size;
        out = SDL_Rect{ty * cell, row * cell, cell, cell};
        return true;
    }

private:
    SDL_Texture* tex_ = nullptr;
    int w_ = 0;
    int h_ = 0;
};

/// Acumula quads de la capa de unidades y los vuelca en bloque.
/// Grupos: 0=color plano, 1=sprites (atlas), 2=banderas, 3=iconos, 4=glifos.
/// El orden de volcado (sprites → color → banderas → iconos → glifos) reproduce
/// la jerarquía visual anterior: sprite bajo su ficha, datos sobre la ficha.
class UnitRenderBatch {
public:
    enum class Group : std::uint8_t { Color = 0, Sprite = 1, Flag = 2, Icon = 3, Glyph = 4, GroupCount = 5 };

    void bind_textures(SDL_Texture* sprite, SDL_Texture* flag, SDL_Texture* icon, SDL_Texture* glyph) noexcept {
        tex_[static_cast<std::size_t>(Group::Sprite)] = sprite;
        tex_[static_cast<std::size_t>(Group::Flag)] = flag;
        tex_[static_cast<std::size_t>(Group::Icon)] = icon;
        tex_[static_cast<std::size_t>(Group::Glyph)] = glyph;
    }

    /// Sonda única de SDL_RenderGeometry a un render target 1x1. `allow=false`
    /// (p. ej. renderer software) fuerza el volcado inmediato sin tocar la GPU.
    bool probe_geometry(SDL_Renderer* r, bool allow) noexcept {
        if (probed_) return geometry_enabled_ && allow;
        probed_ = true;
        geometry_enabled_ = false;
        if (!allow || r == nullptr) return false;
#if SDL_VERSION_ATLEAST(2, 0, 18)
        SDL_Texture* tgt = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, 4, 4);
        if (tgt == nullptr) return false;
        SDL_Texture* prev = SDL_GetRenderTarget(r);
        bool ok = false;
        if (SDL_SetRenderTarget(r, tgt) == 0) {
            SDL_Vertex verts[4]{};
            SDL_Color white{255, 255, 255, 255};
            verts[0].position = SDL_FPoint{0.0f, 0.0f};
            verts[0].tex_coord = SDL_FPoint{0.0f, 0.0f};
            verts[0].color = white;
            verts[1].position = SDL_FPoint{4.0f, 0.0f};
            verts[1].tex_coord = SDL_FPoint{1.0f, 0.0f};
            verts[1].color = white;
            verts[2].position = SDL_FPoint{4.0f, 4.0f};
            verts[2].tex_coord = SDL_FPoint{1.0f, 1.0f};
            verts[2].color = white;
            verts[3].position = SDL_FPoint{0.0f, 4.0f};
            verts[3].tex_coord = SDL_FPoint{0.0f, 1.0f};
            verts[3].color = white;
            const int idx[6] = {0, 1, 2, 0, 2, 3};
            SDL_SetRenderDrawColor(r, 0, 0, 0, 0);
            SDL_RenderClear(r);
            ok = (SDL_RenderGeometry(r, nullptr, verts, 4, idx, 6) == 0);
            SDL_SetRenderTarget(r, prev);
        }
        SDL_DestroyTexture(tgt);
        geometry_enabled_ = ok;
        return geometry_enabled_;
#else
        (void)r;
        return false;
#endif
    }

    bool geometry_active() const noexcept { return geometry_enabled_; }
    std::size_t pending_ops() const noexcept {
        std::size_t n = 0;
        for (const auto& v : ops_) n += v.size();
        return n;
    }
    std::size_t last_flush_ops() const noexcept { return last_ops_; }
    int last_flush_calls() const noexcept { return last_calls_; }

    void clear() noexcept {
        for (auto& v : ops_) v.clear();
    }

    void push_rect(float x, float y, float w, float h, graphics::Color c) noexcept {
        if (w <= 0.0f || h <= 0.0f) return;
        BatchOp op{};
        op.group = Group::Color;
        op.x = x;
        op.y = y;
        op.w = w;
        op.h = h;
        op.color = c;
        ops_[static_cast<std::size_t>(Group::Color)].push_back(op);
    }

    /// Borde de 1 px equivalente a SDL_RenderDrawRect sobre (x,y,w,h).
    void push_outline(float x, float y, float w, float h, graphics::Color c) noexcept {
        push_rect(x, y, w, 1.0f, c);
        push_rect(x, y + h - 1.0f, w, 1.0f, c);
        push_rect(x, y, 1.0f, h, c);
        push_rect(x + w - 1.0f, y, 1.0f, h, c);
    }

    void push_textured(Group group, const SDL_Rect& src, float x, float y, float w, float h,
                       graphics::Color tint) noexcept {
        if (w <= 0.0f || h <= 0.0f) return;
        BatchOp op{};
        op.group = group;
        op.x = x;
        op.y = y;
        op.w = w;
        op.h = h;
        op.sx = src.x;
        op.sy = src.y;
        op.sw = src.w;
        op.sh = src.h;
        op.color = tint;
        ops_[static_cast<std::size_t>(group)].push_back(op);
    }

    void push_sprite(const UnitSpriteAtlas& atlas, military::UnitType type, std::uint8_t nation,
                     float x, float y, float w, float h) noexcept {
        SDL_Rect cell{};
        if (!atlas.cell_rect(type, nation, cell)) return;
        push_textured(Group::Sprite, cell, x, y, w, h, graphics::Color{255, 255, 255, 255});
    }

    /// Vuelca el lote. Devuelve el nº de llamadas de dibujo emitidas (geometría:
    /// 1 por grupo no vacío; inmediato: 1 por operación).
    int flush(SDL_Renderer* r) noexcept {
        last_ops_ = pending_ops();
        last_calls_ = 0;
        if (r == nullptr || last_ops_ == 0) {
            clear();
            return 0;
        }
        SDL_BlendMode prev_blend = SDL_BLENDMODE_NONE;
        SDL_GetRenderDrawBlendMode(r, &prev_blend);
        SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
#if SDL_VERSION_ATLEAST(2, 0, 18)
        bool flushed = false;
        if (geometry_enabled_) {
            flushed = flush_geometry(r);
            if (!flushed) geometry_enabled_ = false; // caída del backend a mitad: inmediato
        }
        if (!flushed) flush_immediate(r);
#else
        flush_immediate(r);
#endif
        SDL_SetRenderDrawBlendMode(r, prev_blend);
        clear();
        return last_calls_;
    }

private:
    struct BatchOp {
        Group group = Group::Color;
        float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
        int sx = 0, sy = 0, sw = 0, sh = 0;
        graphics::Color color{255, 255, 255, 255};
    };

    static const std::array<Group, 5>& flush_order() noexcept {
        static const std::array<Group, 5> order = {Group::Sprite, Group::Color, Group::Flag,
                                                   Group::Icon, Group::Glyph};
        return order;
    }

#if SDL_VERSION_ATLEAST(2, 0, 18)
    bool flush_geometry(SDL_Renderer* r) noexcept {
        bool ok = true;
        for (const Group g : flush_order()) {
            const auto& src_ops = ops_[static_cast<std::size_t>(g)];
            if (src_ops.empty()) continue;
            SDL_Texture* tex = (g == Group::Color) ? nullptr : tex_[static_cast<std::size_t>(g)];
            if (g != Group::Color && tex == nullptr) continue;
            int tex_w = 1, tex_h = 1;
            if (tex != nullptr &&
                SDL_QueryTexture(tex, nullptr, nullptr, &tex_w, &tex_h) != 0) {
                ok = false;
                break;
            }
            auto& verts = verts_[static_cast<std::size_t>(g)];
            auto& indices = indices_[static_cast<std::size_t>(g)];
            verts.clear();
            indices.clear();
            verts.reserve(src_ops.size() * 4);
            indices.reserve(src_ops.size() * 6);
            for (const BatchOp& op : src_ops) {
                const int base = static_cast<int>(verts.size());
                const float u0 = static_cast<float>(op.sx) / static_cast<float>(tex_w);
                const float v0 = static_cast<float>(op.sy) / static_cast<float>(tex_h);
                const float u1 = static_cast<float>(op.sx + op.sw) / static_cast<float>(tex_w);
                const float v1 = static_cast<float>(op.sy + op.sh) / static_cast<float>(tex_h);
                SDL_Color col{op.color.r, op.color.g, op.color.b, op.color.a};
                SDL_Vertex v0q{};
                v0q.position = SDL_FPoint{op.x, op.y};
                v0q.tex_coord = SDL_FPoint{u0, v0};
                v0q.color = col;
                SDL_Vertex v1q{};
                v1q.position = SDL_FPoint{op.x + op.w, op.y};
                v1q.tex_coord = SDL_FPoint{u1, v0};
                v1q.color = col;
                SDL_Vertex v2q{};
                v2q.position = SDL_FPoint{op.x + op.w, op.y + op.h};
                v2q.tex_coord = SDL_FPoint{u1, v1};
                v2q.color = col;
                SDL_Vertex v3q{};
                v3q.position = SDL_FPoint{op.x, op.y + op.h};
                v3q.tex_coord = SDL_FPoint{u0, v1};
                v3q.color = col;
                verts.push_back(v0q);
                verts.push_back(v1q);
                verts.push_back(v2q);
                verts.push_back(v3q);
                indices.push_back(base);
                indices.push_back(base + 1);
                indices.push_back(base + 2);
                indices.push_back(base);
                indices.push_back(base + 2);
                indices.push_back(base + 3);
            }
            if (SDL_RenderGeometry(r, tex, verts.data(), static_cast<int>(verts.size()),
                                   indices.data(), static_cast<int>(indices.size())) != 0) {
                ok = false;
                break;
            }
            ++last_calls_;
        }
        return ok;
    }
#endif

    void flush_immediate(SDL_Renderer* r) noexcept {
        for (const Group g : flush_order()) {
            const auto& src_ops = ops_[static_cast<std::size_t>(g)];
            if (src_ops.empty()) continue;
            SDL_Texture* tex = (g == Group::Color) ? nullptr : tex_[static_cast<std::size_t>(g)];
            for (const BatchOp& op : src_ops) {
                if (g == Group::Color) {
                    SDL_SetRenderDrawColor(r, op.color.r, op.color.g, op.color.b, op.color.a);
                    const SDL_Rect dst{static_cast<int>(op.x), static_cast<int>(op.y),
                                       static_cast<int>(op.w), static_cast<int>(op.h)};
                    SDL_RenderFillRect(r, &dst);
                } else if (tex != nullptr) {
                    SDL_SetTextureColorMod(tex, op.color.r, op.color.g, op.color.b);
                    SDL_SetTextureAlphaMod(tex, op.color.a);
                    const SDL_Rect src{op.sx, op.sy, op.sw, op.sh};
                    const SDL_Rect dst{static_cast<int>(op.x), static_cast<int>(op.y),
                                       static_cast<int>(op.w), static_cast<int>(op.h)};
                    SDL_RenderCopy(r, tex, &src, &dst);
                }
                ++last_calls_;
            }
        }
    }

    std::array<std::vector<BatchOp>, static_cast<std::size_t>(Group::GroupCount)> ops_{};
    std::array<std::vector<SDL_Vertex>, static_cast<std::size_t>(Group::GroupCount)> verts_{};
    std::array<std::vector<int>, static_cast<std::size_t>(Group::GroupCount)> indices_{};
    std::array<SDL_Texture*, static_cast<std::size_t>(Group::GroupCount)> tex_{nullptr, nullptr, nullptr, nullptr, nullptr};
    bool probed_ = false;
    bool geometry_enabled_ = false;
    std::size_t last_ops_ = 0;
    int last_calls_ = 0;
};

#endif // !ENGINE_LOD_NO_SDL

} // namespace engine::runtime

#endif // ENGINE_RUNTIME_LOD_RENDERER_HPP
