#include "engine/military/generals_data.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <string>

namespace engine::military {

namespace {

inline GeneralSkill sk(GeneralSkillType type,
                       std::int32_t base_val,
                       std::int32_t step,
                       const char* name_es,
                       const char* desc_es) noexcept {
    GeneralSkill g = {};
    g.type = type;
    g.base_value = base_val;
    g.per_level_step = step;
    g.name_es = name_es;
    g.desc_es = desc_es;
    return g;
}

inline PortraitStyle pt(std::uint8_t sr, std::uint8_t sg, std::uint8_t sb,
                        std::uint8_t hr, std::uint8_t hg, std::uint8_t hb,
                        std::uint8_t ur, std::uint8_t ug, std::uint8_t ub,
                        std::uint8_t tr, std::uint8_t tg, std::uint8_t tb,
                        HeadgearStyle hg_style,
                        std::uint8_t facial_hair,
                        bool glasses = false) noexcept {
    PortraitStyle p = {};
    p.skin_r = sr; p.skin_g = sg; p.skin_b = sb;
    p.hair_r = hr; p.hair_g = hg; p.hair_b = hb;
    p.uniform_r = ur; p.uniform_g = ug; p.uniform_b = ub;
    p.trim_r = tr; p.trim_g = tg; p.trim_b = tb;
    p.headgear = hg_style;
    p.facial_hair = facial_hair;
    p.glasses = glasses;
    return p;
}

inline std::string normalize_ascii_lower(const char* raw) {
    if (raw == nullptr) return {};
    std::string in(raw);
    std::string out;
    out.reserve(in.size());
    for (std::size_t i = 0; i < in.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(in[i]);
        if (c == 0xC3U && (i + 1U) < in.size()) {
            const unsigned char c2 = static_cast<unsigned char>(in[i + 1U]);
            char mapped = '\0';
            switch (c2) {
                case 0xA1U: case 0x81U: mapped = 'a'; break;
                case 0xA9U: case 0x89U: mapped = 'e'; break;
                case 0xADU: case 0x8DU: mapped = 'i'; break;
                case 0xB3U: case 0x93U: mapped = 'o'; break;
                case 0xBAU: case 0x9AU: case 0xBCU: case 0x9CU: mapped = 'u'; break;
                case 0xB1U: case 0x91U: mapped = 'n'; break;
                default: break;
            }
            if (mapped != '\0') {
                out.push_back(mapped);
                ++i;
                continue;
            }
        }
        if (c < 128U) {
            out.push_back(static_cast<char>(std::tolower(c)));
        }
    }
    return out;
}

inline bool contains_kw(const std::string& hay, const char* needle) noexcept {
    return hay.find(needle) != std::string::npos;
}

std::vector<GeneralSpec> build_general_catalog() {
    std::vector<GeneralSpec> v;
    v.reserve(160U);

    std::uint16_t next_id = 1U;
    auto add = [&](const char* nation_key,
                   std::uint8_t nhint,
                   const char* name,
                   const char* title_es,
                   const char* bio_es,
                   GeneralSpecialty sp,
                   std::uint8_t rarity,
                   std::int32_t unlock_day,
                   GeneralSkill s0,
                   GeneralSkill s1,
                   GeneralSkill s2,
                   PortraitStyle portrait) {
        GeneralSpec g = {};
        g.id = next_id++;
        g.name = name;
        g.title_es = title_es;
        g.bio_es = bio_es;
        g.nation_key = nation_key;
        g.nation_index_hint = nhint;
        g.specialty = sp;
        g.rarity = rarity;
        g.unlock_day = unlock_day;
        g.skills = {s0, s1, s2};
        g.portrait = portrait;
        v.push_back(g);
    };

    // Paletas históricas base (uniformes nacionales reales 1908-1918)
    const PortraitStyle kGerField   = pt(226,188,162, 198,196,192, 92,98,86,   194,42,46,  HeadgearStyle::Pickelhaube, 2);
    const PortraitStyle kGerHussar  = pt(224,186,158, 186,184,182, 46,48,52,   220,188,92, HeadgearStyle::Busby, 2);
    const PortraitStyle kGerNaval   = pt(226,188,162, 206,204,198, 28,40,66,   218,184,84, HeadgearStyle::NavalCap, 4);
    const PortraitStyle kGerAir     = pt(232,194,170, 128,96,64,  88,92,80,   204,44,44,  HeadgearStyle::AviatorCap, 0);

    const PortraitStyle kAusField   = pt(224,186,158, 174,170,166, 102,114,122,208,168,68, HeadgearStyle::Kepi, 2);
    const PortraitStyle kAusNaval   = pt(224,186,158, 196,192,188, 30,44,72,   218,184,84, HeadgearStyle::NavalCap, 3);
    const PortraitStyle kAusAir     = pt(226,190,166, 86,66,52,   96,108,116, 206,164,74, HeadgearStyle::AviatorCap, 1);

    const PortraitStyle kRusField   = pt(222,184,156, 168,162,154, 96,100,66,  212,172,72, HeadgearStyle::PeakedCap, 2);
    const PortraitStyle kRusNaval   = pt(224,186,160, 74,60,48,   28,42,68,   218,184,84, HeadgearStyle::NavalCap, 0);
    const PortraitStyle kRusAir     = pt(228,190,166, 98,74,56,   94,98,64,   212,172,72, HeadgearStyle::AviatorCap, 1);

    const PortraitStyle kOttField   = pt(212,170,136, 62,48,38,   104,98,68,  214,176,78, HeadgearStyle::Kalpak, 1);
    const PortraitStyle kOttNaval   = pt(212,170,136, 56,44,36,   28,40,64,   218,184,84, HeadgearStyle::NavalCap, 1);
    const PortraitStyle kOttAir     = pt(216,174,142, 68,52,40,   100,94,66,  214,176,78, HeadgearStyle::AviatorCap, 0);

    const PortraitStyle kFraField   = pt(226,188,162, 184,180,174, 64,96,134,  214,174,72, HeadgearStyle::Kepi, 2);
    const PortraitStyle kFraNaval   = pt(224,186,160, 196,192,188, 26,40,68,   218,184,84, HeadgearStyle::NavalCap, 3);
    const PortraitStyle kFraAir     = pt(232,194,170, 92,70,52,   60,90,126,  214,174,72, HeadgearStyle::AviatorCap, 0);

    const PortraitStyle kUkField    = pt(228,188,162, 178,174,168, 114,98,70,  212,172,72, HeadgearStyle::PeakedCap, 2);
    const PortraitStyle kUkLawrence = pt(226,188,164, 152,118,68,  228,220,200,206,168,74, HeadgearStyle::Keffiyeh, 0);
    const PortraitStyle kUkNaval    = pt(226,188,160, 182,178,174, 24,38,66,   222,188,88, HeadgearStyle::NavalCap, 0);
    const PortraitStyle kUkAir      = pt(232,194,170, 108,82,58,  108,94,68,  212,172,72, HeadgearStyle::AviatorCap, 0);

    const PortraitStyle kItaField   = pt(220,180,152, 182,178,174, 102,112,96, 212,174,74, HeadgearStyle::PeakedCap, 2);
    const PortraitStyle kItaNaval   = pt(220,180,152, 196,192,188, 26,40,68,   218,184,84, HeadgearStyle::NavalCap, 3);
    const PortraitStyle kItaAir     = pt(224,184,158, 72,54,42,   98,108,92,  212,174,74, HeadgearStyle::AviatorCap, 1);

    const PortraitStyle kEspField   = pt(218,178,148, 176,172,166, 98,104,76,  214,174,68, HeadgearStyle::PeakedCap, 2);
    const PortraitStyle kEspNaval   = pt(218,178,148, 188,184,178, 26,38,66,   218,184,84, HeadgearStyle::NavalCap, 3);
    const PortraitStyle kEspAir     = pt(222,182,154, 78,60,46,   96,102,74,  214,174,68, HeadgearStyle::AviatorCap, 1);

    // ------------------------------------------------------------------------
    // 0. Imperio alemán (Alemania) - SIN héroes extranjeros
    // ------------------------------------------------------------------------
    add("alemania", 0, "Paul von Hindenburg", "Mariscal de Campo del Imperio",
        "Vencedor de Tannenberg y jefe del Alto Mando alemán.",
        GeneralSpecialty::Infantry, 3, 1,
        sk(GeneralSkillType::DefensePct, 10, 4, "Línea de Hindenburg", "+% defensa del regimiento"),
        sk(GeneralSkillType::AttackPct, 8, 3, "Contraofensiva", "+% ataque terrestre"),
        sk(GeneralSkillType::MoraleRecoveryPct, 12, 6, "Firmeza Prusiana", "+% recuperación de moral"),
        kGerField);
    add("alemania", 0, "Erich Ludendorff", "Cuartelmaestre General",
        "Arquitecto de la táctica de infiltración Sturmtruppen.",
        GeneralSpecialty::Infantry, 3, 3,
        sk(GeneralSkillType::AttackPct, 12, 4, "Táctica de Choque", "+% ataque en asaltos"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Maniobra Rápida", "+% velocidad de marcha"),
        sk(GeneralSkillType::SiegeFortMitigation, 10, 5, "Ruptura de Trinchera", "+% penetración fortificada"),
        pt(226,188,162, 168,162,156, 92,98,86, 194,42,46, HeadgearStyle::Pickelhaube, 1));
    add("alemania", 0, "Alfred von Tirpitz", "Gran Almirante de la Flota",
        "Creador de la Flota de Alta Mar y guerra submarina.",
        GeneralSpecialty::Naval, 3, 6,
        sk(GeneralSkillType::AttackPct, 10, 4, "Salva de Alta Mar", "+% ataque de flota"),
        sk(GeneralSkillType::AntiSubmarinePct, 12, 5, "Escolta Oceánica", "+% eficacia antisubmarina"),
        sk(GeneralSkillType::SpeedPct, 10, 3, "Vapor a Plena Máquina", "+% velocidad naval"),
        kGerNaval);
    add("alemania", 0, "Manfred von Richthofen", "As del Circo Volador",
        "El Barón Rojo, máximo as de caza de la aviación imperial.",
        GeneralSpecialty::Air, 3, 9,
        sk(GeneralSkillType::ReconVisionPct, 16, 6, "Ojo del Halcón", "+% radio de reconocimiento"),
        sk(GeneralSkillType::AirStrikePct, 12, 5, "Escuadrilla de Caza", "+% eficacia aérea y apoyo"),
        sk(GeneralSkillType::SpeedPct, 10, 4, "Vanguardia Móvil", "+% velocidad de regimiento"),
        kGerAir);
    add("alemania", 0, "Georg Bruchmüller", "Maestro de Artillería",
        "Pionero del bombardeo relámpago coordinado (Feuerwalze).",
        GeneralSpecialty::Artillery, 2, 12,
        sk(GeneralSkillType::ArtilleryRangePct, 10, 4, "Alcance Balístico", "+% alcance de bombardeo"),
        sk(GeneralSkillType::AttackPct, 12, 4, "Cortina Rodante", "+% potencia ofensiva"),
        sk(GeneralSkillType::SiegeFortMitigation, 12, 5, "Demolición de Búnker", "+% daño sobre fortalezas"),
        pt(224,186,158, 174,170,164, 92,98,86, 194,42,46, HeadgearStyle::PeakedCap, 2, true));
    add("alemania", 0, "August von Mackensen", "Mariscal de los Húsares",
        "Comandante invicto de las campañas de Polonia, Serbia y Rumanía.",
        GeneralSpecialty::Cavalry, 3, 15,
        sk(GeneralSkillType::SpeedPct, 14, 4, "Carga de Húsares", "+% velocidad operativa"),
        sk(GeneralSkillType::AttackPct, 10, 4, "Cerco Envolvente", "+% ataque ofensivo"),
        sk(GeneralSkillType::MoraleRecoveryPct, 10, 5, "Espíritu Imperial", "+% recuperación de moral"),
        kGerHussar);

    // ------------------------------------------------------------------------
    // 1. Imperio austrohúngaro
    // ------------------------------------------------------------------------
    add("austroh", 1, "Svetozar Boroević", "El León del Isonzo",
        "Brillante mariscal defensivo en las montañas del Isonzo.",
        GeneralSpecialty::Fortress, 3, 1,
        sk(GeneralSkillType::DefensePct, 14, 5, "Muralla del Karst", "+% defensa posicional"),
        sk(GeneralSkillType::SiegeFortMitigation, 10, 4, "Trinchera Alpina", "+% aprovechamiento defensivo"),
        sk(GeneralSkillType::MoraleRecoveryPct, 12, 5, "Disciplina K.u.K.", "+% recuperación de moral"),
        kAusField);
    add("austroh", 1, "Franz Conrad von Hötzendorf", "Jefe del Estado Mayor",
        "Estratega imperial del frente oriental y los Balcanes.",
        GeneralSpecialty::Infantry, 2, 3,
        sk(GeneralSkillType::AttackPct, 10, 4, "Plan de Campaña", "+% ataque del cuerpo"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Despliegue Ferroviario", "+% velocidad de marcha"),
        sk(GeneralSkillType::ReconVisionPct, 10, 4, "Estado Mayor", "+% radio de detección"),
        pt(226,188,162, 188,184,180, 102,114,122, 208,168,68, HeadgearStyle::PeakedCap, 2));
    add("austroh", 1, "Anton Haus", "Gran Almirante del Adriático",
        "Comandante supremo de la armada austrohúngara en Pola.",
        GeneralSpecialty::Naval, 3, 6,
        sk(GeneralSkillType::DefensePct, 12, 4, "Bastión de Pola", "+% defensa naval"),
        sk(GeneralSkillType::AntiSubmarinePct, 12, 5, "Patrulla del Adriático", "+% lucha antisubmarina"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Escuadra Ligera", "+% velocidad naval"),
        kAusNaval);
    add("austroh", 1, "Hermann Kövess", "Mariscal Imperial",
        "Comandante de artillería y asedios en Galitzia y los Balcanes.",
        GeneralSpecialty::Artillery, 2, 9,
        sk(GeneralSkillType::ArtilleryRangePct, 10, 4, "Baterías Pesadas", "+% alcance de artillería"),
        sk(GeneralSkillType::SiegeFortMitigation, 12, 5, "Morteros Skoda", "+% penetración fortificada"),
        sk(GeneralSkillType::AttackPct, 8, 3, "Fuego Concentrado", "+% ataque efectivo"),
        kAusField);
    add("austroh", 1, "Godwin von Brumowski", "As del Imperio Dual",
        "Máximo aviador de caza de la fuerza aérea austrohúngara.",
        GeneralSpecialty::Air, 2, 12,
        sk(GeneralSkillType::ReconVisionPct, 15, 5, "Vuelo de Reconocimiento", "+% alcance visual"),
        sk(GeneralSkillType::AirStrikePct, 10, 5, "Caza Imperial", "+% potencia aérea"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Marcha Coordinada", "+% velocidad de unidad"),
        kAusAir);

    // ------------------------------------------------------------------------
    // 2. Imperio ruso
    // ------------------------------------------------------------------------
    add("ruso", 2, "Aleksei Brusilov", "General de Caballería",
        "Creador de la ofensiva Brusilov con choque múltiple coordinado.",
        GeneralSpecialty::Infantry, 3, 1,
        sk(GeneralSkillType::AttackPct, 12, 5, "Ofensiva Brusilov", "+% ataque en ruptura"),
        sk(GeneralSkillType::SiegeFortMitigation, 12, 5, "Asalto Escalonado", "+% penetración de fuertes"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Avance Sostenido", "+% velocidad de marcha"),
        kRusField);
    add("ruso", 2, "Aleksandr Kolchak", "Almirante del Imperio",
        "Comandante de la Flota del Mar Negro y experto en minado naval.",
        GeneralSpecialty::Naval, 3, 3,
        sk(GeneralSkillType::AttackPct, 10, 4, "Escuadra del Mar Negro", "+% ataque naval"),
        sk(GeneralSkillType::AntiSubmarinePct, 14, 5, "Guerra de Minas", "+% control antisubmarino"),
        sk(GeneralSkillType::SpeedPct, 10, 3, "Navegación Polar", "+% velocidad naval"),
        kRusNaval);
    add("ruso", 2, "Nikolai Yudenich", "General del Cáucaso",
        "Invicto comandante ruso en las montañas del Cáucaso y Erzurum.",
        GeneralSpecialty::Fortress, 3, 6,
        sk(GeneralSkillType::DefensePct, 12, 5, "Resistencia Invernal", "+% defensa del ejército"),
        sk(GeneralSkillType::MoraleRecoveryPct, 12, 5, "Veteranos del Frente", "+% recuperación de moral"),
        sk(GeneralSkillType::AttackPct, 8, 3, "Golpe de Flanco", "+% ataque efectivo"),
        pt(222,184,156, 178,174,168, 96,100,66, 212,172,72, HeadgearStyle::PeakedCap, 2));
    add("ruso", 2, "Pyotr Nesterov", "Pionero de la Aviación",
        "Aviador ruso de reconocimiento táctico y acrobacia aérea.",
        GeneralSpecialty::Air, 2, 9,
        sk(GeneralSkillType::ReconVisionPct, 16, 6, "Reconocimiento Profundo", "+% radio visual"),
        sk(GeneralSkillType::AirStrikePct, 10, 4, "Interceptación", "+% potencia aérea"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Despliegue Rápido", "+% velocidad operativa"),
        kRusAir);
    add("ruso", 2, "Lavr Kornilov", "Comandante de Choque",
        "General de caballería y regimientos de choque de élite.",
        GeneralSpecialty::Cavalry, 2, 12,
        sk(GeneralSkillType::SpeedPct, 14, 4, "Incursión Cosaca", "+% velocidad de marcha"),
        sk(GeneralSkillType::AttackPct, 10, 4, "Regimiento de Choque", "+% ataque efectivo"),
        sk(GeneralSkillType::DefensePct, 6, 3, "Guardia Veterana", "+% defensa"),
        pt(218,178,148, 54,44,38, 96,100,66, 212,172,72, HeadgearStyle::Kalpak, 2));

    // ------------------------------------------------------------------------
    // 3. Imperio otomano
    // ------------------------------------------------------------------------
    add("otomano", 3, "Mustafa Kemal", "Comandante de Anafartalar",
        "Héroe de Galípoli y maestro de la defensa móvil otomana.",
        GeneralSpecialty::Infantry, 3, 1,
        sk(GeneralSkillType::DefensePct, 14, 5, "Muralla de Galípoli", "+% defensa del regimiento"),
        sk(GeneralSkillType::MoraleRecoveryPct, 14, 6, "Arenga Decisiva", "+% recuperación de moral"),
        sk(GeneralSkillType::AttackPct, 10, 3, "Contraataque de Cresta", "+% ataque terrestre"),
        kOttField);
    add("otomano", 3, "Enver Pasha", "Ministro de Guerra Otomano",
        "Impulsor de las campañas móviles en Anatolia y el Cáucaso.",
        GeneralSpecialty::Cavalry, 2, 3,
        sk(GeneralSkillType::SpeedPct, 12, 4, "Marcha Acelerada", "+% velocidad de columnas"),
        sk(GeneralSkillType::AttackPct, 10, 4, "Ofensiva Imperial", "+% ataque"),
        sk(GeneralSkillType::ReconVisionPct, 10, 4, "Exploradores Otomanos", "+% alcance visual"),
        pt(214,172,138, 52,40,32, 104,98,68, 214,176,78, HeadgearStyle::Kalpak, 2));
    add("otomano", 3, "Kazım Karabekir", "Comandante del Este",
        "Disciplinado estratega de fortificaciones y frentes orientales.",
        GeneralSpecialty::Fortress, 3, 6,
        sk(GeneralSkillType::DefensePct, 12, 4, "Reducto de Anatolia", "+% defensa"),
        sk(GeneralSkillType::AttackPct, 8, 4, "Disciplina Táctica", "+% ataque"),
        sk(GeneralSkillType::SiegeFortMitigation, 10, 4, "Asedio de Montaña", "+% ruptura de fuertes"),
        pt(212,170,136, 68,52,40, 104,98,68, 214,176,78, HeadgearStyle::PeakedCap, 1));
    add("otomano", 3, "Rauf Orbay", "Capitán del Hamidiye",
        "Marino otomano célebre por sus incursiones en el Mediterráneo y Egeo.",
        GeneralSpecialty::Naval, 2, 9,
        sk(GeneralSkillType::SpeedPct, 12, 4, "Corsario del Egeo", "+% velocidad naval"),
        sk(GeneralSkillType::AttackPct, 10, 4, "Fuego de Crucero", "+% ataque naval"),
        sk(GeneralSkillType::AntiSubmarinePct, 10, 4, "Vigilancia de Estrechos", "+% defensa submarina"),
        kOttNaval);
    add("otomano", 3, "Cevat Çobanlı", "Héroe de los Dardanelos",
        "Comandante de las baterías costeras que cerraron el estrecho en 1915.",
        GeneralSpecialty::Artillery, 2, 12,
        sk(GeneralSkillType::ArtilleryRangePct, 12, 4, "Baterías de Çanakkale", "+% alcance de fuego"),
        sk(GeneralSkillType::DefensePct, 10, 4, "Fuego Costero", "+% defensa"),
        sk(GeneralSkillType::SiegeFortMitigation, 10, 4, "Obús Pesado", "+% daño a fortificaciones"),
        kOttField);
    add("otomano", 3, "Vecihi Hürkuş", "As de la Aviación Otomana",
        "Pionero de la aviación de combate y reconocimiento otomana.",
        GeneralSpecialty::Air, 2, 15,
        sk(GeneralSkillType::ReconVisionPct, 14, 5, "Patrulla del Bósforo", "+% alcance visual"),
        sk(GeneralSkillType::AirStrikePct, 10, 4, "Escuadrón Otomano", "+% eficacia aérea"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Escolta Ligera", "+% velocidad"),
        kOttAir);

    // ------------------------------------------------------------------------
    // 4. República francesa
    // ------------------------------------------------------------------------
    add("francesa", 4, "Ferdinand Foch", "Mariscal de Francia",
        "Comandante supremo aliado y maestro de la ofensiva coordinada.",
        GeneralSpecialty::Infantry, 3, 1,
        sk(GeneralSkillType::AttackPct, 12, 5, "Espíritu Ofensivo", "+% ataque del regimiento"),
        sk(GeneralSkillType::MoraleRecoveryPct, 12, 5, "Voluntad de Vencer", "+% recuperación de moral"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Coordinación Aliada", "+% velocidad"),
        kFraField);
    add("francesa", 4, "Joseph Joffre", "Héroe del Marne",
        "Estratega francés de la defensa y artillería pesada de 1914.",
        GeneralSpecialty::Artillery, 3, 3,
        sk(GeneralSkillType::DefensePct, 10, 4, "Milagro del Marne", "+% defensa"),
        sk(GeneralSkillType::ArtilleryRangePct, 10, 4, "Cañón de 75 mm", "+% alcance de bombardeo"),
        sk(GeneralSkillType::MoraleRecoveryPct, 10, 5, "Calma Republicana", "+% moral recuperada"),
        pt(226,188,162, 198,196,192, 64,96,134, 214,174,72, HeadgearStyle::Kepi, 2));
    add("francesa", 4, "Philippe Pétain", "Defensor de Verdún",
        "Organizador de la logística rotativa en la Vía Sagrada de Verdún.",
        GeneralSpecialty::Fortress, 3, 6,
        sk(GeneralSkillType::DefensePct, 15, 5, "¡No Pasarán!", "+% defensa posicional"),
        sk(GeneralSkillType::MoraleRecoveryPct, 12, 5, "Vía Sagrada", "+% moral del regimiento"),
        sk(GeneralSkillType::SiegeFortMitigation, 8, 4, "Trinchera Reforzada", "+% eficacia de asedio"),
        pt(226,188,162, 196,194,190, 64,96,134, 214,174,72, HeadgearStyle::Helmet, 1));
    add("francesa", 4, "Georges Guynemer", "As de las Cigüeñas",
        "Legendario piloto francés de caza y reconocimiento sobre el frente.",
        GeneralSpecialty::Air, 3, 9,
        sk(GeneralSkillType::ReconVisionPct, 16, 6, "Escadrille des Cigognes", "+% radio de detección"),
        sk(GeneralSkillType::AirStrikePct, 12, 5, "Caza Superior", "+% potencia aérea"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Vanguardia Aérea", "+% velocidad"),
        kFraAir);
    add("francesa", 4, "Augustin Boué de Lapeyrère", "Almirante del Mediterráneo",
        "Comandante de la flota francesa que aseguró el control mediterráneo.",
        GeneralSpecialty::Naval, 2, 12,
        sk(GeneralSkillType::AttackPct, 10, 4, "Escuadra de Tolón", "+% ataque naval"),
        sk(GeneralSkillType::AntiSubmarinePct, 12, 4, "Bloqueo de Otranto", "+% guerra antisubmarina"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Travesía Segura", "+% velocidad naval"),
        kFraNaval);
    add("francesa", 4, "Jean-Baptiste Estienne", "Padre de la Artillería de Asalto",
        "Creador de los carros de combate Renault FT franceses.",
        GeneralSpecialty::Armor, 3, 15,
        sk(GeneralSkillType::AttackPct, 12, 5, "Artillería de Asalto", "+% ataque blindado/inf."),
        sk(GeneralSkillType::SiegeFortMitigation, 12, 5, "Ruptura Blindada", "+% daño a fortificaciones"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Apoyo Mecanizado", "+% velocidad"),
        pt(224,186,160, 178,174,168, 64,96,134, 214,174,72, HeadgearStyle::Helmet, 2));

    // ------------------------------------------------------------------------
    // 5. Reino Unido - ÚNICO con T.E. Lawrence (y Egipto británico)
    // ------------------------------------------------------------------------
    add("reino unido", 5, "Douglas Haig", "Mariscal de Campo Británico",
        "Comandante en jefe de la Fuerza Expedicionaria Británica.",
        GeneralSpecialty::Infantry, 3, 1,
        sk(GeneralSkillType::AttackPct, 10, 4, "Embestida Imperial", "+% ataque del regimiento"),
        sk(GeneralSkillType::DefensePct, 10, 4, "Línea del Somme", "+% defensa"),
        sk(GeneralSkillType::MoraleRecoveryPct, 10, 4, "Tenacidad Británica", "+% recuperación de moral"),
        kUkField);
    add("reino unido", 5, "T. E. Lawrence", "Lawrence de Arabia",
        "Oficial británico de guerra irregular, sabotaje y incursiones rápidas.",
        GeneralSpecialty::Cavalry, 3, 3,
        sk(GeneralSkillType::SpeedPct, 16, 5, "Incursión del Desierto", "+% velocidad operativa"),
        sk(GeneralSkillType::ReconVisionPct, 16, 6, "Red de Inteligencia", "+% radio de detección"),
        sk(GeneralSkillType::AttackPct, 10, 4, "Golpe de Flanco", "+% ataque sorpresa"),
        kUkLawrence);
    add("reino unido", 5, "John Jellicoe", "Almirante de la Gran Flota",
        "Comandante de la Royal Navy en la batalla de Jutlandia.",
        GeneralSpecialty::Naval, 3, 6,
        sk(GeneralSkillType::AttackPct, 12, 5, "Línea de Jutlandia", "+% ataque naval"),
        sk(GeneralSkillType::DefensePct, 12, 4, "Dominio de los Mares", "+% defensa naval"),
        sk(GeneralSkillType::AntiSubmarinePct, 12, 5, "Convoyes del Atlántico", "+% eficacia antisubmarina"),
        kUkNaval);
    add("reino unido", 5, "Albert Ball", "As del Royal Flying Corps",
        "Pionero británico de la aviación de caza y escolta táctica.",
        GeneralSpecialty::Air, 2, 9,
        sk(GeneralSkillType::ReconVisionPct, 14, 5, "Ojo de Escuadra", "+% alcance visual"),
        sk(GeneralSkillType::AirStrikePct, 12, 5, "Patrulla Ofensiva", "+% potencia aérea"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Coordinación Rápida", "+% velocidad"),
        kUkAir);
    add("reino unido", 5, "Ernest Swinton", "Pionero de los Tanques",
        "Impulsor británico del arma acorazada Mark I en el frente occidental.",
        GeneralSpecialty::Armor, 3, 12,
        sk(GeneralSkillType::AttackPct, 10, 4, "Asalto Mark I", "+% ataque terrestre"),
        sk(GeneralSkillType::SiegeFortMitigation, 14, 5, "Aplastar Trincheras", "+% ruptura de fuertes"),
        sk(GeneralSkillType::DefensePct, 8, 3, "Cobertura Blindada", "+% defensa"),
        pt(226,188,162, 168,164,158, 114,98,70, 212,172,72, HeadgearStyle::PeakedCap, 1));
    add("reino unido", 5, "Edmund Allenby", "Mariscal de Campaña",
        "Maestro de la guerra combinada de artillería y caballería en Oriente.",
        GeneralSpecialty::Artillery, 3, 15,
        sk(GeneralSkillType::ArtilleryRangePct, 10, 4, "Fuego Preparatorio", "+% alcance de artillería"),
        sk(GeneralSkillType::SpeedPct, 10, 4, "Ruptura de Megido", "+% velocidad"),
        sk(GeneralSkillType::AttackPct, 10, 4, "Fuerzas Combinadas", "+% ataque efectivo"),
        kUkField);

    // ------------------------------------------------------------------------
    // 6. Reino de Italia
    // ------------------------------------------------------------------------
    add("italia", 6, "Armando Diaz", "Duca della Vittoria",
        "Comandante supremo italiano vencedor en el Piave y Vittorio Veneto.",
        GeneralSpecialty::Infantry, 3, 1,
        sk(GeneralSkillType::MoraleRecoveryPct, 15, 6, "Renacer del Piave", "+% moral del regimiento"),
        sk(GeneralSkillType::AttackPct, 10, 4, "Vittorio Veneto", "+% ataque efectivo"),
        sk(GeneralSkillType::DefensePct, 10, 4, "Línea del Grappa", "+% defensa"),
        kItaField);
    add("italia", 6, "Luigi Cadorna", "Comandante del Frente Alpino",
        "General de artillería y asaltos sobre posiciones fortificadas alpinas.",
        GeneralSpecialty::Fortress, 2, 3,
        sk(GeneralSkillType::DefensePct, 10, 4, "Reductos Alpinos", "+% defensa"),
        sk(GeneralSkillType::SiegeFortMitigation, 10, 4, "Zapadores Alpinos", "+% penetración fortificada"),
        sk(GeneralSkillType::AttackPct, 8, 3, "Ofensiva del Carso", "+% ataque"),
        pt(220,180,152, 188,184,180, 102,112,96, 212,174,74, HeadgearStyle::PeakedCap, 2));
    add("italia", 6, "Paolo Thaon di Revel", "Gran Almirante del Mar",
        "Jefe de la Regia Marina en el Mediterráneo central y el Adriático.",
        GeneralSpecialty::Naval, 3, 6,
        sk(GeneralSkillType::AttackPct, 10, 4, "Regia Marina", "+% ataque naval"),
        sk(GeneralSkillType::AntiSubmarinePct, 14, 5, "Lanchas MAS", "+% guerra antisubmarina"),
        sk(GeneralSkillType::SpeedPct, 10, 4, "Flota Veloz", "+% velocidad naval"),
        kItaNaval);
    add("italia", 6, "Francesco Baracca", "As del Cavallino Rampante",
        "Máximo as aéreo italiano, emblema inmortalizado de la aviación italiana.",
        GeneralSpecialty::Air, 3, 9,
        sk(GeneralSkillType::ReconVisionPct, 15, 5, "Ojo de Escuadra", "+% alcance visual"),
        sk(GeneralSkillType::AirStrikePct, 12, 5, "Escuadrilla de Ases", "+% potencia aérea"),
        sk(GeneralSkillType::SpeedPct, 10, 3, "Impulso Táctico", "+% velocidad"),
        kItaAir);
    add("italia", 6, "Emanuele Filiberto de Aosta", "Comandante del III Ejército",
        "Príncipe y general de artillería del invicto Tercer Ejército italiano.",
        GeneralSpecialty::Artillery, 2, 12,
        sk(GeneralSkillType::ArtilleryRangePct, 10, 4, "Baterías del Bajo Piave", "+% alcance de fuego"),
        sk(GeneralSkillType::DefensePct, 10, 4, "Armata Invitta", "+% defensa"),
        sk(GeneralSkillType::MoraleRecoveryPct, 10, 4, "Cohesión Regia", "+% recuperación de moral"),
        kItaField);

    // ------------------------------------------------------------------------
    // 7. Reino de España
    // ------------------------------------------------------------------------
    add("espana", 7, "Valeriano Weyler", "Capitán General del Ejército",
        "Veterano estratega español de fortificación y defensa territorial.",
        GeneralSpecialty::Fortress, 3, 1,
        sk(GeneralSkillType::DefensePct, 12, 5, "Defensa Peninsular", "+% defensa del regimiento"),
        sk(GeneralSkillType::MoraleRecoveryPct, 10, 5, "Orden de Campaña", "+% recuperación de moral"),
        sk(GeneralSkillType::SiegeFortMitigation, 8, 4, "Ingenieros Reales", "+% eficacia de asedio"),
        kEspField);
    add("espana", 7, "Manuel Fernández Silvestre", "General de Caballería",
        "Jefe de columnas móviles de caballería y vanguardias españolas.",
        GeneralSpecialty::Cavalry, 2, 3,
        sk(GeneralSkillType::SpeedPct, 14, 4, "Carga de Regulares", "+% velocidad operativa"),
        sk(GeneralSkillType::AttackPct, 10, 4, "Vanguardia Audaz", "+% ataque efectivo"),
        sk(GeneralSkillType::ReconVisionPct, 10, 4, "Exploradores", "+% alcance visual"),
        pt(216,176,146, 82,62,48, 98,104,76, 214,174,68, HeadgearStyle::PeakedCap, 2));
    add("espana", 7, "Augusto Miranda y Godoy", "Almirante de la Armada",
        "Impulsor de los acorazados clase España y la defensa costera.",
        GeneralSpecialty::Naval, 3, 6,
        sk(GeneralSkillType::DefensePct, 12, 4, "Escuadra de El Ferrol", "+% defensa naval"),
        sk(GeneralSkillType::AttackPct, 10, 4, "Acorazados España", "+% ataque naval"),
        sk(GeneralSkillType::AntiSubmarinePct, 10, 4, "Patrulla del Estrecho", "+% defensa submarina"),
        kEspNaval);
    add("espana", 7, "Emilio Herrera Linares", "Pionero de Aeronáutica Militar",
        "Ingeniero y aviador militar español de observación y globos.",
        GeneralSpecialty::Air, 2, 9,
        sk(GeneralSkillType::ReconVisionPct, 16, 5, "Aerostación de Cuatro Vientos", "+% radio visual"),
        sk(GeneralSkillType::ArtilleryRangePct, 8, 4, "Corrección de Tiro", "+% alcance de artillería"),
        sk(GeneralSkillType::AirStrikePct, 8, 4, "Alas Españolas", "+% potencia aérea"),
        kEspAir);
    add("espana", 7, "Miguel Primo de Rivera", "General de Infantería",
        "Comandante peninsular con amplia experiencia en organización militar.",
        GeneralSpecialty::Infantry, 2, 12,
        sk(GeneralSkillType::AttackPct, 10, 4, "Regimientos de Línea", "+% ataque"),
        sk(GeneralSkillType::DefensePct, 8, 3, "Guarnición Firme", "+% defensa"),
        sk(GeneralSkillType::MoraleRecoveryPct, 10, 4, "Moral de Tropa", "+% moral recuperada"),
        pt(220,180,150, 96,76,58, 98,104,76, 214,174,68, HeadgearStyle::PeakedCap, 1));
    add("espana", 7, "Dámaso Berenguer", "General de Estado Mayor",
        "Organizador de operaciones combinadas de infantería y logística.",
        GeneralSpecialty::Artillery, 2, 15,
        sk(GeneralSkillType::ArtilleryRangePct, 10, 4, "Baterías de Campaña", "+% alcance de fuego"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Columna Logística", "+% velocidad"),
        sk(GeneralSkillType::DefensePct, 8, 3, "Despliegue Ordenado", "+% defensa"),
        pt(218,178,148, 136,128,120, 98,104,76, 214,174,68, HeadgearStyle::PeakedCap, 1));

    // ------------------------------------------------------------------------
    // 8. Reino de Portugal
    // ------------------------------------------------------------------------
    add("portugal", 8, "Fernando Tamagnini", "Comandante del CEP",
        "General al mando del Cuerpo Expedicionario Portugués.",
        GeneralSpecialty::Infantry, 3, 1,
        sk(GeneralSkillType::DefensePct, 12, 4, "Resistencia del Lys", "+% defensa"),
        sk(GeneralSkillType::MoraleRecoveryPct, 12, 5, "Espíritu Lusitano", "+% recuperación de moral"),
        sk(GeneralSkillType::AttackPct, 8, 3, "Línea Portuguesa", "+% ataque"),
        kEspField);
    add("portugal", 8, "José Norton de Matos", "Reorganizador del Ejército",
        "Artillero y estratega portugués de movilización moderna.",
        GeneralSpecialty::Artillery, 2, 4,
        sk(GeneralSkillType::ArtilleryRangePct, 10, 4, "Artillería Moderna", "+% alcance"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Movilización", "+% velocidad"),
        sk(GeneralSkillType::AttackPct, 8, 3, "Fuego Sostenido", "+% ataque"),
        pt(220,180,152, 168,162,156, 86,98,84, 214,176,72, HeadgearStyle::PeakedCap, 2));
    add("portugal", 8, "João do Canto e Castro", "Almirante Atlántico",
        "Oficial naval portugués protector de las rutas atlánticas.",
        GeneralSpecialty::Naval, 2, 8,
        sk(GeneralSkillType::AntiSubmarinePct, 12, 5, "Escolta del Tajo", "+% guerra antisubmarina"),
        sk(GeneralSkillType::SpeedPct, 10, 3, "Rutas Atlánticas", "+% velocidad naval"),
        sk(GeneralSkillType::DefensePct, 8, 3, "Defensa Costera", "+% defensa naval"),
        kEspNaval);
    add("portugal", 8, "Sacadura Cabral", "Pionero de Aviación Naval",
        "Aviador y navegante portugués experto en reconocimiento marítimo.",
        GeneralSpecialty::Air, 2, 12,
        sk(GeneralSkillType::ReconVisionPct, 16, 5, "Exploración Atlántica", "+% alcance visual"),
        sk(GeneralSkillType::AirStrikePct, 10, 4, "Escuadra Aérea", "+% potencia aérea"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Navegación Precisa", "+% velocidad"),
        kEspAir);

    // ------------------------------------------------------------------------
    // 9. Reino de Bélgica
    // ------------------------------------------------------------------------
    add("belgica", 9, "Alberto I de Bélgica", "El Rey Caballero",
        "Monarca que lideró personalmente la defensa belga tras el río Yser.",
        GeneralSpecialty::Infantry, 3, 1,
        sk(GeneralSkillType::DefensePct, 14, 5, "Inundación del Yser", "+% defensa"),
        sk(GeneralSkillType::MoraleRecoveryPct, 14, 6, "Rey en el Frente", "+% moral recuperada"),
        sk(GeneralSkillType::AttackPct, 8, 3, "Honor Nacional", "+% ataque"),
        pt(228,190,164, 152,132,96, 84,88,70, 214,174,72, HeadgearStyle::Helmet, 1));
    add("belgica", 9, "Gérard Leman", "Defensor de Lieja",
        "General ingeniero belga de la legendaria resistencia en los fuertes de Lieja.",
        GeneralSpecialty::Fortress, 3, 4,
        sk(GeneralSkillType::DefensePct, 16, 5, "Fuertes de Lieja", "+% defensa fortificada"),
        sk(GeneralSkillType::SiegeFortMitigation, 10, 4, "Casamata Hormigonada", "+% asedio"),
        sk(GeneralSkillType::MoraleRecoveryPct, 8, 4, "Deber Intacto", "+% moral"),
        pt(226,188,162, 194,190,186, 84,88,70, 214,174,72, HeadgearStyle::Kepi, 2));
    add("belgica", 9, "Willy Coppens", "As Belga de los Globos",
        "Aviador belga especialista en cazar globos de observación y reconocimiento.",
        GeneralSpecialty::Air, 3, 8,
        sk(GeneralSkillType::ReconVisionPct, 15, 5, "Cazador de Globos", "+% alcance visual"),
        sk(GeneralSkillType::AirStrikePct, 12, 5, "Escuadra del Yser", "+% eficacia aérea"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Vuelo Rasante", "+% velocidad"),
        kFraAir);
    add("belgica", 9, "Léon de Witte", "Héroe de Halen",
        "Comandante de la división de caballería belga victoriosa en Halen.",
        GeneralSpecialty::Cavalry, 2, 12,
        sk(GeneralSkillType::SpeedPct, 12, 4, "Cascos de Plata", "+% velocidad"),
        sk(GeneralSkillType::AttackPct, 10, 4, "Carga de Halen", "+% ataque"),
        sk(GeneralSkillType::DefensePct, 8, 3, "Línea Flanqueada", "+% defensa"),
        pt(226,188,162, 178,172,166, 84,88,70, 214,174,72, HeadgearStyle::Helmet, 2));

    // ------------------------------------------------------------------------
    // 10. Países Bajos
    // ------------------------------------------------------------------------
    add("paises bajos", 10, "Cornelis Snijders", "Comandante en Jefe",
        "Jefe del ejército neerlandés y de la Línea de Agua de Defensa.",
        GeneralSpecialty::Fortress, 3, 1,
        sk(GeneralSkillType::DefensePct, 14, 5, "Línea de Agua", "+% defensa"),
        sk(GeneralSkillType::MoraleRecoveryPct, 10, 4, "Vigilancia Fronteriza", "+% moral"),
        sk(GeneralSkillType::SiegeFortMitigation, 8, 4, "Esclusas Tácticas", "+% fortificación"),
        pt(228,190,164, 186,182,178, 72,82,94, 214,174,72, HeadgearStyle::PeakedCap, 2));
    add("paises bajos", 10, "Willem Naudin ten Cate", "Almirante de la Flota",
        "Vicealmirante neerlandés experto en defensa marítima del Mar del Norte.",
        GeneralSpecialty::Naval, 2, 4,
        sk(GeneralSkillType::DefensePct, 12, 4, "Escuadra de Den Helder", "+% defensa naval"),
        sk(GeneralSkillType::AntiSubmarinePct, 12, 5, "Estrechos Seguros", "+% antisubmarino"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Navegación Costera", "+% velocidad naval"),
        kUkNaval);
    add("paises bajos", 10, "Hendrik Walaardt Sacré", "Pionero de Soesterberg",
        "Fundador de la división aérea militar de los Países Bajos.",
        GeneralSpecialty::Air, 2, 8,
        sk(GeneralSkillType::ReconVisionPct, 15, 5, "Patrulla de Soesterberg", "+% alcance visual"),
        sk(GeneralSkillType::AirStrikePct, 10, 4, "Escuadrón Aéreo", "+% potencia aérea"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Enlace Táctico", "+% velocidad"),
        kUkAir);
    add("paises bajos", 10, "Popko Pop", "Jefe del Estado Mayor",
        "General de infantería e ingenieros del ejército real neerlandés.",
        GeneralSpecialty::Infantry, 2, 12,
        sk(GeneralSkillType::AttackPct, 10, 4, "Cuerpo Móvil", "+% ataque"),
        sk(GeneralSkillType::DefensePct, 10, 4, "Brigada de Línea", "+% defensa"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Marcha Ordenada", "+% velocidad"),
        pt(226,188,162, 162,158,152, 72,82,94, 214,174,72, HeadgearStyle::PeakedCap, 1));

    // ------------------------------------------------------------------------
    // 11. Luxemburgo
    // ------------------------------------------------------------------------
    add("luxemburgo", 11, "Émile Speller", "Comandante de la Guardia",
        "Comandante de la compañía de voluntarios y guardia gran ducal.",
        GeneralSpecialty::Fortress, 2, 1,
        sk(GeneralSkillType::DefensePct, 14, 5, "Ciudadela del Alzette", "+% defensa"),
        sk(GeneralSkillType::MoraleRecoveryPct, 12, 4, "Espíritu Cívico", "+% moral"),
        sk(GeneralSkillType::SiegeFortMitigation, 8, 3, "Bastiones de Vauban", "+% fortificación"),
        pt(226,188,162, 156,148,138, 68,84,104, 214,174,72, HeadgearStyle::Kepi, 1));
    add("luxemburgo", 11, "Joseph Gauthier", "Comandante de Infantería",
        "Oficial luxemburgués de defensa territorial y fronteras del Mosela.",
        GeneralSpecialty::Infantry, 2, 5,
        sk(GeneralSkillType::AttackPct, 10, 4, "Brigada del Mosela", "+% ataque"),
        sk(GeneralSkillType::DefensePct, 10, 4, "Paso Defendido", "+% defensa"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Reagrupamiento", "+% velocidad"),
        pt(226,188,162, 112,88,68, 68,84,104, 214,174,72, HeadgearStyle::PeakedCap, 1));
    add("luxemburgo", 11, "Félix de Luxemburgo", "Oficial de Caballería",
        "Príncipe y oficial de enlace al servicio del Gran Ducado.",
        GeneralSpecialty::Cavalry, 2, 10,
        sk(GeneralSkillType::SpeedPct, 12, 4, "Escolta Rápida", "+% velocidad"),
        sk(GeneralSkillType::ReconVisionPct, 12, 4, "Vanguardia", "+% detección"),
        sk(GeneralSkillType::AttackPct, 8, 3, "Choque Ligero", "+% ataque"),
        pt(228,190,164, 78,58,44, 68,84,104, 214,174,72, HeadgearStyle::PeakedCap, 0));
    add("luxemburgo", 11, "Jean-Pierre Muller", "Batería de Frontera",
        "Oficial de artillería encargado de proteger el acero del sur.",
        GeneralSpecialty::Artillery, 2, 14,
        sk(GeneralSkillType::ArtilleryRangePct, 10, 4, "Baterías del Sur", "+% alcance"),
        sk(GeneralSkillType::AttackPct, 8, 3, "Salva Defensiva", "+% ataque"),
        sk(GeneralSkillType::DefensePct, 8, 3, "Posición Firme", "+% defensa"),
        pt(224,186,160, 144,136,128, 68,84,104, 214,174,72, HeadgearStyle::Kepi, 2));

    // ------------------------------------------------------------------------
    // 12. Suiza
    // ------------------------------------------------------------------------
    add("suiza", 12, "Ulrich Wille", "General de la Confederación",
        "Comandante en jefe del ejército suizo durante toda la Gran Guerra.",
        GeneralSpecialty::Fortress, 3, 1,
        sk(GeneralSkillType::DefensePct, 15, 5, "Reducto Alpino", "+% defensa"),
        sk(GeneralSkillType::MoraleRecoveryPct, 12, 5, "Milicia Armada", "+% recuperación de moral"),
        sk(GeneralSkillType::AttackPct, 8, 3, "Contraataque Helvético", "+% ataque"),
        pt(226,188,162, 188,184,180, 96,104,92, 206,48,48, HeadgearStyle::PeakedCap, 2));
    add("suiza", 12, "Theophil Sprecher von Bernegg", "Jefe del Estado Mayor Suizo",
        "Estratega helvético de movilización rápida en pasos montañosos.",
        GeneralSpecialty::Infantry, 2, 5,
        sk(GeneralSkillType::SpeedPct, 10, 4, "Movilización Alpina", "+% velocidad"),
        sk(GeneralSkillType::DefensePct, 12, 4, "Pasos Cerrados", "+% defensa"),
        sk(GeneralSkillType::ReconVisionPct, 10, 4, "Centinelas de Cumbre", "+% radio visual"),
        pt(226,188,162, 174,170,164, 96,104,92, 206,48,48, HeadgearStyle::PeakedCap, 2));
    add("suiza", 12, "Oskar Bider", "Pionero de Aviación Suiza",
        "Aviador suizo que cruzó los Alpes e impulsó la fuerza aérea alpina.",
        GeneralSpecialty::Air, 2, 9,
        sk(GeneralSkillType::ReconVisionPct, 16, 5, "Vuelo Transalpino", "+% alcance visual"),
        sk(GeneralSkillType::AirStrikePct, 10, 4, "Escuadrilla Alpina", "+% potencia aérea"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Viento de Cumbres", "+% velocidad"),
        kAusAir);
    add("suiza", 12, "Hermann Steinbuch", "Artillería de San Gotardo",
        "Oficial suizo de las baterías fortificadas de San Gotardo.",
        GeneralSpecialty::Artillery, 2, 13,
        sk(GeneralSkillType::ArtilleryRangePct, 12, 4, "Cañones del Gotardo", "+% alcance"),
        sk(GeneralSkillType::DefensePct, 10, 4, "Baterías Ocultas", "+% defensa"),
        sk(GeneralSkillType::SiegeFortMitigation, 10, 4, "Tiro de Alta Cota", "+% eficacia asedio"),
        pt(224,186,160, 148,142,136, 96,104,92, 206,48,48, HeadgearStyle::PeakedCap, 2));

    // ------------------------------------------------------------------------
    // 13. Reino de Dinamarca
    // ------------------------------------------------------------------------
    add("dinamarca", 13, "Vilhelm Gørtz", "Comandante en Jefe Danés",
        "General encargado de la Fuerza de Seguridad danesa y Jutlandia.",
        GeneralSpecialty::Infantry, 2, 1,
        sk(GeneralSkillType::DefensePct, 12, 5, "Línea de Copenhague", "+% defensa"),
        sk(GeneralSkillType::MoraleRecoveryPct, 12, 4, "Guardia Danesa", "+% moral"),
        sk(GeneralSkillType::AttackPct, 8, 3, "Contraataque", "+% ataque"),
        kGerField);
    add("dinamarca", 13, "Otto Kofoed-Hansen", "Almirante del Øresund",
        "Vicealmirante danés protector de los estrechos entre el Mar del Norte y Báltico.",
        GeneralSpecialty::Naval, 3, 5,
        sk(GeneralSkillType::DefensePct, 12, 4, "Minado del Belt", "+% defensa naval"),
        sk(GeneralSkillType::AntiSubmarinePct, 14, 5, "Patrulla del Estrecho", "+% antisubmarino"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Torpederos Daneses", "+% velocidad naval"),
        kGerNaval);
    add("dinamarca", 13, "Ellis Tuxen", "Artillería Real Danesa",
        "Comandante de las baterías pesadas costeras de Zeeland.",
        GeneralSpecialty::Artillery, 2, 10,
        sk(GeneralSkillType::ArtilleryRangePct, 12, 4, "Fuerte de Trekroner", "+% alcance"),
        sk(GeneralSkillType::DefensePct, 10, 4, "Baterías Costeras", "+% defensa"),
        sk(GeneralSkillType::AttackPct, 8, 3, "Fuego de Barricada", "+% ataque"),
        pt(228,190,164, 178,174,168, 76,92,86, 206,44,44, HeadgearStyle::PeakedCap, 2));
    add("dinamarca", 13, "Ulrik Birch", "Pionero Aéreo Danés",
        "Aviador naval y militar de reconocimiento sobre los estrechos.",
        GeneralSpecialty::Air, 2, 14,
        sk(GeneralSkillType::ReconVisionPct, 15, 5, "Alas sobre el Báltico", "+% alcance visual"),
        sk(GeneralSkillType::AirStrikePct, 10, 4, "Escuadrón Costero", "+% potencia aérea"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Reconocimiento Rápido", "+% velocidad"),
        kUkAir);

    // ------------------------------------------------------------------------
    // 14. Reino de Noruega
    // ------------------------------------------------------------------------
    add("noruega", 14, "Jens Bratlie", "Comandante Territorial",
        "Oficial noruego y estadista de la defensa independiente tras 1905.",
        GeneralSpecialty::Infantry, 2, 1,
        sk(GeneralSkillType::DefensePct, 13, 5, "Defensa de los Fiordos", "+% defensa"),
        sk(GeneralSkillType::MoraleRecoveryPct, 12, 4, "Espíritu Nórdico", "+% moral"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Esquíes Militares", "+% velocidad"),
        pt(230,192,166, 176,170,164, 72,88,76, 208,168,72, HeadgearStyle::PeakedCap, 2));
    add("noruega", 14, "Karl Dawes", "Almirante de Noruega",
        "Almirante de los acorazados costeros Norge y Eidsvold.",
        GeneralSpecialty::Naval, 3, 5,
        sk(GeneralSkillType::DefensePct, 12, 4, "Escuadra de Horten", "+% defensa naval"),
        sk(GeneralSkillType::AntiSubmarinePct, 14, 5, "Aguas del Mar del Norte", "+% antisubmarino"),
        sk(GeneralSkillType::AttackPct, 8, 4, "Tiro de Fiordo", "+% ataque naval"),
        kUkNaval);
    add("noruega", 14, "Einar Sem-Jacobsen", "Pionero Aéreo de Kjeller",
        "Fundador de la fuerza aérea del ejército noruego en Kjeller.",
        GeneralSpecialty::Air, 2, 10,
        sk(GeneralSkillType::ReconVisionPct, 16, 5, "Patrulla Polar", "+% alcance visual"),
        sk(GeneralSkillType::AirStrikePct, 10, 4, "Escuadrón de Kjeller", "+% potencia aérea"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Enlace Rápido", "+% velocidad"),
        kUkAir);
    add("noruega", 14, "Christian Sparre", "Baterías de Oscarsborg",
        "Almirante y artillero de fortificaciones costeras noruegas.",
        GeneralSpecialty::Artillery, 2, 14,
        sk(GeneralSkillType::ArtilleryRangePct, 12, 4, "Oscarsborg", "+% alcance"),
        sk(GeneralSkillType::DefensePct, 10, 4, "Torpedos y Cañones", "+% defensa"),
        sk(GeneralSkillType::SiegeFortMitigation, 8, 4, "Fuego Concentrado", "+% asedio"),
        kUkNaval);

    // ------------------------------------------------------------------------
    // 15. Reino de Suecia
    // ------------------------------------------------------------------------
    add("suecia", 15, "Knut Bildt", "Jefe del Estado Mayor Sueco",
        "Comandante sueco modernizador del ejército y defensa del norte.",
        GeneralSpecialty::Infantry, 3, 1,
        sk(GeneralSkillType::DefensePct, 12, 4, "Guardia Sueca", "+% defensa"),
        sk(GeneralSkillType::AttackPct, 10, 4, "Doctrina de Fuego", "+% ataque"),
        sk(GeneralSkillType::MoraleRecoveryPct, 10, 4, "Disciplina Nórdica", "+% moral"),
        pt(230,192,166, 178,174,168, 64,84,116, 218,184,78, HeadgearStyle::PeakedCap, 2));
    add("suecia", 15, "Wilhelm Dyrssen", "Almirante del Báltico",
        "Comandante de la flota acorazada sueca en Karlskrona.",
        GeneralSpecialty::Naval, 3, 5,
        sk(GeneralSkillType::AttackPct, 11, 4, "Acorazados Sverige", "+% ataque naval"),
        sk(GeneralSkillType::DefensePct, 11, 4, "Archipiélago Armado", "+% defensa naval"),
        sk(GeneralSkillType::AntiSubmarinePct, 12, 4, "Escolta Báltica", "+% antisubmarino"),
        kGerNaval);
    add("suecia", 15, "Enoch Thulin", "Constructor y Aviador Sueco",
        "Impulsor de la industria aeronáutica militar en Landskrona.",
        GeneralSpecialty::Air, 2, 9,
        sk(GeneralSkillType::ReconVisionPct, 15, 5, "Patrulla del Báltico", "+% alcance visual"),
        sk(GeneralSkillType::AirStrikePct, 11, 4, "Cazas Thulin", "+% potencia aérea"),
        sk(GeneralSkillType::SpeedPct, 9, 3, "Vuelo Veloz", "+% velocidad"),
        kGerAir);
    add("suecia", 15, "Hugo Jungstedt", "Comandante de Boden",
        "General al mando de la poderosa fortaleza ártica de Boden.",
        GeneralSpecialty::Fortress, 2, 13,
        sk(GeneralSkillType::DefensePct, 14, 5, "Fortaleza de Boden", "+% defensa fortificada"),
        sk(GeneralSkillType::ArtilleryRangePct, 10, 4, "Torretas Blindadas", "+% alcance"),
        sk(GeneralSkillType::MoraleRecoveryPct, 10, 4, "Guarnición del Norte", "+% moral"),
        pt(228,190,164, 186,182,178, 64,84,116, 218,184,78, HeadgearStyle::PeakedCap, 2));

    // ------------------------------------------------------------------------
    // 16. Gran Ducado de Finlandia
    // ------------------------------------------------------------------------
    add("finlandia", 16, "C. G. E. Mannerheim", "Mariscal de Finlandia",
        "Caballero brillante, estratega del invierno y padre de la defensa finesa.",
        GeneralSpecialty::Cavalry, 3, 1,
        sk(GeneralSkillType::DefensePct, 14, 5, "Muralla de Carelia", "+% defensa"),
        sk(GeneralSkillType::SpeedPct, 12, 4, "Maniobra Invernal", "+% velocidad"),
        sk(GeneralSkillType::MoraleRecoveryPct, 14, 6, "Sisu Finés", "+% recuperación de moral"),
        pt(228,190,164, 152,146,138, 108,112,114, 218,184,84, HeadgearStyle::Kalpak, 1));
    add("finlandia", 16, "Hannes Ignatius", "Estratega de Infantería",
        "Jefe de planificación del ejército finés en terrenos boscosos.",
        GeneralSpecialty::Infantry, 2, 5,
        sk(GeneralSkillType::AttackPct, 10, 4, "Táctica Motti", "+% ataque en bosque"),
        sk(GeneralSkillType::ReconVisionPct, 12, 4, "Exploradores de Bosque", "+% detección"),
        sk(GeneralSkillType::DefensePct, 8, 3, "Emboscada", "+% defensa"),
        pt(228,190,164, 168,162,156, 108,112,114, 218,184,84, HeadgearStyle::PeakedCap, 1));
    add("finlandia", 16, "Karl Fredrik Wilkama", "Comandante de Campaña",
        "General finlandés especialista en coordinación de artillería e infantería.",
        GeneralSpecialty::Artillery, 2, 10,
        sk(GeneralSkillType::ArtilleryRangePct, 10, 4, "Baterías del Istmo", "+% alcance"),
        sk(GeneralSkillType::AttackPct, 10, 4, "Fuego Preciso", "+% ataque"),
        sk(GeneralSkillType::MoraleRecoveryPct, 8, 4, "Firmeza", "+% moral"),
        pt(228,190,164, 96,82,66, 108,112,114, 218,184,84, HeadgearStyle::PeakedCap, 1));
    add("finlandia", 16, "Väinö Valve", "Comandante de Defensa Costera",
        "Marino finés defensor del Golfo de Finlandia.",
        GeneralSpecialty::Naval, 2, 14,
        sk(GeneralSkillType::DefensePct, 12, 4, "Archipiélago del Golfo", "+% defensa naval"),
        sk(GeneralSkillType::AntiSubmarinePct, 12, 4, "Minas Costeras", "+% antisubmarino"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Lanchas Rápidas", "+% velocidad naval"),
        kRusNaval);

    // ------------------------------------------------------------------------
    // 17. Reino de Serbia
    // ------------------------------------------------------------------------
    add("serbia", 17, "Radomir Putnik", "Voivoda de Serbia",
        "Estratega supremo serbio en las Guerras Balcánicas y 1914.",
        GeneralSpecialty::Infantry, 3, 1,
        sk(GeneralSkillType::DefensePct, 14, 5, "Escudo de Serbia", "+% defensa"),
        sk(GeneralSkillType::MoraleRecoveryPct, 14, 6, "Moral Indomable", "+% recuperación de moral"),
        sk(GeneralSkillType::AttackPct, 10, 3, "Contraofensiva", "+% ataque"),
        pt(220,180,152, 188,184,180, 96,94,74, 206,46,46, HeadgearStyle::PeakedCap, 4));
    add("serbia", 17, "Živojin Mišić", "Vencedor del Kolubara",
        "Genio táctico del contraataque sorpresa del Kolubara.",
        GeneralSpecialty::Artillery, 3, 4,
        sk(GeneralSkillType::AttackPct, 13, 5, "Golpe del Kolubara", "+% ataque"),
        sk(GeneralSkillType::ArtilleryRangePct, 10, 4, "Fuego en Pendiente", "+% alcance"),
        sk(GeneralSkillType::SpeedPct, 10, 3, "Contraataque Relámpago", "+% velocidad"),
        pt(220,180,152, 174,170,166, 96,94,74, 206,46,46, HeadgearStyle::PeakedCap, 2));
    add("serbia", 17, "Stepa Stepanović", "Héroe del Monte Cer",
        "Mariscal serbio de la primera victoria aliada en 1914.",
        GeneralSpecialty::Fortress, 3, 8,
        sk(GeneralSkillType::DefensePct, 13, 5, "Cresta del Cer", "+% defensa"),
        sk(GeneralSkillType::SiegeFortMitigation, 10, 4, "Fuerza de Asalto", "+% penetración"),
        sk(GeneralSkillType::MoraleRecoveryPct, 10, 4, "Tenacidad Balcánica", "+% moral"),
        pt(220,180,152, 168,162,158, 96,94,74, 206,46,46, HeadgearStyle::PeakedCap, 2));
    add("serbia", 17, "Petar Bojović", "Ruptura de Salónica",
        "Mariscal de caballería e infantería en la liberación de 1918.",
        GeneralSpecialty::Cavalry, 2, 12,
        sk(GeneralSkillType::SpeedPct, 14, 4, "Ruptura del Vardar", "+% velocidad"),
        sk(GeneralSkillType::AttackPct, 10, 4, "Persecución", "+% ataque"),
        sk(GeneralSkillType::ReconVisionPct, 10, 4, "Vanguardia", "+% detección"),
        pt(220,180,152, 174,170,164, 96,94,74, 206,46,46, HeadgearStyle::PeakedCap, 2));

    // ------------------------------------------------------------------------
    // 18. Reino de Rumanía
    // ------------------------------------------------------------------------
    add("rumania", 18, "Alexandru Averescu", "Héroe de Mărăști",
        "Mariscal rumano vencedor de la ofensiva de Mărăști en 1917.",
        GeneralSpecialty::Infantry, 3, 1,
        sk(GeneralSkillType::AttackPct, 12, 4, "Ofensiva de Mărăști", "+% ataque"),
        sk(GeneralSkillType::DefensePct, 10, 4, "Línea del Siret", "+% defensa"),
        sk(GeneralSkillType::MoraleRecoveryPct, 12, 5, "Resurgir Rumano", "+% moral"),
        pt(222,182,154, 178,174,168, 92,98,84, 214,174,72, HeadgearStyle::PeakedCap, 2));
    add("rumania", 18, "Constantin Prezan", "Estratega de Moldavia",
        "Jefe del Estado Mayor rumano que salvó Moldavia en 1917.",
        GeneralSpecialty::Artillery, 2, 4,
        sk(GeneralSkillType::ArtilleryRangePct, 10, 4, "Baterías del Siret", "+% alcance"),
        sk(GeneralSkillType::DefensePct, 10, 4, "Coordinación de Frente", "+% defensa"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Despliegue Rápido", "+% velocidad"),
        pt(222,182,154, 168,162,156, 92,98,84, 214,174,72, HeadgearStyle::Kepi, 2));
    add("rumania", 18, "Eremia Grigorescu", "Defensor de Mărășești",
        "Célebre por su lema «¡Por aquí no se pasa!» en Mărășești.",
        GeneralSpecialty::Fortress, 3, 8,
        sk(GeneralSkillType::DefensePct, 15, 5, "¡Pe aici nu se trece!", "+% defensa"),
        sk(GeneralSkillType::MoraleRecoveryPct, 12, 5, "Muralla Humana", "+% moral"),
        sk(GeneralSkillType::SiegeFortMitigation, 8, 4, "Fortificación de Río", "+% asedio"),
        pt(220,180,152, 86,68,52, 92,98,84, 214,174,72, HeadgearStyle::Helmet, 2));
    add("rumania", 18, "Vasile Scodrea", "Escuadra del Danubio",
        "Comandante naval rumano en los monitores fluviales y el Mar Negro.",
        GeneralSpecialty::Naval, 2, 12,
        sk(GeneralSkillType::DefensePct, 10, 4, "Monitores del Danubio", "+% defensa naval"),
        sk(GeneralSkillType::AntiSubmarinePct, 12, 4, "Defensa de Constanța", "+% antisubmarino"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Escuadra Costera", "+% velocidad naval"),
        kFraNaval);

    // ------------------------------------------------------------------------
    // 19. Principado de Montenegro
    // ------------------------------------------------------------------------
    add("montenegro", 19, "Janko Vukotić", "Sirdar de Montenegro",
        "Héroe de la batalla de Mojkovac protegiendo la retirada aliada.",
        GeneralSpecialty::Infantry, 3, 1,
        sk(GeneralSkillType::DefensePct, 15, 5, "Paso de Mojkovac", "+% defensa"),
        sk(GeneralSkillType::MoraleRecoveryPct, 14, 5, "Leones del Lovćen", "+% moral"),
        sk(GeneralSkillType::AttackPct, 8, 3, "Asalto Montañés", "+% ataque"),
        pt(218,178,150, 96,76,58, 92,88,72, 208,168,72, HeadgearStyle::PeakedCap, 2));
    add("montenegro", 19, "Mitar Martinović", "General de Artillería",
        "Oficial montenegrino formado en artillería de sitio y montaña.",
        GeneralSpecialty::Artillery, 2, 5,
        sk(GeneralSkillType::ArtilleryRangePct, 11, 4, "Baterías del Lovćen", "+% alcance"),
        sk(GeneralSkillType::SiegeFortMitigation, 10, 4, "Asedio Balcánico", "+% penetración"),
        sk(GeneralSkillType::AttackPct, 8, 3, "Salva de Cumbre", "+% ataque"),
        pt(218,178,150, 156,148,142, 92,88,72, 208,168,72, HeadgearStyle::PeakedCap, 2));
    add("montenegro", 19, "Radomir Vešović", "Comandante de Brigadas",
        "General montenegrino especialista en combate defensivo alpino.",
        GeneralSpecialty::Fortress, 2, 10,
        sk(GeneralSkillType::DefensePct, 12, 4, "Rocas del Adriático", "+% defensa"),
        sk(GeneralSkillType::SpeedPct, 10, 3, "Sendas de Montaña", "+% velocidad"),
        sk(GeneralSkillType::MoraleRecoveryPct, 10, 4, "Resistencia", "+% moral"),
        pt(220,180,152, 82,64,48, 92,88,72, 208,168,72, HeadgearStyle::PeakedCap, 1));
    add("montenegro", 19, "Krsto Popović", "Guerrillero del Karst",
        "Oficial montenegrino experto en incursiones rápidas de montaña.",
        GeneralSpecialty::Cavalry, 2, 14,
        sk(GeneralSkillType::SpeedPct, 14, 4, "Marcha Ligera", "+% velocidad"),
        sk(GeneralSkillType::ReconVisionPct, 12, 4, "Oteadores del Karst", "+% alcance visual"),
        sk(GeneralSkillType::AttackPct, 8, 3, "Golpe de Mano", "+% ataque"),
        pt(220,180,152, 68,52,40, 92,88,72, 208,168,72, HeadgearStyle::Kalpak, 2));

    // ------------------------------------------------------------------------
    // 20. Reino de Grecia
    // ------------------------------------------------------------------------
    add("grecia", 20, "Pavlos Kountouriotis", "Almirante del Averof",
        "Héroe naval de las batallas de Elli y Lemnos al mando del Averof.",
        GeneralSpecialty::Naval, 3, 1,
        sk(GeneralSkillType::AttackPct, 13, 5, "Crucero Averof", "+% ataque naval"),
        sk(GeneralSkillType::SpeedPct, 12, 4, "Maniobra en el Egeo", "+% velocidad naval"),
        sk(GeneralSkillType::AntiSubmarinePct, 10, 4, "Dominio del Egeo", "+% antisubmarino"),
        kUkNaval);
    add("grecia", 20, "Konstantinos Sapountzakis", "Conquistador de Bizani",
        "General de infantería y artillería griego en el frente del Epiro.",
        GeneralSpecialty::Infantry, 2, 4,
        sk(GeneralSkillType::AttackPct, 11, 4, "Asalto al Epiro", "+% ataque"),
        sk(GeneralSkillType::DefensePct, 10, 4, "Guardia Evzone", "+% defensa"),
        sk(GeneralSkillType::MoraleRecoveryPct, 10, 4, "Moral Helénica", "+% moral"),
        pt(218,178,150, 178,174,168, 86,98,84, 214,174,72, HeadgearStyle::PeakedCap, 2));
    add("grecia", 20, "Panagiotis Danglis", "Artillero Schneider-Danglis",
        "Diseñador de obuses de montaña y comandante griego en Salónica.",
        GeneralSpecialty::Artillery, 3, 8,
        sk(GeneralSkillType::ArtilleryRangePct, 12, 4, "Obús Danglis", "+% alcance"),
        sk(GeneralSkillType::SiegeFortMitigation, 12, 5, "Fuego sobre Bizani", "+% asedio"),
        sk(GeneralSkillType::AttackPct, 8, 3, "Batería Ligera", "+% ataque"),
        pt(218,178,150, 186,182,178, 86,98,84, 214,174,72, HeadgearStyle::Kepi, 4));
    add("grecia", 20, "Aristeidis Moraitinis", "As Naval Helénico",
        "Pionero griego del bombardeo y caza naval sobre los estrechos.",
        GeneralSpecialty::Air, 2, 12,
        sk(GeneralSkillType::ReconVisionPct, 15, 5, "Hidroaviones del Egeo", "+% alcance visual"),
        sk(GeneralSkillType::AirStrikePct, 12, 5, "Ataque Costero", "+% potencia aérea"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Incursión Aérea", "+% velocidad"),
        kUkAir);

    // ------------------------------------------------------------------------
    // 21. Principado de Bulgaria
    // ------------------------------------------------------------------------
    add("bulgaria", 21, "Nikola Zhekov", "Comandante en Jefe Búlgaro",
        "Jefe supremo de los ejércitos búlgaros en los Balcanes.",
        GeneralSpecialty::Infantry, 3, 1,
        sk(GeneralSkillType::AttackPct, 11, 4, "Fuerza de Choque Búlgara", "+% ataque"),
        sk(GeneralSkillType::DefensePct, 11, 4, "Posición de Dobruja", "+% defensa"),
        sk(GeneralSkillType::MoraleRecoveryPct, 10, 4, "Disciplina Férrea", "+% moral"),
        pt(220,180,152, 162,158,152, 92,98,74, 206,48,48, HeadgearStyle::PeakedCap, 2));
    add("bulgaria", 21, "Vladimir Vazov", "Defensor de Doiran",
        "Comandante invicto que resistió asaltos abrumadores en Doiran.",
        GeneralSpecialty::Fortress, 3, 4,
        sk(GeneralSkillType::DefensePct, 16, 5, "Muralla de Doiran", "+% defensa"),
        sk(GeneralSkillType::MoraleRecoveryPct, 12, 5, "Moral Inquebrantable", "+% moral"),
        sk(GeneralSkillType::ArtilleryRangePct, 8, 3, "Fuego Cruzado", "+% alcance"),
        pt(220,180,152, 148,142,136, 92,98,74, 206,48,48, HeadgearStyle::PeakedCap, 2));
    add("bulgaria", 21, "Georgi Todorov", "Artillería e Ingeniería",
        "Maestro de la cortina artillera búlgara en Tracia y Macedonia.",
        GeneralSpecialty::Artillery, 2, 8,
        sk(GeneralSkillType::ArtilleryRangePct, 11, 4, "Baterías de Adrianópolis", "+% alcance"),
        sk(GeneralSkillType::SiegeFortMitigation, 12, 4, "Ruptura Balcánica", "+% asedio"),
        sk(GeneralSkillType::AttackPct, 9, 3, "Tiro Concentrado", "+% ataque"),
        pt(220,180,152, 168,162,158, 92,98,74, 206,48,48, HeadgearStyle::PeakedCap, 2));
    add("bulgaria", 21, "Ivan Kolev", "Padre de la Caballería Búlgara",
        "Brillante comandante de las cargas de caballería en Dobruja.",
        GeneralSpecialty::Cavalry, 3, 12,
        sk(GeneralSkillType::SpeedPct, 15, 5, "Caballería de Dobruja", "+% velocidad"),
        sk(GeneralSkillType::AttackPct, 11, 4, "Sable en Flanco", "+% ataque"),
        sk(GeneralSkillType::ReconVisionPct, 10, 4, "Exploradores Rápidos", "+% detección"),
        pt(220,180,152, 74,56,42, 92,98,74, 206,48,48, HeadgearStyle::Kalpak, 2));

    // ------------------------------------------------------------------------
    // 22. Bosnia y Herzegovina
    // ------------------------------------------------------------------------
    add("bosnia", 22, "Stjepan Sarkotić", "Gobernador Militar de Bosnia",
        "Comandante de las defensas montañosas de Sarajevo y el Drina.",
        GeneralSpecialty::Fortress, 2, 1,
        sk(GeneralSkillType::DefensePct, 13, 5, "Reductos del Drina", "+% defensa"),
        sk(GeneralSkillType::MoraleRecoveryPct, 10, 4, "Disciplina Alpina", "+% moral"),
        sk(GeneralSkillType::SiegeFortMitigation, 8, 4, "Fuerte de Sarajevo", "+% asedio"),
        kAusField);
    add("bosnia", 22, "Mihajlo Mihaljević", "Regimientos Bosniacos",
        "Comandante de las célebres divisiones de infantería bosnio-herzegovinas.",
        GeneralSpecialty::Infantry, 3, 5,
        sk(GeneralSkillType::AttackPct, 12, 4, "Asalto Bosniaco", "+% ataque"),
        sk(GeneralSkillType::MoraleRecoveryPct, 12, 5, "Valor de Regimiento", "+% moral"),
        sk(GeneralSkillType::DefensePct, 8, 3, "Paso Montañoso", "+% defensa"),
        pt(220,180,152, 148,142,136, 102,114,122, 208,48,48, HeadgearStyle::Kalpak, 2));
    add("bosnia", 22, "Emil Uzelac", "Pionero Aéreo Dálmata-Bosnio",
        "Comandante y piloto pionero de reconocimiento sobre los Balcanes.",
        GeneralSpecialty::Air, 2, 10,
        sk(GeneralSkillType::ReconVisionPct, 15, 5, "Ojo de los Balcanes", "+% alcance visual"),
        sk(GeneralSkillType::AirStrikePct, 10, 4, "Escuadrón Aéreo", "+% potencia aérea"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Despliegue", "+% velocidad"),
        kAusAir);
    add("bosnia", 22, "Muhamed Hadžijamaković", "Defensa del Vardar",
        "Comandante local de columnas ligeras en terreno montañoso.",
        GeneralSpecialty::Cavalry, 2, 14,
        sk(GeneralSkillType::SpeedPct, 12, 4, "Sendas del Dinárico", "+% velocidad"),
        sk(GeneralSkillType::AttackPct, 9, 4, "Vanguardia", "+% ataque"),
        sk(GeneralSkillType::ReconVisionPct, 10, 4, "Vigilancia", "+% detección"),
        pt(216,174,144, 68,52,40, 96,92,74, 214,174,72, HeadgearStyle::Kalpak, 1));

    // ------------------------------------------------------------------------
    // 23. Argelia francesa
    // ------------------------------------------------------------------------
    add("argelia", 23, "François-Henry Laperrine", "Comandante Sahariano",
        "Creador de las compañías meharistas de patrulla y largo alcance.",
        GeneralSpecialty::Cavalry, 3, 1,
        sk(GeneralSkillType::SpeedPct, 15, 5, "Compañías Saharianas", "+% velocidad"),
        sk(GeneralSkillType::ReconVisionPct, 15, 5, "Horizonte del Atlas", "+% alcance visual"),
        sk(GeneralSkillType::AttackPct, 8, 3, "Incursión Móvil", "+% ataque"),
        kFraField);
    add("argelia", 23, "Charles Mangin", "Comandante de Choque",
        "General curtido en África del Norte, maestro del asalto decidido.",
        GeneralSpecialty::Infantry, 3, 5,
        sk(GeneralSkillType::AttackPct, 13, 5, "Zouaves y Tiradores", "+% ataque"),
        sk(GeneralSkillType::MoraleRecoveryPct, 10, 4, "Ímpetu Africano", "+% moral"),
        sk(GeneralSkillType::SiegeFortMitigation, 8, 4, "Asalto Frontal", "+% asedio"),
        pt(222,184,158, 126,104,84, 114,98,74, 214,174,72, HeadgearStyle::Kepi, 2));
    add("argelia", 23, "Hubert Lyautey", "Comandante de Orán",
        "Organizador militar y estratégico en la frontera del Magreb.",
        GeneralSpecialty::Fortress, 3, 9,
        sk(GeneralSkillType::DefensePct, 12, 4, "Puestos Avanzados", "+% defensa"),
        sk(GeneralSkillType::MoraleRecoveryPct, 12, 5, "Estabilidad", "+% moral"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Movilidad Columnas", "+% velocidad"),
        kFraField);
    add("argelia", 23, "Jean-Baptiste Darrieus", "Almirante de Argel",
        "Oficial naval protector de los convoyes entre Argel y Marsella.",
        GeneralSpecialty::Naval, 2, 13,
        sk(GeneralSkillType::AntiSubmarinePct, 12, 5, "Convoyes del Mediterráneo", "+% antisubmarino"),
        sk(GeneralSkillType::SpeedPct, 10, 3, "Travesía Rápida", "+% velocidad naval"),
        sk(GeneralSkillType::DefensePct, 10, 4, "Puerto de Orán", "+% defensa naval"),
        kFraNaval);

    // ------------------------------------------------------------------------
    // 24. Protectorado de Túnez
    // ------------------------------------------------------------------------
    add("tunez", 24, "Émile Guépratte", "Almirante de Bizerta",
        "Valiente comandante naval de la base estratégica de Bizerta.",
        GeneralSpecialty::Naval, 3, 1,
        sk(GeneralSkillType::AttackPct, 12, 5, "Escuadra de Bizerta", "+% ataque naval"),
        sk(GeneralSkillType::SpeedPct, 10, 4, "Paso de Sicilia", "+% velocidad naval"),
        sk(GeneralSkillType::MoraleRecoveryPct, 10, 4, "Ejemplo en Puente", "+% moral"),
        kFraNaval);
    add("tunez", 24, "Léonard-Léopold Forgemol", "Comandante de Túnez",
        "Veterano organizador del cuerpo expedicionario en Túnez.",
        GeneralSpecialty::Infantry, 2, 5,
        sk(GeneralSkillType::DefensePct, 11, 4, "Línea de Cartago", "+% defensa"),
        sk(GeneralSkillType::AttackPct, 10, 4, "Cazadores Tunecinos", "+% ataque"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Marcha Costera", "+% velocidad"),
        kFraField);
    add("tunez", 24, "Henri Gouraud", "Comandante de Cuerpo",
        "Oficial con reputación legendaria en artillería y asedio.",
        GeneralSpecialty::Artillery, 3, 10,
        sk(GeneralSkillType::ArtilleryRangePct, 11, 4, "Baterías Costeras", "+% alcance"),
        sk(GeneralSkillType::DefensePct, 12, 4, "Resistencia Férrea", "+% defensa"),
        sk(GeneralSkillType::AttackPct, 9, 3, "Fuego Sostenido", "+% ataque"),
        pt(222,184,158, 128,112,98, 114,98,74, 214,174,72, HeadgearStyle::Kepi, 3));
    add("tunez", 24, "Jacques Sautter", "Cazadores de África",
        "Comandante de caballería ligera del sur tunecino.",
        GeneralSpecialty::Cavalry, 2, 14,
        sk(GeneralSkillType::SpeedPct, 13, 4, "Escuadrón Ligero", "+% velocidad"),
        sk(GeneralSkillType::ReconVisionPct, 12, 4, "Patrulla del Sur", "+% detección"),
        sk(GeneralSkillType::AttackPct, 8, 3, "Asalto", "+% ataque"),
        pt(222,184,158, 86,66,52, 114,98,74, 214,174,72, HeadgearStyle::Kepi, 1));

    // ------------------------------------------------------------------------
    // 25. Sultanato de Marruecos
    // ------------------------------------------------------------------------
    add("marruecos", 25, "Mohammed ben Abd el-Krim", "Estratega del Rif",
        "Brillante líder táctico experto en emboscadas, fortificación y guerrilla.",
        GeneralSpecialty::Fortress, 3, 1,
        sk(GeneralSkillType::DefensePct, 15, 5, "Barrancos del Rif", "+% defensa"),
        sk(GeneralSkillType::AttackPct, 10, 4, "Cerco de Montaña", "+% ataque"),
        sk(GeneralSkillType::ReconVisionPct, 12, 4, "Oteadores Rifeños", "+% alcance visual"),
        pt(206,164,132, 46,36,28, 114,104,84, 212,174,74, HeadgearStyle::Kalpak, 3));
    add("marruecos", 25, "Moha ou Hammou Zayani", "Héroe de El Herri",
        "Líder militar del Atlas que infligió graves derrotas a columnas invasoras.",
        GeneralSpecialty::Infantry, 3, 5,
        sk(GeneralSkillType::AttackPct, 12, 5, "Emboscada de El Herri", "+% ataque"),
        sk(GeneralSkillType::MoraleRecoveryPct, 12, 5, "Honor del Atlas", "+% moral"),
        sk(GeneralSkillType::DefensePct, 10, 4, "Pasos del Medio Atlas", "+% defensa"),
        pt(204,162,130, 178,174,168, 124,116,96, 212,174,74, HeadgearStyle::Kalpak, 4));
    add("marruecos", 25, "El Raisuni", "Jinetes de Yebala",
        "Comandante de caballería móvil entre Tánger, Tetuán y Fez.",
        GeneralSpecialty::Cavalry, 2, 9,
        sk(GeneralSkillType::SpeedPct, 14, 4, "Jinetes de Yebala", "+% velocidad"),
        sk(GeneralSkillType::ReconVisionPct, 12, 4, "Exploración", "+% alcance visual"),
        sk(GeneralSkillType::AttackPct, 8, 3, "Incursión", "+% ataque"),
        pt(208,166,134, 58,46,36, 128,118,98, 212,174,74, HeadgearStyle::Kalpak, 3));
    add("marruecos", 25, "Assou Oubasslam", "Defensor del Saghro",
        "Estratega bereber de resistencia prolongada en alturas fortificadas.",
        GeneralSpecialty::Artillery, 2, 14,
        sk(GeneralSkillType::ArtilleryRangePct, 10, 4, "Fuego desde Cumbres", "+% alcance"),
        sk(GeneralSkillType::DefensePct, 12, 4, "Bastión Rocoso", "+% defensa"),
        sk(GeneralSkillType::MoraleRecoveryPct, 10, 4, "Resiliencia", "+% moral"),
        pt(206,164,132, 74,58,46, 118,108,88, 212,174,74, HeadgearStyle::Kalpak, 2));

    // ------------------------------------------------------------------------
    // 26. Jedivato de Egipto (bajo esfera británica - incluye enlace británico/Lawrence)
    // ------------------------------------------------------------------------
    add("egipto", 26, "Aziz Ali al-Misri", "Comandante del Ejército Egipcio",
        "Brillante oficial egipcio veterano de las campañas del Nilo y Levante.",
        GeneralSpecialty::Infantry, 3, 1,
        sk(GeneralSkillType::AttackPct, 11, 4, "Guardia del Nilo", "+% ataque"),
        sk(GeneralSkillType::DefensePct, 11, 4, "Línea del Canal", "+% defensa"),
        sk(GeneralSkillType::MoraleRecoveryPct, 12, 5, "Cohesión Árabe", "+% moral"),
        pt(208,168,136, 52,40,32, 114,98,70, 214,174,72, HeadgearStyle::Kalpak, 1));
    add("egipto", 26, "Reginald Wingate", "Sirdar del Nilo",
        "Comandante de las guarniciones del canal de Suez y Sudán.",
        GeneralSpecialty::Fortress, 2, 5,
        sk(GeneralSkillType::DefensePct, 12, 4, "Defensa de Suez", "+% defensa"),
        sk(GeneralSkillType::MoraleRecoveryPct, 10, 4, "Logística del Nilo", "+% moral"),
        sk(GeneralSkillType::SiegeFortMitigation, 8, 4, "Fortines del Desierto", "+% asedio"),
        kUkField);
    add("egipto", 26, "T. E. Lawrence", "Oficial de Enlace en El Cairo",
        "Destacado en la oficina de inteligencia de El Cairo para incursiones en Arabia.",
        GeneralSpecialty::Cavalry, 3, 8,
        sk(GeneralSkillType::SpeedPct, 16, 5, "Guerra en el Desierto", "+% velocidad"),
        sk(GeneralSkillType::ReconVisionPct, 15, 5, "Inteligencia de El Cairo", "+% alcance visual"),
        sk(GeneralSkillType::AttackPct, 10, 4, "Sabotaje de Flanco", "+% ataque"),
        kUkLawrence);
    add("egipto", 26, "Rosslyn Wemyss", "Almirante de Port Said",
        "Comandante naval protector del canal de Suez y el Mar Rojo.",
        GeneralSpecialty::Naval, 2, 12,
        sk(GeneralSkillType::AntiSubmarinePct, 12, 5, "Escolta de Suez", "+% antisubmarino"),
        sk(GeneralSkillType::AttackPct, 10, 4, "Escuadra del Levante", "+% ataque naval"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Tránsito Marítimo", "+% velocidad naval"),
        kUkNaval);

    // ------------------------------------------------------------------------
    // 27. Chipre
    // ------------------------------------------------------------------------
    add("chipre", 27, "Charles King-Harman", "Defensor de Nicosia",
        "Administrador y comandante de guarnición en la isla de Chipre.",
        GeneralSpecialty::Fortress, 2, 1,
        sk(GeneralSkillType::DefensePct, 14, 5, "Murallas de Nicosia", "+% defensa"),
        sk(GeneralSkillType::MoraleRecoveryPct, 10, 4, "Guarnición Insular", "+% moral"),
        sk(GeneralSkillType::ArtilleryRangePct, 8, 3, "Baterías de Famagusta", "+% alcance"),
        kUkField);
    add("chipre", 27, "Christodoulos Sozos", "Voluntarios Chipriotas",
        "Líder militar y voluntario grecochipriota distinguido en combate.",
        GeneralSpecialty::Infantry, 3, 5,
        sk(GeneralSkillType::AttackPct, 11, 4, "Batallón Chipriota", "+% ataque"),
        sk(GeneralSkillType::MoraleRecoveryPct, 13, 5, "Coraje Ejemplar", "+% moral"),
        sk(GeneralSkillType::DefensePct, 9, 3, "Línea de Costa", "+% defensa"),
        pt(218,178,150, 68,52,40, 96,94,74, 212,174,74, HeadgearStyle::PeakedCap, 2));
    add("chipre", 27, "Percy Scott", "Almirante del Levante",
        "Experto en artillería naval y defensa de bases insulares británicas.",
        GeneralSpecialty::Naval, 2, 10,
        sk(GeneralSkillType::AttackPct, 11, 4, "Dirección de Tiro Naval", "+% ataque naval"),
        sk(GeneralSkillType::AntiSubmarinePct, 12, 4, "Aguas de Chipre", "+% antisubmarino"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Patrulla", "+% velocidad naval"),
        kUkNaval);
    add("chipre", 27, "Richard Bell-Davies", "Escuadrón del Mediterráneo",
        "Aviador naval con Cruz Victoria destacado en el Mediterráneo oriental.",
        GeneralSpecialty::Air, 3, 14,
        sk(GeneralSkillType::ReconVisionPct, 16, 5, "Exploración del Levante", "+% alcance visual"),
        sk(GeneralSkillType::AirStrikePct, 12, 5, "Bombardeo Naval", "+% potencia aérea"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Despegue Insular", "+% velocidad"),
        kUkAir);

    // ------------------------------------------------------------------------
    // 28. Estado de Creta
    // ------------------------------------------------------------------------
    add("creta", 28, "Eleftherios Venizelos", "Líder de La Canea",
        "Estadista y organizador cretense de las milicias autónomas de Creta.",
        GeneralSpecialty::Fortress, 3, 1,
        sk(GeneralSkillType::MoraleRecoveryPct, 15, 6, "Ideal Cretense", "+% moral"),
        sk(GeneralSkillType::DefensePct, 12, 4, "Bahía de Suda", "+% defensa"),
        sk(GeneralSkillType::ReconVisionPct, 10, 4, "Vigías de Creta", "+% alcance visual"),
        pt(220,180,152, 168,164,158, 76,88,104, 214,174,72, HeadgearStyle::PeakedCap, 4, true));
    add("creta", 28, "Georgios Tsontos", "Cazadores Cretenses",
        "Experimentado comandante cretense de infantería ligera y montaña.",
        GeneralSpecialty::Infantry, 2, 5,
        sk(GeneralSkillType::AttackPct, 11, 4, "Fusileros de Sfakía", "+% ataque"),
        sk(GeneralSkillType::SpeedPct, 10, 3, "Marcha Serrana", "+% velocidad"),
        sk(GeneralSkillType::DefensePct, 9, 3, "Pasos Rocosos", "+% defensa"),
        pt(218,178,150, 74,56,42, 86,96,82, 214,174,72, HeadgearStyle::Kalpak, 2));
    add("creta", 28, "Konstantinos Manos", "Guardia de La Canea",
        "Comandante de caballería y escuadrón aéreo voluntario cretense.",
        GeneralSpecialty::Cavalry, 2, 10,
        sk(GeneralSkillType::SpeedPct, 13, 4, "Patrulla Rápida", "+% velocidad"),
        sk(GeneralSkillType::ReconVisionPct, 12, 4, "Reconocimiento", "+% detección"),
        sk(GeneralSkillType::AttackPct, 9, 3, "Vanguardia", "+% ataque"),
        pt(220,180,152, 82,64,48, 86,96,82, 214,174,72, HeadgearStyle::PeakedCap, 2));
    add("creta", 28, "Alexandros Kontoulis", "Baterías de Suda",
        "General helénico-cretense de artillería costera.",
        GeneralSpecialty::Artillery, 2, 14,
        sk(GeneralSkillType::ArtilleryRangePct, 11, 4, "Baterías de la Bahía", "+% alcance"),
        sk(GeneralSkillType::DefensePct, 10, 4, "Defensa Costera", "+% defensa"),
        sk(GeneralSkillType::AttackPct, 8, 3, "Salva Precisa", "+% ataque"),
        pt(220,180,152, 162,158,152, 86,96,82, 214,174,72, HeadgearStyle::Kepi, 2));

    // ------------------------------------------------------------------------
    // 29. Malta
    // ------------------------------------------------------------------------
    add("malta", 29, "Leslie Rundle", "Gobernador de La Valeta",
        "Comandante británico de la inexpugnable fortaleza naval de Malta.",
        GeneralSpecialty::Fortress, 3, 1,
        sk(GeneralSkillType::DefensePct, 15, 5, "Gran Puerto de Malta", "+% defensa"),
        sk(GeneralSkillType::ArtilleryRangePct, 10, 4, "Baterías de San Elmo", "+% alcance"),
        sk(GeneralSkillType::MoraleRecoveryPct, 10, 4, "Guarnición Real", "+% moral"),
        kUkField);
    add("malta", 29, "Somerset Gough-Calthorpe", "Almirante del Mediterráneo",
        "Comandante en jefe de las flotas aliadas basadas en La Valeta.",
        GeneralSpecialty::Naval, 3, 5,
        sk(GeneralSkillType::AntiSubmarinePct, 14, 5, "Caza de U-Boote", "+% antisubmarino"),
        sk(GeneralSkillType::AttackPct, 10, 4, "Escuadra de Malta", "+% ataque naval"),
        sk(GeneralSkillType::SpeedPct, 10, 4, "Interceptación Naval", "+% velocidad naval"),
        kUkNaval);
    add("malta", 29, "Henry Methuen", "Regimiento Real de Malta",
        "Mariscal británico organizador de los hospitales y refuerzos en Malta.",
        GeneralSpecialty::Infantry, 2, 10,
        sk(GeneralSkillType::MoraleRecoveryPct, 14, 5, "Enfermería de Valeta", "+% moral"),
        sk(GeneralSkillType::DefensePct, 10, 4, "Línea Insular", "+% defensa"),
        sk(GeneralSkillType::AttackPct, 8, 3, "Desembarco Apoyado", "+% ataque"),
        kUkField);
    add("malta", 29, "Charles Samson", "Hidroaviones de Calafrana",
        "Audaz comandante aéreo británico que operó desde bases mediterráneas.",
        GeneralSpecialty::Air, 3, 14,
        sk(GeneralSkillType::ReconVisionPct, 16, 5, "Ojo del Mediterráneo", "+% alcance visual"),
        sk(GeneralSkillType::AirStrikePct, 12, 5, "Ataque en Picado", "+% potencia aérea"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Escolta Rápida", "+% velocidad"),
        kUkAir);

    // ------------------------------------------------------------------------
    // Catálogo de respaldo para mundos procedurales (Albion, Varenia, Dravik...)
    // ------------------------------------------------------------------------
    add("generic", 0xFFU, "Mariscal Aldric", "Comandante de Línea",
        "Oficial disciplinado de infantería de campaña y maniobras.",
        GeneralSpecialty::Infantry, 2, 1,
        sk(GeneralSkillType::AttackPct, 10, 4, "Orden de Batalla", "+% ataque"),
        sk(GeneralSkillType::DefensePct, 10, 4, "Línea Firme", "+% defensa"),
        sk(GeneralSkillType::MoraleRecoveryPct, 10, 4, "Moral de Cuerpo", "+% moral"),
        kFraField);
    add("generic", 0xFFU, "General Korvin", "Maestro de Artillería",
        "Comandante experto en fuego pesado y demolición de fortalezas.",
        GeneralSpecialty::Artillery, 2, 3,
        sk(GeneralSkillType::ArtilleryRangePct, 10, 4, "Cálculo Balístico", "+% alcance"),
        sk(GeneralSkillType::SiegeFortMitigation, 10, 4, "Demolición", "+% asedio"),
        sk(GeneralSkillType::AttackPct, 8, 3, "Cortina de Fuego", "+% ataque"),
        kAusField);
    add("generic", 0xFFU, "Almirante Vane", "Almirante de Escuadra",
        "Comandante naval veterano en escolta de rutas y combate de superficie.",
        GeneralSpecialty::Naval, 2, 6,
        sk(GeneralSkillType::AttackPct, 10, 4, "Salva de Escuadra", "+% ataque naval"),
        sk(GeneralSkillType::AntiSubmarinePct, 12, 4, "Escolta Marítima", "+% antisubmarino"),
        sk(GeneralSkillType::SpeedPct, 8, 3, "Navegación", "+% velocidad naval"),
        kUkNaval);
    add("generic", 0xFFU, "General Orlov", "Comandante de Vanguardia",
        "Estratega de columnas rápidas y reconocimiento adelantado.",
        GeneralSpecialty::Cavalry, 2, 9,
        sk(GeneralSkillType::SpeedPct, 12, 4, "Marcha Acelerada", "+% velocidad"),
        sk(GeneralSkillType::ReconVisionPct, 12, 4, "Batidores", "+% alcance visual"),
        sk(GeneralSkillType::AttackPct, 8, 3, "Carga", "+% ataque"),
        kRusField);
    add("generic", 0xFFU, "Comandante Valerius", "Ingeniero de Fortificación",
        "Especialista en defensa territorial y posiciones fortificadas.",
        GeneralSpecialty::Fortress, 2, 12,
        sk(GeneralSkillType::DefensePct, 13, 5, "Bastión Territorial", "+% defensa"),
        sk(GeneralSkillType::MoraleRecoveryPct, 10, 4, "Guarnición", "+% moral"),
        sk(GeneralSkillType::SiegeFortMitigation, 8, 4, "Trinchera", "+% asedio"),
        kEspField);

    return v;
}

} // namespace

const std::vector<GeneralSpec>& all_general_specs() noexcept {
    static const std::vector<GeneralSpec> kCatalog = build_general_catalog();
    return kCatalog;
}

const GeneralSpec* find_general_spec(std::uint16_t general_id) noexcept {
    if (general_id == kInvalidGeneralId) return nullptr;
    const auto& cat = all_general_specs();
    for (const GeneralSpec& g : cat) {
        if (g.id == general_id) return &g;
    }
    return nullptr;
}

std::vector<const GeneralSpec*> generals_catalog_for_nation(
    const char* nation_name,
    std::uint8_t nation_id) noexcept {
    const std::string norm = normalize_ascii_lower(nation_name);
    const char* matched_key = nullptr;

    // Coincidencia estricta por país histórico (sin fuga de héroes extranjeros)
    if (contains_kw(norm, "aleman")) matched_key = "alemania";
    else if (contains_kw(norm, "austro") || contains_kw(norm, "hungria")) matched_key = "austroh";
    else if (contains_kw(norm, "ruso") || contains_kw(norm, "rusia")) matched_key = "ruso";
    else if (contains_kw(norm, "otoman") || contains_kw(norm, "turq")) matched_key = "otomano";
    else if (contains_kw(norm, "frances") || contains_kw(norm, "francia")) matched_key = "francesa";
    else if (contains_kw(norm, "reino unido") || contains_kw(norm, "britan") || contains_kw(norm, "inglaterra")) matched_key = "reino unido";
    else if (contains_kw(norm, "ital")) matched_key = "italia";
    else if (contains_kw(norm, "espan")) matched_key = "espana";
    else if (contains_kw(norm, "portug")) matched_key = "portugal";
    else if (contains_kw(norm, "belg")) matched_key = "belgica";
    else if (contains_kw(norm, "paises bajos") || contains_kw(norm, "holand")) matched_key = "paises bajos";
    else if (contains_kw(norm, "luxemburg")) matched_key = "luxemburgo";
    else if (contains_kw(norm, "suiz")) matched_key = "suiza";
    else if (contains_kw(norm, "dinamarc")) matched_key = "dinamarca";
    else if (contains_kw(norm, "norueg")) matched_key = "noruega";
    else if (contains_kw(norm, "suec")) matched_key = "suecia";
    else if (contains_kw(norm, "finland")) matched_key = "finlandia";
    else if (contains_kw(norm, "serb")) matched_key = "serbia";
    else if (contains_kw(norm, "ruman")) matched_key = "rumania";
    else if (contains_kw(norm, "montenegr")) matched_key = "montenegro";
    else if (contains_kw(norm, "grec") || contains_kw(norm, "helen")) matched_key = "grecia";
    else if (contains_kw(norm, "bulgar")) matched_key = "bulgaria";
    else if (contains_kw(norm, "bosni")) matched_key = "bosnia";
    else if (contains_kw(norm, "argel")) matched_key = "argelia";
    else if (contains_kw(norm, "tunez")) matched_key = "tunez";
    else if (contains_kw(norm, "marruec")) matched_key = "marruecos";
    else if (contains_kw(norm, "egipt")) matched_key = "egipto";
    else if (contains_kw(norm, "chipr")) matched_key = "chipre";
    else if (contains_kw(norm, "cret")) matched_key = "creta";
    else if (contains_kw(norm, "malt")) matched_key = "malta";

    const auto& cat = all_general_specs();
    std::vector<const GeneralSpec*> out;
    if (matched_key != nullptr) {
        for (const GeneralSpec& g : cat) {
            if (std::strcmp(g.nation_key, matched_key) == 0) {
                out.push_back(&g);
            }
        }
    }

    // Respaldo determinista para mundos procedurales (Albion, Varenia, Dravik, etc.)
    if (out.empty()) {
        for (const GeneralSpec& g : cat) {
            if (std::strcmp(g.nation_key, "generic") == 0) {
                out.push_back(&g);
            }
        }
        (void)nation_id;
    }

    std::sort(out.begin(), out.end(), [](const GeneralSpec* a, const GeneralSpec* b) {
        if (a->unlock_day != b->unlock_day) return a->unlock_day < b->unlock_day;
        return a->id < b->id;
    });
    return out;
}

} // namespace engine::military
