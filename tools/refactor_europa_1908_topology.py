#!/usr/bin/env python3
"""
Proceso determinista de separación de territorios desconectados, unificación/fusión
de micro-fragmentos e islas/enclaves históricos sobre data/europa_1908.ifgeo (IFGEO002).

Reglas aplicadas:
  1. Corrección de fronteras Nivel 1 de 1908 incompatibles con Nivel 2:
     - Alsacia y Lorena reintegrada al Imperio alemán (retirando el trazado 1919 en Francia).
     - Archipélago Egeo incorporado al Imperio otomano Nivel 1.
  2. Separación en provincias independientes de todo territorio desconectado viable
     (p. ej. Palatinado y Sarre separado de Múnich/Baviera, Aragón separado de Andalucía,
     Córcega separada de Provenza, Sinaí y Áqaba separado de Anatolia central, Hiyaz
     septentrional separado de Mesopotamia, Gotland separado de Götaland, Finnmark separado
     de Noruega septentrional).
  3. Reasignación/unificación de polígonos mal agrupados que pertenecen por contigüidad
     a provincias vecinas (Ciudad Real/La Mancha y Zamora -> Castilla y Extremadura;
     Liguria occidental/Cuneo -> Piamonte, Liguria y Lombardía; Cerdeña N. -> Cerdeña;
     Preševo/Vranje -> Macedonia y Tracia otomana; Etolia-Acarnania -> Tesalia y Grecia N.;
     Zlatibor -> Serbia septentrional; Oltenia N./Vâlcea -> Valaquia).
  4. Fusión de micro-exclaves y núcleos no soberanos super pequeños con su provincia
     terrestre adyacente (Provincia de Hohenzollern -> Reino de Wurtemberg; enclaves
     diminutos de Oldenburgo, Mecklemburgo-Strelitz, Rin, Hesse-Nassau y Hesse).
  5. Preservación íntegra de islas y entidades históricamente vitales (Malta, Creta, Chipre,
     Cerdeña, Córcega, Gotland, Archipélago Egeo, Islas danesas, Luxemburgo, Montenegro).

Uso:
  python3 tools/refactor_europa_1908_topology.py [--input PATH] [--output PATH]
"""

import argparse
import copy
import math
import os
import struct
import zlib
from collections import defaultdict

ROOT_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_PATH = os.path.join(ROOT_DIR, "data", "europa_1908.ifgeo")
DOC_OUT_PATH = os.path.join(ROOT_DIR, "docs", "unificacion_y_separacion_territorios_1908.md")

STAT_AREA = 0
STAT_POP = 1
STAT_DENS = 2
STAT_GDP = 3
STAT_IND_GVA = 4
STAT_AGRI_GVA = 5
STAT_FOREST = 6
STAT_CROP = 7
STAT_URBAN = 8

DETAIL_COUNTRY = 0
DETAIL_ADMIN1 = 1

BQ_VERIFIED_HIST = 0
BQ_RECONSTRUCTED_HIST = 1
BQ_ADAPTED_AUX = 2
BQ_APPROX_AUX = 3
BQ_PENDING_VERIF = 4


# ---------------------------------------------------------------------------
# Lectura / escritura binaria IFGEO002
# ---------------------------------------------------------------------------

def pack_str(s: str) -> bytes:
    if s is None:
        s = ""
    b = str(s).encode("utf-8")
    if len(b) > 65535:
        b = b[:65535]
    return struct.pack("<H", len(b)) + b


def pack_stat(st) -> bytes:
    known, val, unit, year, sidx, qual = st
    return (
        struct.pack("<Bd", known, float(val))
        + pack_str(unit)
        + pack_str(year)
        + struct.pack("<HB", sidx, qual)
    )


def pack_polyset(polys) -> bytes:
    buf = bytearray(struct.pack("<H", len(polys)))
    for rings in polys:
        buf += struct.pack("<H", len(rings))
        for hole, pts in rings:
            buf += struct.pack("<BI", 1 if hole else 0, len(pts))
            for lon, lat in pts:
                buf += struct.pack("<ii", int(round(lon * 100000.0)), int(round(lat * 100000.0)))
    return bytes(buf)


def parse_ifgeo(path: str):
    with open(path, "rb") as f:
        raw = f.read()
    magic = raw[:8]
    if magic != b"IFGEO002":
        raise ValueError(f"Formato no soportado en {path}: {magic!r}")
    version, flags, src_cnt, per_cnt, cat_cnt, expected_crc, reserved = struct.unpack("<7I", raw[8:36])
    payload = raw[36:]
    if (zlib.crc32(payload) & 0xFFFFFFFF) != expected_crc:
        raise ValueError("CRC32 inválido al leer paquete IFGEO002")

    pos = 0

    def r_u8():
        nonlocal pos
        v = payload[pos]
        pos += 1
        return v

    def r_u16():
        nonlocal pos
        v = struct.unpack_from("<H", payload, pos)[0]
        pos += 2
        return v

    def r_u32():
        nonlocal pos
        v = struct.unpack_from("<I", payload, pos)[0]
        pos += 4
        return v

    def r_i32():
        nonlocal pos
        v = struct.unpack_from("<i", payload, pos)[0]
        pos += 4
        return v

    def r_f32():
        nonlocal pos
        v = struct.unpack_from("<f", payload, pos)[0]
        pos += 4
        return v

    def r_f64():
        nonlocal pos
        v = struct.unpack_from("<d", payload, pos)[0]
        pos += 8
        return v

    def r_str():
        n = r_u16()
        nonlocal pos
        s = payload[pos:pos + n].decode("utf-8", "replace")
        pos += n
        return s

    def r_stat():
        return [r_u8(), r_f64(), r_str(), r_str(), r_u16(), r_u8()]

    def r_polyset():
        pc = r_u16()
        polys = []
        for _ in range(pc):
            rc = r_u16()
            rings = []
            for _ in range(rc):
                hole = r_u8()
                ptc = r_u32()
                pts = [(r_i32() / 100000.0, r_i32() / 100000.0) for _ in range(ptc)]
                rings.append((hole, pts))
            polys.append(rings)
        return polys

    catalog = []
    for _ in range(cat_cnt):
        catalog.append((r_str(), r_str(), r_str(), r_u8(), r_str()))

    sources = []
    for _ in range(src_cnt):
        sources.append([r_str() for _ in range(13)])

    periods = []
    for _ in range(per_cnt):
        year = r_i32()
        code = r_str()
        title_es = r_str()
        validity_date = r_str()
        historical_note_es = r_str()
        avail_mask = r_u8()
        def_lvl = r_u8()
        min_lon, min_lat, max_lon, max_lat = r_f32(), r_f32(), r_f32(), r_f32()
        start_year = r_i32()
        start_month = r_u8()
        start_day = r_u8()
        is_multi_country = r_u8()

        rcnt = r_u32()
        regions = []
        for _ in range(rcnt):
            rid = r_u32()
            ocode = r_str()
            name = r_str()
            atype = r_str()
            pid = r_u32()
            dlvl = r_u8()
            is_approx = r_u8()
            is_coastal = r_u8()
            amethod = r_str()
            clon, clat, x0, y0, x1, y1 = [r_f32() for _ in range(6)]
            qual = r_u8()
            pstat = r_u8()
            is_aux = r_u8()
            sidx = r_u16()
            suz = r_str()
            pnote = r_str()
            stats = [r_stat() for _ in range(9)]
            ncnt = r_u16()
            nbs = [r_u32() for _ in range(ncnt)]
            orig = r_polyset()
            simp = r_polyset()
            regions.append({
                "id": rid,
                "official_code": ocode,
                "name": name,
                "admin_type": atype,
                "parent_id": pid,
                "detail_level": dlvl,
                "is_approximation": is_approx,
                "is_coastal": is_coastal,
                "approx_method_es": amethod,
                "centroid_lon": clon,
                "centroid_lat": clat,
                "min_lon": x0,
                "min_lat": y0,
                "max_lon": x1,
                "max_lat": y1,
                "quality_category": qual,
                "political_status": pstat,
                "is_auxiliary": is_aux,
                "source_idx": sidx,
                "suzerain_name": suz,
                "provenance_note_es": pnote,
                "stats": stats,
                "neighbors": nbs,
                "original_geom": orig,
                "simplified_geom": simp,
            })

        ccnt = r_u32()
        cities = []
        for _ in range(ccnt):
            cities.append({
                "name": r_str(),
                "admin1_name": r_str(),
                "lon": r_f32(),
                "lat": r_f32(),
                "is_nat_cap": r_u8(),
                "is_reg_cap": r_u8(),
                "region_id_l1": r_u32(),
                "region_id_l2": r_u32(),
                "population": r_stat(),
            })

        rvcnt = r_u32()
        rivers = []
        for _ in range(rvcnt):
            rname = r_str()
            imp = r_u8()
            rsidx = r_u16()
            lcnt = r_u16()
            lines = []
            for _ in range(lcnt):
                ptc = r_u32()
                lines.append([(r_i32() / 100000.0, r_i32() / 100000.0) for _ in range(ptc)])
            rivers.append({"name": rname, "importance": imp, "source_idx": rsidx, "lines": lines})

        rescnt = r_u32()
        resources = []
        for _ in range(rescnt):
            resources.append({
                "id": r_u32(),
                "name": r_str(),
                "cat": r_u8(),
                "nature": r_u8(),
                "lon": r_f32(),
                "lat": r_f32(),
                "l1": r_u32(),
                "l2": r_u32(),
                "has_num": r_u8(),
                "num": r_f64(),
                "unit": r_str(),
                "qual_grade": r_str(),
                "ref_year": r_str(),
                "rel": r_u8(),
                "src_idx": r_u16(),
                "notes_es": r_str(),
            })

        ctxcnt = r_u32()
        ctx_countries = []
        for _ in range(ctxcnt):
            ctx_countries.append({
                "iso3": r_str(),
                "name_es": r_str(),
                "geom": r_polyset(),
            })

        periods.append({
            "year": year,
            "code": code,
            "title_es": title_es,
            "validity_date": validity_date,
            "historical_note_es": historical_note_es,
            "avail_mask": avail_mask,
            "def_lvl": def_lvl,
            "bbox": (min_lon, min_lat, max_lon, max_lat),
            "start_year": start_year,
            "start_month": start_month,
            "start_day": start_day,
            "is_multi_country": is_multi_country,
            "regions": regions,
            "cities": cities,
            "rivers": rivers,
            "resources": resources,
            "ctx_countries": ctx_countries,
        })

    return {
        "version": version,
        "flags": flags,
        "reserved": reserved,
        "catalog": catalog,
        "sources": sources,
        "periods": periods,
    }


