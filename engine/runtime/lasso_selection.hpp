#ifndef ENGINE_RUNTIME_LASSO_SELECTION_HPP
#define ENGINE_RUNTIME_LASSO_SELECTION_HPP

#include <algorithm>
#include <cstddef>
#include <vector>

namespace engine::runtime {

struct LassoPoint {
    int x = 0;
    int y = 0;
};

struct LassoSpan {
    int y = 0;
    int x0 = 0;
    int x1 = 0;
};

/// Distancia cuadrática mínima de un punto (px, py) al segmento (ax, ay)-(bx, by).
inline double point_segment_dist2(int px, int py, int ax, int ay, int bx, int by) noexcept {
    const double dx = static_cast<double>(bx - ax);
    const double dy = static_cast<double>(by - ay);
    const double len2 = dx * dx + dy * dy;
    if (len2 <= 1e-6) {
        const double ex = static_cast<double>(px - ax);
        const double ey = static_cast<double>(py - ay);
        return ex * ex + ey * ey;
    }
    double t = (static_cast<double>(px - ax) * dx + static_cast<double>(py - ay) * dy) / len2;
    t = std::max(0.0, std::min(1.0, t));
    const double proj_x = static_cast<double>(ax) + t * dx;
    const double proj_y = static_cast<double>(ay) + t * dy;
    const double ex = static_cast<double>(px) - proj_x;
    const double ey = static_cast<double>(py) - proj_y;
    return ex * ex + ey * ey;
}

/// Prueba par-impar (ray-casting) sobre el polígono cerrado definido por `pts`.
inline bool point_in_lasso_polygon(int px, int py, const std::vector<LassoPoint>& pts) noexcept {
    const std::size_t n = pts.size();
    if (n < 3U) return false;
    bool inside = false;
    std::size_t j = n - 1U;
    for (std::size_t i = 0U; i < n; ++i) {
        const int xi = pts[i].x;
        const int yi = pts[i].y;
        const int xj = pts[j].x;
        const int yj = pts[j].y;
        if ((yi > py) != (yj > py)) {
            const double x_intersect = static_cast<double>(xj - xi) *
                                         static_cast<double>(py - yi) /
                                         static_cast<double>(yj - yi) +
                                     static_cast<double>(xi);
            if (static_cast<double>(px) < x_intersect) {
                inside = !inside;
            }
        }
        j = i;
    }
    return inside;
}

/// Determina si la ficha de un ejército centrada en (cx, cy) queda capturada por el lazo.
/// Evalúa el centro y puntos interiores cercanos del emblema, además de contacto directo con el trazo.
inline bool marker_captured_by_lasso(
    int cx,
    int cy,
    const std::vector<LassoPoint>& pts,
    int marker_half_radius = 6) noexcept {
    if (pts.empty()) return false;
    if (pts.size() >= 3U) {
        if (point_in_lasso_polygon(cx, cy, pts)) return true;
        const int r = std::max(1, marker_half_radius);
        if (point_in_lasso_polygon(cx - r, cy, pts) ||
            point_in_lasso_polygon(cx + r, cy, pts) ||
            point_in_lasso_polygon(cx, cy - r, pts) ||
            point_in_lasso_polygon(cx, cy + r, pts)) {
            return true;
        }
        const double hit_r2 = static_cast<double>(r * r);
        for (std::size_t i = 0U; i < pts.size(); ++i) {
            const std::size_t j = (i + 1U) % pts.size();
            if (point_segment_dist2(cx, cy, pts[i].x, pts[i].y, pts[j].x, pts[j].y) <= hit_r2) {
                return true;
            }
        }
        return false;
    }
    if (pts.size() == 2U) {
        const double hit_r2 = static_cast<double>((marker_half_radius + 4) * (marker_half_radius + 4));
        return point_segment_dist2(cx, cy, pts[0].x, pts[0].y, pts[1].x, pts[1].y) <= hit_r2;
    }
    return false;
}

/// Genera franjas horizontales de relleno (regla par-impar) para un polígono libre arbitrario.
inline void build_lasso_fill_spans(
    const std::vector<LassoPoint>& pts,
    int clip_y_min,
    int clip_y_max,
    int clip_x_min,
    int clip_x_max,
    std::vector<LassoSpan>& out_spans) {
    out_spans.clear();
    const std::size_t n = pts.size();
    if (n < 3U || clip_y_max < clip_y_min || clip_x_max < clip_x_min) return;

    int min_y = pts[0].y;
    int max_y = pts[0].y;
    for (std::size_t i = 1U; i < n; ++i) {
        min_y = std::min(min_y, pts[i].y);
        max_y = std::max(max_y, pts[i].y);
    }
    min_y = std::max(min_y, clip_y_min);
    max_y = std::min(max_y, clip_y_max);
    if (min_y > max_y) return;

    std::vector<int> xs;
    xs.reserve(16U);
    out_spans.reserve(static_cast<std::size_t>(max_y - min_y + 1));

    for (int y = min_y; y <= max_y; ++y) {
        xs.clear();
        std::size_t j = n - 1U;
        for (std::size_t i = 0U; i < n; ++i) {
            const int yi = pts[i].y;
            const int yj = pts[j].y;
            if ((yi <= y && yj > y) || (yj <= y && yi > y)) {
                const double x_val = static_cast<double>(pts[j].x - pts[i].x) *
                                         static_cast<double>(y - yi) /
                                         static_cast<double>(yj - yi) +
                                     static_cast<double>(pts[i].x);
                xs.push_back(static_cast<int>(x_val + (x_val >= 0.0 ? 0.5 : -0.5)));
            }
            j = i;
        }
        if (xs.size() < 2U) continue;
        std::sort(xs.begin(), xs.end());
        for (std::size_t k = 0U; k + 1U < xs.size(); k += 2U) {
            const int x0 = std::max(clip_x_min, xs[k]);
            const int x1 = std::min(clip_x_max, xs[k + 1U]);
            if (x0 <= x1) {
                out_spans.push_back(LassoSpan{y, x0, x1});
            }
        }
    }
}

} // namespace engine::runtime

#endif // ENGINE_RUNTIME_LASSO_SELECTION_HPP
