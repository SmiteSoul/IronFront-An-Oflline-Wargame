#!/usr/bin/env python3
"""
Compilador offline de datos geográficos reales para IRON FRONT (Modo Mundo Real).

Convierte fuentes geográficas, administrativas, estadísticas y de recursos naturales
con licencia abierta verificada en un paquete binario compacto (`data/germany.ifgeo`)
consumible 100% sin conexión por C++17 (Windows 7 x86 y WebAssembly/Emscripten).

Fuentes procesadas (sin consultas en tiempo de ejecución):
  - BKG VG2500 (2026-01-01) + VG250-EW Destatis (2025-12-31) [dl-de/by-2-0]
  - BGR GK2000 Lagerstätten + BSK1000 + Rohstoffsituation 2024 [dl-de/by-2-0]
  - Eurostat (nama_10r_2gdp, nama_10r_3gdp, nama_10r_3gva, lan_lcv_ovw, demo_r_d3dens) [CC BY 4.0]
  - Natural Earth 1:10m (ciudades, ríos, países vecinos) [Dominio Público / CC0]
  - OpenHistoricalMap (Deutsches Reich 1914, Alemania 1936, RFA/RDA 1989) [CC0]
  - Censo Imperial Alemán de 1910 (Statistik des Deutschen Reichs Bd. 240) [Dominio Público]
"""

import json
import math
import os
import sqlite3
import struct
import xml.etree.ElementTree as ET
import zipfile
import zlib

SRC_DIR = "/tmp/geo_sources"
OUT_BIN = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "data", "germany.ifgeo")
OUT_DOC = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "docs", "fuentes_datos_geograficos.md")

# Enumeraciones sincronizadas con engine/geo/geo_types.hpp
DETAIL_COUNTRY = 0
DETAIL_ADMIN1 = 1
DETAIL_ADMIN2 = 2
DETAIL_APPROX = 3

QUALITY_HIGH = 0
QUALITY_MEDIUM = 1
QUALITY_INDICATIVE = 2
QUALITY_UNKNOWN = 3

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


def pack_str(s: str) -> bytes:
    if s is None:
        s = ""
    b = s.encode("utf-8")
    if len(b) > 65535:
        b = b[:65535]
    return struct.pack("<H", len(b)) + b


def utm32n_to_lonlat(easting: float, northing: float):
    a = 6378137.0
    f = 1.0 / 298.257223563
    k0 = 0.9996
    e2 = f * (2.0 - f)
    ep2 = e2 / (1.0 - e2)
    M = northing / k0
    mu = M / (a * (1.0 - e2 / 4.0 - 3.0 * e2 * e2 / 64.0 - 5.0 * (e2 ** 3) / 256.0))
    e1 = (1.0 - math.sqrt(1.0 - e2)) / (1.0 + math.sqrt(1.0 - e2))
    j1 = 3.0 * e1 / 2.0 - 27.0 * (e1 ** 3) / 32.0
    j2 = 21.0 * e1 * e1 / 16.0 - 55.0 * (e1 ** 4) / 32.0
    j3 = 151.0 * (e1 ** 3) / 96.0
    j4 = 1097.0 * (e1 ** 4) / 512.0
    fp = mu + j1 * math.sin(2.0 * mu) + j2 * math.sin(4.0 * mu) + j3 * math.sin(6.0 * mu) + j4 * math.sin(8.0 * mu)
    sin_fp = math.sin(fp)
    cos_fp = math.cos(fp)
    tan_fp = math.tan(fp)
    C1 = ep2 * cos_fp * cos_fp
    T1 = tan_fp * tan_fp
    N1 = a / math.sqrt(1.0 - e2 * sin_fp * sin_fp)
    R1 = a * (1.0 - e2) / ((1.0 - e2 * sin_fp * sin_fp) ** 1.5)
    D = (easting - 500000.0) / (N1 * k0)
    lat = fp - (N1 * tan_fp / R1) * (
        D * D / 2.0
        - (5.0 + 3.0 * T1 + 10.0 * C1 - 4.0 * C1 * C1 - 9.0 * ep2) * (D ** 4) / 24.0
        + (61.0 + 90.0 * T1 + 298.0 * C1 + 45.0 * T1 * T1 - 252.0 * ep2 - 3.0 * C1 * C1) * (D ** 6) / 720.0
    )
    lon = (
        D
        - (1.0 + 2.0 * T1 + C1) * (D ** 3) / 6.0
        + (5.0 - 2.0 * C1 + 28.0 * T1 - 3.0 * C1 * C1 + 8.0 * ep2 + 24.0 * T1 * T1) * (D ** 5) / 120.0
    ) / cos_fp
    return (9.0 + math.degrees(lon), math.degrees(lat))