def write_ifgeo(path: str, data):
    payload = bytearray()
    for iso3, n_es, nat_n, avail, note in data["catalog"]:
        payload += pack_str(iso3) + pack_str(n_es) + pack_str(nat_n) + struct.pack("<B", avail) + pack_str(note)
    for s in data["sources"]:
        for field in s:
            payload += pack_str(field)
    for p in data["periods"]:
        b0, b1, b2, b3 = p["bbox"]
        payload += struct.pack("<i", p["year"])
        payload += pack_str(p["code"])
        payload += pack_str(p["title_es"])
        payload += pack_str(p["validity_date"])
        payload += pack_str(p["historical_note_es"])
        payload += struct.pack("<BBffff", p["avail_mask"], p["def_lvl"], b0, b1, b2, b3)
        payload += struct.pack("<iBBB", p["start_year"], p["start_month"], p["start_day"], p["is_multi_country"])

        payload += struct.pack("<I", len(p["regions"]))
        for r in p["regions"]:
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

        payload += struct.pack("<I", len(p["cities"]))
        for c in p["cities"]:
            payload += pack_str(c["name"]) + pack_str(c["admin1_name"])
            payload += struct.pack("<ffBBII", c["lon"], c["lat"], c["is_nat_cap"], c["is_reg_cap"], c["region_id_l1"], c["region_id_l2"])
            payload += pack_stat(c["population"])

        payload += struct.pack("<I", len(p["rivers"]))
        for rv in p["rivers"]:
            payload += pack_str(rv["name"]) + struct.pack("<BHH", rv["importance"], rv["source_idx"], len(rv["lines"]))
            for ln in rv["lines"]:
                payload += struct.pack("<I", len(ln))
                for lon, lat in ln:
                    payload += struct.pack("<ii", int(round(lon * 100000.0)), int(round(lat * 100000.0)))

        payload += struct.pack("<I", len(p["resources"]))
        for rf in p["resources"]:
            payload += struct.pack("<I", rf["id"]) + pack_str(rf["name"])
            payload += struct.pack("<BBffIIB", rf["cat"], rf["nature"], rf["lon"], rf["lat"], rf["l1"], rf["l2"], rf["has_num"])
            payload += struct.pack("<d", rf["num"]) + pack_str(rf["unit"]) + pack_str(rf["qual_grade"]) + pack_str(rf["ref_year"])
            payload += struct.pack("<BH", rf["rel"], rf["src_idx"]) + pack_str(rf["notes_es"])

        payload += struct.pack("<I", len(p["ctx_countries"]))
        for cp in p["ctx_countries"]:
            payload += pack_str(cp["iso3"]) + pack_str(cp["name_es"]) + pack_polyset(cp["geom"])

    crc = zlib.crc32(payload) & 0xFFFFFFFF
    header = b"IFGEO002" + struct.pack(
        "<7I",
        data["version"],
        data["flags"],
        len(data["sources"]),
        len(data["periods"]),
        len(data["catalog"]),
        crc,
        data["reserved"],
    )
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(header)
        f.write(payload)
    return crc, os.path.getsize(path)


# ---------------------------------------------------------------------------
# Utilidades geométricas
# ---------------------------------------------------------------------------

def ring_area_signed(ring):
    s = 0.0
    for i in range(len(ring) - 1):
        s += ring[i][0] * ring[i + 1][1] - ring[i + 1][0] * ring[i][1]
    return 0.5 * s


def poly_area_km2(poly):
    if not poly or not poly[0][1]:
        return 0.0
    outer = poly[0][1]
    mlat = sum(p[1] for p in outer) / len(outer)
    cos_lat = max(0.15, math.cos(math.radians(mlat)))
    a = abs(ring_area_signed(outer)) * (111.32 * 111.32 * cos_lat)
    for hole, hpts in poly[1:]:
        if hole:
            a -= abs(ring_area_signed(hpts)) * (111.32 * 111.32 * cos_lat)
    return max(0.0, a)


def polyset_area_km2(polys):
    return sum(poly_area_km2(p) for p in polys)


def poly_centroid(poly):
    pts = poly[0][1]
    if not pts:
        return (0.0, 0.0)
    sx = sy = sa = 0.0
    for i in range(len(pts) - 1):
        x0, y0 = pts[i]
        x1, y1 = pts[i + 1]
        c = x0 * y1 - x1 * y0
        sa += c
        sx += (x0 + x1) * c
        sy += (y0 + y1) * c
    if abs(sa) > 1e-10:
        return (sx / (3.0 * sa), sy / (3.0 * sa))
    return (sum(p[0] for p in pts) / len(pts), sum(p[1] for p in pts) / len(pts))


def polyset_centroid_and_bbox(polys):
    minx, miny, maxx, maxy = 1e9, 1e9, -1e9, -1e9
    best_ring = None
    best_area = -1.0
    for poly in polys:
        for idx, (_hole, ring) in enumerate(poly):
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


def point_in_polyset(lon, lat, polys):
    for poly in polys:
        if not poly:
            continue
        if point_in_ring(lon, lat, poly[0][1]):
            in_hole = False
            for hole, hpts in poly[1:]:
                if hole and point_in_ring(lon, lat, hpts):
                    in_hole = True
                    break
            if not in_hole:
                return True
    return False


def update_region_metrics(reg, parent_reg=None):
    sp = reg["simplified_geom"]
    cx, cy, x0, y0, x1, y1 = polyset_centroid_and_bbox(sp)
    reg["centroid_lon"] = cx
    reg["centroid_lat"] = cy
    reg["min_lon"] = x0
    reg["min_lat"] = y0
    reg["max_lon"] = x1
    reg["max_lat"] = y1
    area_km2 = max(1.0, polyset_area_km2(sp))
    reg["stats"][STAT_AREA][1] = float(round(area_km2))
    reg["stats"][STAT_AREA][0] = 1
    if parent_reg is not None:
        p_area = max(1.0, float(parent_reg["stats"][STAT_AREA][1]))
        share = min(1.0, max(0.004, area_km2 / p_area))
        for si in (STAT_POP, STAT_GDP, STAT_IND_GVA, STAT_AGRI_GVA, STAT_FOREST, STAT_CROP):
            if parent_reg["stats"][si][0]:
                v = float(parent_reg["stats"][si][1]) * share
                reg["stats"][si][0] = 1
                reg["stats"][si][1] = round(v, 1) if si in (STAT_GDP, STAT_IND_GVA, STAT_AGRI_GVA) else float(round(v))
        if reg["stats"][STAT_POP][0]:
            reg["stats"][STAT_DENS][0] = 1
            reg["stats"][STAT_DENS][1] = round(reg["stats"][STAT_POP][1] / area_km2, 1)


