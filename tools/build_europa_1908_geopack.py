#!/usr/bin/env python3
"""
Compilador offline del paquete geográfico histórico de Europa, Norte de África,
Anatolia y Levante (1 de enero de 1908) para IRON FRONT.

Genera:
  - data/europa_1908.ifgeo          (formato binario IFGEO002 con CRC32)
  - docs/fuentes_y_reconstruccion_1908.md (informe verificable en español)

Fuentes locales en /tmp/geo1908/ (sin llamadas de red en tiempo de ejecución):
  - world_1900.geojson / world_1914.geojson (aourednik/historical-basemaps, GPL-3.0)
  - ohm_adm4_geom.json (OpenHistoricalMap 1908-01-01 admin_level=4, CC0)
  - ne_10m_admin1.geojson (Natural Earth 1:10m Admin-1, CC0)
  - ne_50m_places.geojson (Natural Earth 1:50m Populated Places, CC0)
  - ne_50m_rivers.geojson (Natural Earth 1:50m Rivers, CC0)
"""

import json
import math
import os
import struct
import zlib
from collections import defaultdict

SRC_DIR = "/tmp/geo1908"
ROOT_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT_BIN = os.path.join(ROOT_DIR, "data", "europa_1908.ifgeo")
OUT_DOC = os.path.join(ROOT_DIR, "docs", "fuentes_y_reconstruccion_1908.md")

# Delimitación geográfica exclusiva del teatro de 1908 (Europa, Norte de África, Anatolia y Levante)
BBOX_MIN_LON = -11.5
BBOX_MIN_LAT = 25.0
BBOX_MAX_LON = 48.5
BBOX_MAX_LAT = 68.0

# Enumeraciones sincronizadas con engine/geo/geo_types.hpp
DETAIL_COUNTRY = 0
DETAIL_ADMIN1 = 1

QUALITY_HIGH = 0
QUALITY_MEDIUM = 1
QUALITY_INDICATIVE = 2
QUALITY_UNKNOWN = 3

# Clasificación obligatoria de 5 niveles (BoundaryQuality)
BQ_VERIFIED_HIST = 0      # Histórica verificada
BQ_RECONSTRUCTED_HIST = 1 # Histórica reconstruida
BQ_ADAPTED_AUX = 2        # Auxiliar adaptada
BQ_APPROX_AUX = 3         # Auxiliar aproximada
BQ_PENDING_VERIF = 4      # Pendiente de verificar

BQ_NAMES_ES = {
    BQ_VERIFIED_HIST: "Histórica verificada",
    BQ_RECONSTRUCTED_HIST: "Histórica reconstruida",
    BQ_ADAPTED_AUX: "Auxiliar adaptada",
    BQ_APPROX_AUX: "Auxiliar aproximada",
    BQ_PENDING_VERIF: "Pendiente de verificar",
}

# PoliticalStatus
PS_SOVEREIGN = 0
PS_EMPIRE = 1
PS_COLONY = 2
PS_PROTECTORATE = 3
PS_OCCUPIED = 4
PS_AUTONOMOUS = 5
PS_MONARCHY = 6

# Recursos naturales
RES_COAL = 0
RES_IRON = 1
RES_OIL = 2
RES_GAS = 3
RES_COPPER = 4
RES_POTASH = 5
RES_FORESTRY = 6
RES_AGRICULTURE = 7
RES_FISHERY = 8

NAT_KNOWN_DEPOSIT = 0
NAT_ESTIMATED_RESERVE = 1
NAT_ANNUAL_PRODUCTION = 2
NAT_ACTIVE_MINE = 3
NAT_INACTIVE_HIST = 4
NAT_SECTOR_AVAIL = 5

# Índices de estadísticas regionales
STAT_AREA = 0
STAT_POP = 1
STAT_DENS = 2
STAT_GDP = 3
STAT_IND_GVA = 4
STAT_AGRI_GVA = 5
STAT_FOREST = 6
STAT_CROP = 7
STAT_URBAN = 8


def pack_str(s: str) -> bytes:
    if s is None:
        s = ""
    b = str(s).encode("utf-8")
    if len(b) > 65535:
        b = b[:65535]
    return struct.pack("<H", len(b)) + b


def pack_stat(st) -> bytes:
    return (
        struct.pack("<B", st["known"])
        + struct.pack("<d", float(st["value"]))
        + pack_str(st["unit"])
        + pack_str(st["year"])
        + struct.pack("<H", st["source_idx"])
        + struct.pack("<B", st["quality"])
    )


def stat_unknown(source_idx=0, unit="", year=""):
    return {"known": 0, "value": 0.0, "unit": unit, "year": year, "source_idx": source_idx, "quality": QUALITY_UNKNOWN}


def stat_val(value, unit, year, source_idx, quality=QUALITY_INDICATIVE):
    return {"known": 1, "value": float(value), "unit": unit, "year": year, "source_idx": source_idx, "quality": quality}


def dp_simplify_open(pts, tol):
    if len(pts) <= 3 or tol <= 0.0:
        return list(pts)
    tol2 = tol * tol
    keep = [False] * len(pts)
    keep[0] = True
    keep[-1] = True
    stack = [(0, len(pts) - 1)]
    while stack:
        a, b = stack.pop()
        if b <= a + 1:
            continue
        ax, ay = pts[a]
        bx, by = pts[b]
        dx = bx - ax
        dy = by - ay
        len2 = dx * dx + dy * dy
        max_d2 = -1.0
        idx = -1
        for i in range(a + 1, b):
            px, py = pts[i]
            if len2 <= 1e-18:
                d2 = (px - ax) ** 2 + (py - ay) ** 2
            else:
                t = ((px - ax) * dx + (py - ay) * dy) / len2
                if t < 0.0:
                    t = 0.0
                elif t > 1.0:
                    t = 1.0
                qx = ax + t * dx
                qy = ay + t * dy
                d2 = (px - qx) ** 2 + (py - qy) ** 2
            if d2 > max_d2:
                max_d2 = d2
                idx = i
        if max_d2 > tol2 and idx != -1:
            keep[idx] = True
            stack.append((a, idx))
            stack.append((idx, b))
    return [pts[i] for i in range(len(pts)) if keep[i]]


