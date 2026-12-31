#include "engine/geo/geo_economy_bridge.hpp"

#include <algorithm>
#include <cstring>
#include <string>
#include <unordered_map>

namespace engine::geo {

namespace {

const GeoRegion* find_region_by_id(const RealScenarioPeriod& period, std::uint32_t id) noexcept {
    if (id == kInvalidGeoId) return nullptr;
    if (id < period.regions.size() && period.regions[id].id == id) {
        return &period.regions[id];
    }
    for (const GeoRegion& r : period.regions) {
        if (r.id == id) return &r;
    }
    return nullptr;
}

std::uint8_t importance_for(economy::ResourceId rid, economy::ResourceSubtype st) noexcept {
    // Jerarquía estratégica basada en Supremacy 1914:
    // Tier 3 (CRÍTICO): Grano y Petróleo (sostenimiento de tropas/moral + mecanización/marina tardía)
    // Tier 2 (ALTO):    Hierro, Madera, Carbón y Gas (infraestructura, ferrocarriles, fábricas, energía)
    // Tier 1 (MEDIO):   Pesca y Comercio general
    if (st == economy::ResourceSubtype::Grain || st == economy::ResourceSubtype::Oil ||
        rid == economy::ResourceId::Grain || rid == economy::ResourceId::Oil) {
        return 3U;
    }
    if (st == economy::ResourceSubtype::IronOre || st == economy::ResourceSubtype::Timber ||
        st == economy::ResourceSubtype::Coal || st == economy::ResourceSubtype::Gas ||
        rid == economy::ResourceId::Iron || rid == economy::ResourceId::Wood ||
        rid == economy::ResourceId::Coal || rid == economy::ResourceId::Gas) {
        return 2U;
    }
    return 1U;
}

struct Hist1908ResSpec {
    const char* name_substr;
    economy::ResourceId primary_res;
    economy::ResourceSubtype primary_sub;
    std::int64_t primary_base;
    bool is_double;
    economy::ResourceId secondary_res;
    economy::ResourceSubtype secondary_sub;
    std::int64_t secondary_base;
};

// Asignación histórica documentada de Europa, Norte de África, Anatolia y Levante (1908)
// combinada con la jerarquía de recursos de Supremacy 1914.
// Regla: TODA provincia produce 1 recurso principal; las grandes potencias industriales,
// agrícolas o energéticas históricas de 1908 producen DOBLE fuente del MISMO recurso (2x).
bool apply_historical_1908_resource(
    const GeoRegion& reg,
    const world::Province& wp,
    std::int32_t global_pct,
    bool has_active_mine,
    std::int32_t active_bonus_pct,
    economy::ProvinceEconomy& pe) noexcept {
    using R = economy::ResourceId;
    using S = economy::ResourceSubtype;

    static constexpr Hist1908ResSpec kTable[] = {
        // --- IMPERIO ALEMÁN (OHM 1908) ---
        {"Provincia del Rin",            R::Coal,  S::Coal,     28, true,  R::Coal,  S::Coal,     28}, // Cuenca del Ruhr (2x Carbón)
        {"Westfalia",                    R::Coal,  S::Coal,     26, true,  R::Coal,  S::Coal,     26}, // Cuenca del Ruhr (2x Carbón)
        {"Alsacia y Lorena",             R::Iron,  S::IronOre,  28, true,  R::Iron,  S::IronOre,  28}, // Minette de Lorena (2x Hierro)
        {"Provincia de Silesia",         R::Coal,  S::Coal,     26, true,  R::Coal,  S::Coal,     26}, // Alta Silesia (2x Carbón)
        {"Reino de Sajonia",             R::Coal,  S::Coal,     20, true,  R::Coal,  S::Coal,     20}, // Industria textil/maquinaria
        {"Provincia de Sajonia",         R::Grain, S::Grain,    22, false, R::Grain, S::Grain,     0}, // Magdeburgo (remolacha/grano)
        {"Brandeburgo",                  R::Money, S::Commerce, 22, true,  R::Money, S::Commerce, 22}, // Berlín imperial
        {"Prusia Oriental",              R::Grain, S::Grain,    24, false, R::Grain, S::Grain,     0}, // Granero junker
        {"Prusia Occidental",            R::Grain, S::Grain,    20, false, R::Grain, S::Grain,     0},
        {"Posen",                        R::Grain, S::Grain,    22, false, R::Grain, S::Grain,     0},
        {"Pomerania",                    R::Fish,  S::Fish,     18, false, R::Fish,  S::Fish,      0}, // Báltico
        {"Schleswig-Holstein",           R::Fish,  S::Fish,     18, false, R::Fish,  S::Fish,      0}, // Kiel / Mar del Norte
        {"Mecklemburgo-Schwerin",        R::Grain, S::Grain,    18, false, R::Grain, S::Grain,     0},
        {"Mecklemburgo-Strelitz",        R::Wood,  S::Timber,   16, false, R::Wood,  S::Timber,    0},
        {"Hannover",                     R::Gas,   S::Gas,      16, true,  R::Gas,   S::Gas,      16}, // Gas natural / hulla del norte (2x Gas)
        {"Oldenburgo",                   R::Fish,  S::Fish,     16, false, R::Fish,  S::Fish,      0},
        {"Baviera",                      R::Wood,  S::Timber,   22, true,  R::Wood,  S::Timber,   22}, // Bosques del sur (2x Madera)
        {"Palatinado y Sarre",           R::Coal,  S::Coal,     22, true,  R::Coal,  S::Coal,     22}, // Cuenca hullera del Sarre (2x Carbón)
        {"Wurtemberg",                   R::Wood,  S::Timber,   18, false, R::Wood,  S::Timber,    0},
        {"Baden",                        R::Wood,  S::Timber,   18, false, R::Wood,  S::Timber,    0},
        {"Hesse-Nassau",                 R::Iron,  S::IronOre,  18, false, R::Iron,  S::IronOre,   0}, // Lahn-Dill / Fráncfort
        {"Gran Ducado de Hesse",         R::Grain, S::Grain,    16, false, R::Grain, S::Grain,     0},

        // --- IMPERIO AUSTROHÚNGARO (OHM 1908) ---
        {"Reino de Bohemia",             R::Coal,  S::Coal,     24, true,  R::Coal,  S::Coal,     24}, // Skoda / Kladno (2x Carbón)
        {"Moravia",                      R::Coal,  S::Coal,     20, false, R::Coal,  S::Coal,      0}, // Ostrava
        {"Silesia austríaca",            R::Gas,   S::Gas,      16, false, R::Gas,   S::Gas,       0}, // Gas de coquería de Karviná
        {"Galicia y Lodomeria",          R::Oil,   S::Oil,      16, true,  R::Oil,   S::Oil,      16}, // Boryslav (2x Petróleo)
        {"Reino de Hungría",             R::Grain, S::Grain,    28, true,  R::Grain, S::Grain,    28}, // Llanura panónica (2x Grano)
        {"Croacia-Eslavonia",            R::Wood,  S::Timber,   18, false, R::Wood,  S::Timber,    0},
        {"Estiria",                      R::Iron,  S::IronOre,  22, false, R::Iron,  S::IronOre,   0}, // Erzberg
        {"Baja Austria",                 R::Money, S::Commerce, 22, true,  R::Money, S::Commerce, 22}, // Viena imperial
        {"Alta Austria",                 R::Wood,  S::Timber,   18, false, R::Wood,  S::Timber,    0},
        {"Salzburgo",                    R::Wood,  S::Timber,   16, false, R::Wood,  S::Timber,    0},
        {"Tirol",                        R::Wood,  S::Timber,   18, false, R::Wood,  S::Timber,    0},
        {"Carintia",                     R::Iron,  S::IronOre,  16, false, R::Iron,  S::IronOre,   0},
        {"Carniola",                     R::Wood,  S::Timber,   16, false, R::Wood,  S::Timber,    0},
        {"Bucovina",                     R::Wood,  S::Timber,   16, false, R::Wood,  S::Timber,    0},
        {"Dalmacia",                     R::Fish,  S::Fish,     16, false, R::Fish,  S::Fish,      0},

        // --- IMPERIO RUSO (OHM + auxiliares) ---
        {"Transcaucasia",                R::Oil,   S::Oil,      26, true,  R::Oil,   S::Oil,      26}, // Bakú (2x Petróleo)
        {"Ucrania oriental",             R::Coal,  S::Coal,     28, true,  R::Coal,  S::Coal,     28}, // Donbás (2x Carbón)
        {"Ucrania del Dniéper",          R::Grain, S::Grain,    28, true,  R::Grain, S::Grain,    28}, // Tierra Negra (2x Grano)
        {"Volinia / Podolia",            R::Grain, S::Grain,    24, false, R::Grain, S::Grain,     0},
        {"Táurida",                      R::Grain, S::Grain,    22, true,  R::Grain, S::Grain,    22}, // Crimea (2x Grano)
        {"Chernígov",                    R::Grain, S::Grain,    20, false, R::Grain, S::Grain,     0},
        {"Besarabia",                    R::Grain, S::Grain,    20, false, R::Grain, S::Grain,     0},
        {"Polonia del Congreso",         R::Coal,  S::Coal,     22, true,  R::Coal,  S::Coal,     22}, // Łódź / Dąbrowa (2x Carbón)
        {"Moscovia central",             R::Money, S::Commerce, 22, true,  R::Money, S::Commerce, 22}, // Moscú imperial
        {"Ingria / San Petersburgo",     R::Money, S::Commerce, 22, true,  R::Money, S::Commerce, 22}, // Capital naval e industrial
        {"Tierra Negra central",         R::Grain, S::Grain,    26, false, R::Grain, S::Grain,     0},
        {"Estepa del Don",               R::Grain, S::Grain,    24, false, R::Grain, S::Grain,     0},
        {"Cáucaso Norte / Kubán",        R::Grain, S::Grain,    22, true,  R::Grain, S::Grain,    22}, // Kubán (2x Grano)
        {"Volga inferior",               R::Gas,   S::Gas,      18, false, R::Gas,   S::Gas,       0}, // Cuenca de gas de Sarátov/Astracán
        {"Volga superior",               R::Wood,  S::Timber,   20, false, R::Wood,  S::Timber,    0},
        {"Rusia septentrional",          R::Wood,  S::Timber,   26, false, R::Wood,  S::Timber,    0},
        {"Bielorrusia occidental",       R::Wood,  S::Timber,   20, false, R::Wood,  S::Timber,    0},
        {"Lituania / Vilna",             R::Wood,  S::Timber,   18, false, R::Wood,  S::Timber,    0},
        {"Gobernaciones bálticas",       R::Wood,  S::Timber,   18, true,  R::Wood,  S::Timber,   18}, // Riga / Tallin (2x Madera)

        // --- IMPERIO OTOMANO ---
        {"Mesopotamia",                  R::Oil,   S::Oil,      14, true,  R::Oil,   S::Oil,      14}, // Mosul/Bagdad (2x Petróleo)
        {"Anatolia noroccidental",       R::Coal,  S::Coal,     18, true,  R::Coal,  S::Coal,     18}, // Zonguldak (2x Carbón)
        {"Anatolia occidental / Esmirna",R::Grain, S::Grain,    20, false, R::Grain, S::Grain,     0},
        {"Anatolia central / Konya",     R::Grain, S::Grain,    22, false, R::Grain, S::Grain,     0},
        {"Anatolia póntica",             R::Wood,  S::Timber,   18, false, R::Wood,  S::Timber,    0},
        {"Cilicia y Capadocia",          R::Gas,   S::Gas,      14, false, R::Gas,   S::Gas,       0}, // Yacimientos anatolios de gas
        {"Anatolia oriental",            R::Iron,  S::IronOre,  14, false, R::Iron,  S::IronOre,   0},
        {"Macedonia y Tracia otomana",   R::Grain, S::Grain,    18, true,  R::Grain, S::Grain,    18}, // Tracia/Salónica (2x Grano)
        {"Valiato de Kosovo",            R::Iron,  S::IronOre,  14, false, R::Iron,  S::IronOre,   0},
        {"Rumelia occidental",           R::Wood,  S::Timber,   16, false, R::Wood,  S::Timber,    0},
        {"Archipélago Egeo",             R::Fish,  S::Fish,     14, false, R::Fish,  S::Fish,      0},
        {"Levante / Siria",              R::Grain, S::Grain,    18, false, R::Grain, S::Grain,     0},
        {"Palestina",                    R::Grain, S::Grain,    14, false, R::Grain, S::Grain,     0},
        {"Sinaí y Áqaba",                R::Money, S::Commerce, 12, false, R::Money, S::Commerce,  0},
        {"Hiyaz septentrional",          R::Money, S::Commerce, 14, false, R::Money, S::Commerce,  0}, // Ferrocarril del Hiyaz (1908)
        {"Tripolitania",                 R::Fish,  S::Fish,     12, false, R::Fish,  S::Fish,      0},
        {"Cirenaica",                    R::Grain, S::Grain,    12, false, R::Grain, S::Grain,     0},

        // --- REPÚBLICA FRANCESA ---
        {"Norte y Normandía",            R::Coal,  S::Coal,     24, true,  R::Coal,  S::Coal,     24}, // Nord-Pas-de-Calais (2x Carbón)
        {"Champaña y Lorena fr.",        R::Iron,  S::IronOre,  26, true,  R::Iron,  S::IronOre,  26}, // Cuenca de Briey-Longwy (2x Hierro)
        {"Isla de Francia",              R::Grain, S::Grain,    24, true,  R::Grain, S::Grain,    24}, // París y Beauce (2x Grano)
        {"Bretaña y Loira",              R::Fish,  S::Fish,     20, false, R::Fish,  S::Fish,      0},
        {"Borgoña y Franco Condado",     R::Wood,  S::Timber,   18, false, R::Wood,  S::Timber,    0},
        {"Aquitania y Gascuña",          R::Gas,   S::Gas,      16, true,  R::Gas,   S::Gas,      16}, // Cuenca de Lacq (2x Gas)
        {"Ródano, Alpes y Provenza",     R::Money, S::Commerce, 20, true,  R::Money, S::Commerce, 20}, // Lyon / Marsella (2x Comercio)
        {"Córcega",                      R::Wood,  S::Timber,   14, false, R::Wood,  S::Timber,    0},
        {"Occitania y Languedoc",        R::Grain, S::Grain,    20, false, R::Grain, S::Grain,     0},

        // --- REINO UNIDO ---
        {"Inglaterra y Gales",           R::Coal,  S::Coal,     30, true,  R::Coal,  S::Coal,     30}, // Gales del Sur (2x Carbón)
        {"Escocia",                      R::Gas,   S::Gas,      18, false, R::Gas,   S::Gas,       0}, // Gas de esquisto y fábricas de Clyde
        {"Irlanda: Úlster",              R::Iron,  S::IronOre,  16, false, R::Iron,  S::IronOre,   0}, // Astilleros de Belfast
        {"Irlanda: Leinster",            R::Grain, S::Grain,    18, false, R::Grain, S::Grain,     0},
        {"Irlanda: Munster",             R::Fish,  S::Fish,     16, false, R::Fish,  S::Fish,      0},

        // --- REINO DE ITALIA ---
        {"Piamonte, Liguria",            R::Iron,  S::IronOre,  22, true,  R::Iron,  S::IronOre,  22}, // Triángulo industrial (2x Hierro)
        {"Véneto y Emilia",              R::Grain, S::Grain,    22, true,  R::Grain, S::Grain,    22}, // Valle del Po (2x Grano)
        {"Toscana, Umbría",              R::Iron,  S::IronOre,  18, false, R::Iron,  S::IronOre,   0}, // Elba / minería toscana
        {"Lacio y Abruzos",              R::Gas,   S::Gas,      14, false, R::Gas,   S::Gas,       0}, // Gas del Lacio/Abruzos
        {"Nápoles y Apulia",             R::Grain, S::Grain,    20, false, R::Grain, S::Grain,     0},
        {"Cerdeña",                      R::Iron,  S::IronOre,  14, false, R::Iron,  S::IronOre,   0},
        {"Sicilia y Calabria",           R::Fish,  S::Fish,     18, false, R::Fish,  S::Fish,      0},

        // --- REINO DE ESPAÑA ---
        {"Galicia, Asturias y León",     R::Coal,  S::Coal,     20, false, R::Coal,  S::Coal,      0}, // Cuenca minera asturiana
        {"Vascongadas y Navarra",        R::Iron,  S::IronOre,  22, false, R::Iron,  S::IronOre,   0}, // Vizcaya / Bilbao
        {"Aragón",                       R::Gas,   S::Gas,      14, false, R::Gas,   S::Gas,       0}, // Valle del Ebro
        {"Cataluña",                     R::Money, S::Commerce, 18, true,  R::Money, S::Commerce, 18}, // Industria textil Barcelona (2x Comercio)
        {"Castilla y Extremadura",       R::Grain, S::Grain,    22, false, R::Grain, S::Grain,     0}, // Meseta cerealista
        {"Levante y Baleares",           R::Fish,  S::Fish,     16, false, R::Fish,  S::Fish,      0},
        {"Andalucía y Murcia",           R::Iron,  S::IronOre,  16, true,  R::Iron,  S::IronOre,  16}, // Riotinto / Cartagena (2x Hierro)

        // --- PORTUGAL, BENELUX, SUIZA ---
        {"Portugal septentrional",       R::Wood,  S::Timber,   16, false, R::Wood,  S::Timber,    0},
        {"Portugal meridional",          R::Fish,  S::Fish,     16, false, R::Fish,  S::Fish,      0},
        {"Flandes",                      R::Grain, S::Grain,    18, true,  R::Grain, S::Grain,    18}, // Llanura flamenca (2x Grano)
        {"Valonia",                      R::Coal,  S::Coal,     24, true,  R::Coal,  S::Coal,     24}, // Charleroi / Lieja (2x Carbón)
        {"Países Bajos N.",              R::Gas,   S::Gas,      16, true,  R::Gas,   S::Gas,      16}, // Groningen (2x Gas)
        {"Países Bajos S.",              R::Money, S::Commerce, 20, true,  R::Money, S::Commerce, 20}, // Róterdam (2x Comercio)
        {"Luxemburgo",                   R::Iron,  S::IronOre,  18, false, R::Iron,  S::IronOre,   0}, // Cuenca siderúrgica
        {"Suiza occidental",             R::Money, S::Commerce, 18, false, R::Money, S::Commerce,  0},
        {"Suiza oriental",               R::Wood,  S::Timber,   18, false, R::Wood,  S::Timber,    0},

        // --- ESCANDINAVIA Y FINLANDIA ---
        {"Jutlandia",                    R::Grain, S::Grain,    18, false, R::Grain, S::Grain,     0},
        {"Islas danesas",                R::Fish,  S::Fish,     16, false, R::Fish,  S::Fish,      0},
        {"Noruega septentrional",        R::Fish,  S::Fish,     20, false, R::Fish,  S::Fish,      0}, // Lofoten
        {"Finnmark",                     R::Fish,  S::Fish,     14, false, R::Fish,  S::Fish,      0}, // Ártico / Varanger
        {"Noruega occidental",           R::Fish,  S::Fish,     18, false, R::Fish,  S::Fish,      0},
        {"Noruega oriental",             R::Wood,  S::Timber,   20, false, R::Wood,  S::Timber,    0},
        {"Norrland",                     R::Iron,  S::IronOre,  26, true,  R::Iron,  S::IronOre,  26}, // Kiruna / Gällivare (2x Hierro)
        {"Svealand",                     R::Iron,  S::IronOre,  20, false, R::Iron,  S::IronOre,   0}, // Bergslagen
        {"Götaland",                     R::Grain, S::Grain,    18, false, R::Grain, S::Grain,     0},
        {"Gotland",                      R::Fish,  S::Fish,     14, false, R::Fish,  S::Fish,      0}, // Isla báltica de Gotland
        {"Ostrobotnia",                  R::Wood,  S::Timber,   20, false, R::Wood,  S::Timber,    0},
        {"Savonia y Carelia",            R::Wood,  S::Timber,   22, false, R::Wood,  S::Timber,    0},
        {"Finlandia suroccidental",      R::Wood,  S::Timber,   18, false, R::Wood,  S::Timber,    0},

        // --- BALCANES ---
        {"Valaquia",                     R::Oil,   S::Oil,      22, true,  R::Oil,   S::Oil,      22}, // Ploiești (2x Petróleo)
        {"Moldavia rumana",              R::Grain, S::Grain,    20, false, R::Grain, S::Grain,     0},
        {"Dobruja",                      R::Gas,   S::Gas,      14, false, R::Gas,   S::Gas,       0}, // Gas del Mar Negro
        {"Serbia septentrional",         R::Grain, S::Grain,    18, false, R::Grain, S::Grain,     0},
        {"Serbia meridional",            R::Iron,  S::IronOre,  14, false, R::Iron,  S::IronOre,   0},
        {"Principado de Montenegro",     R::Wood,  S::Timber,   12, false, R::Wood,  S::Timber,    0},
        {"Bulgaria septentrional",       R::Grain, S::Grain,    18, false, R::Grain, S::Grain,     0},
        {"Rumelia oriental",             R::Wood,  S::Timber,   16, false, R::Wood,  S::Timber,    0},
        {"Tesalia y Grecia N.",          R::Grain, S::Grain,    16, false, R::Grain, S::Grain,     0},
        {"Ática, Peloponeso",            R::Fish,  S::Fish,     16, false, R::Fish,  S::Fish,      0},
        {"Bosnia",                       R::Wood,  S::Timber,   18, false, R::Wood,  S::Timber,    0},
        {"Herzegovina",                  R::Iron,  S::IronOre,  12, false, R::Iron,  S::IronOre,   0},

        // --- NORTE DE ÁFRICA E ISLAS DEL MEDITERRÁNEO ---
        {"Bajo Egipto y Delta",          R::Grain, S::Grain,    24, true,  R::Grain, S::Grain,    24}, // Delta del Nilo (2x Grano)
        {"Alto Egipto",                  R::Grain, S::Grain,    18, false, R::Grain, S::Grain,     0},
        {"Orán",                         R::Iron,  S::IronOre,  14, false, R::Iron,  S::IronOre,   0},
        {"Argel",                        R::Grain, S::Grain,    18, false, R::Grain, S::Grain,     0},
        {"Constantina",                  R::Grain, S::Grain,    16, false, R::Grain, S::Grain,     0},
        {"Túnez septentrional",          R::Grain, S::Grain,    16, false, R::Grain, S::Grain,     0},
        {"Túnez meridional",             R::Iron,  S::IronOre,  12, false, R::Iron,  S::IronOre,   0},
        {"Marruecos septentrional",      R::Grain, S::Grain,    16, false, R::Grain, S::Grain,     0},
        {"Marruecos meridional",         R::Iron,  S::IronOre,  12, false, R::Iron,  S::IronOre,   0},
        {"Chipre",                       R::Iron,  S::IronOre,  12, false, R::Iron,  S::IronOre,   0}, // Cobre/pirita chipriota
        {"Estado de Creta",              R::Fish,  S::Fish,     12, false, R::Fish,  S::Fish,      0},
        {"Malta",                        R::Money, S::Commerce, 12, false, R::Money, S::Commerce,  0}, // Base naval británica

        // --- FALLBACKS DE NIVEL 1 (modo PAÍSES N1) ---
        {"Imperio alemán",               R::Coal,  S::Coal,     32, true,  R::Coal,  S::Coal,     32},
        {"Imperio austrohúngaro",        R::Grain, S::Grain,    28, true,  R::Grain, S::Grain,    28},
        {"Imperio ruso",                 R::Grain, S::Grain,    30, true,  R::Grain, S::Grain,    30},
        {"Imperio otomano",              R::Grain, S::Grain,    24, true,  R::Grain, S::Grain,    24},
        {"República francesa",           R::Iron,  S::IronOre,  28, true,  R::Iron,  S::IronOre,  28},
        {"Reino Unido",                  R::Coal,  S::Coal,     32, true,  R::Coal,  S::Coal,     32},
        {"Reino de Italia",              R::Grain, S::Grain,    24, true,  R::Grain, S::Grain,    24},
        {"Reino de España",              R::Iron,  S::IronOre,  22, true,  R::Iron,  S::IronOre,  22},
        {"Reino de Portugal",            R::Fish,  S::Fish,     16, false, R::Fish,  S::Fish,      0},
        {"Reino de Bélgica",             R::Coal,  S::Coal,     24, true,  R::Coal,  S::Coal,     24},
        {"Países Bajos",                 R::Money, S::Commerce, 20, true,  R::Money, S::Commerce, 20},
        {"Suiza",                        R::Money, S::Commerce, 18, false, R::Money, S::Commerce,  0},
        {"Reino de Dinamarca",           R::Grain, S::Grain,    18, false, R::Grain, S::Grain,     0},
        {"Reino de Noruega",             R::Fish,  S::Fish,     20, false, R::Fish,  S::Fish,      0},
        {"Reino de Suecia",              R::Iron,  S::IronOre,  26, true,  R::Iron,  S::IronOre,  26},
        {"Gran Ducado de Finlandia",     R::Wood,  S::Timber,   22, false, R::Wood,  S::Timber,    0},
        {"Reino de Serbia",              R::Grain, S::Grain,    18, false, R::Grain, S::Grain,     0},
        {"Reino de Rumanía",             R::Oil,   S::Oil,      22, true,  R::Oil,   S::Oil,      22},
        {"Reino de Grecia",              R::Fish,  S::Fish,     16, false, R::Fish,  S::Fish,      0},
        {"Principado de Bulgaria",       R::Grain, S::Grain,    18, false, R::Grain, S::Grain,     0},
        {"Bosnia y Herzegovina",         R::Wood,  S::Timber,   16, false, R::Wood,  S::Timber,    0},
        {"Argelia francesa",             R::Grain, S::Grain,    18, false, R::Grain, S::Grain,     0},
        {"Protectorado de Túnez",        R::Grain, S::Grain,    16, false, R::Grain, S::Grain,     0},
        {"Sultanato de Marruecos",       R::Grain, S::Grain,    16, false, R::Grain, S::Grain,     0},
        {"Jedivato de Egipto",           R::Grain, S::Grain,    24, true,  R::Grain, S::Grain,    24},
    };

    const Hist1908ResSpec* matched = nullptr;
    for (const auto& entry : kTable) {
        if (reg.name.find(entry.name_substr) != std::string::npos) {
            matched = &entry;
            break;
        }
    }

    std::int32_t mod_pct = global_pct;
    if (has_active_mine) {
        mod_pct += std::clamp<std::int32_t>(active_bonus_pct, 0, 200);
    }
    if (wp.is_coastal) {
        mod_pct += 10;
    }
    pe.modifier_pct = std::max<std::int32_t>(10, mod_pct);

    if (matched != nullptr) {
        pe.primary_resource = matched->primary_res;
        pe.primary_subtype = matched->primary_sub;
        pe.base_production = std::max<std::int64_t>(1, matched->primary_base);
        pe.effective_production = std::max<std::int64_t>(
            1, (pe.base_production * static_cast<std::int64_t>(pe.modifier_pct)) / 100LL);
        pe.has_secondary_resource = matched->is_double;
        pe.secondary_resource = pe.primary_resource;
        pe.secondary_subtype = pe.primary_subtype;
        pe.secondary_base_production = matched->is_double ? pe.base_production : 0;
        pe.secondary_production = matched->is_double ? pe.effective_production : 0;
        pe.strategic_importance = importance_for(pe.primary_resource, pe.primary_subtype);
        return true;
    }
    return false;
}

} // namespace

core::Error initialize_real_world_economy(
    const RealScenarioPeriod& period,
    const RealMapContext& ctx,
    const world::WorldMap& world,
    const RealToGameEconomyScale& scale,
    simulation::SimulationManager& sim,
    economy::EconomySystem& out_econ) noexcept {
    if (world.provinces.empty() || world.nations.empty()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Mapa real inválido para inicializar economía");
    }

    const std::int64_t pop_div = std::max<std::int64_t>(10000LL, scale.pop_per_food_consumption);
    const std::int64_t gdp_div = std::max<std::int64_t>(100LL, scale.gdp_mio_per_tax_unit);
    const std::int64_t ind_div = std::max<std::int64_t>(100LL, scale.gva_mio_per_iron_coal);
    const std::int64_t forest_div = std::max<std::int64_t>(50LL, scale.forest_km2_per_wood_unit);
    const std::int64_t crop_div = std::max<std::int64_t>(50LL, scale.crop_km2_per_food_unit);
    const std::int32_t global_pct = std::clamp<std::int32_t>(scale.global_output_scale_pct, 25, 400);

    // Contabilizar recursos naturales reales por región fuente
    struct RegionResourceFlags {
        bool has_coal = false;
        bool has_oil_gas = false;
        bool has_iron_copper = false;
        bool has_active_mine = false;
        double forest_km2 = 0.0;
        double crop_km2 = 0.0;
    };
    std::unordered_map<std::uint32_t, RegionResourceFlags> res_by_region;
    for (const GeoResourceFeature& rf : period.resources) {
        auto apply_to = [&](std::uint32_t rid) {
            if (rid == kInvalidGeoId) return;
            RegionResourceFlags& fl = res_by_region[rid];
            if (rf.category == NaturalResourceCategory::Coal) fl.has_coal = true;
            if (rf.category == NaturalResourceCategory::Oil || rf.category == NaturalResourceCategory::NaturalGas) {
                fl.has_oil_gas = true;
            }
            if (rf.category == NaturalResourceCategory::Iron || rf.category == NaturalResourceCategory::Copper) {
                fl.has_iron_copper = true;
            }
            if (rf.nature == ResourceDataNature::ActiveMine) fl.has_active_mine = true;
            if (rf.category == NaturalResourceCategory::Forestry && rf.has_numeric_value) {
                fl.forest_km2 = std::max(fl.forest_km2, rf.numeric_value);
            }
            if (rf.category == NaturalResourceCategory::Agriculture && rf.has_numeric_value) {
                fl.crop_km2 = std::max(fl.crop_km2, rf.numeric_value);
            }
        };
        apply_to(rf.region_id_l1);
        apply_to(rf.region_id_l2);
    }

    std::unordered_map<std::uint32_t, std::int64_t> split_counts;
    for (const RealProvinceBinding& b : ctx.province_bindings) {
        ++split_counts[b.source_region_id];
    }

    std::vector<economy::ProvinceEconomy> overrides(world.provinces.size());
    std::int64_t total_pop = 0;

    for (std::size_t i = 0; i < world.provinces.size(); ++i) {
        const world::Province& wp = world.provinces[i];
        economy::ProvinceEconomy& pe = overrides[i];
        pe.province_id = wp.id;
        pe.nation_id = wp.nation_id;

        const RealProvinceBinding* bind = ctx.find_binding(wp.id);
        const GeoRegion* reg = (bind != nullptr) ? find_region_by_id(period, bind->source_region_id) : nullptr;
        const std::int64_t splits = (bind != nullptr && split_counts[bind->source_region_id] > 0)
            ? split_counts[bind->source_region_id]
            : 1LL;

        if (reg == nullptr) {
            pe.primary_resource = economy::ResourceId::Grain;
            pe.primary_subtype = economy::ResourceSubtype::Grain;
            pe.base_production = 12;
            pe.modifier_pct = global_pct;
            pe.effective_production = (12 * static_cast<std::int64_t>(global_pct)) / 100LL;
            pe.strategic_importance = 3U;
            pe.tax_income = 14;
            continue;
        }

        const StatField& st_pop = reg->stat(RegionalStatIndex::Population);
        const StatField& st_gdp = reg->stat(RegionalStatIndex::GdpMioEur);
        const StatField& st_ind = reg->stat(RegionalStatIndex::IndustryGvaMioEur);
        const StatField& st_agri = reg->stat(RegionalStatIndex::AgriGvaMioEur);
        const StatField& st_wood = reg->stat(RegionalStatIndex::ForestKm2);
        const StatField& st_crop = reg->stat(RegionalStatIndex::CroplandKm2);

        if (st_pop.known && splits == 1LL) {
            total_pop += static_cast<std::int64_t>(st_pop.value);
        } else if (st_pop.known) {
            total_pop += static_cast<std::int64_t>(st_pop.value) / splits;
        }

        const RegionResourceFlags rflags = res_by_region[reg->id];

        // En el escenario histórico multinacional de 1908 aplicamos la tabla histórica fiel
        // con recursos simples y DOBLES basados en Supremacy 1914.
        bool assigned_1908 = false;
        if (period.is_multi_country) {
            assigned_1908 = apply_historical_1908_resource(
                *reg, wp, global_pct, rflags.has_active_mine, scale.active_deposit_bonus_pct, pe);
        }

        if (!assigned_1908) {
            const double ind_v = st_ind.known ? st_ind.value : 0.0;
            const double agri_v = st_agri.known ? st_agri.value : 0.0;
            const double wood_km2 = st_wood.known ? st_wood.value : rflags.forest_km2;
            const double crop_km2 = st_crop.known ? st_crop.value : rflags.crop_km2;

            std::int64_t base_prod = 10;
            if (rflags.has_oil_gas && rflags.has_active_mine) {
                pe.primary_resource = economy::ResourceId::Oil;
                pe.primary_subtype = economy::ResourceSubtype::Oil;
                base_prod = 9;
            } else if (rflags.has_coal && rflags.has_active_mine) {
                pe.primary_resource = economy::ResourceId::Coal;
                pe.primary_subtype = economy::ResourceSubtype::Coal;
                base_prod = std::max<std::int64_t>(10, static_cast<std::int64_t>(ind_v) / ind_div);
            } else if (wood_km2 / static_cast<double>(forest_div) > crop_km2 / static_cast<double>(crop_div) &&
                       wood_km2 >= 1000.0) {
                pe.primary_resource = economy::ResourceId::Wood;
                pe.primary_subtype = economy::ResourceSubtype::Timber;
                base_prod = std::max<std::int64_t>(8, static_cast<std::int64_t>(wood_km2) / forest_div);
            } else if (ind_v > 12000.0 && (ind_v > agri_v * 15.0)) {
                const bool iron = (rflags.has_iron_copper || (wp.id % 2U == 0U));
                pe.primary_resource = iron ? economy::ResourceId::Iron : economy::ResourceId::Coal;
                pe.primary_subtype = iron ? economy::ResourceSubtype::IronOre : economy::ResourceSubtype::Coal;
                base_prod = std::max<std::int64_t>(8, static_cast<std::int64_t>(ind_v) / ind_div);
            } else if (st_gdp.known && st_gdp.value >= 120000.0 && st_pop.known && st_pop.value >= 1000000.0 &&
                       wp.area_pixels < 40U) {
                pe.primary_resource = economy::ResourceId::Money;
                pe.primary_subtype = economy::ResourceSubtype::Commerce;
                base_prod = std::max<std::int64_t>(10, static_cast<std::int64_t>(st_gdp.value) / gdp_div);
            } else {
                pe.primary_resource = wp.is_coastal ? economy::ResourceId::Fish : economy::ResourceId::Grain;
                pe.primary_subtype = wp.is_coastal ? economy::ResourceSubtype::Fish : economy::ResourceSubtype::Grain;
                if (crop_km2 >= 100.0) {
                    base_prod = std::max<std::int64_t>(10, static_cast<std::int64_t>(crop_km2) / crop_div);
                } else if (st_agri.known) {
                    base_prod = std::max<std::int64_t>(8, static_cast<std::int64_t>(agri_v / 35.0));
                } else {
                    base_prod = 14;
                }
            }

            pe.base_production = std::max<std::int64_t>(1, base_prod / splits);
            std::int32_t mod_pct = global_pct;
            if (rflags.has_active_mine) {
                mod_pct += std::clamp<std::int32_t>(scale.active_deposit_bonus_pct, 0, 200);
            }
            if (wp.is_coastal) {
                mod_pct += 10;
            }
            pe.modifier_pct = std::max<std::int32_t>(10, mod_pct);
            pe.effective_production = std::max<std::int64_t>(
                1, (pe.base_production * static_cast<std::int64_t>(pe.modifier_pct)) / 100LL);
            pe.strategic_importance = importance_for(pe.primary_resource, pe.primary_subtype);
        }

        std::int64_t tax = 18;
        if (st_gdp.known) {
            tax = std::max<std::int64_t>(15, 8LL + static_cast<std::int64_t>(st_gdp.value) / gdp_div);
        } else if (st_pop.known) {
            tax = std::max<std::int64_t>(14, 8LL + static_cast<std::int64_t>(st_pop.value) / 220000LL);
        }
        pe.tax_income = std::max<std::int64_t>(8, (tax * static_cast<std::int64_t>(global_pct)) / (100LL * splits));
    }

    economy::EconomyConfig cfg = {};
    cfg.base_admin_expense_per_province = 6;
    cfg.overexpansion_free_provinces = 16U;
    cfg.corruption_per_extra_province_pct = 1;
    // Reservas iniciales calibradas al ritmo de Supremacy 1914 (margen inicial ~5-7 días
    // para que el comercio exterior impacte desde la primera semana de partida).
    cfg.initial_stock[static_cast<std::size_t>(economy::ResourceId::Grain)] = 240;
    cfg.initial_stock[static_cast<std::size_t>(economy::ResourceId::Fish)]  = 160;
    cfg.initial_stock[static_cast<std::size_t>(economy::ResourceId::Wood)]  = 200;
    cfg.initial_stock[static_cast<std::size_t>(economy::ResourceId::Iron)]  = 160;
    cfg.initial_stock[static_cast<std::size_t>(economy::ResourceId::Coal)]  = 240;
    cfg.initial_stock[static_cast<std::size_t>(economy::ResourceId::Oil)]   = 80;
    cfg.initial_stock[static_cast<std::size_t>(economy::ResourceId::Gas)]   = 100;
    cfg.initial_stock[static_cast<std::size_t>(economy::ResourceId::Money)] = 800;

    // Consumo de materias primas por CI desactivado para evitar doble cobro (estilo Supremacy 1914).
    cfg.ic_consume_raw_materials = false;
    cfg.cg_generates_money = true;
    cfg.base_ic_per_province = 2;
    cfg.ic_per_factory_level = 4;
    cfg.ic_coal_per_10 = 0;
    cfg.ic_iron_per_10 = 0;
    cfg.ic_wood_per_10 = 0;
    cfg.ic_oil_per_10 = 0;
    cfg.ic_gas_per_10 = 0;
    cfg.cg_money_per_ic = 5;
    cfg.supplies_per_ic = 8;
    cfg.initial_supplies_stock = 120;
    cfg.cg_peace_demand_pct = 26;
    cfg.cg_war_demand_pct = 14;
    cfg.min_reserve_days = 3;
    cfg.desired_reserve_days = 10;
    cfg.max_reserve_days = 30;
    cfg.war_reserve_bonus_pct = 50;
    cfg.enable_emergency_debt = true;
    cfg.debt_daily_interest_pct = 2;
    cfg.max_debt_income_days = 15;

    if (total_pop > 0 && !world.provinces.empty()) {
        const std::int64_t avg_food_cons = std::max<std::int64_t>(
            2, (total_pop / pop_div) / static_cast<std::int64_t>(world.provinces.size()));
        const std::int64_t clamped_food = std::clamp<std::int64_t>(avg_food_cons, 2, 5);
        cfg.base_consumption_per_province[static_cast<std::size_t>(economy::ResourceId::Grain)] =
            (clamped_food + 1) / 2;
        cfg.base_consumption_per_province[static_cast<std::size_t>(economy::ResourceId::Fish)] =
            clamped_food / 2;
    }

    return out_econ.initialize_with_provinces(world, sim, cfg, overrides);
}

} // namespace engine::geo