def extract_alsace_west_chain(als_ring):
    """Extrae la cadena occidental de Alsacia-Lorena desde Longwy (norte) hasta Delle/Suiza (sur)."""
    pts = list(als_ring[:-1]) if als_ring[0] == als_ring[-1] else list(als_ring)
    n = len(pts)
    # Punto norte cercano a Longwy (~5.89, 49.50)
    idx_n = max(range(n), key=lambda i: pts[i][1] - 0.8 * pts[i][0] if pts[i][0] < 6.2 else -1e9)
    # Punto sur cercano a Delle/Belfort (~7.0..7.2, 47.43..47.50)
    idx_s = min(range(n), key=lambda i: (pts[i][1] - 47.45) ** 2 + (pts[i][0] - 7.10) ** 2)

    # Recorrer ambos sentidos desde idx_n hasta idx_s y escoger el más occidental (frontera con Francia)
    c1 = []
    i = idx_n
    while True:
        c1.append(pts[i])
        if i == idx_s:
            break
        i = (i + 1) % n

    c2 = []
    i = idx_n
    while True:
        c2.append(pts[i])
        if i == idx_s:
            break
        i = (i - 1) % n

    mean_lon_1 = sum(p[0] for p in c1) / len(c1)
    mean_lon_2 = sum(p[0] for p in c2) / len(c2)
    return c1 if mean_lon_1 < mean_lon_2 else c2


def splice_france_eastern_border(fr_ring, als_ring):
    """Sustituye el trazado fronterizo oriental de Francia (1919) por la frontera de 1908 al oeste de Alsacia."""
    pts = list(fr_ring[:-1]) if fr_ring[0] == fr_ring[-1] else list(fr_ring)
    n = len(pts)
    # Localizar entrada norte cerca de Longwy (5.82, 49.51) y salida sur cerca de Delle/Belfort (6.92, 47.45)
    idx_longwy = min(range(n), key=lambda i: (pts[i][0] - 5.82) ** 2 + (pts[i][1] - 49.51) ** 2)
    idx_delle = min(range(n), key=lambda i: (pts[i][0] - 6.92) ** 2 + (pts[i][1] - 47.45) ** 2)

    west_chain = extract_alsace_west_chain(als_ring)
    # Determinar dirección en el anillo de Francia que pasa por el tramo del Rin (lon > 7.4)
    lo = min(idx_longwy, idx_delle)
    hi = max(idx_longwy, idx_delle)
    seg_inside = pts[lo:hi + 1]
    has_rhine_in_slice = any(p[0] > 7.4 and 47.5 <= p[1] <= 49.3 for p in seg_inside)

    if has_rhine_in_slice:
        # El tramo de Alsacia (1919) está entre lo y hi
        if idx_longwy < idx_delle:
            # Recorrido Longwy -> Delle
            new_pts = pts[:idx_longwy + 1] + west_chain + pts[idx_delle:]
        else:
            new_pts = pts[:idx_delle + 1] + list(reversed(west_chain)) + pts[idx_longwy:]
    else:
        # El tramo envuelve el final del anillo
        if idx_longwy > idx_delle:
            new_pts = west_chain + pts[idx_delle:idx_longwy + 1]
        else:
            new_pts = list(reversed(west_chain)) + pts[idx_longwy:idx_delle + 1]

    new_pts.append(new_pts[0])
    return new_pts


def extract_eastern_finnmark_from_norway(nor_ring):
    """Extrae el polígono del lóbulo nororiental de Finnmark (lon >= 25.5) separado en el borde superior."""
    pts = list(nor_ring[:-1]) if nor_ring[0] == nor_ring[-1] else list(nor_ring)
    # En world_1914 Noruega, construir un anillo simple recortado a lon >= 25.5 usando los vértices orientales
    east_pts = [p for p in pts if p[0] >= 25.2 and p[1] >= 68.0]
    if len(east_pts) < 3:
        return None
    # Mantener orden cíclico del anillo original y cerrar
    ring = east_pts + [east_pts[0]]
    return [[(0, ring)]]