def simplify_ring(ring, tol):
    if len(ring) < 4:
        return list(ring)
    is_closed = abs(ring[0][0] - ring[-1][0]) < 1e-6 and abs(ring[0][1] - ring[-1][1]) < 1e-6
    pts = ring[:-1] if is_closed else list(ring)
    if len(pts) <= 4:
        out = pts[:]
    else:
        mid = len(pts) // 2
        h1 = dp_simplify_open(pts[: mid + 1], tol)
        h2 = dp_simplify_open(pts[mid:] + [pts[0]], tol)
        out = h1[:-1] + h2[:-1]
        if len(out) < 3:
            out = [pts[0], pts[len(pts) // 3], pts[(2 * len(pts)) // 3]]
    out.append(out[0])
    return out


def ring_area_signed(ring):
    s = 0.0
    for i in range(len(ring) - 1):
        s += ring[i][0] * ring[i + 1][1] - ring[i + 1][0] * ring[i][1]
    return 0.5 * s


def approx_area_km2(polys):
    total = 0.0
    for poly in polys:
        if not poly:
            continue
        outer = poly[0]
        mean_lat = sum(p[1] for p in outer) / max(1, len(outer))
        cos_lat = max(0.15, math.cos(math.radians(mean_lat)))
        a = abs(ring_area_signed(outer)) * (111.32 * 111.32 * cos_lat)
        for hole in poly[1:]:
            a -= abs(ring_area_signed(hole)) * (111.32 * 111.32 * cos_lat)
        if a > 0:
            total += a
    return total


def clip_point(p):
    x = max(BBOX_MIN_LON - 1.5, min(BBOX_MAX_LON + 1.5, p[0]))
    y = max(BBOX_MIN_LAT - 1.5, min(BBOX_MAX_LAT + 1.5, p[1]))
    return (round(x, 5), round(y, 5))


def simplify_polys(polys, tol, min_area_deg2=0.002, clamp_to_theater=True):
    out_polys = []
    for rings in polys:
        if not rings or len(rings[0]) < 4:
            continue
        outer = rings[0]
        xs = [p[0] for p in outer]
        ys = [p[1] for p in outer]
        # Excluir polígonos completamente fuera del teatro de 1908
        if max(xs) < BBOX_MIN_LON - 0.5 or min(xs) > BBOX_MAX_LON + 0.5:
            continue
        if max(ys) < BBOX_MIN_LAT - 0.5 or min(ys) > BBOX_MAX_LAT + 0.5:
            continue
        raw_area = abs(ring_area_signed(outer))
        if raw_area < min_area_deg2:
            continue
        out_rings = []
        for ri, ring in enumerate(rings):
            if ri > 0 and abs(ring_area_signed(ring)) < min_area_deg2:
                continue
            src = [clip_point(p) for p in ring] if clamp_to_theater else [(round(p[0], 5), round(p[1], 5)) for p in ring]
            sr = simplify_ring(src, tol)
            if len(sr) >= 4:
                out_rings.append(sr)
        if out_rings:
            out_polys.append(out_rings)
    return out_polys


def polys_centroid_and_bbox(polys):
    minx, miny, maxx, maxy = 1e9, 1e9, -1e9, -1e9
    best_ring = None
    best_area = -1.0
    for poly in polys:
        for idx, ring in enumerate(poly):
            for x, y in ring:
                if x < minx: minx = x
                if y < miny: miny = y
                if x > maxx: maxx = x
                if y > maxy: maxy = y
            if idx == 0:
                a = abs(ring_area_signed(ring))
                if a > best_area:
                    best_area = a
                    best_ring = ring
    if minx > maxx:
        return (0.0, 0.0, 0.0, 0.0, 0.0, 0.0)
    cx = 0.5 * (minx + maxx)
    cy = 0.5 * (miny + maxy)
    if best_ring and len(best_ring) >= 4:
        sx = sy = sa = 0.0
        for i in range(len(best_ring) - 1):
            x0, y0 = best_ring[i]
            x1, y1 = best_ring[i + 1]
            c = x0 * y1 - x1 * y0
            sa += c
            sx += (x0 + x1) * c
            sy += (y0 + y1) * c
        if abs(sa) > 1e-10:
            cx = sx / (3.0 * sa)
            cy = sy / (3.0 * sa)
    return (cx, cy, minx, miny, maxx, maxy)


def point_in_ring(lon, lat, ring):
    inside = False
    n = len(ring)
    j = n - 1
    for i in range(n):
        xi, yi = ring[i]
        xj, yj = ring[j]
        if ((yi > lat) != (yj > lat)) and (
            lon < (xj - xi) * (lat - yi) / ((yj - yi) if abs(yj - yi) > 1e-12 else 1e-12) + xi
        ):
            inside = not inside
        j = i
    return inside


def point_in_polys(lon, lat, polys):
    for poly in polys:
        if not poly:
            continue
        if point_in_ring(lon, lat, poly[0]):
            in_hole = False
            for hole in poly[1:]:
                if point_in_ring(lon, lat, hole):
                    in_hole = True
                    break
            if not in_hole:
                return True
    return False


def geojson_geom_to_polys(geom):
    if not geom:
        return []
    gtype = geom.get("type")
    coords = geom.get("coordinates", [])
    polys = []
    if gtype == "Polygon":
        polys.append([[(float(p[0]), float(p[1])) for p in ring] for ring in coords])
    elif gtype == "MultiPolygon":
        for poly in coords:
            polys.append([[(float(p[0]), float(p[1])) for p in ring] for ring in poly])
    return polys


def pack_polyset(polys) -> bytes:
    buf = bytearray(struct.pack("<H", len(polys)))
    for rings in polys:
        buf += struct.pack("<H", len(rings))
        for ri, ring in enumerate(rings):
            is_hole = 1 if ri > 0 else 0
            buf += struct.pack("<BI", is_hole, len(ring))
            for lon, lat in ring:
                buf += struct.pack("<ii", int(round(lon * 100000.0)), int(round(lat * 100000.0)))
    return bytes(buf)


def stitch_ohm_element(el):
    outer_segs = []
    inner_segs = []
    for m in el.get("members", []):
        if m.get("type") != "way" or not m.get("geometry"):
            continue
        pts = [(round(float(p["lon"]), 5), round(float(p["lat"]), 5)) for p in m["geometry"]]
        if len(pts) < 2:
            continue
        if m.get("role") == "inner":
            inner_segs.append(pts)
        else:
            outer_segs.append(pts)

    def merge_segs(segs):
        segs = [list(s) for s in segs]
        rings = []
        used = [False] * len(segs)
        for i in range(len(segs)):
            if used[i]:
                continue
            used[i] = True
            cur = segs[i][:]
            changed = True
            while changed and cur[0] != cur[-1]:
                changed = False
                for j in range(len(segs)):
                    if used[j]:
                        continue
                    s = segs[j]
                    if cur[-1] == s[0]:
                        cur.extend(s[1:])
                        used[j] = True
                        changed = True
                        break
                    elif cur[-1] == s[-1]:
                        cur.extend(reversed(s[:-1]))
                        used[j] = True
                        changed = True
                        break
                    elif cur[0] == s[-1]:
                        cur = s[:-1] + cur
                        used[j] = True
                        changed = True
                        break
                    elif cur[0] == s[0]:
                        cur = list(reversed(s[1:])) + cur
                        used[j] = True
                        changed = True
                        break
            if cur[0] != cur[-1]:
                cur.append(cur[0])
            if len(cur) >= 4:
                rings.append(cur)
        return rings

    outers = merge_segs(outer_segs)
    inners = merge_segs(inner_segs)
    # Ordenar por área descendente y descartar microfragmentos
    outers = [r for r in outers if abs(ring_area_signed(r)) >= 0.002]
    outers.sort(key=lambda r: -abs(ring_area_signed(r)))
    polys = [[r] for r in outers]
    for hr in inners:
        if abs(ring_area_signed(hr)) < 0.005:
            continue
        cx, cy = hr[0]
        for poly in polys:
            if point_in_ring(cx, cy, poly[0]):
                poly.append(hr)
                break
    return polys


def build_sources():
    return [
        {
            "id": "SRC_OHM_1908",
            "name": "OpenHistoricalMap — Relaciones admin_level=4 (1908-01-01)",
            "institution": "OpenHistoricalMap (OHM)",
            "url": "https://www.openhistoricalmap.org/",
            "pub_date": "2025 (corte temporal 1908-01-01)",
            "access_date": "2026-12-26",
            "coverage": "Imperio alemán, Imperio austrohúngaro, Táurida, Chernígov, Kosovo, Archipélago Egeo, Gran Bretaña",
            "detail_level": "Nivel 2 (divisiones administrativas internas históricas)",
            "license": "CC0 1.0 (Dominio Público)",
            "limitations": "Cartografía histórica colaborativa abierta; cobertura parcial fuera de Europa Central. No equivale a un levantamiento catastral oficial de 1908.",
            "reconstruction_method": "Ensamblado topológico de vías de relaciones Overpass vigentes el 1908-01-01 y simplificación Douglas-Peucker (0,045°).",
            "modern_data_used": "Ninguno (geometría histórica directa de OHM).",
            "confidence_grade": "Alta (fuente histórica directa colaborativa)",
        },
        {
            "id": "SRC_HB_1900_1914",
            "name": "Historical Basemaps (world_1900 / world_1914)",
            "institution": "André Ourednik (aourednik/historical-basemaps)",
            "url": "https://github.com/aourednik/historical-basemaps",
            "pub_date": "2024 (cortes 1900 y 1914)",
            "access_date": "2026-12-26",
            "coverage": "Europa, Norte de África, Anatolia y Levante (fronteras nacionales y entidades dependientes)",
            "detail_level": "Nivel 1 (estados, imperios, protectorados, colonias y territorios ocupados/autónomos)",
            "license": "GPL-3.0",
            "limitations": "Síntesis histórica de resolución media (~1:50m). Se usa el corte de 1900 para evitar las alteraciones de 1911-1913 (Libia, Balcanes, Albania) y solo Noruega, Suecia y Finlandia del corte de 1914 (disolución de 1905). No sustituye tratados ni mapas oficiales a gran escala.",
            "reconstruction_method": "Selección combinada de world_1900 (base pre-guerras balcánicas/italoturca), extracción de Chipre y Creta del polígono otomano, e incorporación de Noruega/Suecia/Finlandia de world_1914.",
            "modern_data_used": "Ninguno directo en las capas nacionales; simplificado a 0,025°.",
            "confidence_grade": "Media-Alta (reconstrucción histórica de síntesis)",
        },
        {
            "id": "SRC_NE_10M_ADM1",
            "name": "Natural Earth 1:10m Admin 1 — States, Provinces",
            "institution": "Natural Earth / NACIS",
            "url": "https://www.naturalearthdata.com/",
            "pub_date": "v5.1.2",
            "access_date": "2026-12-26",
            "coverage": "Cobertura completa del teatro para rellenar divisiones internas sin polígono OHM 1908",
            "detail_level": "Nivel 2 auxiliar (adaptado estrictamente dentro de las fronteras nacionales de 1908)",
            "license": "Dominio Público (CC0)",
            "limitations": "DATO MODERNO: refleja subdivisiones administrativas contemporáneas. NO representa fronteras provinciales históricas exactas de 1908; se agrupa y recorta estrictamente contra la máscara nacional de 1908.",
            "reconstruction_method": "Agrupación de unidades modernas en regiones auxiliares mediante pertenencia por centroide al país de 1908 y recorte estricto en tiempo de proyección (geo_projector.cpp) con relleno BFS del mismo país.",
            "modern_data_used": "Natural Earth 1:10m Admin-1 (adaptado y recortado a fronteras de 1908).",
            "confidence_grade": "Baja-Media (auxiliar adaptada/aproximada)",
        },
        {
            "id": "SRC_NE_50M_CTX",
            "name": "Natural Earth 1:50m Places & Rivers",
            "institution": "Natural Earth / NACIS",
            "url": "https://www.naturalearthdata.com/",
            "pub_date": "v5.1.2",
            "access_date": "2026-12-26",
            "coverage": "Capitales, ciudades principales e hidrografía del teatro europeo-mediterráneo",
            "detail_level": "Capas de referencia (ciudades y ríos)",
            "license": "Dominio Público (CC0)",
            "limitations": "Las poblaciones reflejan estimaciones modernas de Natural Earth únicamente como indicador relativo y no censos oficiales de 1908; los topónimos de capitales históricas clave han sido adaptados al español de época.",
            "reconstruction_method": "Filtrado geográfico dentro del teatro de 1908, adaptación toponímica histórica (p. ej. Constantinopla, San Petersburgo, Christiania) y simplificación fluvial.",
            "modern_data_used": "Natural Earth 1:50m Places y Rivers.",
            "confidence_grade": "Media (referencia geográfica general)",
        },
        {
            "id": "SRC_HIST_NOTES_1908",
            "name": "Síntesis documental histórica de estatus político (enero de 1908)",
            "institution": "Compilación documental interna IRON FRONT",
            "url": "https://es.wikipedia.org/wiki/Anexo:Cronolog%C3%ADa_de_1908",
            "pub_date": "Referencias históricas 1878-1908",
            "access_date": "2026-12-26",
            "coverage": "Estatus de Bosnia-Herzegovina, Bulgaria, Finlandia, Creta, Chipre, Egipto, Argelia, Túnez, Marruecos y Malta",
            "detail_level": "Metadatos de soberanía y recursos estratégicos indicativos",
            "license": "Documentación interna de referencia",
            "limitations": "Los valores de población, PIB y recursos marcados como indicativos son órdenes de magnitud agregados para equilibrio del motor económico y no censos estadísticos primarios de 1908.",
            "reconstruction_method": "Verificación cronológica al 1 de enero de 1908 (antes de la anexión de Bosnia en octubre de 1908, la independencia búlgara de octubre de 1908, la guerra italoturca de 1911 y los protectorados de Marruecos de 1912).",
            "modern_data_used": "Ninguno.",
            "confidence_grade": "Alta para estatus político / Indicativa para cifras agregadas",
        },
    ]


# Nombres históricos de ciudades clave en español (1908)
CITY_NAME_ES = {
    "Berlin": "Berlín",
    "Vienna": "Viena",
    "Budapest": "Budapest",
    "Saint Petersburg": "San Petersburgo",
    "St. Petersburg": "San Petersburgo",
    "Moscow": "Moscú",
    "Istanbul": "Constantinopla",
    "Paris": "París",
    "London": "Londres",
    "Rome": "Roma",
    "Madrid": "Madrid",
    "Lisbon": "Lisboa",
    "Brussels": "Bruselas",
    "Amsterdam": "Ámsterdam",
    "The Hague": "La Haya",
    "Luxembourg": "Luxemburgo",
    "Bern": "Berna",
    "Copenhagen": "Copenhague",
    "Oslo": "Christiania",
    "Stockholm": "Estocolmo",
    "Helsinki": "Helsingfors",
    "Warsaw": "Varsovia",
    "Prague": "Praga",
    "Belgrade": "Belgrado",
    "Bucharest": "Bucarest",
    "Sofia": "Sofía",
    "Athens": "Atenas",
    "Sarajevo": "Sarajevo",
    "Cetinje": "Cetiña",
    "Podgorica": "Podgorica",
    "Cairo": "El Cairo",
    "Algiers": "Argel",
    "Tunis": "Túnez",
    "Rabat": "Rabat",
    "Tangier": "Tánger",
    "Fez": "Fez",
    "Tripoli": "Trípoli",
    "Damascus": "Damasco",
    "Beirut": "Beirut",
    "Jerusalem": "Jerusalén",
    "Baghdad": "Bagdad",
    "Izmir": "Esmirna",
    "Ankara": "Angora",
    "Thessaloniki": "Salónica",
    "Kyiv": "Kiev",
    "Odesa": "Odesa",
    "Tbilisi": "Tiflis",
    "Baku": "Bakú",
    "Riga": "Riga",
    "Dublin": "Dublín",
    "Munich": "Múnich",
    "Hamburg": "Hamburgo",
    "Milan": "Milán",
    "Naples": "Nápoles",
    "Barcelona": "Barcelona",
    "Seville": "Sevilla",
    "Marseille": "Marsella",
    "Lyon": "Lyon",
    "Nicosia": "Nicosia",
    "Heraklion": "Candía",
    "Valletta": "La Valeta",
}

RIVER_NAME_ES = {
    "Danube": "Danubio",
    "Rhine": "Rin",
    "Elbe": "Elba",
    "Vistula": "Vístula",
    "Oder": "Óder",
    "Volga": "Volga",
    "Dnieper": "Dniéper",
    "Dniester": "Dniéster",
    "Don": "Don",
    "Rhone": "Ródano",
    "Rhône": "Ródano",
    "Seine": "Sena",
    "Loire": "Loira",
    "Garonne": "Garona",
    "Tagus": "Tajo",
    "Ebro": "Ebro",
    "Douro": "Duero",
    "Guadalquivir": "Guadalquivir",
    "Po": "Po",
    "Tiber": "Tíber",
    "Nile": "Nilo",
    "Tigris": "Tigris",
    "Euphrates": "Éufrates",
    "Thames": "Támesis",
    "Meuse": "Mosa",
    "Daugava": "Daugava",
    "Neman": "Niemen",
    "Bug": "Bug",
    "Sava": "Sava",
    "Drava": "Drava",
    "Tisza": "Tisza",
    "Prut": "Prut",
    "Ural": "Ural",
    "Kura": "Kurá",
    "Kuban": "Kubán",
    "Sakarya": "Sakarya",
    "Kizil": "Kizilirmak",
}


def make_empty_stats():
    return [stat_unknown(0) for _ in range(9)]


def main():
    print("Cargando fuentes locales de /tmp/geo1908/ ...")
    w1900 = json.load(open(os.path.join(SRC_DIR, "world_1900.geojson"), "r", encoding="utf-8"))
    w1914 = json.load(open(os.path.join(SRC_DIR, "world_1914.geojson"), "r", encoding="utf-8"))
    ohm_raw = json.load(open(os.path.join(SRC_DIR, "ohm_adm4_geom.json"), "r", encoding="utf-8"))
    ne_adm1 = json.load(open(os.path.join(SRC_DIR, "ne_10m_admin1.geojson"), "r", encoding="utf-8"))
    ne_places = json.load(open(os.path.join(SRC_DIR, "ne_50m_places.geojson"), "r", encoding="utf-8"))
    ne_rivers = json.load(open(os.path.join(SRC_DIR, "ne_50m_rivers.geojson"), "r", encoding="utf-8"))

    sources = build_sources()
    src_ohm = 0
    src_hb = 1
    src_ne1 = 2
    src_ne50 = 3
    src_hist = 4

    # Indexar features por nombre
    f1900 = {}
    for f in w1900["features"]:
        n = (f["properties"].get("NAME") or "").strip()
        if n:
            f1900[n] = f
    f1914 = {}
    for f in w1914["features"]:
        n = (f["properties"].get("NAME") or "").strip()
        if n:
            f1914[n] = f

    # Separar polígonos otomanos de world_1900:
    # poly 0: Anatolia + Levante + Mesopotamia + Arabia
    # poly 1: Tripolitania y Cirenaica (Libia otomana)
    # poly 2: Chipre (adm. británica desde 1878)
    # poly 3: Creta (Estado autónomo desde 1898)
    # poly 4: Rumelia otomana (Albania, Kosovo, Macedonia, Epiro, Tracia)
    ott_all_polys = geojson_geom_to_polys(f1900["Ottoman Empire"]["geometry"])
    ott_main_polys = [ott_all_polys[0], ott_all_polys[1], ott_all_polys[4]]
    cyprus_polys = [ott_all_polys[2]]
    crete_polys = [ott_all_polys[3]]

    # Definición exacta de entidades Level-1 (orden sincronizado con nation_palette_color en geo_projector.cpp)
    # (id, code, name_es, admin_type, source_polys, status, suzerain, quality, est_pop_mio, prov_note)
    country_defs = [
        (0,  "DEU_1908", "Imperio alemán", "Imperio federal", geojson_geom_to_polys(f1900["Germany"]["geometry"]), PS_EMPIRE, "", BQ_RECONSTRUCTED_HIST, 62.5, "Fronteras de 1908 (incluye Alsacia-Lorena, Posen, Prusia Oriental/Occidental, Silesia y Schleswig-Holstein)."),
        (1,  "AUH_1908", "Imperio austrohúngaro", "Imperio dual", geojson_geom_to_polys(f1900["Austria Hungary"]["geometry"]), PS_EMPIRE, "", BQ_RECONSTRUCTED_HIST, 48.0, "Monarquía dual de Austria-Hungría (Cisleitania y Transleitania). Sin Bosnia-Herzegovina formalmente anexada aún."),
        (2,  "RUS_1908", "Imperio ruso", "Imperio", geojson_geom_to_polys(f1900["Russian Empire"]["geometry"]), PS_EMPIRE, "", BQ_RECONSTRUCTED_HIST, 118.0, "Sector europeo y caucásico del Imperio ruso (incluye Polonia del Congreso, Báltico, Ucrania, Bielorrusia, Besarabia y Cáucaso)."),
        (3,  "OTT_1908", "Imperio otomano", "Imperio", ott_main_polys, PS_EMPIRE, "", BQ_RECONSTRUCTED_HIST, 24.0, "Situación de enero de 1908: conserva Rumelia (Albania, Kosovo, Macedonia, Tracia), Anatolia, Levante y Tripolitania/Cirenaica."),
        (4,  "FRA_1908", "República francesa", "República", geojson_geom_to_polys(f1900["France"]["geometry"]), PS_SOVEREIGN, "", BQ_RECONSTRUCTED_HIST, 39.3, "Francia metropolitana (sin Alsacia-Lorena)."),
        (5,  "GBR_1908", "Reino Unido", "Monarquía", geojson_geom_to_polys(f1900["United Kingdom of Great Britain and Ireland"]["geometry"]), PS_MONARCHY, "", BQ_RECONSTRUCTED_HIST, 44.2, "Reino Unido de Gran Bretaña e Irlanda (incluye toda Irlanda en 1908)."),
        (6,  "ITA_1908", "Reino de Italia", "Monarquía", geojson_geom_to_polys(f1900["Italy"]["geometry"]), PS_MONARCHY, "", BQ_RECONSTRUCTED_HIST, 34.0, "Italia en 1908 (sin Trentino, Tirol del Sur, Trieste, Istria, Dalmacia, Dodecaneso ni Libia)."),
        (7,  "ESP_1908", "Reino de España", "Monarquía", geojson_geom_to_polys(f1900["Spain"]["geometry"]), PS_MONARCHY, "", BQ_RECONSTRUCTED_HIST, 19.6, "España peninsular e islas Baleares (recortado al teatro europeo-mediterráneo)."),
        (8,  "PRT_1908", "Reino de Portugal", "Monarquía", geojson_geom_to_polys(f1900["Portugal"]["geometry"]), PS_MONARCHY, "", BQ_RECONSTRUCTED_HIST, 5.8, "Reino de Portugal continental (monarquía hasta 1910)."),
        (9,  "BEL_1908", "Reino de Bélgica", "Monarquía", geojson_geom_to_polys(f1900["Belgium"]["geometry"]), PS_MONARCHY, "", BQ_RECONSTRUCTED_HIST, 7.3, "Bélgica en 1908."),
        (10, "NLD_1908", "Países Bajos", "Monarquía", geojson_geom_to_polys(f1900["Netherlands"]["geometry"]), PS_MONARCHY, "", BQ_RECONSTRUCTED_HIST, 5.7, "Reino de los Países Bajos en 1908."),
        (11, "LUX_1908", "Luxemburgo", "Gran Ducado", geojson_geom_to_polys(f1900["Luxembourg"]["geometry"]), PS_MONARCHY, "", BQ_RECONSTRUCTED_HIST, 0.25, "Gran Ducado soberano de Luxemburgo."),
        (12, "CHE_1908", "Suiza", "Confederación", geojson_geom_to_polys(f1900["Switzerland"]["geometry"]), PS_SOVEREIGN, "", BQ_RECONSTRUCTED_HIST, 3.6, "Confederación Suiza neutral."),
        (13, "DNK_1908", "Reino de Dinamarca", "Monarquía", geojson_geom_to_polys(f1900["Denmark"]["geometry"]), PS_MONARCHY, "", BQ_RECONSTRUCTED_HIST, 2.7, "Dinamarca antes del plebiscito de Schleswig de 1920."),
        (14, "NOR_1908", "Reino de Noruega", "Monarquía", geojson_geom_to_polys(f1914["Norway"]["geometry"]), PS_MONARCHY, "", BQ_RECONSTRUCTED_HIST, 2.35, "Reino independiente desde la disolución de la unión con Suecia en 1905 (polígono de world_1914)."),
        (15, "SWE_1908", "Reino de Suecia", "Monarquía", geojson_geom_to_polys(f1914["Sweden"]["geometry"]), PS_MONARCHY, "", BQ_RECONSTRUCTED_HIST, 5.4, "Reino separado de Noruega desde 1905 (polígono de world_1914)."),
        (16, "FIN_1908", "Gran Ducado de Finlandia", "Gran Ducado autónomo", geojson_geom_to_polys(f1914["Grand Duchy of Finland"]["geometry"]), PS_AUTONOMOUS, "Imperio ruso", BQ_RECONSTRUCTED_HIST, 2.9, "Entidad autónoma dentro del Imperio ruso (polígono de world_1914)."),
        (17, "SRB_1908", "Reino de Serbia", "Monarquía", geojson_geom_to_polys(f1900["Serbia"]["geometry"]), PS_MONARCHY, "", BQ_RECONSTRUCTED_HIST, 2.8, "Fronteras anteriores a las guerras balcánicas de 1912-1913."),
        (18, "ROU_1908", "Reino de Rumanía", "Monarquía", geojson_geom_to_polys(f1900["Romania"]["geometry"]), PS_MONARCHY, "", BQ_RECONSTRUCTED_HIST, 6.7, "Fronteras anteriores a 1913 (sin Transilvania, Bucovina, Besarabia ni Dobruja meridional)."),
        (19, "MNE_1908", "Principado de Montenegro", "Principado", geojson_geom_to_polys(f1900["Montenegro"]["geometry"]), PS_MONARCHY, "", BQ_RECONSTRUCTED_HIST, 0.25, "Principado hasta 1910; fronteras previas a las guerras balcánicas."),
        (20, "GRC_1908", "Reino de Grecia", "Monarquía", geojson_geom_to_polys(f1900["Greece"]["geometry"]), PS_MONARCHY, "", BQ_RECONSTRUCTED_HIST, 2.65, "Fronteras previas a 1912 (sin Macedonia griega, Epiro septentrional, Tracia occidental ni Creta)."),
        (21, "BGR_1908", "Principado de Bulgaria", "Principado autónomo", geojson_geom_to_polys(f1900["Bulgaria"]["geometry"]), PS_AUTONOMOUS, "Imperio otomano", BQ_RECONSTRUCTED_HIST, 4.15, "Principado autónomo tributario en enero de 1908 (declaración de independencia: octubre de 1908)."),
        (22, "BIH_1908", "Bosnia y Herzegovina", "Territorio ocupado", geojson_geom_to_polys(f1900["Bosnia-Herzegovina"]["geometry"]), PS_OCCUPIED, "Imperio otomano (ocup. austrohúngara)", BQ_RECONSTRUCTED_HIST, 1.85, "Bajo ocupación/administración austrohúngara desde 1878; la anexión formal ocurrió en octubre de 1908."),
        (23, "DZA_1908", "Argelia francesa", "Colonia / Departamentos", geojson_geom_to_polys(f1900["Algeria"]["geometry"]), PS_COLONY, "República francesa", BQ_RECONSTRUCTED_HIST, 5.2, "Argelia bajo soberanía y administración francesa."),
        (24, "TUN_1908", "Protectorado de Túnez", "Protectorado", geojson_geom_to_polys(f1900["Tunisia"]["geometry"]), PS_PROTECTORATE, "República francesa", BQ_RECONSTRUCTED_HIST, 1.9, "Protectorado francés desde el Tratado de El Bardo (1881)."),
        (25, "MAR_1908", "Sultanato de Marruecos", "Monarquía independiente", geojson_geom_to_polys(f1900["Morocco"]["geometry"]), PS_MONARCHY, "", BQ_RECONSTRUCTED_HIST, 5.0, "Sultanato independiente en enero de 1908 (los protectorados francés y español se establecieron en 1912)."),
        (26, "EGY_1908", "Jedivato de Egipto", "Territorio ocupado", geojson_geom_to_polys(f1900["Egypt"]["geometry"]), PS_OCCUPIED, "Imperio otomano (ocup. británica)", BQ_RECONSTRUCTED_HIST, 11.3, "Jedivato otomano bajo ocupación militar y administración británica desde 1882."),
        (27, "CYP_1908", "Chipre", "Territorio administrado", cyprus_polys, PS_OCCUPIED, "Imperio otomano (adm. británica)", BQ_RECONSTRUCTED_HIST, 0.26, "Isla otomana cedida en administración a Gran Bretaña en 1878 (separada del polígono otomano de world_1900)."),
        (28, "CRE_1908", "Estado de Creta", "Estado autónomo", crete_polys, PS_AUTONOMOUS, "Imperio otomano (autónomo desde 1898)", BQ_RECONSTRUCTED_HIST, 0.32, "Estado autónomo bajo soberanía otomana nominal desde 1898 (separado de world_1900)."),
        (29, "MLT_1908", "Malta", "Colonia", geojson_geom_to_polys(f1900["Malta"]["geometry"]), PS_COLONY, "Reino Unido", BQ_RECONSTRUCTED_HIST, 0.21, "Colonia británica de la Corona en el Mediterráneo."),
    ]

    regions = []
    country_polys_by_id = {}
    country_info_by_id = {}

    for cid, code, name_es, admin_type, raw_polys, pstatus, suz, bq, pop_mio, note in country_defs:
        sp = simplify_polys(raw_polys, tol=0.025, min_area_deg2=0.002, clamp_to_theater=True)
        op = simplify_polys(raw_polys, tol=0.012, min_area_deg2=0.002, clamp_to_theater=True)
        if not sp:
            print(f"  AVISO: país {name_es} quedó vacío tras filtrado")
            continue
        cx, cy, x0, y0, x1, y1 = polys_centroid_and_bbox(sp)
        area_km2 = approx_area_km2(sp)
        st = make_empty_stats()
        st[STAT_AREA] = stat_val(round(area_km2), "km²", "1908", src_hb, QUALITY_INDICATIVE)
        st[STAT_POP] = stat_val(round(pop_mio * 1e6), "hab.", "1908 (est.)", src_hist, QUALITY_INDICATIVE)
        if area_km2 > 0:
            st[STAT_DENS] = stat_val(round(pop_mio * 1e6 / area_km2, 1), "hab./km²", "1908 (est.)", src_hist, QUALITY_INDICATIVE)
        # GDP indicativo proporcional a población/industrialización para equilibrio de juego
        gdp_factor = 1100.0 if cid in (0, 5, 4) else (750.0 if cid in (1, 6, 9, 10, 12, 13, 14, 15) else 420.0)
        gdp_val = round(pop_mio * gdp_factor, 1)
        st[STAT_GDP] = stat_val(gdp_val, "M EUR eq.", "1908 (ind.)", src_hist, QUALITY_INDICATIVE)
        st[STAT_IND_GVA] = stat_val(round(gdp_val * 0.34, 1), "M EUR eq.", "1908 (ind.)", src_hist, QUALITY_INDICATIVE)
        st[STAT_AGRI_GVA] = stat_val(round(gdp_val * 0.28, 1), "M EUR eq.", "1908 (ind.)", src_hist, QUALITY_INDICATIVE)
        st[STAT_FOREST] = stat_val(round(area_km2 * 0.22), "km²", "1908 (ind.)", src_hist, QUALITY_INDICATIVE)
        st[STAT_CROP] = stat_val(round(area_km2 * 0.30), "km²", "1908 (ind.)", src_hist, QUALITY_INDICATIVE)

        reg = {
            "id": cid,
            "official_code": code,
            "name": name_es,
            "admin_type": admin_type,
            "parent_id": 0xFFFFFFFF,
            "detail_level": DETAIL_COUNTRY,
            "is_approximation": 0,
            "is_coastal": 1 if cid not in (12, 11, 17) else 0,
            "approx_method_es": "",
            "quality_category": bq,
            "political_status": pstatus,
            "is_auxiliary": 0,
            "source_idx": src_hb,
            "suzerain_name": suz,
            "provenance_note_es": note,
            "centroid_lon": cx,
            "centroid_lat": cy,
            "min_lon": x0,
            "min_lat": y0,
            "max_lon": x1,
            "max_lat": y1,
            "stats": st,
            "neighbors": [],
            "original_geom": op,
            "simplified_geom": sp,
        }
        regions.append(reg)
        country_polys_by_id[cid] = sp
        country_info_by_id[cid] = reg

    # ------------------------------------------------------------------
    # NIVEL 2 (Admin1): Prioridad 1 — OpenHistoricalMap 1908-01-01
    # ------------------------------------------------------------------
    next_id = 100
    ohm_owner_map = {
        # Imperio alemán (parent_id=0)
        2661247: (0, "Provincia de Hohenzollern", "Provincia prusiana"),
        2661249: (0, "Gran Ducado de Baden", "Estado federado"),
        2661269: (0, "Reino de Wurtemberg", "Estado federado"),
        2690372: (0, "Provincia del Rin", "Provincia prusiana"),
        2690428: (0, "Provincia de Westfalia", "Provincia prusiana"),
        2690434: (0, "Gran Ducado de Hesse", "Estado federado"),
        2690438: (0, "Reino de Baviera", "Estado federado"),
        2690442: (0, "Provincia de Hesse-Nassau", "Provincia prusiana"),
        2690945: (0, "Alsacia y Lorena", "Territorio imperial"),
        2691470: (0, "Provincia de Pomerania", "Provincia prusiana"),
        2691481: (0, "Provincia de Posen", "Provincia prusiana"),
        2691482: (0, "Provincia de Prusia Oriental", "Provincia prusiana"),
        2691483: (0, "Provincia de Prusia Occidental", "Provincia prusiana"),
        2691484: (0, "Provincia de Silesia", "Provincia prusiana"),
        2691495: (0, "Gran Ducado de Oldenburgo", "Estado federado"),
        2691582: (0, "Provincia de Brandeburgo", "Provincia prusiana"),
        2691965: (0, "Mecklemburgo-Strelitz", "Gran Ducado"),
        2692587: (0, "Provincia de Sajonia", "Provincia prusiana"),
        2745233: (0, "Provincia de Hannover", "Provincia prusiana"),
        2831961: (0, "Reino de Sajonia", "Estado federado"),
        2856511: (0, "Schleswig-Holstein", "Provincia prusiana"),
        2856512: (0, "Mecklemburgo-Schwerin", "Gran Ducado"),
        # Imperio austrohúngaro (parent_id=1)
        2661870: (1, "Margraviato de Moravia", "Tierra de la Corona"),
        2684067: (1, "Silesia austríaca", "Tierra de la Corona"),
        2684070: (1, "Ducado de Carintia", "Tierra de la Corona"),
        2684071: (1, "Ducado de Carniola", "Tierra de la Corona"),
        2684072: (1, "Ducado de Estiria", "Tierra de la Corona"),
        2684074: (1, "Ducado de Salzburgo", "Tierra de la Corona"),
        2684075: (1, "Condado de Tirol", "Tierra de la Corona"),
        2684076: (1, "Alta Austria", "Archiducado"),
        2746355: (1, "Baja Austria", "Archiducado"),
        2746401: (1, "Ducado de Bucovina", "Tierra de la Corona"),
        2800213: (1, "Galicia y Lodomeria", "Reino (Cisleitania)"),
        2800214: (1, "Reino de Hungría", "Transleitania"),
        2692704: (1, "Croacia-Eslavonia", "Reino autónomo (Transleitania)"),
        2856862: (1, "Reino de Bohemia", "Tierra de la Corona"),
        2857683: (1, "Reino de Dalmacia", "Tierra de la Corona"),
        # Imperio ruso (parent_id=2)
        2742176: (2, "Gobernación de Táurida", "Gobernación (Gubérniya)"),
        2854339: (2, "Gobernación de Chernígov", "Gobernación (Gubérniya)"),
        # Imperio otomano (parent_id=3)
        2854751: (3, "Valiato de Kosovo", "Valiato otomano"),
        2979870: (3, "Archipélago Egeo", "Valiato otomano"),
        # Reino Unido (parent_id=5)
        2874397: (5, "Inglaterra y Gales", "Nación constituyente"),
        2874398: (5, "Escocia", "Nación constituyente"),
    }

    ohm_regions_added = 0
    ohm_covered_countries = defaultdict(list)
    for el in ohm_raw.get("elements", []):
        if el.get("type") != "relation":
            continue
        rid = int(el["id"])
        if rid not in ohm_owner_map:
            continue
        parent_id, name_es, admin_type = ohm_owner_map[rid]
        if parent_id not in country_info_by_id:
            continue
        raw_polys = stitch_ohm_element(el)
        sp = simplify_polys(raw_polys, tol=0.042, min_area_deg2=0.002, clamp_to_theater=True)
        op = simplify_polys(raw_polys, tol=0.022, min_area_deg2=0.002, clamp_to_theater=True)
        if not sp:
            print(f"  AVISO OHM {rid} ({name_es}): geometría vacía")
            continue
        tags = el.get("tags", {})
        cx, cy, x0, y0, x1, y1 = polys_centroid_and_bbox(sp)
        area_km2 = approx_area_km2(sp)
        st = make_empty_stats()
        st[STAT_AREA] = stat_val(round(area_km2), "km²", "1908", src_ohm, QUALITY_MEDIUM)
        parent = country_info_by_id[parent_id]
        p_area = max(1.0, parent["stats"][STAT_AREA]["value"])
        share = min(1.0, max(0.005, area_km2 / p_area))
        st[STAT_POP] = stat_val(round(parent["stats"][STAT_POP]["value"] * share), "hab.", "1908 (est.)", src_hist, QUALITY_INDICATIVE)
        st[STAT_GDP] = stat_val(round(parent["stats"][STAT_GDP]["value"] * share, 1), "M EUR eq.", "1908 (ind.)", src_hist, QUALITY_INDICATIVE)
        st[STAT_IND_GVA] = stat_val(round(parent["stats"][STAT_IND_GVA]["value"] * share, 1), "M EUR eq.", "1908 (ind.)", src_hist, QUALITY_INDICATIVE)
        st[STAT_AGRI_GVA] = stat_val(round(parent["stats"][STAT_AGRI_GVA]["value"] * share, 1), "M EUR eq.", "1908 (ind.)", src_hist, QUALITY_INDICATIVE)
        st[STAT_FOREST] = stat_val(round(parent["stats"][STAT_FOREST]["value"] * share), "km²", "1908 (ind.)", src_hist, QUALITY_INDICATIVE)
        st[STAT_CROP] = stat_val(round(parent["stats"][STAT_CROP]["value"] * share), "km²", "1908 (ind.)", src_hist, QUALITY_INDICATIVE)

        reg = {
            "id": next_id,
            "official_code": f"OHM_{rid}",
            "name": name_es,
            "admin_type": admin_type,
            "parent_id": parent_id,
            "detail_level": DETAIL_ADMIN1,
            "is_approximation": 0,
            "is_coastal": 1 if parent_id in (5, 3) else 0,
            "approx_method_es": "",
            "quality_category": BQ_VERIFIED_HIST,
            "political_status": parent["political_status"],
            "is_auxiliary": 0,
            "source_idx": src_ohm,
            "suzerain_name": parent["suzerain_name"],
            "provenance_note_es": f"Relación histórica OpenHistoricalMap #{rid} (vigencia: {tags.get('start_date','?')} a {tags.get('end_date','?')}).",
            "centroid_lon": cx,
            "centroid_lat": cy,
            "min_lon": x0,
            "min_lat": y0,
            "max_lon": x1,
            "max_lat": y1,
            "stats": st,
            "neighbors": [],
            "original_geom": op,
            "simplified_geom": sp,
        }
        regions.append(reg)
        ohm_covered_countries[parent_id].append(sp)
        next_id += 1
        ohm_regions_added += 1

    print(f"  OHM 1908-01-01 Nivel 2 añadidos: {ohm_regions_added}")

    # ------------------------------------------------------------------
    # NIVEL 2 (Admin1): Prioridad 2/3 — Agrupación limpia de Natural Earth
    # 1:10m Admin-1 estrictamente acotada por centroide dentro de cada país 1908
    # ------------------------------------------------------------------
    # Pequeños estados de una sola provincia en Nivel 2 (reutilizan frontera nacional 1908)
    single_prov_countries = {11, 19, 27, 28, 29}
    for cid in sorted(single_prov_countries):
        parent = country_info_by_id[cid]
        st = [dict(s) for s in parent["stats"]]
        reg = {
            "id": next_id,
            "official_code": parent["official_code"] + "_P0",
            "name": parent["name"],
            "admin_type": "Territorio único (Nivel 1)",
            "parent_id": cid,
            "detail_level": DETAIL_ADMIN1,
            "is_approximation": 0,
            "is_coastal": parent["is_coastal"],
            "approx_method_es": "",
            "quality_category": BQ_RECONSTRUCTED_HIST,
            "political_status": parent["political_status"],
            "is_auxiliary": 0,
            "source_idx": src_hb,
            "suzerain_name": parent["suzerain_name"],
            "provenance_note_es": "Entidad de territorio reducido representada en un único bloque alineado con su frontera nacional de 1908.",
            "centroid_lon": parent["centroid_lon"],
            "centroid_lat": parent["centroid_lat"],
            "min_lon": parent["min_lon"],
            "min_lat": parent["min_lat"],
            "max_lon": parent["max_lon"],
            "max_lat": parent["max_lat"],
            "stats": st,
            "neighbors": [],
            "original_geom": parent["original_geom"],
            "simplified_geom": parent["simplified_geom"],
        }
        regions.append(reg)
        next_id += 1

    # Para evitar sobrescribir zonas cubiertas por OHM dentro de Alemania, Austria-Hungría y UK,
    # omitimos Natural Earth para cid 0 y 1 (ya cubiertos casi al 100% por OHM; el BFS interno de
    # geo_projector.cpp cierra cualquier resquicio como pequeños principados turingios/Litoral).
    # En UK (5) solo añadimos Irlanda desde ne_10m_admin1.
    # En Rusia (2) y Otomano (3) solo añadimos las unidades ne_10m_admin1 cuyo centroide NO caiga en OHM.

    def point_in_any_polys(lon, lat, poly_list):
        for ps in poly_list:
            if point_in_polys(lon, lat, ps):
                return True
        return False

    # Funciones de agrupamiento regional auxiliar limpio (evita cientos de micro-unidades en 1908)
    def aux_bucket_for(cid, feat_props, lon, lat):
        admin = (feat_props.get("admin") or "").strip()
        if cid == 2:  # Imperio ruso (provincias auxiliares regionales por sector histórico)
            if admin == "Poland": return ("Polonia del Congreso (auxiliar)", BQ_ADAPTED_AUX)
            if admin in ("Estonia", "Latvia"): return ("Gobernaciones bálticas N. (auxiliar)", BQ_ADAPTED_AUX)
            if admin == "Lithuania": return ("Lituania / Vilna-Kovno (auxiliar)", BQ_ADAPTED_AUX)
            if admin == "Belarus": return ("Bielorrusia occidental (auxiliar)", BQ_ADAPTED_AUX)
            if admin == "Moldova": return ("Besarabia (auxiliar)", BQ_ADAPTED_AUX)
            if admin == "Ukraine":
                if lon < 27.5: return ("Volinia / Podolia (auxiliar)", BQ_ADAPTED_AUX)
                if lon < 33.5: return ("Ucrania del Dniéper (auxiliar)", BQ_ADAPTED_AUX)
                return ("Ucrania oriental (auxiliar)", BQ_APPROX_AUX)
            if admin in ("Georgia", "Armenia", "Azerbaijan"):
                return ("Transcaucasia (auxiliar)", BQ_APPROX_AUX)
            if lat > 60.5: return ("Rusia septentrional (auxiliar)", BQ_APPROX_AUX)
            if lat >= 56.5 and lon < 34.5: return ("Ingria / San Petersburgo (auxiliar)", BQ_ADAPTED_AUX)
            if lat >= 54.0 and lon < 41.0: return ("Moscovia central (auxiliar)", BQ_ADAPTED_AUX)
            if lat >= 50.0 and lon < 41.0: return ("Tierra Negra central (auxiliar)", BQ_APPROX_AUX)
            if lon >= 41.0 and lat >= 54.0: return ("Volga superior (auxiliar)", BQ_APPROX_AUX)
            if lon >= 41.0 and lat >= 47.0: return ("Volga inferior / Sarátov (auxiliar)", BQ_APPROX_AUX)
            if lat < 47.0: return ("Cáucaso Norte / Kubán (auxiliar)", BQ_APPROX_AUX)
            return ("Estepa del Don (auxiliar)", BQ_APPROX_AUX)

        if cid == 3:  # Imperio otomano
            if admin in ("Libya",):
                return ("Tripolitania (auxiliar)", BQ_APPROX_AUX) if lon < 18.0 else ("Cirenaica (auxiliar)", BQ_APPROX_AUX)
            if admin in ("Albania", "Macedonia", "Kosovo"):
                return ("Rumelia occidental (auxiliar)", BQ_PENDING_VERIF)
            if admin in ("Greece", "Bulgaria"):
                return ("Macedonia y Tracia otomana (auxiliar)", BQ_PENDING_VERIF)
            if admin in ("Syria", "Lebanon"):
                return ("Levante / Siria otomana (auxiliar)", BQ_PENDING_VERIF)
            if admin in ("Israel", "Jordan", "West Bank", "Gaza Strip"):
                return ("Palestina / Mutasarrifato (auxiliar)", BQ_PENDING_VERIF)
            if admin in ("Iraq", "Kuwait", "Saudi Arabia"):
                return ("Mesopotamia / Frontera árabe (auxiliar)", BQ_APPROX_AUX)
            # Anatolia
            if lon < 30.0: return ("Anatolia occidental / Esmirna (auxiliar)", BQ_ADAPTED_AUX)
            if lon < 35.5 and lat >= 39.5: return ("Anatolia noroccidental (auxiliar)", BQ_ADAPTED_AUX)
            if lon < 35.5: return ("Anatolia central / Konya (auxiliar)", BQ_ADAPTED_AUX)
            if lon < 40.5 and lat >= 39.0: return ("Anatolia póntica / Trebisonda (auxiliar)", BQ_APPROX_AUX)
            if lon < 40.5: return ("Cilicia y Capadocia (auxiliar)", BQ_APPROX_AUX)
            return ("Anatolia oriental (auxiliar)", BQ_PENDING_VERIF)

        if cid == 4:  # Francia
            if lat > 49.0 and lon < 4.0: return ("Norte y Normandía (auxiliar)", BQ_ADAPTED_AUX)
            if lat > 48.0 and lon >= 4.0: return ("Champaña y Lorena fr. (auxiliar)", BQ_ADAPTED_AUX)
            if lat > 47.0 and lon < 0.0: return ("Bretaña y Loira (auxiliar)", BQ_ADAPTED_AUX)
            if lat > 46.8 and lon < 3.6: return ("Isla de Francia y Centro (auxiliar)", BQ_ADAPTED_AUX)
            if lat > 45.2 and lon >= 3.6: return ("Borgoña y Franco Condado (auxiliar)", BQ_ADAPTED_AUX)
            if lon < 1.5: return ("Aquitania y Gascuña (auxiliar)", BQ_ADAPTED_AUX)
            if lon >= 3.8: return ("Ródano, Alpes y Provenza (auxiliar)", BQ_ADAPTED_AUX)
            return ("Occitania y Languedoc (auxiliar)", BQ_ADAPTED_AUX)

        if cid == 5:  # Reino Unido (solo Irlanda; Inglaterra/Gales y Escocia vienen de OHM)
            if admin == "Ireland" or (admin == "United Kingdom" and lon < -5.2):
                if lat >= 54.0: return ("Irlanda: Úlster (auxiliar)", BQ_ADAPTED_AUX)
                if lat >= 52.8: return ("Irlanda: Leinster y Connacht (auxiliar)", BQ_ADAPTED_AUX)
                return ("Irlanda: Munster (auxiliar)", BQ_ADAPTED_AUX)
            return None

        if cid == 6:  # Italia
            if lat > 44.5 and lon < 10.2: return ("Piamonte, Liguria y Lombardía (auxiliar)", BQ_ADAPTED_AUX)
            if lat > 44.5: return ("Véneto y Emilia (auxiliar)", BQ_ADAPTED_AUX)
            if lat > 42.3: return ("Toscana, Umbría y Marcas (auxiliar)", BQ_ADAPTED_AUX)
            if lat > 40.8: return ("Lacio y Abruzos (auxiliar)", BQ_ADAPTED_AUX)
            if lat > 38.2 and lon > 11.0: return ("Nápoles y Apulia (auxiliar)", BQ_ADAPTED_AUX)
            if lon < 10.5: return ("Cerdeña (auxiliar)", BQ_ADAPTED_AUX)
            return ("Sicilia y Calabria (auxiliar)", BQ_ADAPTED_AUX)

        if cid == 7:  # España
            if lat > 41.8 and lon < -4.0: return ("Galicia, Asturias y León (auxiliar)", BQ_ADAPTED_AUX)
            if lat > 41.6 and lon < -0.5: return ("Vascongadas, Navarra y Aragón N. (auxiliar)", BQ_ADAPTED_AUX)
            if lat > 40.5 and lon >= -0.5: return ("Cataluña (auxiliar)", BQ_ADAPTED_AUX)
            if lat > 39.2 and lon < -2.0: return ("Castilla y Extremadura (auxiliar)", BQ_ADAPTED_AUX)
            if lon >= -2.0 and lat <= 40.5: return ("Levante y Baleares (auxiliar)", BQ_ADAPTED_AUX)
            return ("Andalucía y Murcia (auxiliar)", BQ_ADAPTED_AUX)

        if cid == 8:  # Portugal
            return ("Portugal septentrional (auxiliar)", BQ_ADAPTED_AUX) if lat >= 39.8 else ("Portugal meridional (auxiliar)", BQ_ADAPTED_AUX)

        if cid == 9:  # Bélgica
            return ("Flandes (auxiliar)", BQ_ADAPTED_AUX) if lat >= 50.85 else ("Valonia (auxiliar)", BQ_ADAPTED_AUX)

        if cid == 10:  # Países Bajos
            return ("Países Bajos N. (auxiliar)", BQ_ADAPTED_AUX) if lat >= 52.0 else ("Países Bajos S. (auxiliar)", BQ_ADAPTED_AUX)

        if cid == 12:  # Suiza
            return ("Suiza occidental (auxiliar)", BQ_ADAPTED_AUX) if lon < 8.1 else ("Suiza oriental (auxiliar)", BQ_ADAPTED_AUX)

        if cid == 13:  # Dinamarca
            return ("Jutlandia (auxiliar)", BQ_ADAPTED_AUX) if lon < 10.6 else ("Islas danesas (auxiliar)", BQ_ADAPTED_AUX)

        if cid == 14:  # Noruega
            if lat >= 63.0: return ("Noruega septentrional (auxiliar)", BQ_APPROX_AUX)
            if lon < 8.8: return ("Noruega occidental (auxiliar)", BQ_ADAPTED_AUX)
            return ("Noruega oriental (auxiliar)", BQ_ADAPTED_AUX)

        if cid == 15:  # Suecia
            if lat >= 62.5: return ("Norrland (auxiliar)", BQ_APPROX_AUX)
            if lat >= 58.6: return ("Svealand (auxiliar)", BQ_ADAPTED_AUX)
            return ("Götaland (auxiliar)", BQ_ADAPTED_AUX)

        if cid == 16:  # Finlandia
            if lat >= 63.5: return ("Ostrobotnia / Norte fin. (auxiliar)", BQ_APPROX_AUX)
            if lon < 25.0: return ("Finlandia suroccidental (auxiliar)", BQ_ADAPTED_AUX)
            return ("Savonia y Carelia (auxiliar)", BQ_ADAPTED_AUX)

        if cid == 17:  # Serbia
            return ("Serbia septentrional (auxiliar)", BQ_ADAPTED_AUX) if lat >= 43.7 else ("Serbia meridional (auxiliar)", BQ_ADAPTED_AUX)

        if cid == 18:  # Rumanía
            if lon > 27.6: return ("Dobruja y Moldavia S. (auxiliar)", BQ_ADAPTED_AUX)
            if lat >= 45.9: return ("Moldavia rumana (auxiliar)", BQ_ADAPTED_AUX)
            return ("Valaquia (auxiliar)", BQ_ADAPTED_AUX)

        if cid == 20:  # Grecia
            if lat >= 38.6: return ("Tesalia y Grecia N. (auxiliar)", BQ_ADAPTED_AUX)
            return ("Ática, Peloponeso e Islas (auxiliar)", BQ_ADAPTED_AUX)

        if cid == 21:  # Bulgaria
            return ("Bulgaria septentrional (auxiliar)", BQ_ADAPTED_AUX) if lat >= 42.9 else ("Rumelia oriental (auxiliar)", BQ_ADAPTED_AUX)

        if cid == 22:  # Bosnia y Herzegovina
            return ("Bosnia (auxiliar)", BQ_ADAPTED_AUX) if lat >= 43.7 else ("Herzegovina (auxiliar)", BQ_ADAPTED_AUX)

        if cid == 23:  # Argelia
            if lon < 1.5: return ("Orán (auxiliar)", BQ_ADAPTED_AUX)
            if lon < 5.0: return ("Argel (auxiliar)", BQ_ADAPTED_AUX)
            return ("Constantina (auxiliar)", BQ_ADAPTED_AUX)

        if cid == 24:  # Túnez
            return ("Túnez septentrional (auxiliar)", BQ_APPROX_AUX) if lat >= 34.5 else ("Túnez meridional (auxiliar)", BQ_APPROX_AUX)

        if cid == 25:  # Marruecos
            return ("Marruecos septentrional (auxiliar)", BQ_APPROX_AUX) if lat >= 32.5 else ("Marruecos meridional (auxiliar)", BQ_APPROX_AUX)

        if cid == 26:  # Egipto
            if lat >= 29.8: return ("Bajo Egipto y Delta (auxiliar)", BQ_ADAPTED_AUX)
            return ("Alto Egipto (auxiliar)", BQ_APPROX_AUX)

        return None

    aux_buckets = {}  # (cid, bucket_name) -> {"quality": bq, "polys": [], "orig_polys": [], "src_count": 0}
    for feat in ne_adm1.get("features", []):
        props = feat.get("properties", {})
        lon_val = props.get("longitude")
        lat_val = props.get("latitude")
        if lon_val is None or lat_val is None:
            continue
        lon, lat = float(lon_val), float(lat_val)
        if not (BBOX_MIN_LON - 0.5 <= lon <= BBOX_MAX_LON + 0.5 and BBOX_MIN_LAT - 0.5 <= lat <= BBOX_MAX_LAT + 0.5):
            continue
        geom = feat.get("geometry")
        if not geom:
            continue

        # Determinar a qué país de 1908 pertenece este polígono moderno (usando centroide)
        # Priorizamos entidades autónomas/pequeñas antes que grandes imperios (2=Rusia, 3=Otomano)
        owner_cid = None
        match_order = [cid for cid in country_polys_by_id.keys() if cid not in (0, 1, 2, 3)] + [3, 2]
        for cid in match_order:
            if cid in single_prov_countries or cid in (0, 1):
                continue
            if point_in_polys(lon, lat, country_polys_by_id[cid]):
                owner_cid = cid
                break
        if owner_cid is None:
            continue
        # No pisar regiones ya cubiertas por OHM dentro del mismo país
        if owner_cid in ohm_covered_countries and point_in_any_polys(lon, lat, ohm_covered_countries[owner_cid]):
            continue

        bucket = aux_bucket_for(owner_cid, props, lon, lat)
        if bucket is None:
            continue
        bname, bq = bucket
        raw_polys = geojson_geom_to_polys(geom)
        sp = simplify_polys(raw_polys, tol=0.055, min_area_deg2=0.008, clamp_to_theater=True)
        op = simplify_polys(raw_polys, tol=0.030, min_area_deg2=0.005, clamp_to_theater=True)
        if not sp:
            continue
        key = (owner_cid, bname)
        if key not in aux_buckets:
            aux_buckets[key] = {"quality": bq, "polys": [], "orig_polys": [], "src_count": 0}
        aux_buckets[key]["polys"].extend(sp)
        aux_buckets[key]["orig_polys"].extend(op)
        aux_buckets[key]["src_count"] += 1

    # Garantizar que todo país sin regiones Level-2 tenga al menos una entrada auxiliar/reconstruida
    represented_parents = set(r["parent_id"] for r in regions if r["detail_level"] == DETAIL_ADMIN1)
    for (cid, _bname) in aux_buckets:
        represented_parents.add(cid)

    for (cid, bname), info in sorted(aux_buckets.items()):
        parent = country_info_by_id[cid]
        sp = info["polys"]
        op = info["orig_polys"]
        cx, cy, x0, y0, x1, y1 = polys_centroid_and_bbox(sp)
        area_km2 = approx_area_km2(sp)
        st = make_empty_stats()
        st[STAT_AREA] = stat_val(round(area_km2), "km²", "1908 (aux.)", src_ne1, QUALITY_INDICATIVE)
        p_area = max(1.0, parent["stats"][STAT_AREA]["value"])
        share = min(1.0, max(0.01, area_km2 / p_area))
        st[STAT_POP] = stat_val(round(parent["stats"][STAT_POP]["value"] * share), "hab.", "1908 (est.)", src_hist, QUALITY_INDICATIVE)
        st[STAT_GDP] = stat_val(round(parent["stats"][STAT_GDP]["value"] * share, 1), "M EUR eq.", "1908 (ind.)", src_hist, QUALITY_INDICATIVE)
        st[STAT_IND_GVA] = stat_val(round(parent["stats"][STAT_IND_GVA]["value"] * share, 1), "M EUR eq.", "1908 (ind.)", src_hist, QUALITY_INDICATIVE)
        st[STAT_AGRI_GVA] = stat_val(round(parent["stats"][STAT_AGRI_GVA]["value"] * share, 1), "M EUR eq.", "1908 (ind.)", src_hist, QUALITY_INDICATIVE)
        st[STAT_FOREST] = stat_val(round(parent["stats"][STAT_FOREST]["value"] * share), "km²", "1908 (ind.)", src_hist, QUALITY_INDICATIVE)
        st[STAT_CROP] = stat_val(round(parent["stats"][STAT_CROP]["value"] * share), "km²", "1908 (ind.)", src_hist, QUALITY_INDICATIVE)

        bq = info["quality"]
        reg = {
            "id": next_id,
            "official_code": f"AUX_{cid}_{next_id}",
            "name": bname,
            "admin_type": "Región auxiliar (base moderna)",
            "parent_id": cid,
            "detail_level": DETAIL_ADMIN1,
            "is_approximation": 1,
            "is_coastal": parent["is_coastal"],
            "approx_method_es": f"Agregación de {info['src_count']} unidades modernas de Natural Earth 1:10m Admin-1 recortadas estrictamente a la frontera nacional de 1908.",
            "quality_category": bq,
            "political_status": parent["political_status"],
            "is_auxiliary": 1,
            "source_idx": src_ne1,
            "suzerain_name": parent["suzerain_name"],
            "provenance_note_es": f"División auxiliar NO verificada como límite provincial exacto de 1908 ({BQ_NAMES_ES[bq]}). Base moderna: Natural Earth 1:10m Admin-1.",
            "centroid_lon": cx,
            "centroid_lat": cy,
            "min_lon": x0,
            "min_lat": y0,
            "max_lon": x1,
            "max_lat": y1,
            "stats": st,
            "neighbors": [],
            "original_geom": op,
            "simplified_geom": sp,
        }
        regions.append(reg)
        next_id += 1

    # Fallback de seguridad si algún país grande quedara sin provincias Nivel 2
    for cid in sorted(country_info_by_id.keys()):
        if cid not in represented_parents:
            parent = country_info_by_id[cid]
            regions.append({
                "id": next_id,
                "official_code": f"FB_{cid}",
                "name": f"{parent['name']} (auxiliar)",
                "admin_type": "División provisional",
                "parent_id": cid,
                "detail_level": DETAIL_ADMIN1,
                "is_approximation": 1,
                "is_coastal": parent["is_coastal"],
                "approx_method_es": "Respaldo de cobertura nacional completa.",
                "quality_category": BQ_PENDING_VERIF,
                "political_status": parent["political_status"],
                "is_auxiliary": 1,
                "source_idx": src_hb,
                "suzerain_name": parent["suzerain_name"],
                "provenance_note_es": "Pendiente de subdivisión histórica de primer nivel.",
                "centroid_lon": parent["centroid_lon"],
                "centroid_lat": parent["centroid_lat"],
                "min_lon": parent["min_lon"],
                "min_lat": parent["min_lat"],
                "max_lon": parent["max_lon"],
                "max_lat": parent["max_lat"],
                "stats": [dict(s) for s in parent["stats"]],
                "neighbors": [],
                "original_geom": parent["original_geom"],
                "simplified_geom": parent["simplified_geom"],
            })
            next_id += 1

    # ------------------------------------------------------------------
    # Ciudades principales y capitales históricas de 1908
    # ------------------------------------------------------------------
    cities = []
    seen_cities = set()
    l1_regions = [r for r in regions if r["detail_level"] == DETAIL_COUNTRY]
    l2_regions = [r for r in regions if r["detail_level"] == DETAIL_ADMIN1]

    for f in ne_places.get("features", []):
        p = f.get("properties", {})
        g = f.get("geometry")
        if not g or g.get("type") != "Point":
            continue
        lon, lat = float(g["coordinates"][0]), float(g["coordinates"][1])
        if not (BBOX_MIN_LON <= lon <= BBOX_MAX_LON and BBOX_MIN_LAT <= lat <= BBOX_MAX_LAT):
            continue
        raw_name = (p.get("NAME") or "").strip()
        is_cap = bool(p.get("ADM0CAP")) or (raw_name in ("Budapest", "Constantinople", "Istanbul", "Saint Petersburg", "Cetinje", "Dublin", "Nicosia", "Heraklion", "Valletta", "Sarajevo", "Helsinki", "Oslo", "Rabat", "Fez", "Algiers", "Tunis", "Cairo", "Tripoli"))
        pop_max = float(p.get("POP_MAX") or 0.0)
        srank = int(p.get("SCALERANK") or 99)
        if not is_cap and srank > 3 and pop_max < 700000:
            continue
        name_es = CITY_NAME_ES.get(raw_name, (p.get("NAME_ES") or raw_name).strip())
        if name_es in seen_cities:
            continue
        # Excluir capitales que no eran capitales de estado independiente en 1908 como nacionales
        rid_l1 = 0xFFFFFFFF
        l1_match_order = [r for r in l1_regions if r["id"] not in (2, 3)] + [r for r in l1_regions if r["id"] in (3, 2)]
        for r in l1_match_order:
            if point_in_polys(lon, lat, r["simplified_geom"]):
                rid_l1 = r["id"]
                break
        if rid_l1 == 0xFFFFFFFF:
            continue
        rid_l2 = 0xFFFFFFFF
        for r in l2_regions:
            if r["parent_id"] == rid_l1 and point_in_polys(lon, lat, r["simplified_geom"]):
                rid_l2 = r["id"]
                break
        nat_cap_names = {
            "Berlín", "Viena", "Budapest", "San Petersburgo", "Constantinopla", "París",
            "Londres", "Roma", "Madrid", "Lisboa", "Bruselas", "Ámsterdam", "Luxemburgo",
            "Berna", "Copenhague", "Christiania", "Estocolmo", "Helsingfors", "Belgrado",
            "Bucarest", "Cetiña", "Atenas", "Sofía", "Sarajevo", "Argel", "Túnez", "Rabat",
            "El Cairo", "Nicosia", "Candía", "La Valeta"
        }
        cities.append({
            "name": name_es,
            "admin1_name": country_info_by_id[rid_l1]["name"],
            "lon": lon,
            "lat": lat,
            "is_nat_cap": 1 if name_es in nat_cap_names else 0,
            "is_reg_cap": 1 if (is_cap or srank <= 2) else 0,
            "region_id_l1": rid_l1,
            "region_id_l2": rid_l2,
            "population": stat_val(pop_max, "hab.", "ref. NE", src_ne50, QUALITY_INDICATIVE) if pop_max > 0 else stat_unknown(src_ne50),
        })
        seen_cities.add(name_es)

    # ------------------------------------------------------------------
    # Ríos principales del teatro de 1908
    # ------------------------------------------------------------------
    rivers = []
    for f in ne_rivers.get("features", []):
        p = f.get("properties", {})
        raw_name = (p.get("name") or "").strip()
        if raw_name not in RIVER_NAME_ES:
            continue
        g = f.get("geometry")
        if not g:
            continue
        lines_raw = []
        if g["type"] == "LineString":
            lines_raw = [g["coordinates"]]
        elif g["type"] == "MultiLineString":
            lines_raw = g["coordinates"]
        lines = []
        for lr in lines_raw:
            pts = [(float(c[0]), float(c[1])) for c in lr if BBOX_MIN_LON - 1.0 <= c[0] <= BBOX_MAX_LON + 1.0 and BBOX_MIN_LAT - 1.0 <= c[1] <= BBOX_MAX_LAT + 1.0]
            if len(pts) >= 2:
                lines.append(dp_simplify_open(pts, 0.04))
        if not lines:
            continue
        srank = int(p.get("scalerank") or 5)
        imp = 3 if srank <= 2 else (2 if srank <= 4 else 1)
        rivers.append({
            "name": RIVER_NAME_ES[raw_name],
            "importance": imp,
            "source_idx": src_ne50,
            "lines": lines,
        })

    # ------------------------------------------------------------------
    # Recursos estratégicos indicativos de 1908
    # ------------------------------------------------------------------
    res_seed = [
        ("Cuenca hullera del Ruhr", RES_COAL, 7.1, 51.45, "Principal cuenca hullera del Imperio alemán (indicativo 1908)."),
        ("Carbón de Alta Silesia", RES_COAL, 18.8, 50.25, "Cuenca minera de Silesia prusiana."),
        ("Hierro de Lorena", RES_IRON, 6.1, 49.3, "Minette de Alsacia-Lorena (Imperio alemán en 1908)."),
        ("Carbón de Gales del Sur", RES_COAL, -3.3, 51.65, "Cuenca carbonífera clave del Reino Unido."),
        ("Hierro de Kiruna", RES_IRON, 20.2, 67.85, "Minería de hierro del norte de Suecia."),
        ("Hierro de Vizcaya", RES_IRON, -3.0, 43.3, "Cuenca férrica de Bilbao/Vizcaya."),
        ("Carbón de Asturias", RES_COAL, -5.8, 43.3, "Cuenca hullera asturiana."),
        ("Cuenca de Nord-Pas-de-Calais", RES_COAL, 2.8, 50.4, "Carbón del norte de Francia."),
        ("Hierro de Lorena francesa", RES_IRON, 5.9, 49.1, "Yacimientos férricos de Meurthe-et-Moselle."),
        ("Carbón del Dombás", RES_COAL, 37.8, 48.0, "Principal cuenca hullera del Imperio ruso."),
        ("Hierro de Krivói Rog", RES_IRON, 33.4, 47.9, "Cuenca férrica de Ucrania (Imperio ruso)."),
        ("Petróleo de Bakú", RES_OIL, 49.8 if 49.8 <= BBOX_MAX_LON else 48.2, 40.4, "Principal región petrolera mundial hacia 1908 (borde oriental del mapa)."),
        ("Petróleo de Ploiești", RES_OIL, 26.0, 44.95, "Yacimientos petroleros del Reino de Rumanía."),
        ("Petróleo de Galicia", RES_OIL, 23.4, 49.3, "Campos de Boryslav (Imperio austrohúngaro)."),
        ("Carbón de Bohemia-Moravia", RES_COAL, 18.2, 49.8, "Carbón industrial de Ostrava/Karviná."),
        ("Hierro de Estiria (Erzberg)", RES_IRON, 14.9, 47.5, "Mineral de hierro de Estiria."),
        ("Cobre de Bor", RES_COPPER, 22.1, 44.1, "Explotación cuprífera del Reino de Serbia."),
        ("Fosfatos/Agricultura del Delta del Nilo", RES_AGRICULTURE, 31.1, 30.8, "Producción algodonera y agrícola del Jedivato de Egipto."),
        ("Granero de Ucrania", RES_AGRICULTURE, 31.5, 49.5, "Tierras negras agrícolas del Imperio ruso."),
        ("Granero de Hungría", RES_AGRICULTURE, 19.8, 46.8, "Llanura agrícola de la llanura panónica."),
        ("Pesca del Mar del Norte", RES_FISHERY, 2.5, 55.2, "Caladeros históricos del Mar del Norte."),
        ("Bosques de Finlandia", RES_FORESTRY, 27.5, 62.5, "Recursos madereros del Gran Ducado de Finlandia."),
        ("Carbón de Zonguldak", RES_COAL, 31.8, 41.45, "Cuenca hullera del Mar Negro (Imperio otomano)."),
        ("Cobre de Huelva (Riotinto)", RES_COPPER, -6.56, 37.7, "Explotación histórica de cobre y pirita en España."),
    ]
    resources = []
    for i, (rname, cat, rlon, rlat, rnote) in enumerate(res_seed):
        rid_l1 = 0xFFFFFFFF
        l1_match_order = [r for r in l1_regions if r["id"] not in (2, 3)] + [r for r in l1_regions if r["id"] in (3, 2)]
        for r in l1_match_order:
            if point_in_polys(rlon, rlat, r["simplified_geom"]):
                rid_l1 = r["id"]
                break
        rid_l2 = 0xFFFFFFFF
        for r in l2_regions:
            if r["parent_id"] == rid_l1 and point_in_polys(rlon, rlat, r["simplified_geom"]):
                rid_l2 = r["id"]
                break
        resources.append({
            "id": i + 1,
            "name": rname,
            "cat": cat,
            "nature": NAT_KNOWN_DEPOSIT if cat in (RES_COAL, RES_IRON, RES_OIL, RES_COPPER) else NAT_SECTOR_AVAIL,
            "lon": rlon,
            "lat": rlat,
            "l1": rid_l1,
            "l2": rid_l2,
            "has_num": 0,
            "num": 0.0,
            "unit": "",
            "qual_grade": "Indicativo 1908",
            "ref_year": "1908",
            "rel": QUALITY_INDICATIVE,
            "src_idx": src_hist,
            "notes_es": rnote,
        })

    # ------------------------------------------------------------------
    # Países / territorios de contexto no jugables (África sahariana y sudanesa,
    # Fezán, Hiyaz meridional, Arabia, Persia y Asia Central/oriental) para
    # no falsificar fronteras marítimas ni abrir océanos ficticios.
    # ------------------------------------------------------------------
    def sh_clip_ring(pts, minx, maxx, miny, maxy):
        def clip_edge(poly, inside_fn, intersect_fn):
            if not poly:
                return []
            out = []
            s = poly[-1]
            for e in poly:
                if inside_fn(e):
                    if not inside_fn(s):
                        out.append(intersect_fn(s, e))
                    out.append(e)
                elif inside_fn(s):
                    out.append(intersect_fn(s, e))
                s = e
            return out
        def lerp_x(a, b, xv):
            dx = b[0] - a[0]
            t = 0.0 if abs(dx) < 1e-12 else (xv - a[0]) / dx
            return (xv, a[1] + t * (b[1] - a[1]))
        def lerp_y(a, b, yv):
            dy = b[1] - a[1]
            t = 0.0 if abs(dy) < 1e-12 else (yv - a[1]) / dy
            return (a[0] + t * (b[0] - a[0]), yv)
        ring = pts[:-1] if len(pts) > 1 and pts[0] == pts[-1] else list(pts)
        ring = clip_edge(ring, lambda pt: pt[0] >= minx, lambda a, b: lerp_x(a, b, minx))
        ring = clip_edge(ring, lambda pt: pt[0] <= maxx, lambda a, b: lerp_x(a, b, maxx))
        ring = clip_edge(ring, lambda pt: pt[1] >= miny, lambda a, b: lerp_y(a, b, miny))
        ring = clip_edge(ring, lambda pt: pt[1] <= maxy, lambda a, b: lerp_y(a, b, maxy))
        if len(ring) < 3:
            return []
        ring = [(round(x, 5), round(y, 5)) for x, y in ring]
        ring.append(ring[0])
        return ring

    def build_ctx_polys(raw_polys, minx, maxx, miny, maxy, tol=0.02):
        out = []
        for poly in raw_polys:
            orings = []
            for ri, r in enumerate(poly):
                cr = sh_clip_ring(r, minx, maxx, miny, maxy)
                if not cr:
                    continue
                sr = simplify_ring(cr, tol)
                if len(sr) >= 4 and abs(ring_area_signed(sr)) >= 0.005:
                    orings.append(sr)
            if orings:
                out.append(orings)
        return out

    ctx_countries = []
    # 1) África sahariana / occidental / ecuatorial (polígono anónimo en world_1900)
    for feat in w1900["features"]:
        props = feat.get("properties") or {}
        if props.get("NAME") is None and feat.get("geometry"):
            raw = geojson_geom_to_polys(feat["geometry"])
            for p0 in raw:
                if p0 and p0[0]:
                    xs = [pt[0] for pt in p0[0]]
                    ys = [pt[1] for pt in p0[0]]
                    if min(xs) < -10.0 and max(xs) > 40.0 and max(ys) > 25.0:
                        sp = build_ctx_polys([p0], -25.0, 60.0, 19.0, 36.0)
                        if sp:
                            ctx_countries.append({"iso3": "AFR", "name_es": "África sahariana y sudanesa (contexto)", "geom": sp})
                        break
    # 2) Sudán Anglo-Egipcio (continuación sur de Egipto más allá de 23.5°N)
    if "Egypt" in f1900:
        eg_polys = geojson_geom_to_polys(f1900["Egypt"]["geometry"])
        sp = build_ctx_polys(eg_polys, 20.0, 42.0, 19.0, 23.8)
        if sp:
            ctx_countries.append({"iso3": "SDN", "name_es": "Sudán Anglo-Egipcio (contexto)", "geom": sp})
    # 3) Fezán meridional y Hiyaz meridional (continuación sur otomana más allá de 23.5°N)
    if len(ott_all_polys) >= 2:
        sp_fez = build_ctx_polys([ott_all_polys[1]], 8.0, 27.0, 19.0, 23.8)
        if sp_fez:
            ctx_countries.append({"iso3": "FEZ", "name_es": "Fezán meridional (contexto)", "geom": sp_fez})
        sp_yem = build_ctx_polys([ott_all_polys[0]], 34.0, 55.0, 19.0, 23.8)
        if sp_yem:
            ctx_countries.append({"iso3": "YEM", "name_es": "Hiyaz meridional y Arabia occ. (contexto)", "geom": sp_yem})
    # 4) Arabia y Golfo Pérsico / Persia / Afganistán / India / Rusia asiática
    ara_raw = []
    for cname in ("Arabia", "Trucial Oman", "Qatar", "Oman"):
        if cname in f1900:
            ara_raw.extend(geojson_geom_to_polys(f1900[cname]["geometry"]))
    if ara_raw:
        sp = build_ctx_polys(ara_raw, 34.0, 65.0, 19.0, 36.0)
        if sp:
            ctx_countries.append({"iso3": "ARA", "name_es": "Arabia y Golfo Pérsico (contexto)", "geom": sp})
    if "Persia" in f1900:
        sp = build_ctx_polys(geojson_geom_to_polys(f1900["Persia"]["geometry"]), 42.0, 65.0, 19.0, 45.0)
        if sp:
            ctx_countries.append({"iso3": "IRN", "name_es": "Persia (contexto)", "geom": sp})
    afg_raw = []
    for cname in ("Afghanistan", "central Asian khanates"):
        if cname in f1900:
            afg_raw.extend(geojson_geom_to_polys(f1900[cname]["geometry"]))
    if afg_raw:
        sp = build_ctx_polys(afg_raw, 50.0, 78.0, 24.0, 42.0)
        if sp:
            ctx_countries.append({"iso3": "AFG", "name_es": "Afganistán y Kanatos (contexto)", "geom": sp})
    ind_raw = []
    for cname in ("British Raj", "India"):
        if cname in f1900:
            ind_raw.extend(geojson_geom_to_polys(f1900[cname]["geometry"]))
    if ind_raw:
        sp = build_ctx_polys(ind_raw, 58.0, 92.0, 19.0, 40.0)
        if sp:
            ctx_countries.append({"iso3": "IND", "name_es": "India británica (contexto)", "geom": sp})
    if "Russian Empire" in f1900:
        sp = build_ctx_polys(geojson_geom_to_polys(f1900["Russian Empire"]["geometry"]), 49.0, 92.0, 35.0, 73.0)
        if sp:
            ctx_countries.append({"iso3": "ASI", "name_es": "Rusia asiática y Estepa (contexto)", "geom": sp})

    # ------------------------------------------------------------------
    # Empaquetado binario IFGEO002
    # ------------------------------------------------------------------
    payload = bytearray()
    # Catálogo (1 entrada de teatro multinacional)
    payload += pack_str("EUR")
    payload += pack_str("Europa, Norte de África, Anatolia y Levante (1908)")
    payload += pack_str("Europa 1908")
    payload += struct.pack("<B", 1)
    payload += pack_str("Escenario histórico único de 1914 iniciado el 1 de enero de 1908.")

    # Fuentes
    for s in sources:
        payload += (
            pack_str(s["id"]) + pack_str(s["name"]) + pack_str(s["institution"]) + pack_str(s["url"])
            + pack_str(s["pub_date"]) + pack_str(s["access_date"]) + pack_str(s["coverage"])
            + pack_str(s["detail_level"]) + pack_str(s["license"]) + pack_str(s["limitations"])
            + pack_str(s["reconstruction_method"]) + pack_str(s["modern_data_used"]) + pack_str(s["confidence_grade"])
        )

    # Periodo único (escenario base 1914 iniciado en 1908-01-01)
    payload += struct.pack("<i", 1914)
    payload += pack_str("HIST_1914_START_1908")
    payload += pack_str("Escenario histórico de 1914 (inicio: 1908)")
    payload += pack_str("1908-01-01")
    payload += pack_str(
        "Escenario histórico de 1914 ajustado para iniciar el 1 de enero de 1908. "
        "Representa Europa, Norte de África, Anatolia y Levante con fronteras nacionales "
        "de principios de 1908 (antes de la anexión austrohúngara de Bosnia, la independencia "
        "búlgara, la guerra italoturca y las guerras balcánicas) y divisiones internas de primer nivel."
    )
    payload += struct.pack("<BB", (1 << DETAIL_COUNTRY) | (1 << DETAIL_ADMIN1), DETAIL_ADMIN1)
    payload += struct.pack("<ffff", BBOX_MIN_LON, BBOX_MIN_LAT, BBOX_MAX_LON, BBOX_MAX_LAT)
    # Campos v2 de época
    payload += struct.pack("<iBBB", 1908, 1, 1, 1)

    # Regiones
    payload += struct.pack("<I", len(regions))
    for r in regions:
        payload += struct.pack("<I", r["id"])
        payload += pack_str(r["official_code"])
        payload += pack_str(r["name"])
        payload += pack_str(r["admin_type"])
        payload += struct.pack("<IBBB", r["parent_id"], r["detail_level"], r["is_approximation"], r["is_coastal"])
        payload += pack_str(r["approx_method_es"])
        payload += struct.pack(
            "<ffffff",
            r["centroid_lon"], r["centroid_lat"],
            r["min_lon"], r["min_lat"], r["max_lon"], r["max_lat"],
        )
        # Metadatos v2
        payload += struct.pack("<BBBH", r["quality_category"], r["political_status"], r["is_auxiliary"], r["source_idx"])
        payload += pack_str(r["suzerain_name"])
        payload += pack_str(r["provenance_note_es"])
        for st in r["stats"]:
            payload += pack_stat(st)
        payload += struct.pack("<H", len(r["neighbors"]))
        for nid in r["neighbors"]:
            payload += struct.pack("<I", nid)
        payload += pack_polyset(r["original_geom"])
        payload += pack_polyset(r["simplified_geom"])

    # Ciudades
    payload += struct.pack("<I", len(cities))
    for c in cities:
        payload += pack_str(c["name"]) + pack_str(c["admin1_name"])
        payload += struct.pack("<ffBBII", c["lon"], c["lat"], c["is_nat_cap"], c["is_reg_cap"], c["region_id_l1"], c["region_id_l2"])
        payload += pack_stat(c["population"])

    # Ríos
    payload += struct.pack("<I", len(rivers))
    for rv in rivers:
        payload += pack_str(rv["name"]) + struct.pack("<BHH", rv["importance"], rv["source_idx"], len(rv["lines"]))
        for ln in rv["lines"]:
            payload += struct.pack("<I", len(ln))
            for lon, lat in ln:
                payload += struct.pack("<ii", int(round(lon * 100000.0)), int(round(lat * 100000.0)))

    # Recursos
    payload += struct.pack("<I", len(resources))
    for rf in resources:
        payload += struct.pack("<I", rf["id"]) + pack_str(rf["name"])
        payload += struct.pack("<BBffIIB", rf["cat"], rf["nature"], rf["lon"], rf["lat"], rf["l1"], rf["l2"], rf["has_num"])
        payload += struct.pack("<d", rf["num"]) + pack_str(rf["unit"]) + pack_str(rf["qual_grade"]) + pack_str(rf["ref_year"])
        payload += struct.pack("<BH", rf["rel"], rf["src_idx"]) + pack_str(rf["notes_es"])

    # Países de contexto
    payload += struct.pack("<I", len(ctx_countries))
    for cp in ctx_countries:
        payload += pack_str(cp["iso3"]) + pack_str(cp["name_es"]) + pack_polyset(cp["geom"])

    crc = zlib.crc32(payload) & 0xFFFFFFFF
    header = b"IFGEO002" + struct.pack("<7I", 2, 1, len(sources), 1, 1, crc, 0)
    os.makedirs(os.path.dirname(OUT_BIN), exist_ok=True)
    with open(OUT_BIN, "wb") as f:
        f.write(header)
        f.write(payload)

    # ------------------------------------------------------------------
    # Resumen cuantitativo + Documentación en español
    # ------------------------------------------------------------------
    l1_counts = defaultdict(int)
    l2_counts = defaultdict(int)
    aux_l2 = 0
    hist_l2 = 0
    for r in regions:
        if r["detail_level"] == DETAIL_COUNTRY:
            l1_counts[r["quality_category"]] += 1
        else:
            l2_counts[r["quality_category"]] += 1
            if r["is_auxiliary"]:
                aux_l2 += 1
            else:
                hist_l2 += 1

    fsize = os.path.getsize(OUT_BIN)
    print(f"\n=== RESUMEN PAQUETE {OUT_BIN} ===")
    print(f"  Tamaño binario: {fsize / (1024 * 1024):.2f} MB ({fsize} bytes) | CRC32: 0x{crc:08X}")
    print(f"  Entidades Nivel 1 (países/imperios/territorios): {len(l1_regions)}")
    for q in range(5):
        print(f"    - {BQ_NAMES_ES[q]}: {l1_counts[q]}")
    print(f"  Divisiones Nivel 2 (primer nivel interno): {len(l2_regions)} (históricas: {hist_l2}, auxiliares: {aux_l2})")
    for q in range(5):
        print(f"    - {BQ_NAMES_ES[q]}: {l2_counts[q]}")
    print(f"  Ciudades: {len(cities)} | Ríos: {len(rivers)} | Recursos: {len(resources)} | Contexto: {len(ctx_countries)}")

    # Generar documentación Markdown en español
    os.makedirs(os.path.dirname(OUT_DOC), exist_ok=True)
    lines = [
        "# Fuentes históricas, reconstrucción y clasificación de calidad (Escenario 1908)",
        "",
        "Este documento describe la procedencia, los métodos de reconstrucción y las limitaciones del paquete geográfico **`data/europa_1908.ifgeo`** (formato binario `IFGEO002`, CRC32 `0x{:08X}`, {:.2f} MB).".format(crc, fsize / (1024 * 1024)),
        "",
        "## 1. Fecha inicial y ámbito geográfico",
        "",
        "- **Escenario base:** Escenario histórico de 1914 (`code = HIST_1914_START_1908`).",
        "- **Fecha inicial de la simulación:** `1908-01-01 00:00:00`.",
        "- **Ámbito geográfico:** Europa, Norte de África, Anatolia y Levante (`lon: -11.5° a 48.5°`, `lat: 25.0° a 68.0°`).",
        "- **Niveles representados:** Exclusivamente Nivel 1 (entidades políticas/territoriales de 1908) y Nivel 2 (primer nivel administrativo interno o regiones auxiliares equivalentes).",
        "",
        "## 2. Resumen cuantitativo",
        "",
        "| Categoría de calidad | Nivel 1 (entidades/fronteras) | Nivel 2 (divisiones internas) | Total |",
        "|---|---:|---:|---:|",
    ]
    for q in range(5):
        lines.append(f"| {BQ_NAMES_ES[q]} | {l1_counts[q]} | {l2_counts[q]} | {l1_counts[q] + l2_counts[q]} |")
    lines.extend([
        f"| **Total** | **{len(l1_regions)}** | **{len(l2_regions)}** | **{len(regions)}** |",
        "",
        f"- **Provincias Nivel 2 históricas (no auxiliares):** {hist_l2}",
        f"- **Provincias Nivel 2 auxiliares (base moderna recortada a 1908):** {aux_l2}",
        f"- **Ciudades / capitales:** {len(cities)}",
        f"- **Ríos principales:** {len(rivers)}",
        f"- **Marcadores de recursos estratégicos indicativos:** {len(resources)}",
        "",
        "## 3. Fuentes utilizadas",
        "",
    ])
    for s in sources:
        lines.extend([
            f"### {s['id']} — {s['name']}",
            f"- **Institución / autor:** {s['institution']}",
            f"- **URL:** {s['url']}",
            f"- **Fecha / versión:** {s['pub_date']} (acceso: {s['access_date']})",
            f"- **Licencia:** {s['license']}",
            f"- **Cobertura:** {s['coverage']}",
            f"- **Método:** {s['reconstruction_method']}",
            f"- **Datos modernos empleados:** {s['modern_data_used']}",
            f"- **Nivel de confianza:** {s['confidence_grade']}",
            f"- **Limitaciones:** {s['limitations']}",
            "",
        ])

    lines.extend([
        "## 4. Entidades de Nivel 1 incluidas (1 de enero de 1908)",
        "",
        "| ID | Entidad | Estatus político | Soberanía / suzeranía | Calidad | Nota |",
        "|---:|---|---|---|---|---|",
    ])
    for r in l1_regions:
        suz = r["suzerain_name"] or "Independiente"
        lines.append(f"| {r['id']} | {r['name']} | {r['admin_type']} | {suz} | {BQ_NAMES_ES[r['quality_category']]} | {r['provenance_note_es']} |")

    lines.extend([
        "",
        "## 5. División interna de Nivel 2: históricas vs auxiliares",
        "",
        "- **Histórica verificada (OHM 1908-01-01):** Estados y provincias prusianas del Imperio alemán, tierras de la Corona/Hungría/Croacia-Eslavonia del Imperio austrohúngaro, Táurida, Chernígov, Kosovo, Archipélago Egeo, Inglaterra y Gales, y Escocia.",
        "- **Histórica reconstruida:** Entidades de bloque único (Luxemburgo, Montenegro, Chipre, Creta, Malta).",
        "- **Auxiliar adaptada / Auxiliar aproximada / Pendiente de verificar:** Resto de territorios construidos mediante agrupación de **Natural Earth 1:10m Admin-1** estrictamente recortada contra la máscara nacional de 1908 dentro del motor (`engine/geo/geo_projector.cpp`) con inundación BFS del mismo país. **Estas fronteras internas NO son divisiones históricas exactas de 1908** y están marcadas explícitamente en el inspector del juego.",
        "",
        "## 6. Limitaciones conocidas",
        "",
        "- La cartografía de síntesis (`historical-basemaps` y `OpenHistoricalMap`) tiene resolución media y posibles simplificaciones costeras o fronterizas respecto a atlas oficiales impresos de 1908.",
        "- Las regiones auxiliares de Francia, España, Italia, Rusia (fuera de Táurida/Chernígov), Imperio otomano (fuera de Kosovo/Egeo), Norte de África y Balcanes deben considerarse provisionales hasta disponer de vectorización histórica directa.",
        "- Las cifras de población, PIB y recursos agregados son estimaciones indicativas destinadas a la simulación económica y no censos oficiales de 1908.",
        "",
    ])

    with open(OUT_DOC, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))
    print(f"Documentación generada: {OUT_DOC}")


if __name__ == "__main__":
    main()