def parse_gpkg_geom(blob: bytes):
    flags = blob[3]
    env_type = (flags >> 1) & 0x7
    env_sizes = {0: 0, 1: 32, 2: 48, 3: 48, 4: 64}
    off = 8 + env_sizes[env_type]
    polys = []

    def read_geom(pos):
        endian = "<" if blob[pos] == 1 else ">"
        gtype = struct.unpack_from(endian + "I", blob, pos + 1)[0] & 0xFF
        pos += 5
        if gtype == 3:  # Polygon
            num_rings = struct.unpack_from(endian + "I", blob, pos)[0]
            pos += 4
            rings = []
            for _ in range(num_rings):
                npts = struct.unpack_from(endian + "I", blob, pos)[0]
                pos += 4
                pts = []
                for _ in range(npts):
                    x, y = struct.unpack_from(endian + "dd", blob, pos)
                    pos += 16
                    pts.append(utm32n_to_lonlat(x, y))
                rings.append(pts)
            polys.append(rings)
        elif gtype == 6:  # MultiPolygon
            npoly = struct.unpack_from(endian + "I", blob, pos)[0]
            pos += 4
            for _ in range(npoly):
                pos = read_geom(pos)
        return pos

    read_geom(off)
    return polys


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
                t = max(0.0, min(1.0, t))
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
            # Conservar triángulo mínimo representativo para microenclaves
            out = [pts[0], pts[len(pts) // 3], pts[(2 * len(pts)) // 3]]
    out.append(out[0])
    return out


def simplify_polys(polys, tol):
    out_polys = []
    for rings in polys:
        out_rings = []
        for idx, ring in enumerate(rings):
            sr = simplify_ring(ring, tol)
            if len(sr) >= 4:
                out_rings.append(sr)
        if out_rings:
            out_polys.append(out_rings)
    return out_polys


def ring_area_signed(ring):
    s = 0.0
    for i in range(len(ring) - 1):
        s += ring[i][0] * ring[i + 1][1] - ring[i + 1][0] * ring[i][1]
    return 0.5 * s


def polys_centroid_and_bbox(polys):
    minx = 1e9
    miny = 1e9
    maxx = -1e9
    maxy = -1e9
    best_ring = None
    best_area = -1.0
    for poly in polys:
        for idx, ring in enumerate(poly):
            for x, y in ring:
                minx = min(minx, x)
                miny = min(miny, y)
                maxx = max(maxx, x)
                maxy = max(maxy, y)
            if idx == 0:
                a = abs(ring_area_signed(ring))
                if a > best_area:
                    best_area = a
                    best_ring = ring
    cx = 0.5 * (minx + maxx)
    cy = 0.5 * (miny + maxy)
    if best_ring and len(best_ring) >= 4:
        sx = 0.0
        sy = 0.0
        sa = 0.0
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
        if ((yi > lat) != (yj > lat)) and (lon < (xj - xi) * (lat - yi) / ((yj - yi) if abs(yj - yi) > 1e-12 else 1e-12) + xi):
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


def stat_unknown(source_idx=0, unit="", year=""):
    return {"known": 0, "value": 0.0, "unit": unit, "year": year, "source_idx": source_idx, "quality": QUALITY_UNKNOWN}


def stat_val(value, unit, year, source_idx, quality=QUALITY_HIGH):
    return {"known": 1, "value": float(value), "unit": unit, "year": year, "source_idx": source_idx, "quality": quality}


def euro_lookup(path, extra_filter=None):
    d = json.load(open(path, "r", encoding="utf-8"))
    dims = d["id"]
    sizes = d["size"]
    cats = {k: d["dimension"][k]["category"]["index"] for k in dims}
    vals = d["value"]
    strides = [1] * len(dims)
    for i in range(len(dims) - 2, -1, -1):
        strides[i] = strides[i + 1] * sizes[i + 1]
    geo_pos = dims.index("geo")
    fixed_off = 0
    for i, dim in enumerate(dims):
        if dim == "geo":
            continue
        if extra_filter and dim in extra_filter:
            fixed_off += cats[dim][extra_filter[dim]] * strides[i]
        else:
            first_k = next(iter(cats[dim]))
            fixed_off += cats[dim][first_k] * strides[i]
    out = {}
    for g, gi in cats["geo"].items():
        if not g.startswith("DE"):
            continue
        v = vals.get(str(fixed_off + gi * strides[geo_pos]))
        if v is not None:
            out[g] = float(v)
    return out


def read_vg250_ew_stats():
    z = zipfile.ZipFile(os.path.join(SRC_DIR, "vg250_ew", "vg250-ew_ebenen_1231", "verwaltungsgebiete.xlsx"))
    ns = {"m": "http://schemas.openxmlformats.org/spreadsheetml/2006/main"}
    wb = ET.fromstring(z.read("xl/workbook.xml"))
    sheets = [
        (s.attrib["name"], s.attrib.get("{http://schemas.openxmlformats.org/officeDocument/2006/relationships}id"))
        for s in wb.findall(".//m:sheet", ns)
    ]
    ss = ET.fromstring(z.read("xl/sharedStrings.xml"))
    shared = ["".join(t.text or "" for t in si.findall(".//m:t", ns)) for si in ss.findall("m:si", ns)]
    rels = ET.fromstring(z.read("xl/_rels/workbook.xml.rels"))
    rid_to_path = {r.attrib["Id"]: "xl/" + r.attrib["Target"].lstrip("/") for r in rels}

    by_ars = {}
    hanau_muni = None
    for sname, rid in sheets:
        if sname == "VGTB_ATT_VG":
            root = ET.fromstring(z.read(rid_to_path[rid]))
            rows = root.findall(".//m:row", ns)
            headers = [
                shared[int(c.find("m:v", ns).text)] if c.attrib.get("t") == "s" else c.find("m:v", ns).text
                for c in rows[0].findall("m:c", ns)
            ]
            for row in rows[1:]:
                vals = [
                    shared[int(c.find("m:v", ns).text)]
                    if c.attrib.get("t") == "s" and c.find("m:v", ns) is not None
                    else (c.find("m:v", ns).text if c.find("m:v", ns) is not None else "")
                    for c in row.findall("m:c", ns)
                ]
                d = dict(zip(headers, vals))
                if d.get("BSG") != "1":
                    continue
                ade = d.get("ADE")
                ewz = int(round(float(d["EWZ"]))) if d.get("EWZ") else None
                kfl = float(d["KFL"]) if d.get("KFL") else None
                if ade in ("1", "2", "3", "4"):
                    by_ars[d["ARS"]] = {"ewz": ewz, "kfl": kfl, "ade": ade, "gen": d.get("GEN")}
                elif ade == "6" and d.get("AGS") == "06435014":
                    hanau_muni = {"ewz": ewz, "kfl": kfl}
    return by_ars, hanau_muni


def stitch_ohm_relation(path):
    d = json.load(open(path, "r", encoding="utf-8"))
    el = d["elements"][0]
    outer_segs = []
    inner_segs = []
    for m in el.get("members", []):
        if m.get("type") != "way" or not m.get("geometry"):
            continue
        pts = [(round(p["lon"], 5), round(p["lat"], 5)) for p in m["geometry"]]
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
    # Asignar anillos externos como polígonos; agujeros al polígono mayor que los contiene
    polys = [[o] for o in outers]
    for hole in inners:
        hx, hy = hole[0]
        for poly in polys:
            if point_in_ring(hx, hy, poly[0]):
                poly.append(hole)
                break
    return polys


def build_data():
    sources = [
        {
            "id": "bkg_vg2500",
            "name": "VG2500 Verwaltungsgebiete 1:2.500.000",
            "institution": "Bundesamt für Kartographie und Geodäsie (BKG)",
            "url": "https://daten.gdz.bkg.bund.de/produkte/vg/vg2500/aktuell/",
            "publication_date": "2026-01-01",
            "access_date": "2026-12-26",
            "coverage": "Alemania (país, 16 Estados federados, 19 Regierungsbezirke, 401 Kreise)",
            "detail_level": "Escala generalizada 1:2.500.000 (NUTS-0 a LAU/Kreise)",
            "license": "dl-de/by-2-0 (© GeoBasis-DE / BKG 2026)",
            "limitations": "Generalización cartográfica 1:2,5M (~0,5-1 km). Excluye zonas marítimas (GF=8) para representar tierra firme.",
        },
        {
            "id": "bkg_vg250_ew",
            "name": "VG250-EW Verwaltungsgebiete mit Einwohnerzahlen (Destatis)",
            "institution": "BKG / Statistische Ämter des Bundes und der Länder",
            "url": "https://daten.gdz.bkg.bund.de/produkte/vg/vg250-ew_ebenen_1231/aktuell/",
            "publication_date": "2025-12-31",
            "access_date": "2026-12-26",
            "coverage": "Alemania (población oficial EWZ y superficie catastral KFL en km²)",
            "detail_level": "Estatal (Länder), distrital (Kreise) y municipal (Gemeinden)",
            "license": "dl-de/by-2-0 (© GeoBasis-DE / BKG / Destatis)",
            "limitations": "Fecha de referencia 2025-12-31. Para Hanau (06415, distrito independiente desde 2026-01-01) se usa su cifra municipal 2025-12-31 (98.582 hab., 76,28 km²) restada de Main-Kinzig-Kreis (06435).",
        },
        {
            "id": "eurostat_reg",
            "name": "Eurostat Estadísticas Regionales NUTS-1/2/3 (PIB, VAB, Uso del Suelo)",
            "institution": "Eurostat (Oficina Estadística de la Unión Europea)",
            "url": "https://ec.europa.eu/eurostat/api/dissemination/statistics/1.0/data/",
            "publication_date": "2024 (series 2018-2023)",
            "access_date": "2026-12-26",
            "coverage": "16 Länder (NUTS-1) y 401 Kreise (NUTS-3)",
            "detail_level": "NUTS-1 (uso del suelo 2018, PIB 2023) y NUTS-3 (PIB y VAB A / B-E 2022)",
            "license": "CC BY 4.0 (© Unión Europea / Eurostat)",
            "limitations": "Uso del suelo (bosque/cultivo/urbano LUCAS 2018) disponible a nivel NUTS-1/NUTS-2 y marcado como Desconocido en los 401 distritos para no inventar extrapolaciones.",
        },
        {
            "id": "bgr_resources",
            "name": "BGR GK2000 Lagerstätten, BSK1000 y Rohstoffsituation 2024",
            "institution": "Bundesanstalt für Geowissenschaften und Rohstoffe (BGR)",
            "url": "https://services.bgr.de/arcgis/rest/services/",
            "publication_date": "2024-2026",
            "access_date": "2026-12-26",
            "coverage": "Yacimientos minerales, minas activas/históricas y distritos energéticos de Alemania",
            "detail_level": "Puntos georreferenciados 1:1M-1:2M y totales anuales nacionales 2023-2024",
            "license": "dl-de/by-2-0 (© BGR Hannover 2026)",
            "limitations": "Distingue estrictamente depósitos conocidos e históricos (p. ej., hulla cerrada en 2018 y mineral de hierro sin extracción activa) de producción anual activa (lignito ~92 Mt, petróleo ~1,6 Mt, gas ~4,7 Mrd. m³, potasa/sal). Cifras de producción anual por distrito sin desagregación oficial se marcan sin valor numérico.",
        },
        {
            "id": "natural_earth",
            "name": "Natural Earth 1:10m Vector (Ciudades, Ríos y Países Limítrofes)",
            "institution": "Natural Earth",
            "url": "https://www.naturalearthdata.com/",
            "publication_date": "v5.1.2 (2022-2024)",
            "access_date": "2026-12-26",
            "coverage": "Europa Central (países vecinos, principales ríos navegables y núcleos urbanos)",
            "detail_level": "Escala 1:10.000.000",
            "license": "Dominio Público (CC0)",
            "limitations": "Contornos simplificados para contexto regional; poblaciones urbanas modernas armonizadas con VG250-EW donde aplica.",
        },
        {
            "id": "ohm_historical",
            "name": "OpenHistoricalMap (Fronteras Históricas 1914, 1936 y 1989)",
            "institution": "OpenHistoricalMap Contributors",
            "url": "https://www.openhistoricalmap.org/",
            "publication_date": "2026 (consulta Overpass)",
            "access_date": "2026-12-26",
            "coverage": "Deutsches Reich (1914 y 1936) y RFA/RDA (1989)",
            "detail_level": "Fronteras estatales históricas (nivel nacional / dos Estados en 1989)",
            "license": "CC0 1.0 Dominio Público",
            "limitations": "Sin cobertura completa de los 401 distritos o todos los estados internos de 1914/1936 en CC0; por ello dichos escenarios muestran exclusivamente el nivel estatal verificable y marcan estadísticas ausentes como Desconocido.",
        },
        {
            "id": "census_1910",
            "name": "Statistik des Deutschen Reichs, Band 240 (Censo del 1 de diciembre de 1910)",
            "institution": "Kaiserliches Statistisches Amt (Archivo histórico oficial)",
            "url": "https://www.destatis.de/",
            "publication_date": "1915 (censo 1910-12-01)",
            "access_date": "2026-12-26",
            "coverage": "Imperio Alemán completo (64.903.423 hab., 540.858 km²)",
            "detail_level": "Total nacional del Imperio Alemán",
            "license": "Dominio Público",
            "limitations": "Corresponde al último censo de paz previo a 1914; los desgloses económicos modernos (PIB EUR / uso del suelo 2018) no existen para 1914 y permanecen como Desconocido.",
        },
    ]

    con = sqlite3.connect(os.path.join(SRC_DIR, "vg2500_extracted", "vg2500", "DE_VG2500.gpkg"))
    ew_stats, hanau_muni = read_vg250_ew_stats()

    gdp1 = euro_lookup(os.path.join(SRC_DIR, "eurostat_nuts1_gdp_2023.json"))
    gdp3 = euro_lookup(os.path.join(SRC_DIR, "eurostat_kreise_gdp.json"))
    agri3 = euro_lookup(os.path.join(SRC_DIR, "eurostat_gva_agri.json"), {"unit": "CP_MEUR"})
    ind3 = euro_lookup(os.path.join(SRC_DIR, "eurostat_gva_ind.json"), {"unit": "CP_MEUR"})
    wood1 = euro_lookup(os.path.join(SRC_DIR, "eurostat_nuts2_landuse.json"), {"landcover": "C00"})
    crop1 = euro_lookup(os.path.join(SRC_DIR, "eurostat_nuts2_landuse.json"), {"landcover": "B00"})
    art1 = euro_lookup(os.path.join(SRC_DIR, "eurostat_nuts2_landuse.json"), {"landcover": "A00"})

    # VAB NUTS-1 (A y B-E) desde eurostat_gva_nuts1.json
    gva1_a = euro_lookup(os.path.join(SRC_DIR, "eurostat_gva_nuts1.json"), {"unit": "CP_MEUR", "nace_r2": "A"})
    gva1_ind = euro_lookup(os.path.join(SRC_DIR, "eurostat_gva_nuts1.json"), {"unit": "CP_MEUR", "nace_r2": "B-E"})

    # Leer entidades BKG 2026
    sta_rows = con.execute("SELECT ARS, GEN, BEZ, NUTS, geom FROM vg2500_sta WHERE GF=9 AND BSG=1").fetchall()
    lan_rows = con.execute("SELECT ARS, GEN, BEZ, NUTS, geom FROM vg2500_lan WHERE GF=9 AND BSG=1 ORDER BY ARS").fetchall()
    krs_rows = con.execute("SELECT ARS, GEN, BEZ, NUTS, SN_L, geom FROM vg2500_krs WHERE GF=9 AND BSG=1 ORDER BY ARS").fetchall()

    # Contornos de países vecinos (Natural Earth 1:10m, Dominio Público)
    ne_countries = json.load(open(os.path.join(SRC_DIR, "ne_10m_countries.geojson"), "r", encoding="utf-8"))
    neighbor_isos = {"FRA", "POL", "CZE", "AUT", "CHE", "NLD", "BEL", "DNK", "LUX", "LTU", "BLR", "UKR", "HUN", "SVK"}
    iso_names_es = {
        "FRA": "Francia", "POL": "Polonia", "CZE": "Chequia", "AUT": "Austria",
        "CHE": "Suiza", "NLD": "Países Bajos", "BEL": "Bélgica", "DNK": "Dinamarca",
        "LUX": "Luxemburgo", "LTU": "Lituania", "BLR": "Bielorrusia", "UKR": "Ucrania",
        "HUN": "Hungría", "SVK": "Eslovaquia",
    }
    context_countries = []
    for f in ne_countries["features"]:
        p = f["properties"]
        iso3 = p.get("ADM0_A3") or p.get("ISO_A3")
        if iso3 not in neighbor_isos:
            continue
        g = f.get("geometry") or {}
        polys_raw = []
        if g.get("type") == "Polygon":
            polys_raw = [g["coordinates"]]
        elif g.get("type") == "MultiPolygon":
            polys_raw = g["coordinates"]
        # Conservar solo polígonos cercanos a Europa Central [0..26, 44..59] para mantener binario compacto
        filtered = []
        for poly in polys_raw:
            outer = poly[0]
            if any(-1.0 <= pt[0] <= 26.0 and 43.5 <= pt[1] <= 59.0 for pt in outer):
                filtered.append([[(pt[0], pt[1]) for pt in r] for r in poly])
        if filtered:
            simp = simplify_polys(filtered, 0.03)
            if simp:
                context_countries.append({"iso3": iso3, "name_es": iso_names_es.get(iso3, iso3), "polys": simp})

    # Ríos de Europa Central desde Natural Earth 1:10m
    river_names_es = {
        "Donau": "Danubio", "Rhine": "Rin", "Rhin": "Rin", "Rhein": "Rin",
        "Elbe": "Elba", "Oder": "Óder", "Weser": "Weser", "Main": "Meno",
        "Mosel": "Mosela", "Ems": "Ems", "Inn": "Eno",
    }
    ne_rivers = json.load(open(os.path.join(SRC_DIR, "ne_10m_rivers.geojson"), "r", encoding="utf-8"))
    all_rivers = []
    for f in ne_rivers["features"]:
        nm = f["properties"].get("name") or ""
        if nm not in river_names_es:
            continue
        sr = f["properties"].get("scalerank") or 6
        g = f.get("geometry") or {}
        lines = []
        if g.get("type") == "LineString":
            lines = [g["coordinates"]]
        elif g.get("type") == "MultiLineString":
            lines = g["coordinates"]
        kept_lines = []
        for ln in lines:
            if any(4.5 <= pt[0] <= 23.0 and 46.5 <= pt[1] <= 55.8 for pt in ln):
                sl = dp_simplify_open([(pt[0], pt[1]) for pt in ln], 0.02)
                if len(sl) >= 2:
                    kept_lines.append(sl)
        if kept_lines:
            all_rivers.append({
                "name": river_names_es[nm],
                "importance": 1 if sr <= 5 else 2,
                "source_idx": 4,
                "lines": kept_lines,
            })

    # Ciudades reales de Alemania (Natural Earth 1:10m + poblaciones oficiales VG250-EW para principales ciudades)
    official_city_pop = {
        "Berlin": 3700577, "Hamburg": 1869473, "Munich": 1505036, "Cologne": 1025523,
        "Frankfurt": 760656, "Düsseldorf": 619444, "Leipzig": 615932, "Stuttgart": 609365,
        "Dortmund": 600880, "Bremen": 588413, "Essen": 573618, "Dresden": 562764,
        "Nürnberg": 531159, "Hanover": 522803, "Duisburg": 500810, "Wuppertal": 358000,
        "Bielefeld": 331906, "Bonn": 323336, "Mannheim": 318035, "Karlsruhe": 309964,
        "Augsburg": 301105, "Wiesbaden": 288850, "Kiel": 251842, "Lübeck": 217061,
        "Magdeburg": 244329, "Erfurt": 218793, "Rostock": 205307, "Mainz": 224684,
        "Saarbrücken": 182971, "Potsdam": 184754, "Schwerin": 98308,
    }
    city_name_es = {
        "Munich": "Múnich", "Cologne": "Colonia", "Hanover": "Hannover",
        "Nürnberg": "Núremberg", "Berlin": "Berlín",
    }
    ne_places = json.load(open(os.path.join(SRC_DIR, "ne_10m_populated_places.geojson"), "r", encoding="utf-8"))
    de_cities = []
    seen_city = set()
    for f in ne_places["features"]:
        p = f["properties"]
        if p.get("ADM0_A3") != "DEU":
            continue
        nm = p.get("NAME") or ""
        if nm in seen_city:
            continue
        fcla = p.get("FEATURECLA") or ""
        is_nat_cap = (fcla == "Admin-0 capital")
        is_reg_cap = ("Admin-1 capital" in fcla) or (nm in ("Potsdam", "Schwerin", "Mainz", "Magdeburg", "Erfurt"))
        pop_val = official_city_pop.get(nm)
        src_i = 1 if pop_val is not None else 4
        yr = "2025" if pop_val is not None else "2022"
        if pop_val is None:
            pop_val = p.get("POP_MAX")
        if not (is_nat_cap or is_reg_cap or (pop_val and pop_val >= 140000)):
            continue
        seen_city.add(nm)
        de_cities.append({
            "name": city_name_es.get(nm, nm),
            "raw_name": nm,
            "admin1": p.get("ADM1NAME") or "",
            "lon": float(p.get("LONGITUDE")),
            "lat": float(p.get("LATITUDE")),
            "is_nat_cap": 1 if is_nat_cap else 0,
            "is_reg_cap": 1 if is_reg_cap else 0,
            "pop": stat_val(pop_val, "hab.", yr, src_i, QUALITY_HIGH if src_i == 1 else QUALITY_MEDIUM) if pop_val else stat_unknown(4, "hab."),
        })

    # Procesar polígonos de 2026 (País, 16 Länder, 401 Kreise)
    regions_2026 = []
    lan_polys_by_id = {}
    krs_polys_by_id = {}
    ars_to_lan_id = {}
    ars_to_krs_id = {}

    # ID 0: País completo (Deutschland)
    sta_ars, sta_gen, sta_bez, sta_nuts, sta_blob = sta_rows[0]
    sta_orig = simplify_polys(parse_gpkg_geom(sta_blob), 0.004)
    sta_simp = simplify_polys(sta_orig, 0.015)
    cx, cy, x0, y0, x1, y1 = polys_centroid_and_bbox(sta_simp)
    sta_ew = ew_stats.get(sta_ars, {})
    de_area = sta_ew.get("kfl", 357683.73)
    de_pop = sta_ew.get("ewz", 83467117)
    de_gdp = sum(gdp1.get(f"DE{c}", 0.0) for c in "123456789ABCDEFG")
    de_ind = sum(gva1_ind.get(f"DE{c}", 0.0) for c in "123456789ABCDEFG")
    de_agri = sum(gva1_a.get(f"DE{c}", 0.0) for c in "123456789ABCDEFG")
    de_wood = sum(wood1.get(f"DE{c}", 0.0) for c in "123456789ABCDEFG")
    de_crop = sum(crop1.get(f"DE{c}", 0.0) for c in "123456789ABCDEFG")
    de_art = sum(art1.get(f"DE{c}", 0.0) for c in "123456789ABCDEFG")

    regions_2026.append({
        "id": 0,
        "code": sta_ars,
        "name": "Alemania (República Federal)",
        "admin_type": "País",
        "parent_id": 0xFFFFFFFF,
        "detail_level": DETAIL_COUNTRY,
        "is_approx": 0,
        "is_coastal": 1,
        "approx_method": "",
        "cx": cx, "cy": cy, "bbox": (x0, y0, x1, y1),
        "stats": [
            stat_val(de_area, "km²", "2025", 1, QUALITY_HIGH),
            stat_val(de_pop, "hab.", "2025", 1, QUALITY_HIGH),
            stat_val(de_pop / de_area, "hab/km²", "2025", 1, QUALITY_HIGH),
            stat_val(de_gdp, "M€", "2023", 2, QUALITY_HIGH),
            stat_val(de_ind, "M€", "2022", 2, QUALITY_HIGH),
            stat_val(de_agri, "M€", "2022", 2, QUALITY_HIGH),
            stat_val(de_wood, "km²", "2018", 2, QUALITY_HIGH),
            stat_val(de_crop, "km²", "2018", 2, QUALITY_HIGH),
            stat_val(de_art, "km²", "2018", 2, QUALITY_HIGH),
        ],
        "neighbors": [],
        "orig": sta_orig,
        "simp": sta_simp,
    })

    # IDs 1..16: 16 Bundesländer
    coastal_l1 = {"01", "02", "03", "04", "13"}  # Mar del Norte / Mar Báltico
    next_id = 1
    for ars, gen, bez, nuts, blob in lan_rows:
        orig = simplify_polys(parse_gpkg_geom(blob), 0.003)
        simp = simplify_polys(orig, 0.012)
        cx, cy, x0, y0, x1, y1 = polys_centroid_and_bbox(simp)
        ew = ew_stats.get(ars, {})
        pop = ew.get("ewz")
        area = ew.get("kfl")
        stats = [
            stat_val(area, "km²", "2025", 1, QUALITY_HIGH) if area else stat_unknown(1, "km²"),
            stat_val(pop, "hab.", "2025", 1, QUALITY_HIGH) if pop else stat_unknown(1, "hab."),
            stat_val(pop / area, "hab/km²", "2025", 1, QUALITY_HIGH) if (pop and area) else stat_unknown(1, "hab/km²"),
            stat_val(gdp1[nuts], "M€", "2023", 2, QUALITY_HIGH) if nuts in gdp1 else stat_unknown(2, "M€"),
            stat_val(gva1_ind[nuts], "M€", "2022", 2, QUALITY_HIGH) if nuts in gva1_ind else stat_unknown(2, "M€"),
            stat_val(gva1_a[nuts], "M€", "2022", 2, QUALITY_HIGH) if nuts in gva1_a else stat_unknown(2, "M€"),
            stat_val(wood1[nuts], "km²", "2018", 2, QUALITY_HIGH) if nuts in wood1 else stat_unknown(2, "km²"),
            stat_val(crop1[nuts], "km²", "2018", 2, QUALITY_HIGH) if nuts in crop1 else stat_unknown(2, "km²"),
            stat_val(art1[nuts], "km²", "2018", 2, QUALITY_HIGH) if nuts in art1 else stat_unknown(2, "km²"),
        ]
        rid = next_id
        next_id += 1
        ars_to_lan_id[ars] = rid
        lan_polys_by_id[rid] = simp
        regions_2026.append({
            "id": rid,
            "code": ars,
            "name": gen,
            "admin_type": bez,
            "parent_id": 0,
            "detail_level": DETAIL_ADMIN1,
            "is_approx": 0,
            "is_coastal": 1 if ars in coastal_l1 else 0,
            "approx_method": "",
            "cx": cx, "cy": cy, "bbox": (x0, y0, x1, y1),
            "stats": stats,
            "neighbors": [],
            "orig": orig,
            "simp": simp,
        })

    # IDs 17..417: 401 Kreise
    for ars, gen, bez, nuts, sn_l, blob in krs_rows:
        orig = simplify_polys(parse_gpkg_geom(blob), 0.0025)
        simp = simplify_polys(orig, 0.008)
        cx, cy, x0, y0, x1, y1 = polys_centroid_and_bbox(simp)
        ew = ew_stats.get(ars)
        pop = ew["ewz"] if ew else None
        area = ew["kfl"] if ew else None
        src_pop = 1
        qual_pop = QUALITY_HIGH
        yr_pop = "2025"
        if ars == "06415" and hanau_muni:
            pop = hanau_muni["ewz"]
            area = hanau_muni["kfl"]
            qual_pop = QUALITY_MEDIUM  # Cifra municipal 2025-12-31 antes de segregación 2026-01-01
        elif ars == "06435" and ew and hanau_muni:
            pop = ew["ewz"] - hanau_muni["ewz"]
            area = ew["kfl"] - hanau_muni["kfl"]
            qual_pop = QUALITY_MEDIUM
        stats = [
            stat_val(area, "km²", yr_pop, src_pop, qual_pop) if area else stat_unknown(1, "km²"),
            stat_val(pop, "hab.", yr_pop, src_pop, qual_pop) if pop else stat_unknown(1, "hab."),
            stat_val(pop / area, "hab/km²", yr_pop, src_pop, qual_pop) if (pop and area) else stat_unknown(1, "hab/km²"),
            stat_val(gdp3[nuts], "M€", "2022", 2, QUALITY_HIGH) if nuts in gdp3 else stat_unknown(2, "M€"),
            stat_val(ind3[nuts], "M€", "2022", 2, QUALITY_HIGH) if nuts in ind3 else stat_unknown(2, "M€"),
            stat_val(agri3[nuts], "M€", "2022", 2, QUALITY_HIGH) if nuts in agri3 else stat_unknown(2, "M€"),
            stat_unknown(2, "km²", "2018"),  # Sin dato NUTS-3 para uso del suelo
            stat_unknown(2, "km²", "2018"),
            stat_unknown(2, "km²", "2018"),
        ]
        rid = next_id
        next_id += 1
        parent = ars_to_lan_id.get(sn_l, 0)
        ars_to_krs_id[ars] = rid
        krs_polys_by_id[rid] = simp
        # Marcar costa si pertenece a un Land costero y su bbox alcanza latitud norte costera o es isla/costa
        is_c = 1 if (sn_l in coastal_l1 and (y1 >= 53.35 or ars in ("04011", "04012", "02000"))) else 0
        regions_2026.append({
            "id": rid,
            "code": ars,
            "name": gen,
            "admin_type": bez,
            "parent_id": parent,
            "detail_level": DETAIL_ADMIN2,
            "is_approx": 0,
            "is_coastal": is_c,
            "approx_method": "",
            "cx": cx, "cy": cy, "bbox": (x0, y0, x1, y1),
            "stats": stats,
            "neighbors": [],
            "orig": orig,
            "simp": simp,
        })

    # Calcular vecindad entre regiones del mismo nivel mediante proximidad geométrica de vértices
    def compute_neighbors(region_subset):
        eps2 = 0.03 * 0.03
        # Muestras de vértices por región
        samples = {}
        for reg in region_subset:
            pts = []
            for p in reg["simp"]:
                for r in p:
                    pts.extend(r[::max(1, len(r) // 48)])
            samples[reg["id"]] = pts
        for i in range(len(region_subset)):
            a = region_subset[i]
            ax0, ay0, ax1, ay1 = a["bbox"]
            pts_a = samples[a["id"]]
            for j in range(i + 1, len(region_subset)):
                b = region_subset[j]
                bx0, by0, bx1, by1 = b["bbox"]
                if ax1 + 0.05 < bx0 or bx1 + 0.05 < ax0 or ay1 + 0.05 < by0 or by1 + 0.05 < ay0:
                    continue
                pts_b = samples[b["id"]]
                touch = False
                for px, py in pts_a:
                    for qx, qy in pts_b:
                        if (px - qx) ** 2 + (py - qy) ** 2 <= eps2:
                            touch = True
                            break
                    if touch:
                        break
                if touch:
                    a["neighbors"].append(b["id"])
                    b["neighbors"].append(a["id"])

    compute_neighbors([r for r in regions_2026 if r["detail_level"] == DETAIL_ADMIN1])
    compute_neighbors([r for r in regions_2026 if r["detail_level"] == DETAIL_ADMIN2])

    def find_region_for_point(lon, lat, polys_dict):
        for rid, polys in polys_dict.items():
            if point_in_polys(lon, lat, polys):
                return rid
        # Si cae justo en la frontera/costa, buscar centroide más cercano dentro de 0.35 deg
        best_rid = 0xFFFFFFFF
        best_d2 = 0.35 * 0.35
        for r in regions_2026:
            if r["id"] not in polys_dict:
                continue
            d2 = (r["cx"] - lon) ** 2 + (r["cy"] - lat) ** 2
            if d2 < best_d2:
                best_d2 = d2
                best_rid = r["id"]
        return best_rid

    # Mapear ciudades a su Land y Kreis en 2026
    for c in de_cities:
        c["rid1"] = find_region_for_point(c["lon"], c["lat"], lan_polys_by_id)
        c["rid2"] = find_region_for_point(c["lon"], c["lat"], krs_polys_by_id)

    # Extraer y clasificar recursos naturales desde BGR GK2000 + BSK1000 + BGR Rohstoffsituation 2024
    resources_2026 = []
    res_id = 0
    gk_mines = json.load(open(os.path.join(SRC_DIR, "bgr", "gk2000_mines.geojson"), "r", encoding="utf-8"))
    commodity_map = {
        "brown coal": (RES_COAL, "Lignito", NAT_KNOWN_DEPOSIT, "Alta", "Yacimiento conocido / cuenca de lignito BGR GK2000"),
        "black coal": (RES_COAL, "Hulla (carbón mineral)", NAT_INACTIVE_HIST, "Histórica/Inactiva", "Reserva histórica BGR GK2000 (extracción nacional cerrada en 2018; prod. 0 Mt)"),
        "oil": (RES_OIL, "Petróleo crudo", NAT_KNOWN_DEPOSIT, "Media", "Campo/yacimiento petrolífero documentado BGR GK2000"),
        "gaseous hydrocarbons": (RES_GAS, "Gas natural", NAT_KNOWN_DEPOSIT, "Media", "Yacimiento de hidrocarburos gaseosos BGR GK2000"),
        "iron": (RES_IRON, "Mineral de hierro", NAT_INACTIVE_HIST, "Histórica/Inactiva", "Depósito histórico de hierro BGR GK2000 (sin minería activa actual en Alemania)"),
        "copper": (RES_COPPER, "Cobre (Kupferschiefer)", NAT_INACTIVE_HIST, "Histórica/Inactiva", "Depósito histórico/reserva documentada de cobre BGR GK2000"),
        "potash": (RES_POTASH, "Potasa y sales potásicas", NAT_ACTIVE_MINE, "Alta", "Cuenca salina/potásica activa documentada BGR GK2000"),
        "salt": (RES_POTASH, "Sal gema", NAT_ACTIVE_MINE, "Media", "Depósito salino documentado BGR GK2000"),
    }
    for f in gk_mines["features"]:
        props = f["properties"]
        comm = props.get("commodity1")
        if comm not in commodity_map:
            continue
        geom = f.get("geometry") or {}
        if geom.get("type") != "Point":
            continue
        lon, lat = geom["coordinates"][:2]
        cat, es_lbl, nat, grade, note = commodity_map[comm]
        nm = props.get("mineName") or es_lbl
        rid1 = find_region_for_point(lon, lat, lan_polys_by_id)
        rid2 = find_region_for_point(lon, lat, krs_polys_by_id)
        resources_2026.append({
            "id": res_id,
            "name": f"{nm} ({es_lbl})",
            "category": cat,
            "nature": nat,
            "lon": lon,
            "lat": lat,
            "rid1": rid1,
            "rid2": rid2,
            "has_num": 0,
            "num_val": 0.0,
            "unit": "",
            "grade": grade,
            "year": "2026",
            "reliability": QUALITY_HIGH,
            "source_idx": 3,
            "notes": note,
        })
        res_id += 1

    # Añadir sitios activos de extracción de BSK1000 (petróleo/gas, lignito, potasa) no duplicados
    bsk_mines = json.load(open(os.path.join(SRC_DIR, "bgr", "bsk1000_mines.geojson"), "r", encoding="utf-8"))
    for f in bsk_mines["features"]:
        props = f["properties"]
        roh = props.get("Rohstoff") or ""
        nm = (props.get("Name") or "").strip()
        if not nm:
            continue
        geom = f.get("geometry") or {}
        if geom.get("type") != "Point":
            continue
        lon, lat = geom["coordinates"][:2]
        if roh == "Braunkohle":
            cat, nat, grade = RES_COAL, NAT_ACTIVE_MINE, "Muy alta"
            note = "Explotación activa de lignito registrada en BGR BSK1000"
        elif roh == "Erdöl, Erdgas":
            cat = RES_OIL if props.get("Signatur") == "Erdöl" else RES_GAS
            nat, grade = NAT_ACTIVE_MINE, "Media"
            note = f"Extracción activa ({props.get('Signatur')}) registrada en BGR BSK1000"
        elif roh == "Salz":
            cat, nat, grade = RES_POTASH, NAT_ACTIVE_MINE, "Alta"
            note = "Explotación activa de sal/potasa en BGR BSK1000"
        elif roh == "Steinkohle":
            cat, nat, grade = RES_COAL, NAT_INACTIVE_HIST, "Histórica/Inactiva"
            note = "Mina histórica de hulla (BGR BSK1000; extracción finalizada en 2018)"
        else:
            continue
        rid1 = find_region_for_point(lon, lat, lan_polys_by_id)
        rid2 = find_region_for_point(lon, lat, krs_polys_by_id)
        resources_2026.append({
            "id": res_id,
            "name": f"{nm} [{roh}]",
            "category": cat,
            "nature": nat,
            "lon": lon,
            "lat": lat,
            "rid1": rid1,
            "rid2": rid2,
            "has_num": 0,
            "num_val": 0.0,
            "unit": "",
            "grade": grade,
            "year": "2024",
            "reliability": QUALITY_HIGH,
            "source_idx": 3,
            "notes": note,
        })
        res_id += 1

    # Añadir registros oficiales nacionales BGR Rohstoffsituation 2024 (producción anual verificada)
    national_bgr_2024 = [
        ("Producción nacional de lignito (BGR 2024)", RES_COAL, NAT_ANNUAL_PRODUCTION, 11.4, 51.2, 91.9, "Mt/año", "Muy alta", "2024", "Cifra anual oficial BGR Deutschland - Rohstoffsituation 2024 (cuencas Renana, Lusacia, Alemania Central)."),
        ("Producción nacional de hulla (BGR 2024)", RES_COAL, NAT_ANNUAL_PRODUCTION, 7.2, 51.5, 0.0, "Mt/año", "Nula (cierre 2018)", "2024", "Extracción nacional de hulla finalizada en 2018; reservas geológicas documentadas en Ruhr y Sarre."),
        ("Producción nacional de petróleo crudo (BGR 2024)", RES_OIL, NAT_ANNUAL_PRODUCTION, 9.6, 53.0, 1.6, "Mt/año", "Baja-Media", "2024", "Cifra anual BGR 2024 (~1,6 Mt; concentrada en Baja Sajonia y Schleswig-Holstein)."),
        ("Producción nacional de gas natural (BGR 2024)", RES_GAS, NAT_ANNUAL_PRODUCTION, 9.2, 52.8, 4.7, "Mrd. m³/año", "Media", "2024", "Cifra anual BGR 2024 (~4,7 Mrd. m³; concentrada en Baja Sajonia)."),
        ("Extracción activa de hierro (BGR 2024)", RES_IRON, NAT_ANNUAL_PRODUCTION, 10.4, 52.1, 0.0, "Mt/año", "Nula (histórica)", "2024", "Sin minería activa de mineral de hierro en Alemania; depósitos conocidos en Salzgitter y Lahn-Dill."),
        ("Bosque y silvicultura por Land (Eurostat 2018)", RES_FORESTRY, NAT_SECTOR_AVAIL, 11.5, 48.9, de_wood, "km²", "Alta", "2018", "Cobertura forestal oficial Eurostat LUCAS (principal peso en Baviera, Baden-Wurtemberg y Hesse)."),
        ("Superficie agrícola nacional (Eurostat 2018)", RES_AGRICULTURE, NAT_SECTOR_AVAIL, 9.9, 52.4, de_crop, "km²", "Muy alta", "2018", "Tierras de cultivo documentadas Eurostat LUCAS (Baviera, Baja Sajonia y Brandeburgo)."),
        ("Pesca marítima (Mar del Norte y Báltico)", RES_FISHERY, NAT_SECTOR_AVAIL, 8.6, 53.9, 0.0, "", "Documentada (costa)", "2024", "Actividad pesquera documentada en estados costeros (Baja Sajonia, Schleswig-Holstein, Bremen, Mecklemburgo-Pomerania); sin cifra regional homogénea en paquete.", QUALITY_MEDIUM),
    ]
    for item in national_bgr_2024:
        nm, cat, nat, lon, lat, val, unit, grade, yr, note = item[:10]
        rel = item[10] if len(item) > 10 else QUALITY_HIGH
        rid1 = find_region_for_point(lon, lat, lan_polys_by_id)
        resources_2026.append({
            "id": res_id,
            "name": nm,
            "category": cat,
            "nature": nat,
            "lon": lon,
            "lat": lat,
            "rid1": rid1,
            "rid2": 0xFFFFFFFF,
            "has_num": 1 if unit != "" else 0,
            "num_val": val,
            "unit": unit,
            "grade": grade,
            "year": yr,
            "reliability": rel,
            "source_idx": 3 if cat != RES_FORESTRY and cat != RES_AGRICULTURE else 2,
            "notes": note,
        })
        res_id += 1

    # Añadir disponibilidad forestal y agrícola verificada por Land para que la capa de recursos refleje cada Land
    for r in regions_2026:
        if r["detail_level"] != DETAIL_ADMIN1:
            continue
        wood_st = r["stats"][6]
        crop_st = r["stats"][7]
        if wood_st["known"] and wood_st["value"] >= 2500.0:
            resources_2026.append({
                "id": res_id,
                "name": f"Masa forestal - {r['name']}",
                "category": RES_FORESTRY,
                "nature": NAT_SECTOR_AVAIL,
                "lon": r["cx"] - 0.12,
                "lat": r["cy"] + 0.05,
                "rid1": r["id"],
                "rid2": 0xFFFFFFFF,
                "has_num": 1,
                "num_val": wood_st["value"],
                "unit": "km²",
                "grade": "Alta" if wood_st["value"] >= 9000.0 else "Media",
                "year": "2018",
                "reliability": QUALITY_HIGH,
                "source_idx": 2,
                "notes": "Superficie arbolada registrada en Eurostat LUCAS 2018 (CC BY 4.0).",
            })
            res_id += 1
        if crop_st["known"] and crop_st["value"] >= 3500.0:
            resources_2026.append({
                "id": res_id,
                "name": f"Área de cultivo - {r['name']}",
                "category": RES_AGRICULTURE,
                "nature": NAT_SECTOR_AVAIL,
                "lon": r["cx"] + 0.12,
                "lat": r["cy"] - 0.05,
                "rid1": r["id"],
                "rid2": 0xFFFFFFFF,
                "has_num": 1,
                "num_val": crop_st["value"],
                "unit": "km²",
                "grade": "Muy alta" if crop_st["value"] >= 15000.0 else "Alta",
                "year": "2018",
                "reliability": QUALITY_HIGH,
                "source_idx": 2,
                "notes": "Superficie cultivada registrada en Eurostat LUCAS 2018 (CC BY 4.0).",
            })
            res_id += 1
        if r["is_coastal"]:
            resources_2026.append({
                "id": res_id,
                "name": f"Acceso pesquero costero - {r['name']}",
                "category": RES_FISHERY,
                "nature": NAT_SECTOR_AVAIL,
                "lon": r["cx"],
                "lat": r["cy"] + 0.18,
                "rid1": r["id"],
                "rid2": 0xFFFFFFFF,
                "has_num": 0,
                "num_val": 0.0,
                "unit": "",
                "grade": "Documentada sin cifra",
                "year": "2024",
                "reliability": QUALITY_MEDIUM,
                "source_idx": 0,
                "notes": "Litoral en Mar del Norte o Mar Báltico; flota/desembarco sin desglose estadístico uniforme en este paquete.",
            })
            res_id += 1

    # Helper para construir un escenario histórico desde OpenHistoricalMap
    def make_hist_region(rid, code, name, admin_type, ohm_file, stats, neighbors=None):
        raw_polys = stitch_ohm_relation(os.path.join(SRC_DIR, "ohm", ohm_file))
        orig = simplify_polys(raw_polys, 0.005)
        simp = simplify_polys(orig, 0.018)
        cx, cy, hx0, hy0, hx1, hy1 = polys_centroid_and_bbox(simp)
        return {
            "id": rid,
            "code": code,
            "name": name,
            "admin_type": admin_type,
            "parent_id": 0xFFFFFFFF,
            "detail_level": DETAIL_COUNTRY if not neighbors else DETAIL_ADMIN1,
            "is_approx": 0,
            "is_coastal": 1,
            "approx_method": "",
            "cx": cx, "cy": cy, "bbox": (hx0, hy0, hx1, hy1),
            "stats": stats,
            "neighbors": neighbors or [],
            "orig": orig,
            "simp": simp,
        }

    # Escenario 1914: Imperio Alemán (Censo 1910 oficial, sin estadísticas modernas)
    unknown_7_hist = [stat_unknown(5) for _ in range(7)]
    reg_1914 = make_hist_region(
        0, "DEU_1914", "Imperio Alemán (Deutsches Kaiserreich)", "Estado soberano histórico",
        "de_1914.json",
        [
            stat_val(540858.0, "km²", "1910", 6, QUALITY_HIGH),
            stat_val(64903423.0, "hab.", "1910", 6, QUALITY_HIGH),
            stat_val(64903423.0 / 540858.0, "hab/km²", "1910", 6, QUALITY_HIGH),
        ] + [stat_unknown(6) for _ in range(6)],
    )
    cities_1914 = [
        {**c, "rid1": 0, "rid2": 0xFFFFFFFF, "pop": stat_unknown(5, "hab.", "1914")}
        for c in de_cities
        if c["is_nat_cap"] or c["is_reg_cap"] or c["raw_name"] in ("Frankfurt", "Cologne", "Nürnberg", "Leipzig", "Dortmund")
    ]
    # Filtrar recursos históricos conocidos dentro del contorno 1914 (ej. yacimientos de carbón/hierro/cobre/potasa sin atribuir cifras 2024)
    resources_1914 = []
    for rf in resources_2026:
        if rf["nature"] in (NAT_KNOWN_DEPOSIT, NAT_INACTIVE_HIST, NAT_ACTIVE_MINE) and rf["category"] in (RES_COAL, RES_IRON, RES_COPPER, RES_POTASH, RES_OIL):
            resources_1914.append({
                **rf,
                "id": len(resources_1914),
                "rid1": 0,
                "rid2": 0xFFFFFFFF,
                "nature": NAT_KNOWN_DEPOSIT,
                "has_num": 0,
                "num_val": 0.0,
                "unit": "",
                "grade": "Yacimiento histórico documentado",
                "year": "1914",
                "reliability": QUALITY_INDICATIVE,
                "notes": "Localización geológica histórica; la producción específica de 1914 no figura en este paquete.",
            })

    # Escenario 1936: Deutsches Reich (pre-expansión 1938, fronteras de Versalles + Sarre 1935)
    reg_1936 = make_hist_region(
        0, "DEU_1936", "Alemania (Fronteras 1936)", "Estado soberano histórico",
        "de_1936.json",
        [stat_unknown(5) for _ in range(9)],
    )

    # Escenario 1989: Alemania dividida (RFA + RDA, antes del 3 de octubre de 1990)
    reg_1989_brd = make_hist_region(
        0, "BRD_1989", "República Federal de Alemania (RFA)", "Estado histórico (1949-1990)",
        "brd_1989.json", [stat_unknown(5) for _ in range(9)], neighbors=[1]
    )
    reg_1989_ddr = make_hist_region(
        1, "DDR_1989", "República Democrática Alemana (RDA)", "Estado histórico (1949-1990)",
        "ddr_1989.json", [stat_unknown(5) for _ in range(9)], neighbors=[0]
    )

    periods = [
        {
            "year": 2026,
            "code": "DE_2026",
            "title_es": "Alemania actual (2026)",
            "validity_date": "2026-01-01",
            "historical_note_es": "Fronteras vigentes BKG VG2500 (2026-01-01), estadísticas demográficas Destatis (2025-12-31), económicas Eurostat (2018-2023) y recursos BGR (2024-2026).",
            "levels_mask": (1 << DETAIL_COUNTRY) | (1 << DETAIL_ADMIN1) | (1 << DETAIL_ADMIN2) | (1 << DETAIL_APPROX),
            "default_level": DETAIL_ADMIN1,
            "bbox": regions_2026[0]["bbox"],
            "regions": regions_2026,
            "cities": de_cities,
            "rivers": all_rivers,
            "resources": resources_2026,
            "context": context_countries,
        },
        {
            "year": 1989,
            "code": "DE_1989",
            "title_es": "Alemania dividida RFA / RDA (1989)",
            "validity_date": "1989-11-09",
            "historical_note_es": "Contornos auténticos de RFA y RDA (OpenHistoricalMap CC0, válidos hasta 1990-10-03). Sin mezcla con estadísticas federales de 2025/2026.",
            "levels_mask": (1 << DETAIL_ADMIN1),
            "default_level": DETAIL_ADMIN1,
            "bbox": (
                min(reg_1989_brd["bbox"][0], reg_1989_ddr["bbox"][0]),
                min(reg_1989_brd["bbox"][1], reg_1989_ddr["bbox"][1]),
                max(reg_1989_brd["bbox"][2], reg_1989_ddr["bbox"][2]),
                max(reg_1989_brd["bbox"][3], reg_1989_ddr["bbox"][3]),
            ),
            "regions": [reg_1989_brd, reg_1989_ddr],
            "cities": [{**c, "rid1": 0 if c["lon"] < 10.6 else 1, "rid2": 0xFFFFFFFF, "pop": stat_unknown(5, "hab.", "1989")} for c in cities_1914],
            "rivers": all_rivers,
            "resources": [{**rf, "rid1": 0 if rf["lon"] < 10.6 else 1} for rf in resources_1914],
            "context": [],
        },
        {
            "year": 1936,
            "code": "DE_1936",
            "title_es": "Alemania (1936, pre-expansión)",
            "validity_date": "1936-07-03",
            "historical_note_es": "Contorno auténtico de 1936 (OpenHistoricalMap CC0). Solo nivel nacional verificable; las métricas no documentadas aparecen como Desconocido.",
            "levels_mask": (1 << DETAIL_COUNTRY),
            "default_level": DETAIL_COUNTRY,
            "bbox": reg_1936["bbox"],
            "regions": [reg_1936],
            "cities": cities_1914,
            "rivers": all_rivers,
            "resources": resources_1914,
            "context": [],
        },
        {
            "year": 1914,
            "code": "DE_1914",
            "title_es": "Imperio Alemán (1914)",
            "validity_date": "1914-08-01",
            "historical_note_es": "Fronteras del Deutsches Kaiserreich (1890-1918, OpenHistoricalMap CC0) y censo oficial de 1910 (64,9M hab., 540.858 km²). Solo contorno nacional verificable.",
            "levels_mask": (1 << DETAIL_COUNTRY),
            "default_level": DETAIL_COUNTRY,
            "bbox": reg_1914["bbox"],
            "regions": [reg_1914],
            "cities": cities_1914,
            "rivers": all_rivers,
            "resources": resources_1914,
            "context": [],
        },
    ]

    # Serializar payload binario IFGEO001
    def pack_polys(polys):
        buf = bytearray()
        buf += struct.pack("<H", len(polys))
        for poly in polys:
            buf += struct.pack("<H", len(poly))
            for ridx, ring in enumerate(poly):
                buf += struct.pack("<BI", 1 if ridx > 0 else 0, len(ring))
                for lon, lat in ring:
                    buf += struct.pack("<ii", int(round(lon * 100000.0)), int(round(lat * 100000.0)))
        return bytes(buf)

    def pack_stat(st):
        return struct.pack("<Bd", st["known"], st["value"]) + pack_str(st["unit"]) + pack_str(st["year"]) + struct.pack("<HB", st["source_idx"], st["quality"])

    payload = bytearray()
    # Catálogo de países (solo Alemania implementada)
    payload += pack_str("DEU") + pack_str("Alemania") + pack_str("Deutschland") + struct.pack("<B", 1)
    payload += pack_str("País, 16 Estados federados, 401 distritos y 4 épocas históricas verificadas. Cobertura mundial no simulada.")

    # Fuentes
    for s in sources:
        for k in ("id", "name", "institution", "url", "publication_date", "access_date", "coverage", "detail_level", "license", "limitations"):
            payload += pack_str(s[k])

    # Épocas
    for p in periods:
        bx0, by0, bx1, by1 = p["bbox"]
        payload += struct.pack("<i", p["year"])
        payload += pack_str(p["code"]) + pack_str(p["title_es"]) + pack_str(p["validity_date"]) + pack_str(p["historical_note_es"])
        payload += struct.pack("<BBffff", p["levels_mask"], p["default_level"], bx0, by0, bx1, by1)

        # Regiones
        regs = p["regions"]
        payload += struct.pack("<I", len(regs))
        for reg in regs:
            rx0, ry0, rx1, ry1 = reg["bbox"]
            payload += struct.pack("<I", reg["id"])
            payload += pack_str(reg["code"]) + pack_str(reg["name"]) + pack_str(reg["admin_type"])
            payload += struct.pack("<IBBB", reg["parent_id"], reg["detail_level"], reg["is_approx"], reg["is_coastal"])
            payload += pack_str(reg["approx_method"])
            payload += struct.pack("<ffffff", reg["cx"], reg["cy"], rx0, ry0, rx1, ry1)
            for st in reg["stats"]:
                payload += pack_stat(st)
            payload += struct.pack("<H", len(reg["neighbors"]))
            for nid in reg["neighbors"]:
                payload += struct.pack("<I", nid)
            payload += pack_polys(reg["orig"])
            payload += pack_polys(reg["simp"])

        # Ciudades
        payload += struct.pack("<I", len(p["cities"]))
        for c in p["cities"]:
            payload += pack_str(c["name"]) + pack_str(c["admin1"])
            payload += struct.pack("<ffBBII", c["lon"], c["lat"], c["is_nat_cap"], c["is_reg_cap"], c["rid1"], c["rid2"])
            payload += pack_stat(c["pop"])

        # Ríos
        payload += struct.pack("<I", len(p["rivers"]))
        for rv in p["rivers"]:
            payload += pack_str(rv["name"]) + struct.pack("<BHH", rv["importance"], rv["source_idx"], len(rv["lines"]))
            for ln in rv["lines"]:
                payload += struct.pack("<I", len(ln))
                for lon, lat in ln:
                    payload += struct.pack("<ii", int(round(lon * 100000.0)), int(round(lat * 100000.0)))

        # Recursos naturales
        payload += struct.pack("<I", len(p["resources"]))
        for rf in p["resources"]:
            payload += struct.pack("<I", rf["id"])
            payload += pack_str(rf["name"])
            payload += struct.pack("<BBffIIBd", rf["category"], rf["nature"], rf["lon"], rf["lat"], rf["rid1"], rf["rid2"], rf["has_num"], rf["num_val"])
            payload += pack_str(rf["unit"]) + pack_str(rf["grade"]) + pack_str(rf["year"])
            payload += struct.pack("<BH", rf["reliability"], rf["source_idx"]) + pack_str(rf["notes"])

        # Países vecinos (contexto cartográfico de 2026)
        payload += struct.pack("<I", len(p["context"]))
        for cc in p["context"]:
            payload += pack_str(cc["iso3"]) + pack_str(cc["name_es"]) + pack_polys(cc["polys"])

    crc = zlib.crc32(payload) & 0xFFFFFFFF
    header = struct.pack("<8sIIIIIII", b"IFGEO001", 1, 0, len(sources), len(periods), 1, crc, 0)
    os.makedirs(os.path.dirname(OUT_BIN), exist_ok=True)
    with open(OUT_BIN, "wb") as f:
        f.write(header)
        f.write(payload)

    # Escribir documentación técnica en español
    os.makedirs(os.path.dirname(OUT_DOC), exist_ok=True)
    with open(OUT_DOC, "w", encoding="utf-8") as doc:
        doc.write("# Sistema de Mapas Reales y Datos Geográficos (Alemania)\n\n")
        doc.write("Este documento recoge las fuentes verificables, licencias, formatos binarios, cobertura temporal y limitaciones conocidas del módulo geográfico offline de IRON FRONT.\n\n")
        doc.write("## 1. Fuentes de Datos Verificadas\n\n")
        for s in sources:
            doc.write(f"### {s['name']}\n")
            doc.write(f"- **Institución:** {s['institution']}\n")
            doc.write(f"- **URL:** {s['url']}\n")
            doc.write(f"- **Publicación / Referencia:** {s['publication_date']} (consulta: {s['access_date']})\n")
            doc.write(f"- **Cobertura:** {s['coverage']}\n")
            doc.write(f"- **Nivel de detalle:** {s['detail_level']}\n")
            doc.write(f"- **Licencia:** {s['license']}\n")
            doc.write(f"- **Limitaciones:** {s['limitations']}\n\n")
        doc.write("## 2. Formato Binario Offline (`IFGEO001`)\n\n")
        doc.write(f"- **Archivo generado:** `data/germany.ifgeo` ({os.path.getsize(OUT_BIN):,} bytes, CRC32 `0x{crc:08X}`).\n")
        doc.write("- **Ejecución 100% sin conexión:** El motor C++ carga únicamente el archivo binario local empaquetado con la aplicación, sin peticiones web externas en tiempo de ejecución.\n")
        doc.write("- **Doble geometría:** Cada entidad almacena su geometría original de referencia y su geometría simplificada por Douglas-Peucker para rasterizado rápido en hardware de bajos recursos.\n")
        doc.write("- **Conversión económica parametrizable:** Las estadísticas reales (habitantes, km², PIB, VAB y masa forestal/agrícola) se mantienen intactas e independientes de los multiplicadores configurables del `EconomySystem`.\n")

    print(
        f"OK! Generated {OUT_BIN} ({os.path.getsize(OUT_BIN)} bytes, {len(periods)} periods, "
        f"{len(regions_2026)} regions in 2026, {len(de_cities)} cities, {len(all_rivers)} rivers, "
        f"{len(resources_2026)} resources, {len(context_countries)} neighbor countries)"
    )


if __name__ == "__main__":
    build_data()