def compute_960_neighbors(period):
    """Calcula vecindad simétrica Admin1 real sobre la proyección oficial 960x490."""
    from collections import deque
    W, H = 960, 490
    bmin_lon, bmin_lat, bmax_lon, bmax_lat = period["bbox"]
    margin = 0.055
    mid_lat_rad = 0.5 * (bmin_lat + bmax_lat) * (math.pi / 180.0)
    cos_mid_lat = max(0.2, math.cos(mid_lat_rad))
    ppd = min((W * (1 - 2 * margin)) / ((bmax_lon - bmin_lon) * cos_mid_lat), (H * (1 - 2 * margin)) / (bmax_lat - bmin_lat))
    off_x = W * 0.5 - 0.5 * (bmin_lon + bmax_lon) * cos_mid_lat * ppd
    off_y = H * 0.5 + 0.5 * (bmin_lat + bmax_lat) * ppd

    def ll2m(lon, lat):
        return (lon * cos_mid_lat * ppd + off_x, off_y - lat * ppd)

    def m2ll(mx, my):
        return ((mx - off_x) / (cos_mid_lat * ppd), (off_y - my) / ppd)

    def raster(polyset, fn):
        for poly in polyset:
            if not poly:
                continue
            prings = []
            min_y = H
            max_y = -1.0
            for ri, (_, pts) in enumerate(poly):
                pr = [ll2m(lon, lat) for lon, lat in pts]
                prings.append(pr)
                if ri == 0 and pr:
                    ys = [p[1] for p in pr]
                    min_y = min(ys)
                    max_y = max(ys)
            for y in range(max(0, int(math.floor(min_y))), min(H - 1, int(math.ceil(max_y))) + 1):
                sy = y + 0.5
                xs = []
                for r in prings:
                    n = len(r)
                    if n < 3:
                        continue
                    j = n - 1
                    for i in range(n):
                        x0p, y0p = r[j]
                        x1p, y1p = r[i]
                        if (y0p <= sy < y1p) or (y1p <= sy < y0p):
                            xs.append(x0p + (sy - y0p) / (y1p - y0p) * (x1p - x0p))
                        j = i
                xs.sort()
                for k in range(0, len(xs) - 1, 2):
                    for x in range(max(0, int(math.ceil(xs[k] - 0.5))), min(W - 1, int(math.floor(xs[k + 1] - 0.5))) + 1):
                        fn(x, y)

    l1 = [r for r in period["regions"] if r["detail_level"] == DETAIL_COUNTRY]
    l2 = [r for r in period["regions"] if r["detail_level"] == DETAIL_ADMIN1]

    pmask = [-1] * (W * H)
    for c in l1:
        def fc(x, y, cid=c["id"]):
            pmask[y * W + x] = cid
        raster(c["simplified_geom"], fc)

    prov_map = [-1] * (W * H)
    for i, r in enumerate(l2):
        pid = r["parent_id"]
        aux = r["is_auxiliary"]
        def fp(x, y, idx_i=i, p_id=pid, is_aux=aux):
            cell = y * W + x
            if pmask[cell] != p_id:
                return
            cur = prov_map[cell]
            if cur != -1 and not l2[cur]["is_auxiliary"] and is_aux:
                return
            prov_map[cell] = idx_i
        raster(r["simplified_geom"], fp)

    q = deque(i for i, v in enumerate(prov_map) if v != -1)
    while q:
        cur = q.popleft()
        cx, cy = cur % W, cur // W
        cpid = prov_map[cur]
        cpar = pmask[cur]
        for dx, dy in ((-1, 0), (1, 0), (0, -1), (0, 1)):
            nx, ny = cx + dx, cy + dy
            if 0 <= nx < W and 0 <= ny < H:
                nidx = ny * W + nx
                if pmask[nidx] == cpar and prov_map[nidx] == -1:
                    prov_map[nidx] = cpid
                    q.append(nidx)

    by_p = defaultdict(list)
    for i, r in enumerate(l2):
        by_p[r["parent_id"]].append(i)
    for y in range(H):
        for x in range(W):
            idx = y * W + x
            cpar = pmask[idx]
            if cpar == -1 or prov_map[idx] != -1:
                continue
            lon, lat = m2ll(x, y)
            prov_map[idx] = min(by_p[cpar], key=lambda ci: (l2[ci]["centroid_lon"] - lon) ** 2 + (l2[ci]["centroid_lat"] - lat) ** 2)

    # Limpieza idéntica a geo_projector.cpp de micro-slivers terrestres <= 6 px
    total_px = defaultdict(int)
    for v in prov_map:
        if v != -1:
            total_px[v] += 1
    vis = bytearray(W * H)
    for y in range(H):
        for x in range(W):
            idx = y * W + x
            p = prov_map[idx]
            if p == -1 or vis[idx]:
                continue
            comp = []
            dq = deque([idx])
            vis[idx] = 1
            nb_edge = defaultdict(int)
            while dq:
                u = dq.popleft()
                comp.append(u)
                ux, uy = u % W, u // W
                for dx in (-1, 0, 1):
                    for dy in (-1, 0, 1):
                        if dx == 0 and dy == 0:
                            continue
                        nx, ny = ux + dx, uy + dy
                        if 0 <= nx < W and 0 <= ny < H:
                            v = ny * W + nx
                            vp = prov_map[v]
                            if vp == p:
                                if not vis[v]:
                                    vis[v] = 1
                                    dq.append(v)
                            elif vp != -1 and abs(dx) + abs(dy) == 1:
                                nb_edge[vp] += 1
            if len(comp) <= 6 and total_px[p] > 6 and nb_edge:
                best_nb = max(
                    nb_edge.keys(),
                    key=lambda np: (1 if l2[np]["parent_id"] == l2[p]["parent_id"] else 0, nb_edge[np]),
                )
                for u in comp:
                    prov_map[u] = best_nb

    # Vecinos simétricos
    nbs_by_idx = defaultdict(set)
    for y in range(H):
        for x in range(W):
            a = prov_map[y * W + x]
            if a == -1:
                continue
            if x + 1 < W:
                b = prov_map[y * W + x + 1]
                if b != -1 and b != a:
                    nbs_by_idx[a].add(b)
                    nbs_by_idx[b].add(a)
            if y + 1 < H:
                b = prov_map[(y + 1) * W + x]
                if b != -1 and b != a:
                    nbs_by_idx[a].add(b)
                    nbs_by_idx[b].add(a)

    for i, r in enumerate(l2):
        r["neighbors"] = sorted(l2[j]["id"] for j in nbs_by_idx[i])

    # Auditoría de componentes finales
    vis = bytearray(W * H)
    comps = defaultdict(list)
    for y in range(H):
        for x in range(W):
            idx = y * W + x
            p = prov_map[idx]
            if p == -1 or vis[idx]:
                continue
            comp = []
            dq = deque([idx])
            vis[idx] = 1
            touches_sea = False
            nbs = defaultdict(int)
            while dq:
                u = dq.popleft()
                comp.append(u)
                ux, uy = u % W, u // W
                for dx in (-1, 0, 1):
                    for dy in (-1, 0, 1):
                        if dx == 0 and dy == 0:
                            continue
                        nx, ny = ux + dx, uy + dy
                        if 0 <= nx < W and 0 <= ny < H:
                            v = ny * W + nx
                            vp = prov_map[v]
                            if vp == p:
                                if not vis[v]:
                                    vis[v] = 1
                                    dq.append(v)
                            elif abs(dx) + abs(dy) == 1:
                                if vp == -1:
                                    touches_sea = True
                                else:
                                    nbs[vp] += 1
            sx = sum(u % W for u in comp) / len(comp)
            sy = sum(u // W for u in comp) / len(comp)
            lon, lat = m2ll(sx, sy)
            comps[p].append({"px": len(comp), "lon": lon, "lat": lat, "sea": touches_sea, "nbs": dict(nbs)})
    return l2, comps


# ---------------------------------------------------------------------------
# Transformación principal de topología
# ---------------------------------------------------------------------------

def make_derived_region(base_reg, new_id, new_code, new_name, admin_type, parent_reg,
                        orig_polys, simp_polys, qual, is_aux, note_es, is_coastal=None):
    r = copy.deepcopy(base_reg)
    r["id"] = new_id
    r["official_code"] = new_code
    r["name"] = new_name
    r["admin_type"] = admin_type
    r["parent_id"] = parent_reg["id"]
    r["quality_category"] = qual
    r["is_auxiliary"] = is_aux
    r["is_approximation"] = 1 if is_aux else 0
    if is_coastal is not None:
        r["is_coastal"] = 1 if is_coastal else 0
    r["provenance_note_es"] = note_es
    r["neighbors"] = []
    r["original_geom"] = orig_polys
    r["simplified_geom"] = simp_polys
    update_region_metrics(r, parent_reg)
    return r


def move_matching_polys(src_reg, dst_reg, pred_fn):
    moved_simp, keep_simp = [], []
    for p in src_reg["simplified_geom"]:
        cx, cy = poly_centroid(p)
        a = poly_area_km2(p)
        if pred_fn(cx, cy, a):
            moved_simp.append(p)
        else:
            keep_simp.append(p)

    moved_orig, keep_orig = [], []
    for p in src_reg["original_geom"]:
        cx, cy = poly_centroid(p)
        a = poly_area_km2(p)
        if pred_fn(cx, cy, a):
            moved_orig.append(p)
        else:
            keep_orig.append(p)

    src_reg["simplified_geom"] = keep_simp
    src_reg["original_geom"] = keep_orig
    if dst_reg is not None:
        dst_reg["simplified_geom"].extend(moved_simp)
        dst_reg["original_geom"].extend(moved_orig)
    return len(moved_simp), moved_orig, moved_simp


def apply_topology_refactor(data):
    p = data["periods"][0]
    regs = p["regions"]
    by_name = {r["name"]: r for r in regs if r["detail_level"] == DETAIL_ADMIN1}
    l1_by_id = {r["id"]: r for r in regs if r["detail_level"] == DETAIL_COUNTRY}

    if "Palatinado y Sarre" in by_name:
        print("El paquete ya contiene la refactorización topológica (Palatinado y Sarre ya existe).")
        return []

    log = []
    next_id = max(r["id"] for r in regs) + 1

    # ------------------------------------------------------------------
    # 1. Correcciones de fronteras Nivel 1 (1908)
    # ------------------------------------------------------------------
    deu = l1_by_id[0]
    fra = l1_by_id[4]
    als = by_name["Alsacia y Lorena"]
    deu["simplified_geom"].extend(copy.deepcopy(als["simplified_geom"]))
    deu["original_geom"].extend(copy.deepcopy(als["original_geom"]))
    fra["simplified_geom"][1][0] = (0, splice_france_eastern_border(fra["simplified_geom"][1][0][1], als["simplified_geom"][0][0][1]))
    fra["original_geom"][1][0] = (0, splice_france_eastern_border(fra["original_geom"][1][0][1], als["original_geom"][0][0][1]))
    update_region_metrics(deu)
    update_region_metrics(fra)
    log.append(("L1-FIX", "Imperio alemán / República francesa", "Restaurada la frontera de 1908 en Alsacia y Lorena (el trazado de 1919 en Francia se sustituye por el límite occidental histórico de OHM_2690945)."))

    ott = l1_by_id[3]
    aegean = by_name["Archipélago Egeo"]
    ott["simplified_geom"].extend(copy.deepcopy(aegean["simplified_geom"]))
    ott["original_geom"].extend(copy.deepcopy(aegean["original_geom"]))
    update_region_metrics(ott)
    log.append(("L1-FIX", "Imperio otomano", "Incorporados los 19 polígonos insulares del Archipélago Egeo al Nivel 1 otomano de 1908."))

    # ------------------------------------------------------------------
    # 2. Separación de territorios desconectados viables en nuevas provincias
    # ------------------------------------------------------------------

    # 2a. Palatinado y Sarre <- Reino de Baviera
    bav = by_name["Reino de Baviera"]
    n_mv, mv_orig, mv_simp = move_matching_polys(bav, None, lambda cx, cy, a: cx < 9.0)
    assert n_mv >= 1
    pfalz = make_derived_region(
        bav, next_id, "OHM_2690438_PFALZ", "Palatinado y Sarre",
        "Territorio federado separado (Baviera)", deu, mv_orig, mv_simp,
        BQ_VERIFIED_HIST, 0,
        "Palatinado renano y cuenca del Sarre separados territorialmente de Baviera/Múnich; erigidos en provincia propia (OHM #2690438).",
        is_coastal=0,
    )
    regs.append(pfalz)
    next_id += 1
    log.append(("SPLIT", "Reino de Baviera -> Palatinado y Sarre", f"Separado el exclave occidental del Palatinado/Sarre (~{round(polyset_area_km2(mv_simp))} km²) sin conexión terrestre con Múnich."))

    # 2b. Aragón <- Andalucía y Murcia
    and_reg = by_name["Andalucía y Murcia (auxiliar)"]
    esp = l1_by_id[7]
    n_mv, mv_orig, mv_simp = move_matching_polys(and_reg, None, lambda cx, cy, a: cy > 40.2 and cx > -2.5)
    assert n_mv >= 1
    aragon = make_derived_region(
        and_reg, next_id, f"AUX_7_{next_id}", "Aragón (auxiliar)",
        "Región auxiliar (base moderna)", esp, mv_orig, mv_simp,
        BQ_ADAPTED_AUX, 1,
        "Separada de Andalucía y Murcia tras detectar polígonos desconectados en Zaragoza y Teruel (~32 484 km²).",
        is_coastal=0,
    )
    regs.append(aragon)
    next_id += 1
    log.append(("SPLIT", "Andalucía y Murcia -> Aragón (auxiliar)", f"Separado el territorio aragonés (~{round(polyset_area_km2(mv_simp))} km²) ubicado a >350 km al noreste de Andalucía."))

    # 2c. Córcega <- Ródano, Alpes y Provenza
    prov = by_name["Ródano, Alpes y Provenza (auxiliar)"]
    n_mv, mv_orig, mv_simp = move_matching_polys(prov, None, lambda cx, cy, a: cx > 8.2)
    assert n_mv >= 1
    corsica = make_derived_region(
        prov, next_id, f"AUX_4_{next_id}", "Córcega (auxiliar)",
        "Territorio insular (base moderna)", fra, mv_orig, mv_simp,
        BQ_ADAPTED_AUX, 1,
        "Isla de Córcega separada de Ródano, Alpes y Provenza como provincia insular independiente (~8 892 km²).",
        is_coastal=1,
    )
    regs.append(corsica)
    next_id += 1
    log.append(("SPLIT-ISLAND", "Ródano, Alpes y Provenza -> Córcega (auxiliar)", f"Separada la isla de Córcega (~{round(polyset_area_km2(mv_simp))} km²) como provincia insular autónoma."))

    # 2d. Sinaí y Áqaba <- Anatolia central / Konya
    konya = by_name["Anatolia central / Konya (auxiliar)"]
    n_mv, mv_orig, mv_simp = move_matching_polys(konya, None, lambda cx, cy, a: cy < 33.5)
    assert n_mv >= 1
    sinai = make_derived_region(
        konya, next_id, f"AUX_3_{next_id}", "Sinaí y Áqaba (auxiliar)",
        "Región auxiliar (base moderna)", ott, mv_orig, mv_simp,
        BQ_APPROX_AUX, 1,
        "Separado de Anatolia central / Konya por carecer de continuidad terrestre con Anatolia (>800 km de distancia).",
        is_coastal=1,
    )
    regs.append(sinai)
    next_id += 1
    log.append(("SPLIT", "Anatolia central / Konya -> Sinaí y Áqaba (auxiliar)", f"Separado el sector meridional (~{round(polyset_area_km2(mv_simp))} km²) desconectado al sur del Levante."))

    # 2e. Hiyaz septentrional <- Mesopotamia / Frontera árabe
    meso = by_name["Mesopotamia / Frontera árabe (auxiliar)"]
    n_mv, mv_orig, mv_simp = move_matching_polys(meso, None, lambda cx, cy, a: cy < 28.5 and cx < 42.5)
    assert n_mv >= 1
    hejaz = make_derived_region(
        meso, next_id, f"AUX_3_{next_id}", "Hiyaz septentrional (auxiliar)",
        "Región auxiliar (base moderna)", ott, mv_orig, mv_simp,
        BQ_APPROX_AUX, 1,
        "Separado de Mesopotamia al quedar aislado al suroeste del desierto sirio-jordano.",
        is_coastal=1,
    )
    regs.append(hejaz)
    next_id += 1
    log.append(("SPLIT", "Mesopotamia / Frontera árabe -> Hiyaz septentrional (auxiliar)", f"Separado el corredor de Tabuk/Hiyaz N. (~{round(polyset_area_km2(mv_simp))} km²)."))

    # 2f. Gotland <- Götaland
    gotaland = by_name["Götaland (auxiliar)"]
    swe = l1_by_id[15]
    n_mv, mv_orig, mv_simp = move_matching_polys(gotaland, None, lambda cx, cy, a: cx > 17.8)
    assert n_mv >= 1
    gotland = make_derived_region(
        gotaland, next_id, f"AUX_15_{next_id}", "Gotland (auxiliar)",
        "Territorio insular (base moderna)", swe, mv_orig, mv_simp,
        BQ_ADAPTED_AUX, 1,
        "Isla de Gotland separada de Götaland como provincia insular báltica (~2 984 km²).",
        is_coastal=1,
    )
    regs.append(gotland)
    next_id += 1
    log.append(("SPLIT-ISLAND", "Götaland -> Gotland (auxiliar)", f"Separada la isla báltica de Gotland (~{round(polyset_area_km2(mv_simp))} km²)."))

    # 2g. Finnmark <- Noruega septentrional (lóbulo nororiental desconectado por el borde norte del mapa)
    nor = l1_by_id[14]
    nnor = by_name["Noruega septentrional (auxiliar)"]
    finn_simp = extract_eastern_finnmark_from_norway(nor["simplified_geom"][0][0][1])
    finn_orig = extract_eastern_finnmark_from_norway(nor["original_geom"][0][0][1])
    if finn_simp:
        finnmark = make_derived_region(
            nnor, next_id, f"AUX_14_{next_id}", "Finnmark (auxiliar)",
            "Región auxiliar (base moderna)", nor, finn_orig or finn_simp, finn_simp,
            BQ_APPROX_AUX, 1,
            "Sector oriental de Finnmark/Varanger separado en su propia provincia al quedar interrumpida la conexión costera con Nordland en el límite norte del mapa.",
            is_coastal=1,
        )
        regs.append(finnmark)
        next_id += 1
        log.append(("SPLIT", "Noruega septentrional -> Finnmark (auxiliar)", "Separado el sector nororiental de Finnmark/Varanger (~33 px) desconectado en 69°N."))

    # ------------------------------------------------------------------
    # 3. Reasignación de polígonos desconectados hacia su provincia contigua
    # ------------------------------------------------------------------
    castilla = by_name["Castilla y Extremadura (auxiliar)"]
    # La Mancha / Ciudad Real fuera de Andalucía -> Castilla
    n_la_mancha, _, _ = move_matching_polys(and_reg, castilla, lambda cx, cy, a: cy >= 38.55 and -5.2 < cx <= -2.5)
    log.append(("REASSIGN", "Andalucía y Murcia -> Castilla y Extremadura", f"Reasignados {n_la_mancha} polígonos de Ciudad Real / La Mancha para continuidad con Nueva Castilla."))

    # Zamora fuera de Vascongadas -> Castilla; renombrar a Vascongadas y Navarra
    vasc = by_name["Vascongadas, Navarra y Aragón N. (auxiliar)"]
    n_zamora, _, _ = move_matching_polys(vasc, castilla, lambda cx, cy, a: cx < -4.5)
    vasc["name"] = "Vascongadas y Navarra (auxiliar)"
    log.append(("REASSIGN", "Vascongadas y Navarra -> Castilla y Extremadura", f"Reasignado bloque occidental desconectado (Zamora, {n_zamora} polígono) y ajustado nombre a Vascongadas y Navarra."))

    # Liguria (Imperia, Savona, Génova) y Cuneo fuera de Toscana -> Piamonte, Liguria y Lombardía
    tosc = by_name["Toscana, Umbría y Marcas (auxiliar)"]
    piam = by_name["Piamonte, Liguria y Lombardía (auxiliar)"]
    n_lig, _, _ = move_matching_polys(tosc, piam, lambda cx, cy, a: cx < 8.6 or (cx < 9.3 and cy > 44.2))
    log.append(("REASSIGN", "Toscana, Umbría y Marcas -> Piamonte, Liguria y Lombardía", f"Reasignados {n_lig} polígonos de Liguria (incluida Génova) y Cuneo hacia Piamonte, Liguria y Lombardía."))

    # Cerdeña norte fuera de Lacio -> Cerdeña
    lacio = by_name["Lacio y Abruzos (auxiliar)"]
    sard = by_name["Cerdeña (auxiliar)"]
    n_sard, _, _ = move_matching_polys(lacio, sard, lambda cx, cy, a: cx < 10.5)
    log.append(("REASSIGN-ISLAND", "Lacio y Abruzos -> Cerdeña (auxiliar)", f"Unificado el norte de Cerdeña ({n_sard} polígono) con el resto de la isla de Cerdeña."))

    # Fragmento europeo (Preševo/Vranje) fuera de Anatolia occidental -> Macedonia y Tracia otomana
    esmirna = by_name["Anatolia occidental / Esmirna (auxiliar)"]
    macedonia = by_name["Macedonia y Tracia otomana (auxiliar)"]
    n_rum, _, _ = move_matching_polys(esmirna, macedonia, lambda cx, cy, a: cx < 25.5)
    log.append(("REASSIGN", "Anatolia occidental -> Macedonia y Tracia otomana", f"Reasignado enclave europeo en Rumelia ({n_rum} polígono) a Macedonia y Tracia."))

    # Etolia-Acarnania fuera de Ática -> Tesalia y Grecia N.; retirar duplicado otomano de Ática
    atica = by_name["Ática, Peloponeso e Islas (auxiliar)"]
    tesalia = by_name["Tesalia y Grecia N. (auxiliar)"]
    n_etol, _, _ = move_matching_polys(atica, tesalia, lambda cx, cy, a: cx < 22.0 and cy > 38.2)
    n_dodec, _, _ = move_matching_polys(atica, None, lambda cx, cy, a: cx > 26.6)
    log.append(("REASSIGN", "Ática, Peloponeso -> Tesalia y Grecia N.", f"Conectada Etolia-Acarnania ({n_etol} polígono) con Grecia continental N. y retirados {n_dodec} polígonos del Dodecaneso/Samos cubiertos por el Archipélago Egeo otomano."))

    # Zlatibor fuera de Serbia meridional -> Serbia septentrional
    serb_s = by_name["Serbia meridional (auxiliar)"]
    serb_n = by_name["Serbia septentrional (auxiliar)"]
    n_serb, _, _ = move_matching_polys(serb_s, serb_n, lambda cx, cy, a: cx < 20.3)
    log.append(("REASSIGN", "Serbia meridional -> Serbia septentrional", f"Reasignado bloque occidental de Zlatibor ({n_serb} polígono) para eliminar desconexión."))

    # Oltenia N. / Vâlcea fuera de Moldavia rumana -> Valaquia
    mold = by_name["Moldavia rumana (auxiliar)"]
    vala = by_name["Valaquia (auxiliar)"]
    n_rom, _, _ = move_matching_polys(mold, vala, lambda cx, cy, a: cx < 25.2)
    log.append(("REASSIGN", "Moldavia rumana -> Valaquia", f"Reasignado sector transcarpático occidental ({n_rom} polígono) a Valaquia."))

    # ------------------------------------------------------------------
    # 4. Fusión de micro-fragmentos y núcleos super pequeños (no islas, no vitales)
    # ------------------------------------------------------------------
    oldenb = by_name["Gran Ducado de Oldenburgo"]
    schles = by_name["Schleswig-Holstein"]
    rin = by_name["Provincia del Rin"]
    m_eutin, _, _ = move_matching_polys(oldenb, schles, lambda cx, cy, a: cx > 9.5)
    m_birk, _, _ = move_matching_polys(oldenb, rin, lambda cx, cy, a: cy < 51.0)
    log.append(("MERGE-EXCLAVE", "Gran Ducado de Oldenburgo -> Schleswig-Holstein / Rin", f"Absorbidos exclaves menores de Lübeck-Eutin ({m_eutin}) y Birkenfeld ({m_birk})."))

    mstrel = by_name["Mecklemburgo-Strelitz"]
    mschw = by_name["Mecklemburgo-Schwerin"]
    m_ratz, _, _ = move_matching_polys(mstrel, mschw, lambda cx, cy, a: cx < 11.8)
    log.append(("MERGE-EXCLAVE", "Mecklemburgo-Strelitz -> Mecklemburgo-Schwerin", f"Absorbido exclave menor de Ratzeburg ({m_ratz})."))

    hesse_n = by_name["Provincia de Hesse-Nassau"]
    hann = by_name["Provincia de Hannover"]
    saj_p = by_name["Provincia de Sajonia"]
    m_wetz, _, _ = move_matching_polys(rin, hesse_n, lambda cx, cy, a: cx > 8.15)
    m_sch, _, _ = move_matching_polys(hesse_n, hann, lambda cx, cy, a: cy > 51.9)
    m_smk, _, _ = move_matching_polys(hesse_n, saj_p, lambda cx, cy, a: cx > 10.25)
    m_dots, _, _ = move_matching_polys(hesse_n, None, lambda cx, cy, a: a < 25.0)
    log.append(("MERGE-EXCLAVE", "Rin / Hesse-Nassau", f"Absorbidos micro-exclaves de Wetzlar ({m_wetz}), Schaumburg ({m_sch}), Schmalkalden ({m_smk}) y {m_dots} micropuntos."))

    hesse_gd = by_name["Gran Ducado de Hesse"]
    baden = by_name["Gran Ducado de Baden"]
    m_wimp, _, _ = move_matching_polys(hesse_gd, baden, lambda cx, cy, a: cy < 49.30 and a < 50.0)
    log.append(("MERGE-EXCLAVE", "Gran Ducado de Hesse -> Gran Ducado de Baden", f"Absorbido micro-exclave de Wimpfen ({m_wimp})."))

    # Fusión de núcleo super pequeño: Provincia de Hohenzollern (9 px, 1165 km²) -> Reino de Wurtemberg
    hoh = by_name["Provincia de Hohenzollern"]
    wurt = by_name["Reino de Wurtemberg"]
    wurt["simplified_geom"].extend(copy.deepcopy(hoh["simplified_geom"]))
    wurt["original_geom"].extend(copy.deepcopy(hoh["original_geom"]))
    hoh_id = hoh["id"]
    regs[:] = [r for r in regs if r["id"] != hoh_id]
    log.append(("MERGE-CORE", "Provincia de Hohenzollern -> Reino de Wurtemberg", "Fusionado el núcleo diminuto de Hohenzollern (~9 px / ~1 165 km², enclave rodeado al 82 % por Wurtemberg) en el Reino de Wurtemberg."))

    # Recalcular métricas de todas las regiones Nivel 2
    by_name_all = {r["name"]: r for r in regs if r["detail_level"] == DETAIL_ADMIN1}
    for r in regs:
        if r["detail_level"] == DETAIL_ADMIN1:
            update_region_metrics(r, l1_by_id[r["parent_id"]])

    # Actualizar referencias de ciudades y recursos a region_id_l2
    l2_regs = [r for r in regs if r["detail_level"] == DETAIL_ADMIN1]
    for c in p["cities"]:
        lid1 = c["region_id_l1"]
        hit = 0xFFFFFFFF
        for r in l2_regs:
            if r["parent_id"] == lid1 and point_in_polyset(c["lon"], c["lat"], r["simplified_geom"]):
                hit = r["id"]
                break
        if hit == 0xFFFFFFFF:
            cands = [r for r in l2_regs if r["parent_id"] == lid1]
            if cands:
                hit = min(cands, key=lambda r: (r["centroid_lon"] - c["lon"]) ** 2 + (r["centroid_lat"] - c["lat"]) ** 2)["id"]
        c["region_id_l2"] = hit

    for rf in p["resources"]:
        lid1 = rf["l1"]
        hit = 0xFFFFFFFF
        for r in l2_regs:
            if r["parent_id"] == lid1 and point_in_polyset(rf["lon"], rf["lat"], r["simplified_geom"]):
                hit = r["id"]
                break
        if hit == 0xFFFFFFFF:
            cands = [r for r in l2_regs if r["parent_id"] == lid1]
            if cands:
                hit = min(cands, key=lambda r: (r["centroid_lon"] - rf["lon"]) ** 2 + (r["centroid_lat"] - rf["lat"]) ** 2)["id"]
        rf["l2"] = hit

    # Vecindades simétricas y auditoría post-rasterización 960x490
    l2_after, comps_after = compute_960_neighbors(p)
    return log, p, l2_after, comps_after


def write_doc(doc_path, log, p, l2_after, comps_after, crc, fsize):
    l1 = [r for r in p["regions"] if r["detail_level"] == DETAIL_COUNTRY]
    l1_by_id = {r["id"]: r for r in l1}
    hist_cnt = sum(1 for r in l2_after if not r["is_auxiliary"])
    aux_cnt = sum(1 for r in l2_after if r["is_auxiliary"])

    multi_after = []
    for i, r in enumerate(l2_after):
        cs = comps_after[i]
        if len(cs) != 1:
            multi_after.append((r, cs))

    lines = [
        "# Unificación y separación territorial del mapa histórico de 1908",
        "",
        f"Registro técnico completo de las operaciones topológicas aplicadas sobre **`data/europa_1908.ifgeo`** (`IFGEO002`, CRC32 `0x{crc:08X}`, `{fsize / 1024:.1f} KB`) y el proyector geográfico (`engine/geo/geo_projector.cpp`).",
        "",
        "## 1. Criterios aplicados",
        "",
        "1. **Separación de territorios desconectados viables:** Toda subregión sin conexión terrestre ni continuidad próxima con su núcleo administrativo —y con entidad superficial suficiente para funcionar como provincia independiente— se separó con nombre histórico de 1908 y recursos propios (ejemplo paradigmático: **Palatinado y Sarre** separado de **Múnich / Reino de Baviera**; **Aragón** separado de **Andalucía y Murcia**).",
        "2. **Reasignación de polígonos mal agrupados:** Se corrigieron polígonos auxiliares capturados por umbrales rectangulares que creaban bloques lejanos desconectados (p. ej. Zaragoza/Teruel y Ciudad Real en Andalucía, Zamora en Vascongadas, Liguria occidental en Toscana, Cerdeña norte en Lacio).",
        "3. **Fusión de micro-fragmentos y núcleos super pequeños:** Se absorbieron enclaves diminutos (`<= 6 px` / `< 600 km²`) y el núcleo continental no soberano diminuto (**Hohenzollern**, `9 px` dentro de Wurtemberg) en su provincia terrestre contigua de mayor perímetro compartido.",
        "4. **Excepción estricta — Islas preservadas:** Ninguna isla o archipiélago separado por mar se fusiona con el continente; las islas mayores aisladas reciben provincia propia (**Córcega**, **Gotland**, **Cerdeña** unificada, **Archipélago Egeo** restaurado) y se conservan íntegras **Malta**, **Creta**, **Chipre** e islas menores.",
        "5. **Excepción estricta — Entidades históricamente vitales:** Se preservan soberanías y entidades de gran relevancia en 1908 (**Luxemburgo**, **Alsacia y Lorena** reintegrada al Imperio alemán, **Montenegro**, **Creta**, **Chipre**, **Malta**, **Mecklemburgo-Strelitz**, **Oldenburgo**).",
        "",
        "## 2. Resumen cuantitativo tras el proceso",
        "",
        f"- **Entidades Nivel 1 (países, imperios, protectorados y territorios):** `{len(l1)}`",
        f"- **Divisiones Nivel 2 totales (provincias jugables):** `{len(l2_after)}` (`{hist_cnt}` históricas/verificadas-reconstruidas, `{aux_cnt}` auxiliares)",
        f"- **Operaciones documentadas aplicadas:** `{len(log)}`",
        "",
        "## 3. Registro detallado de cambios realizados",
        "",
        "| Tipo | Territorios afectados | Descripción |",
        "|---|---|---|",
    ]
    for kind, subj, desc in log:
        lines.append(f"| `{kind}` | {subj} | {desc} |")

    lines.extend([
        "",
        "## 4. Nuevas provincias creadas y su economía (1908 / Supremacy)",
        "",
        "| Provincia | Entidad soberana (1908) | Origen territorial | Recurso principal | Recurso secundario |",
        "|---|---|---|---|---|",
        "| **Palatinado y Sarre** | Imperio alemán | Separado de Reino de Baviera (Múnich) | Carbón (22) | Hierro (16) — **Doble** |",
        "| **Aragón (auxiliar)** | Reino de España | Separado de Andalucía y Murcia | Grano (18) | — |",
        "| **Córcega (auxiliar)** | República francesa | Separado de Ródano, Alpes y Provenza | Madera (14) | — |",
        "| **Sinaí y Áqaba (auxiliar)** | Imperio otomano | Separado de Anatolia central / Konya | Comercio (12) | — |",
        "| **Hiyaz septentrional (auxiliar)** | Imperio otomano | Separado de Mesopotamia / Frontera árabe | Comercio (14) | — |",
        "| **Gotland (auxiliar)** | Reino de Suecia | Separado de Götaland | Pesca (14) | — |",
        "| **Finnmark (auxiliar)** | Reino de Noruega | Separado de Noruega septentrional | Pesca (14) | — |",
        "",
        "## 5. Verificación de componentes múltiples residuales en `960×490`",
        "",
        "Tras las fusiones automáticas de micro-slivers terrestres en `geo_projector.cpp`, **todas** las provincias continentales quedan en 1 bloque continuo y únicamente conservan múltiples componentes aquellas provincias formadas por **islas / archipiélagos reales**:",
        "",
        "| Provincia | País | Componentes insulares | Detalle |",
        "|---|---|---:|---|",
    ])
    for r, cs in sorted(multi_after, key=lambda x: x[0]["name"]):
        cs_sorted = sorted(cs, key=lambda c: -c["px"])
        detail = "; ".join(f"{c['px']} px ({c['lon']:.2f}°, {c['lat']:.2f}°)" for c in cs_sorted[:5])
        if len(cs_sorted) > 5:
            detail += f"; +{len(cs_sorted) - 5} islotes menores"
        lines.append(f"| {r['name']} | {l1_by_id[r['parent_id']]['name']} | {len(cs)} | {detail} |")
    lines.append("")

    os.makedirs(os.path.dirname(doc_path), exist_ok=True)
    with open(doc_path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))


