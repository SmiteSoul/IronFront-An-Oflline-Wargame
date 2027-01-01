#ifndef ENGINE_POLITICS_SCENARIO_1920_HPP
#define ENGINE_POLITICS_SCENARIO_1920_HPP

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "engine/ai/diplomacy_system.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/geo/geo_projector.hpp"
#include "engine/graphics/types.hpp"
#include "engine/politics/historical_politics_system.hpp"
#include "engine/province/province_manager.hpp"
#include "engine/world/world_types.hpp"

namespace engine::politics {

/// Identificador de escenario histórico elegible en el menú principal y modo espectador.
enum class ScenarioId : std::uint8_t {
    Europe1908 = 0,       // Campaña histórica clásica (1908-01-01)
    WorldInFlames1920 = 1 // Posguerra / gripe española / colapso colonial (1920-01-01)
};

inline const char* scenario_short_label_es(ScenarioId id) noexcept {
    switch (id) {
        case ScenarioId::WorldInFlames1920: return "1920";
        case ScenarioId::Europe1908:
        default:                            return "1908";
    }
}

inline const char* scenario_date_badge_es(ScenarioId id) noexcept {
    switch (id) {
        case ScenarioId::WorldInFlames1920: return "ESCENARIO: 1920-01-01";
        case ScenarioId::Europe1908:
        default:                            return "ESCENARIO: 1908-01-01";
    }
}

/// Definición estática de cada una de las 55 naciones de 1920 (Mundo en Llamas).
/// No se añaden micro-islas ni microestados sin provincia propia.
/// Toda antigua colonia, protectorado o mandato es soberano e independiente.
struct NationDef1920 {
    std::uint8_t id;
    const char* name_es;
    const char* capital_es;
    const char* status_es;
    const char* difficulty_es;
    const char* summary_es;
    ai::PoliticalStatus1908 pol_status;
    graphics::Color color;
    graphics::Color accent;
    bool is_major;
    bool former_colony;
};

inline constexpr std::size_t kNationCount1920 = 55U;

inline constexpr std::array<NationDef1920, kNationCount1920> kNations1920 = {{
    {0,  "República de Weimar", "Berlín", "República", "DIFÍCIL",
     "Alemania de posguerra golpeada por la gripe española y la agitación revolucionaria bávara. Mantiene su corazón industrial del Ruhr y Brandeburgo.",
     ai::PoliticalStatus1908::Republic, {104, 114, 128, 255}, {214, 184, 72, 255}, true, false},
    {1,  "República Soviética de Baviera", "Múnich", "República", "DIFÍCIL",
     "República consejista rebelde proclamada en el sur alemán en pleno colapso imperial.",
     ai::PoliticalStatus1908::Republic, {168, 72, 74, 255}, {230, 224, 212, 255}, false, false},
    {2,  "Territorio del Sarre", "Saarbrücken", "República", "MUY DIFÍCIL",
     "Cuenca carbonífera administrada por la Sociedad de Naciones con fuerte autonomía económica.",
     ai::PoliticalStatus1908::Republic, {118, 134, 158, 255}, {228, 228, 224, 255}, false, false},
    {3,  "Ciudad Libre de Danzig", "Danzig", "República", "MUY DIFÍCIL",
     "Puerto báltico autónomo clave entre Weimar y la joven Segunda República Polaca.",
     ai::PoliticalStatus1908::Republic, {174, 78, 84, 255}, {242, 238, 226, 255}, false, false},
    {4,  "República de Austria", "Viena", "República", "DIFÍCIL",
     "Núcleo alpino y danubiano remanente del disuelto Imperio austrohúngaro.",
     ai::PoliticalStatus1908::Republic, {178, 112, 108, 255}, {240, 236, 228, 255}, false, false},
    {5,  "República Checoslovaca", "Praga", "República", "MEDIA",
     "Nueva democracia industrial nacida de Bohemia, Moravia y Silesia austríaca.",
     ai::PoliticalStatus1908::Republic, {108, 146, 174, 255}, {224, 74, 72, 255}, false, false},
    {6,  "Reino de Hungría", "Budapest", "Monarquía", "DIFÍCIL",
     "Hungría tras la disolución imperial y las revueltas de 1919; rica llanura agrícola.",
     ai::PoliticalStatus1908::Monarchy, {122, 156, 112, 255}, {204, 66, 62, 255}, false, false},
    {7,  "Segunda República Polaca", "Varsovia", "República", "MEDIA",
     "Renacida entre Weimar y la Rusia Soviética. En guerra abierta por sus fronteras orientales.",
     ai::PoliticalStatus1908::Republic, {194, 128, 126, 255}, {242, 240, 234, 255}, true, false},
    {8,  "Rusia Soviética (RSFSR)", "Moscú", "República", "DIFÍCIL",
     "Núcleo bolchevique inmerso en una guerra civil total contra múltiples repúblicas y frentes.",
     ai::PoliticalStatus1908::Republic, {158, 66, 66, 255}, {232, 192, 68, 255}, true, false},
    {9,  "República de Ingria del Norte", "San Petersburgo", "República", "MUY DIFÍCIL",
     "Estado efímero báltico-fino en lucha desesperada contra el avance soviético.",
     ai::PoliticalStatus1908::Republic, {186, 166, 86, 255}, {68, 106, 164, 255}, false, false},
    {10, "República de Estonia", "Tallin", "República", "DIFÍCIL",
     "República báltica recién independizada del colapso ruso.",
     ai::PoliticalStatus1908::Republic, {104, 138, 174, 255}, {228, 232, 238, 255}, false, false},
    {11, "República de Lituania", "Kaunas", "República", "DIFÍCIL",
     "Estado báltico independiente entre Polonia, Estonia y Memel.",
     ai::PoliticalStatus1908::Republic, {164, 152, 86, 255}, {66, 126, 74, 255}, false, false},
    {12, "República Popular Bielorrusa", "Minsk", "República", "MUY DIFÍCIL",
     "República proclamada en 1918–1920 atrapada entre Polonia y la Rusia Soviética.",
     ai::PoliticalStatus1908::Republic, {178, 170, 162, 255}, {198, 56, 56, 255}, false, false},
    {13, "República Popular Ucraniana", "Kiev", "República", "DIFÍCIL",
     "Granero del Dniéper en lucha por sobrevivir frente al Ejército Rojo.",
     ai::PoliticalStatus1908::Republic, {118, 148, 178, 255}, {228, 198, 66, 255}, false, false},
    {14, "Territorio Libre (Majnovia)", "Guliái-Pole", "República", "MUY DIFÍCIL",
     "Confederación insurgente del este ucraniano liderada por el Ejército Negro.",
     ai::PoliticalStatus1908::Republic, {92, 92, 96, 255}, {228, 222, 206, 255}, false, false},
    {15, "República de Crimea", "Simferópol", "República", "MUY DIFÍCIL",
     "Bastión marítimo en el mar Negro disputado en la Guerra Civil Rusa.",
     ai::PoliticalStatus1908::Republic, {108, 158, 186, 255}, {226, 188, 72, 255}, false, false},
    {16, "República de Kubán y Don", "Krasnodar", "República", "DIFÍCIL",
     "Coalición cosaca del norte del Cáucaso frente a Moscú y el mar Negro.",
     ai::PoliticalStatus1908::Republic, {138, 118, 148, 255}, {76, 146, 86, 255}, false, false},
    {17, "República Democrática de Georgia", "Tiflis", "República", "DIFÍCIL",
     "Estado transcaucásico independiente con salida al mar Negro y reservas petrolíferas.",
     ai::PoliticalStatus1908::Republic, {158, 88, 92, 255}, {234, 232, 226, 255}, false, false},
    {18, "República de Finlandia", "Helsinki", "República", "MEDIA",
     "Independiente desde 1917 y consolidada tras su guerra civil. Rica en madera.",
     ai::PoliticalStatus1908::Republic, {146, 166, 182, 255}, {44, 86, 154, 255}, false, false},
    {19, "Imperio Otomano", "Constantinopla", "Imperio", "MUY DIFÍCIL",
     "Remanente imperial de Constantinopla en guerra abierta contra los nacionalistas de Ankara.",
     ai::PoliticalStatus1908::Empire, {164, 92, 88, 255}, {240, 234, 220, 255}, false, false},
    {20, "Gran Asamblea Nacional (Ankara)", "Ankara", "República", "MEDIA",
     "Movimiento nacionalista turco de Anatolia enfrentado al sultán y a Grecia.",
     ai::PoliticalStatus1908::Republic, {184, 86, 76, 255}, {242, 212, 92, 255}, true, false},
    {21, "República de Francia", "París", "República", "FÁCIL",
     "Vencedora exhausta de la Gran Guerra con Alsacia-Lorena recuperada, pero sin sus colonias africanas.",
     ai::PoliticalStatus1908::Republic, {98, 128, 168, 255}, {228, 228, 232, 255}, true, false},
    {22, "Reino Unido", "Londres", "Monarquía", "FÁCIL",
     "Potencia naval aún formidable, pero debilitada por la gripe española y la guerra en Irlanda.",
     ai::PoliticalStatus1908::Monarchy, {178, 118, 124, 255}, {240, 238, 232, 255}, true, false},
    {23, "República de Irlanda (Dáil)", "Dublín", "República", "DIFÍCIL",
     "Proclamada unilateralmente en 1919 y en plena guerra de independencia frente al Reino Unido.",
     ai::PoliticalStatus1908::Republic, {104, 154, 108, 255}, {228, 146, 56, 255}, false, true},
    {24, "Reino de Italia", "Roma", "Monarquía", "MEDIA",
     "Potencia mediterránea marcada por la crisis de posguerra y el conflicto por Fiume.",
     ai::PoliticalStatus1908::Monarchy, {118, 156, 124, 255}, {210, 62, 62, 255}, true, false},
    {25, "Estado Libre de Fiume", "Fiume", "República", "MUY DIFÍCIL",
     "Ciudad-Estado rebelde del Adriático nacida de la aventura de 1919–1920.",
     ai::PoliticalStatus1908::Republic, {112, 122, 154, 255}, {214, 174, 62, 255}, false, false},
    {26, "Reino de España", "Madrid", "Monarquía", "MEDIA",
     "Neutral en la Gran Guerra pero severamente golpeada por la gripe española de 1918–1920.",
     ai::PoliticalStatus1908::Monarchy, {188, 150, 96, 255}, {198, 52, 52, 255}, false, false},
    {27, "República Portuguesa", "Lisboa", "República", "DIFÍCIL",
     "Primera República portuguesa tras la revolución de 1910 y su participación en la Gran Guerra.",
     ai::PoliticalStatus1908::Republic, {116, 148, 112, 255}, {198, 54, 52, 255}, false, false},
    {28, "Reino de Bélgica", "Bruselas", "Monarquía", "DIFÍCIL",
     "En reconstrucción tras la ocupación alemana; conserva un núcleo industrial valón decisivo.",
     ai::PoliticalStatus1908::Monarchy, {168, 156, 114, 255}, {44, 44, 48, 255}, false, false},
    {29, "Países Bajos", "Ámsterdam", "Monarquía", "MEDIA",
     "Neutral y comercial en el mar del Norte, ahora desligado de sus colonias de ultramar.",
     ai::PoliticalStatus1908::Monarchy, {190, 134, 96, 255}, {240, 240, 236, 255}, false, false},
    {30, "Gran Ducado de Luxemburgo", "Luxemburgo", "Monarquía", "MUY DIFÍCIL",
     "Pequeño ducado siderúrgico entre Francia, Bélgica y Weimar.",
     ai::PoliticalStatus1908::Monarchy, {144, 158, 174, 255}, {214, 72, 72, 255}, false, false},
    {31, "Confederación Suiza", "Berna", "República", "MEDIA",
     "Fortaleza alpina neutral rodeada por una Europa incendiada.",
     ai::PoliticalStatus1908::Republic, {168, 108, 106, 255}, {242, 242, 240, 255}, false, false},
    {32, "Reino de Dinamarca", "Copenhague", "Monarquía", "DIFÍCIL",
     "Llave del Báltico y puerta del mar del Norte en tiempos de incertidumbre europea.",
     ai::PoliticalStatus1908::Monarchy, {172, 118, 116, 255}, {242, 242, 240, 255}, false, false},
    {33, "Reino de Noruega", "Christiania", "Monarquía", "MEDIA",
     "Potencia marítima nórdica con sólida pesca y control del Ártico europeo.",
     ai::PoliticalStatus1908::Monarchy, {132, 138, 168, 255}, {204, 52, 62, 255}, false, false},
    {34, "Reino de Suecia", "Estocolmo", "Monarquía", "FÁCIL",
     "Exportador intacto de hierro de Kiruna y madera báltica.",
     ai::PoliticalStatus1908::Monarchy, {118, 150, 174, 255}, {238, 204, 62, 255}, false, false},
    {35, "Reino de Yugoslavia (SCS)", "Belgrado", "Monarquía", "MEDIA",
     "Reino de los Serbios, Croatas y Eslovenos nacido del derrumbe austrohúngaro y otomano.",
     ai::PoliticalStatus1908::Monarchy, {126, 134, 168, 255}, {214, 72, 72, 255}, true, false},
    {36, "Reino de Rumanía", "Bucarest", "Monarquía", "MEDIA",
     "Gran Rumanía ampliada con Besarabia y Bucovina; rica en petróleo de Ploiești y grano.",
     ai::PoliticalStatus1908::Monarchy, {182, 162, 98, 255}, {44, 76, 156, 255}, false, false},
    {37, "Reino de Grecia", "Atenas", "Monarquía", "MEDIA",
     "Potencia del Egeo con Creta y archipiélago en guerra contra los nacionalistas de Ankara.",
     ai::PoliticalStatus1908::Monarchy, {112, 146, 178, 255}, {242, 242, 240, 255}, false, false},
    {38, "Reino de Bulgaria", "Sofía", "Monarquía", "DIFÍCIL",
     "Exhausta tras la derrota balcánica y la Gran Guerra, con salida al mar Negro.",
     ai::PoliticalStatus1908::Monarchy, {136, 158, 114, 255}, {210, 62, 62, 255}, false, false},
    {39, "Principado de Albania", "Tirana", "Monarquía", "MUY DIFÍCIL",
     "Joven Estado adriático presionado por sus vecinos balcánicos e Italia.",
     ai::PoliticalStatus1908::Monarchy, {158, 96, 94, 255}, {36, 36, 40, 255}, false, false},
    {40, "República de Argelia", "Argel", "República", "MEDIA",
     "Ex-colonia francesa liberada en 1920. Bandera tricolor invertida con estrella de soberanía.",
     ai::PoliticalStatus1908::Republic, {112, 152, 118, 255}, {206, 56, 56, 255}, false, true},
    {41, "República de Túnez", "Túnez", "República", "DIFÍCIL",
     "Ex-protectorado convertido en república soberana. Bandera francesa de colores invertidos con cruz blanca central.",
     ai::PoliticalStatus1908::Republic, {158, 124, 152, 255}, {244, 244, 240, 255}, false, true},
    {42, "Sultanato de Marruecos", "Fez", "Monarquía", "MEDIA",
     "Soberano y libre de protectorados extranjeros. Bandera carmesí con sello verde y borde dorado.",
     ai::PoliticalStatus1908::Monarchy, {178, 122, 98, 255}, {58, 146, 78, 255}, false, true},
    {43, "Reino de Egipto", "El Cairo", "Monarquía", "MEDIA",
     "Ex-protectorado británico independizado tras la revolución de 1919. Llave del Nilo y Suez.",
     ai::PoliticalStatus1908::Monarchy, {116, 158, 128, 255}, {244, 242, 236, 255}, false, true},
    {44, "República de Chipre", "Nicosia", "República", "MUY DIFÍCIL",
     "Ex-colonia británica independiente con bandera blanca de cruz azul y banda cobriza.",
     ai::PoliticalStatus1908::Republic, {178, 146, 112, 255}, {44, 92, 162, 255}, false, true},
    {45, "Estado Libre de Malta", "La Valeta", "República", "MUY DIFÍCIL",
     "Fortaleza naval mediterránea liberada del dominio imperial. Pabellón rojo-blanco con cruz dorada.",
     ai::PoliticalStatus1908::Republic, {184, 132, 132, 255}, {232, 198, 72, 255}, false, true},
    {46, "República Tripolitana", "Trípoli", "República", "DIFÍCIL",
     "República norteafricana independiente (1918–1922) sin tutela italiana.",
     ai::PoliticalStatus1908::Republic, {108, 158, 178, 255}, {62, 146, 78, 255}, false, true},
    {47, "Emirato de Cirenaica", "Bengasi", "Monarquía", "DIFÍCIL",
     "Emirato sanusí soberano del desierto y la costa oriental libia.",
     ai::PoliticalStatus1908::Monarchy, {116, 120, 126, 255}, {242, 242, 238, 255}, false, true},
    {48, "Reino Árabe de Siria", "Damasco", "Monarquía", "DIFÍCIL",
     "Reino independiente levantino proclamado en 1920 sin mandato francés.",
     ai::PoliticalStatus1908::Monarchy, {168, 146, 108, 255}, {198, 48, 52, 255}, false, true},
    {49, "Estado de Irak", "Bagdad", "Monarquía", "MEDIA",
     "Mesopotamia soberana tras la revuelta de 1920, con gran potencial petrolero.",
     ai::PoliticalStatus1908::Monarchy, {148, 138, 106, 255}, {48, 142, 72, 255}, false, true},
    {50, "República de Palestina", "Jerusalén", "República", "MUY DIFÍCIL",
     "Ex-mandato convertido en república levantina independiente.",
     ai::PoliticalStatus1908::Republic, {158, 142, 118, 255}, {198, 54, 54, 255}, false, true},
    {51, "República del Sinaí", "El Arish", "República", "MUY DIFÍCIL",
     "Franja estratégica del mar Rojo entre Egipto y Palestina, independiente en 1920.",
     ai::PoliticalStatus1908::Republic, {186, 162, 118, 255}, {48, 118, 178, 255}, false, true},
    {52, "Reino del Hiyaz", "La Meca", "Monarquía", "DIFÍCIL",
     "Reino árabe independiente nacido de la Rebelión Árabe de 1916–1918.",
     ai::PoliticalStatus1908::Monarchy, {172, 136, 98, 255}, {188, 38, 44, 255}, false, true},
    {53, "Territorio de Memel", "Königsberg", "República", "MUY DIFÍCIL",
     "Enclave báltico separado de Alemania tras el armisticio de posguerra.",
     ai::PoliticalStatus1908::Republic, {142, 152, 162, 255}, {218, 182, 62, 255}, false, false},
    {54, "Estado Libre de Tracia", "Salónica", "República", "MUY DIFÍCIL",
     "República autónoma macedonio-tracia nacida de la fragmentación de posguerra.",
     ai::PoliticalStatus1908::Republic, {168, 118, 92, 255}, {238, 198, 66, 255}, false, false},
}};

/// Mapeo exacto de cada región ID de `europa_1908.ifgeo` a su nación de 1920 (0..54).
/// Cobertura verificada de las 146 regiones históricas del mapa.
inline std::uint8_t map_region_id_to_1920_nation(std::uint32_t region_id) noexcept {
    switch (region_id) {
        // 0: República de Weimar
        case 101: case 102: case 111: case 112: case 113: case 115:
        case 117: case 121: case 122: case 123: case 124: case 125:
        case 128: case 133: case 136: case 137:
            return 0U;
        // 1: República Soviética de Baviera
        case 114: return 1U;
        // 2: Territorio del Sarre
        case 240: return 2U;
        // 3: Ciudad Libre de Danzig
        case 120: return 3U;
        // 4: República de Austria
        case 105: case 107: case 108: case 109: case 110: case 129:
            return 4U;
        // 5: República Checoslovaca
        case 103: case 104: case 138:
            return 5U;
        // 6: Reino de Hungría
        case 132: return 6U;
        // 7: Segunda República Polaca
        case 118: case 131: case 155:
            return 7U;
        // 8: Rusia Soviética (RSFSR)
        case 154: case 156: case 157: case 161: case 162:
            return 8U;
        // 9: República de Ingria del Norte
        case 152: return 9U;
        // 10: República de Estonia
        case 151: return 10U;
        // 11: República de Lituania
        case 153: return 11U;
        // 12: República Popular Bielorrusa
        case 149: return 12U;
        // 13: República Popular Ucraniana
        case 134: case 159: case 163:
            return 13U;
        // 14: Territorio Libre (Majnovia)
        case 160: return 14U;
        // 15: República de Crimea
        case 127: return 15U;
        // 16: República de Kubán y Don
        case 150: return 16U;
        // 17: República Democrática de Georgia
        case 158: return 17U;
        // 18: República de Finlandia
        case 217: case 218: case 219:
            return 18U;
        // 19: Imperio Otomano (Constantinopla)
        case 165: return 19U;
        // 20: Gran Asamblea Nacional (Ankara)
        case 164: case 166: case 167: case 168: case 169:
            return 20U;
        // 21: República de Francia
        case 116: case 177: case 178: case 179: case 180: case 181:
        case 182: case 183: case 184: case 242:
            return 21U;
        // 22: Reino Unido (incluye Úlster)
        case 140: case 141: case 187:
            return 22U;
        // 23: República de Irlanda (Dáil)
        case 185: case 186:
            return 23U;
        // 24: Reino de Italia
        case 188: case 189: case 190: case 191: case 192: case 193: case 194:
            return 24U;
        // 25: Estado Libre de Fiume
        case 106: return 25U;
        // 26: Reino de España
        case 195: case 196: case 197: case 198: case 199: case 200: case 241:
            return 26U;
        // 27: República Portuguesa
        case 201: case 202:
            return 27U;
        // 28: Reino de Bélgica
        case 203: case 204:
            return 28U;
        // 29: Países Bajos
        case 205: case 206:
            return 29U;
        // 30: Gran Ducado de Luxemburgo
        case 143: return 30U;
        // 31: Confederación Suiza
        case 207: case 208:
            return 31U;
        // 32: Reino de Dinamarca
        case 209: case 210:
            return 32U;
        // 33: Reino de Noruega
        case 211: case 212: case 213: case 246:
            return 33U;
        // 34: Reino de Suecia
        case 214: case 215: case 216: case 245:
            return 34U;
        // 35: Reino de Yugoslavia (SCS)
        case 126: case 135: case 139: case 144: case 220: case 221: case 229: case 230:
            return 35U;
        // 36: Reino de Rumanía
        case 130: case 148: case 222: case 223: case 224:
            return 36U;
        // 37: Reino de Grecia (incluye Creta y Archipiélago Egeo)
        case 142: case 146: case 225: case 226:
            return 37U;
        // 38: Reino de Bulgaria
        case 227: case 228:
            return 38U;
        // 39: Principado de Albania
        case 175: return 39U;
        // 40: República de Argelia (independiente, ex-colonia)
        case 231: case 232: case 233:
            return 40U;
        // 41: República de Túnez (independiente, ex-protectorado)
        case 234: case 235:
            return 41U;
        // 42: Sultanato de Marruecos (independiente)
        case 236: case 237:
            return 42U;
        // 43: Reino de Egipto (independiente, ex-protectorado)
        case 238: case 239:
            return 43U;
        // 44: República de Chipre (independiente, ex-colonia)
        case 145: return 44U;
        // 45: Estado Libre de Malta (independiente, ex-colonia)
        case 147: return 45U;
        // 46: República Tripolitana (independiente, ex-colonia)
        case 176: return 46U;
        // 47: Emirato de Cirenaica (independiente, ex-colonia)
        case 170: return 47U;
        // 48: Reino Árabe de Siria (independiente, ex-mandato)
        case 171: return 48U;
        // 49: Estado de Irak (independiente, ex-mandato)
        case 173: return 49U;
        // 50: República de Palestina (independiente, ex-mandato)
        case 174: return 50U;
        // 51: República del Sinaí (independiente)
        case 243: return 51U;
        // 52: Reino del Hiyaz (independiente)
        case 244: return 52U;
        // 53: Territorio de Memel
        case 119: return 53U;
        // 54: Estado Libre de Tracia (Salónica)
        case 172: return 54U;
        default:
            return 0xFFU;
    }
}

/// Respaldo para modo de detalle País (N1), donde `source_region_id` es el ID del país 1908 (0..29).
inline std::uint8_t map_country_id_to_1920_nation(std::uint32_t country_id_1908) noexcept {
    static constexpr std::uint8_t kMap[30] = {
        0U,  // 0  Alemania -> República de Weimar
        4U,  // 1  Austria-Hungría -> República de Austria
        8U,  // 2  Rusia -> Rusia Soviética (RSFSR)
        20U, // 3  Otomano -> Gran Asamblea Nacional (Ankara)
        21U, // 4  Francia -> República de Francia
        22U, // 5  Reino Unido -> Reino Unido
        24U, // 6  Italia -> Reino de Italia
        26U, // 7  España -> Reino de España
        27U, // 8  Portugal -> República Portuguesa
        28U, // 9  Bélgica -> Reino de Bélgica
        29U, // 10 Países Bajos -> Países Bajos
        30U, // 11 Luxemburgo -> Gran Ducado de Luxemburgo
        31U, // 12 Suiza -> Confederación Suiza
        32U, // 13 Dinamarca -> Reino de Dinamarca
        33U, // 14 Noruega -> Reino de Noruega
        34U, // 15 Suecia -> Reino de Suecia
        18U, // 16 Finlandia -> República de Finlandia
        35U, // 17 Serbia -> Reino de Yugoslavia (SCS)
        36U, // 18 Rumanía -> Reino de Rumanía
        35U, // 19 Montenegro -> Reino de Yugoslavia (SCS)
        37U, // 20 Grecia -> Reino de Grecia
        38U, // 21 Bulgaria -> Reino de Bulgaria
        35U, // 22 Bosnia -> Reino de Yugoslavia (SCS)
        40U, // 23 Argelia -> República de Argelia
        41U, // 24 Túnez -> República de Túnez
        42U, // 25 Marruecos -> Sultanato de Marruecos
        43U, // 26 Egipto -> Reino de Egipto
        44U, // 27 Chipre -> República de Chipre
        37U, // 28 Creta -> Reino de Grecia
        45U, // 29 Malta -> Estado Libre de Malta
    };
    return (country_id_1908 < 30U) ? kMap[country_id_1908] : 0U;
}

/// Remapea un `WorldMap` recién proyectado desde `europa_1908.ifgeo` al escenario 1920
/// sin alterar la geometría de costa, ríos, ciudades ni provincias.
inline void apply_1920_remap_to_world(
    world::WorldMap& world,
    geo::RealMapContext& real_ctx) noexcept {
    // 1. Asignar `province.nation_id` desde los region_id originales.
    std::vector<std::uint8_t> raw_nid(world.provinces.size(), 0U);
    std::array<bool, kNationCount1920> used = {};
    for (std::size_t pid = 0; pid < world.provinces.size(); ++pid) {
        std::uint8_t mapped = 0U;
        if (const auto* b = real_ctx.find_binding(static_cast<std::uint16_t>(pid))) {
            mapped = map_region_id_to_1920_nation(b->source_region_id);
            if (mapped == 0xFFU) {
                mapped = map_country_id_to_1920_nation(b->source_region_id);
            }
        }
        if (mapped >= kNationCount1920) mapped = 0U;
        raw_nid[pid] = mapped;
        used[mapped] = true;
    }

    // 2. Compactar únicamente las naciones con >= 1 provincia (en N2 son las 55 completas).
    std::array<std::uint8_t, kNationCount1920> compact_id = {};
    compact_id.fill(world::kNoNation);
    world.nations.clear();
    world.nations.reserve(kNationCount1920);
    for (std::size_t i = 0; i < kNationCount1920; ++i) {
        if (!used[i]) continue;
        const auto new_id = static_cast<std::uint8_t>(world.nations.size());
        compact_id[i] = new_id;
        world::Nation wn;
        wn.id = new_id;
        wn.name = kNations1920[i].name_es;
        wn.color = kNations1920[i].color;
        wn.accent_color = kNations1920[i].accent;
        wn.anchor_province_id = world::kNoProvince;
        world.nations.push_back(std::move(wn));
    }

    // 3. Reconstruir listas provinciales, centros de masa y limpiar estatus colonial en bindings.
    std::vector<double> sum_x(world.nations.size(), 0.0);
    std::vector<double> sum_y(world.nations.size(), 0.0);
    std::vector<std::uint32_t> max_area(world.nations.size(), 0U);
    for (std::size_t pid = 0; pid < world.provinces.size(); ++pid) {
        const std::uint8_t new_id = compact_id[raw_nid[pid]];
        auto& prov = world.provinces[pid];
        prov.nation_id = new_id;
        if (new_id < world.nations.size()) {
            auto& wn = world.nations[new_id];
            wn.provinces.push_back(static_cast<std::uint16_t>(pid));
            const double w = static_cast<double>(std::max<std::uint32_t>(1U, prov.area_pixels));
            sum_x[new_id] += static_cast<double>(prov.center_x) * w;
            sum_y[new_id] += static_cast<double>(prov.center_y) * w;
            wn.total_area += prov.area_pixels;
            if (prov.area_pixels >= max_area[new_id]) {
                max_area[new_id] = prov.area_pixels;
                wn.anchor_province_id = static_cast<std::uint16_t>(pid);
            }
        }
        if (pid < real_ctx.province_bindings.size()) {
            auto& b = real_ctx.province_bindings[pid];
            b.political_status = geo::PoliticalStatus::SovereignState;
            b.suzerain_name.clear();
        }
    }
    for (std::size_t n = 0; n < world.nations.size(); ++n) {
        auto& wn = world.nations[n];
        const double area_d = static_cast<double>(std::max<std::uint32_t>(1U, wn.total_area));
        wn.center_x = static_cast<float>(sum_x[n] / area_d);
        wn.center_y = static_cast<float>(sum_y[n] / area_d);
        if (wn.anchor_province_id == world::kNoProvince && !wn.provinces.empty()) {
            wn.anchor_province_id = wn.provinces.front();
        }
    }
    world.report.nation_count = static_cast<int>(world.nations.size());
    world.params.seed = 19200101ULL;
}

/// Busca el índice compacto de una nación de 1920 por fragmento de nombre.
inline std::int32_t find_1920_nation(const world::WorldMap& world, const char* exact_name) noexcept {
    if (exact_name == nullptr) return -1;
    for (std::size_t i = 0; i < world.nations.size(); ++i) {
        if (world.nations[i].name == exact_name) {
            return static_cast<std::int32_t>(i);
        }
    }
    return -1;
}

/// Encuentra la definición temática de 1920 correspondiente a un `world.nations[nid]`.
inline const NationDef1920* find_1920_def_by_name(const std::string& name) noexcept {
    for (const auto& def : kNations1920) {
        if (name == def.name_es) return &def;
    }
    return nullptr;
}

/// Aplica estatus 100% soberanos en 1920 (cero colonias, cero protectorados, cero tributos).
inline void apply_1920_initial_politics(
    HistoricalPoliticsSystem& politics,
    const world::WorldMap& world) noexcept {
    for (std::size_t i = 0; i < world.nations.size(); ++i) {
        const auto nid = static_cast<std::uint8_t>(i);
        ai::PoliticalStatus1908 st = ai::PoliticalStatus1908::Republic;
        if (const auto* def = find_1920_def_by_name(world.nations[i].name)) {
            st = def->pol_status;
        }
        politics.set_nation_political_status(nid, st, world::kNoNation, "Soberanía posguerra 1920");
    }
    politics.set_european_tension_for_test(78);
}

/// Configura las guerras y tensiones activas de enero de 1920 ("World in Flames").
inline void apply_1920_initial_diplomacy(
    ai::DiplomaticSystem& diplo,
    const world::WorldMap& world) noexcept {
    auto declare = [&](const char* a_name, const char* b_name) {
        const std::int32_t a = find_1920_nation(world, a_name);
        const std::int32_t b = find_1920_nation(world, b_name);
        if (a >= 0 && b >= 0 && a != b) {
            diplo.set_relation_direct(
                static_cast<std::uint8_t>(a),
                static_cast<std::uint8_t>(b),
                ai::DiplomaticState::War,
                -90,
                5);
        }
    };
    auto tense = [&](const char* a_name, const char* b_name, std::int32_t rel) {
        const std::int32_t a = find_1920_nation(world, a_name);
        const std::int32_t b = find_1920_nation(world, b_name);
        if (a >= 0 && b >= 0 && a != b) {
            diplo.set_relation_direct(
                static_cast<std::uint8_t>(a),
                static_cast<std::uint8_t>(b),
                ai::DiplomaticState::Neutral,
                rel,
                35);
        }
    };

    // Guerra Civil Rusa y frente oriental
    declare("Rusia Soviética (RSFSR)", "Segunda República Polaca");
    declare("Rusia Soviética (RSFSR)", "República Popular Ucraniana");
    declare("Rusia Soviética (RSFSR)", "Territorio Libre (Majnovia)");
    declare("Rusia Soviética (RSFSR)", "República de Crimea");
    declare("Rusia Soviética (RSFSR)", "República de Kubán y Don");
    declare("Rusia Soviética (RSFSR)", "República de Ingria del Norte");
    declare("Rusia Soviética (RSFSR)", "República Popular Bielorrusa");
    // Guerra de Independencia de Irlanda
    declare("Reino Unido", "República de Irlanda (Dáil)");
    // Colapso otomano y guerra greco-turca
    declare("Gran Asamblea Nacional (Ankara)", "Imperio Otomano");
    declare("Gran Asamblea Nacional (Ankara)", "Reino de Grecia");
    // Crisis alemana de posguerra
    declare("República de Weimar", "República Soviética de Baviera");

    // Tensiones graves post-Versalles y descolonización
    tense("República de Weimar", "República de Francia", -65);
    tense("República de Weimar", "Segunda República Polaca", -55);
    tense("Reino de Hungría", "Reino de Rumanía", -60);
    tense("Reino de Hungría", "República Checoslovaca", -50);
    tense("Reino de Italia", "Estado Libre de Fiume", -55);
    tense("Reino de Italia", "Reino de Yugoslavia (SCS)", -45);
    tense("República de Francia", "República de Argelia", -35);
    tense("República de Francia", "República de Túnez", -35);
    tense("Reino Unido", "Reino de Egipto", -40);
    tense("Reino Unido", "Estado de Irak", -40);
}

/// Aplica el impacto narrativo de la gripe española y el agotamiento económico de posguerra.
inline void apply_1920_spanish_flu_and_collapse(
    const world::WorldMap& world,
    economy::EconomySystem& econ,
    province::ProvinceManager& pm,
    bool balanced_virgin_start) noexcept {
    // Gripe española y trauma de la Gran Guerra: moral inicial más baja y exhausta.
    const std::int32_t morale_hit = balanced_virgin_start ? -8 : -14;
    for (std::size_t pid = 0; pid < world.provinces.size(); ++pid) {
        pm.adjust_province_morale_direct(static_cast<std::uint16_t>(pid), morale_hit);
    }

    if (!balanced_virgin_start) {
        // Agotamiento económico y racionamiento: -30% tesoro, -25% reservas críticas.
        for (std::size_t n = 0; n < world.nations.size(); ++n) {
            const auto nid = static_cast<std::uint8_t>(n);
            const auto* ne = econ.nation_economy(nid);
            if (ne == nullptr) continue;
            for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
                const std::int64_t cur = ne->resources[r].stock;
                if (cur <= 0) continue;
                const std::int64_t mult = (r == static_cast<std::size_t>(economy::ResourceId::Money)) ? 70LL : 75LL;
                const std::int64_t scaled = std::max<std::int64_t>(1, (cur * mult) / 100LL);
                econ.set_nation_stock_safe(nid, static_cast<economy::ResourceId>(r), scaled);
            }
        }
    }
    pm.sync_all_province_effects();
}

} // namespace engine::politics

#endif // ENGINE_POLITICS_SCENARIO_1920_HPP