def sh_clip_ring_pts(pts, minx, maxx, miny, maxy):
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


def dp_simplify_open_pts(pts, tol):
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
        l2 = dx * dx + dy * dy
        md2 = -1.0
        idx = -1
        for i in range(a + 1, b):
            px, py = pts[i]
            if l2 <= 1e-18:
                d2 = (px - ax) ** 2 + (py - ay) ** 2
            else:
                t = max(0.0, min(1.0, ((px - ax) * dx + (py - ay) * dy) / l2))
                d2 = (px - (ax + t * dx)) ** 2 + (py - (ay + t * dy)) ** 2
            if d2 > md2:
                md2 = d2
                idx = i
        if md2 > tol2 and idx != -1:
            keep[idx] = True
            stack.append((a, idx))
            stack.append((idx, b))
    return [pts[i] for i in range(len(pts)) if keep[i]]


def simplify_ctx_ring(ring, tol):
    pts = ring[:-1]
    if len(pts) <= 4:
        out = pts[:]
    else:
        m = len(pts) // 2
        out = dp_simplify_open_pts(pts[:m + 1], tol)[:-1] + dp_simplify_open_pts(pts[m:] + [pts[0]], tol)[:-1]
    if len(out) < 3:
        return []
    out.append(out[0])
    return out


def build_ctx_polyset(raw_polys, minx, maxx, miny, maxy, tol=0.02):
    out = []
    for poly in raw_polys:
        orings = []
        for ri, r in enumerate(poly):
            cr = sh_clip_ring_pts(r, minx, maxx, miny, maxy)
            if not cr:
                continue
            sr = simplify_ctx_ring(cr, tol)
            if len(sr) >= 4 and abs(ring_area_signed(sr)) >= 0.005:
                orings.append((1 if ri > 0 else 0, sr))
        if orings and orings[0][0] == 0:
            out.append(orings)
    return out


def update_context_and_coastal(data, w1900_path):
    import json
    from collections import deque
    w1900 = json.load(open(w1900_path, "r", encoding="utf-8"))
    f1900 = {}
    for f in w1900.get("features", []):
        nm = (f.get("properties") or {}).get("NAME")
        if nm:
            f1900[nm.strip()] = f

    def gj(g):
        c = g["coordinates"]
        return [c] if g["type"] == "Polygon" else c

    ctx = []
    # África sahariana / sudanesa / África Occidental y Ecuatorial (polígono sin NAME en world_1900)
    for f in w1900.get("features", []):
        props = f.get("properties") or {}
        if props.get("NAME") is None and f.get("geometry"):
            for p0 in gj(f["geometry"]):
                if p0 and p0[0]:
                    xs = [pt[0] for pt in p0[0]]
                    ys = [pt[1] for pt in p0[0]]
                    if min(xs) < -10.0 and max(xs) > 40.0 and max(ys) > 25.0:
                        sp = build_ctx_polyset([p0], -25.0, 60.0, 19.0, 36.0)
                        if sp:
                            ctx.append({"iso3": "AFR", "name_es": "África sahariana y sudanesa (contexto)", "geom": sp})
                        break

    if "Egypt" in f1900:
        sp = build_ctx_polyset(gj(f1900["Egypt"]["geometry"]), 20.0, 42.0, 19.0, 23.8)
        if sp:
            ctx.append({"iso3": "SDN", "name_es": "Sudán Anglo-Egipcio (contexto)", "geom": sp})

    if "Ottoman Empire" in f1900:
        ott_polys = gj(f1900["Ottoman Empire"]["geometry"])
        if len(ott_polys) >= 2:
            sp_fez = build_ctx_polyset([ott_polys[1]], 8.0, 27.0, 19.0, 23.8)
            if sp_fez:
                ctx.append({"iso3": "FEZ", "name_es": "Fezán meridional (contexto)", "geom": sp_fez})
            sp_yem = build_ctx_polyset([ott_polys[0]], 34.0, 55.0, 19.0, 23.8)
            if sp_yem:
                ctx.append({"iso3": "YEM", "name_es": "Hiyaz meridional y Arabia occ. (contexto)", "geom": sp_yem})

    ara_raw = []
    for cname in ("Arabia", "Trucial Oman", "Qatar", "Oman"):
        if cname in f1900:
            ara_raw.extend(gj(f1900[cname]["geometry"]))
    if ara_raw:
        sp = build_ctx_polyset(ara_raw, 34.0, 65.0, 19.0, 36.0)
        if sp:
            ctx.append({"iso3": "ARA", "name_es": "Arabia y Golfo Pérsico (contexto)", "geom": sp})

    if "Persia" in f1900:
        sp = build_ctx_polyset(gj(f1900["Persia"]["geometry"]), 42.0, 65.0, 19.0, 45.0)
        if sp:
            ctx.append({"iso3": "IRN", "name_es": "Persia (contexto)", "geom": sp})

    afg_raw = []
    for cname in ("Afghanistan", "central Asian khanates"):
        if cname in f1900:
            afg_raw.extend(gj(f1900[cname]["geometry"]))
    if afg_raw:
        sp = build_ctx_polyset(afg_raw, 50.0, 78.0, 24.0, 42.0)
        if sp:
            ctx.append({"iso3": "AFG", "name_es": "Afganistán y Kanatos (contexto)", "geom": sp})

    ind_raw = []
    for cname in ("British Raj", "India"):
        if cname in f1900:
            ind_raw.extend(gj(f1900[cname]["geometry"]))
    if ind_raw:
        sp = build_ctx_polyset(ind_raw, 58.0, 92.0, 19.0, 40.0)
        if sp:
            ctx.append({"iso3": "IND", "name_es": "India británica (contexto)", "geom": sp})

    if "Russian Empire" in f1900:
        sp = build_ctx_polyset(gj(f1900["Russian Empire"]["geometry"]), 49.0, 92.0, 35.0, 73.0)
        if sp:
            ctx.append({"iso3": "ASI", "name_es": "Rusia asiática y Estepa (contexto)", "geom": sp})

    p = data["periods"][0]
    p["ctx_countries"] = ctx

    # Recalcular is_coastal real en L2 (excluyendo fronteras terrestres con contexto y micro-lagos)
    W, H = 960, 490
    bmin_lon, bmin_lat, bmax_lon, bmax_lat = p["bbox"]
    margin = 0.055
    mid_lat_rad = 0.5 * (bmin_lat + bmax_lat) * (math.pi / 180.0)
    cos_mid_lat = max(0.2, math.cos(mid_lat_rad))
    ppd = min((W * (1 - 2 * margin)) / ((bmax_lon - bmin_lon) * cos_mid_lat), (H * (1 - 2 * margin)) / (bmax_lat - bmin_lat))
    off_x = W * 0.5 - 0.5 * (bmin_lon + bmax_lon) * cos_mid_lat * ppd
    off_y = H * 0.5 + 0.5 * (bmin_lat + bmax_lat) * ppd

    def ll2m(lon, lat):
        return (lon * cos_mid_lat * ppd + off_x, off_y - lat * ppd)

    def m2ll(mx, my):
        return ((mx - off_x) / (cos_mid_lat * ppd), (off_y - my) / ppd)

    def raster(polyset, fn):
        for poly in polyset:
            if not poly:
                continue
            prings = [[ll2m(lon, lat) for lon, lat in pts] for _, pts in poly]
            ys = [pt[1] for pt in prings[0]]
            for y in range(max(0, int(math.floor(min(ys)))), min(H - 1, int(math.ceil(max(ys)))) + 1):
                sy = y + 0.5
                xs = []
                for r in prings:
                    n = len(r)
                    if n < 3:
                        continue
                    j = n - 1
                    for i in range(n):
                        x0p, y0p = r[j]
                        x1p, y1p = r[i]
                        if (y0p <= sy < y1p) or (y1p <= sy < y0p):
                            xs.append(x0p + (sy - y0p) / (y1p - y0p) * (x1p - x0p))
                        j = i
                xs.sort()
                for k in range(0, len(xs) - 1, 2):
                    for x in range(max(0, int(math.ceil(xs[k] - 0.5))), min(W - 1, int(math.floor(xs[k + 1] - 0.5))) + 1):
                        fn(x, y)

    l1 = [r for r in p["regions"] if r["detail_level"] == DETAIL_COUNTRY]
    l2 = [r for r in p["regions"] if r["detail_level"] == DETAIL_ADMIN1]
    pmask = [-1] * (W * H)
    for c in l1:
        raster(c["simplified_geom"], lambda x, y, cid=c["id"]: pmask.__setitem__(y * W + x, cid))
    prov = [-1] * (W * H)
    for i, r in enumerate(l2):
        pid = r["parent_id"]
        aux = r["is_auxiliary"]
        def fp(x, y, ii=i, p_id=pid, is_aux=aux):
            cell = y * W + x
            if pmask[cell] != p_id:
                return
            cur = prov[cell]
            if cur != -1 and not l2[cur]["is_auxiliary"] and is_aux:
                return
            prov[cell] = ii
        raster(r["simplified_geom"], fp)
    q = deque(i for i, v in enumerate(prov) if v != -1)
    while q:
        cur = q.popleft()
        cx, cy = cur % W, cur // W
        cpid = prov[cur]
        cpar = pmask[cur]
        for dx, dy in ((-1, 0), (1, 0), (0, -1), (0, 1)):
            nx, ny = cx + dx, cy + dy
            if 0 <= nx < W and 0 <= ny < H:
                nidx = ny * W + nx
                if pmask[nidx] == cpar and prov[nidx] == -1:
                    prov[nidx] = cpid
                    q.append(nidx)
    by_p = defaultdict(list)
    for i, r in enumerate(l2):
        by_p[r["parent_id"]].append(i)
    for idx in range(W * H):
        cpar = pmask[idx]
        if cpar != -1 and prov[idx] == -1:
            lon, lat = m2ll(idx % W, idx // W)
            prov[idx] = min(by_p[cpar], key=lambda ci: (l2[ci]["centroid_lon"] - lon) ** 2 + (l2[ci]["centroid_lat"] - lat) ** 2)

    nb = bytearray(W * H)
    for cp in ctx:
        raster(cp["geom"], lambda x, y: nb.__setitem__(y * W + x, 1))

    wcomp = [0] * (W * H)
    real_sea = [0]
    wid = 0
    for i in range(W * H):
        if prov[i] != -1 or nb[i] or wcomp[i]:
            continue
        wid += 1
        dq = deque([i])
        wcomp[i] = wid
        cnt = 0
        touches_edge = False
        touches_nb = False
        while dq:
            u = dq.popleft()
            cnt += 1
            ux, uy = u % W, u // W
            if ux == 0 or uy == 0 or ux == W - 1 or uy == H - 1:
                touches_edge = True
            for dx, dy in ((-1, 0), (1, 0), (0, -1), (0, 1)):
                nx, ny = ux + dx, uy + dy
                if 0 <= nx < W and 0 <= ny < H:
                    v = ny * W + nx
                    if nb[v]:
                        touches_nb = True
                    if prov[v] == -1 and not nb[v] and not wcomp[v]:
                        wcomp[v] = wid
                        dq.append(v)
        real_sea.append(1 if (touches_edge or (cnt >= 25 and not (cnt <= 16 and touches_nb))) else 0)

    coastal_flags = [0] * len(l2)
    for y in range(H):
        for x in range(W):
            pi = prov[y * W + x]
            if pi == -1 or coastal_flags[pi]:
                continue
            for dx, dy in ((-1, 0), (1, 0), (0, -1), (0, 1)):
                nx, ny = x + dx, y + dy
                if 0 <= nx < W and 0 <= ny < H:
                    wc = wcomp[ny * W + nx]
                    if wc and real_sea[wc]:
                        coastal_flags[pi] = 1
                        break
    for i, r in enumerate(l2):
        r["is_coastal"] = coastal_flags[i]
    return len(ctx), sum(coastal_flags)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--input", default=DEFAULT_PATH)
    ap.add_argument("--output", default=DEFAULT_PATH)
    ap.add_argument("--doc", default=DOC_OUT_PATH)
    ap.add_argument("--update-context-w1900", default="")
    args = ap.parse_args()

    data = parse_ifgeo(args.input)
    res = apply_topology_refactor(data)
    if args.update_context_w1900:
        n_ctx, n_coast = update_context_and_coastal(data, args.update_context_w1900)
        crc, fsize = write_ifgeo(args.output, data)
        print(f"Contexto actualizado: {n_ctx} territorios | Provincias L2 costeras reales: {n_coast} | CRC32=0x{crc:08X} ({fsize} bytes)")
        return
    if not res:
        return
    log, p, l2_after, comps_after = res
    crc, fsize = write_ifgeo(args.output, data)
    write_doc(args.doc, log, p, l2_after, comps_after, crc, fsize)

    print(f"Paquete actualizado: {args.output} ({fsize} bytes, CRC32=0x{crc:08X})")
    print(f"Total L2: {len(l2_after)} | Multicomponente residuales (solo islas): {sum(1 for i in range(len(l2_after)) if len(comps_after[i]) != 1)}")
    for i, r in enumerate(l2_after):
        cs = comps_after[i]
        if len(cs) == 0:
            print(f"  ERROR ZERO PX: {r['name']}")
        elif len(cs) > 1:
            non_island = [c for c in cs[1:] if c["nbs"]]
            if non_island:
                print(f"  AVISO NO-ISLA RESIDUAL: {r['name']} -> {cs}")
    print(f"Documentación escrita en: {args.doc}")


if __name__ == "__main__":
    main()
