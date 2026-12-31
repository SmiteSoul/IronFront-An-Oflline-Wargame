#include "engine/newspaper/news_language_es.hpp"

#include <cctype>
#include <cstdio>
#include <cstring>

namespace engine::newspaper::lang {

namespace {

struct NationDictEntry {
    const char* match;
    const char* formal;
    const char* dem_ms;
    const char* dem_fs;
    const char* dem_mp;
    const char* dem_fp;
    bool starts_el;
};

constexpr NationDictEntry kNationDict[] = {
    {"alemania",           "el Imperio alemán",       "alemán",         "alemana",        "alemanes",        "alemanas",        true},
    {"imperio alemán",     "el Imperio alemán",       "alemán",         "alemana",        "alemanes",        "alemanas",        true},
    {"imperio aleman",     "el Imperio alemán",       "alemán",         "alemana",        "alemanes",        "alemanas",        true},
    {"austria-hungría",    "el Imperio austrohúngaro","austrohúngaro",  "austrohúngara",  "austrohúngaros",  "austrohúngaras",  true},
    {"austria-hungria",    "el Imperio austrohúngaro","austrohúngaro",  "austrohúngara",  "austrohúngaros",  "austrohúngaras",  true},
    {"austrohúngaro",      "el Imperio austrohúngaro","austrohúngaro",  "austrohúngara",  "austrohúngaros",  "austrohúngaras",  true},
    {"austrohungaro",      "el Imperio austrohúngaro","austrohúngaro",  "austrohúngara",  "austrohúngaros",  "austrohúngaras",  true},
    {"austria",            "Austria",                 "austríaco",      "austríaca",      "austríacos",      "austríacas",      false},
    {"francia",            "Francia",                 "francés",        "francesa",       "franceses",       "francesas",       false},
    {"reino unido",        "el Reino Unido",          "británico",      "británica",      "británicos",      "británicas",      true},
    {"gran bretaña",       "Gran Bretaña",            "británico",      "británica",      "británicos",      "británicas",      false},
    {"gran bretana",       "Gran Bretaña",            "británico",      "británica",      "británicos",      "británicas",      false},
    {"rusia",              "el Imperio ruso",         "ruso",           "rusa",           "rusos",           "rusas",           true},
    {"imperio ruso",       "el Imperio ruso",         "ruso",           "rusa",           "rusos",           "rusas",           true},
    {"otomano",            "el Imperio otomano",      "otomano",        "otomana",        "otomanos",        "otomanas",        true},
    {"turquía",            "el Imperio otomano",      "otomano",        "otomana",        "otomanos",        "otomanas",        true},
    {"italia",             "Italia",                  "italiano",       "italiana",       "italianos",       "italianas",       false},
    {"españa",             "España",                  "español",        "española",       "españoles",       "españolas",       false},
    {"espana",             "España",                  "español",        "española",       "españoles",       "españolas",       false},
    {"portugal",           "Portugal",                "portugués",      "portuguesa",     "portugueses",     "portuguesas",     false},
    {"serbia",             "Serbia",                  "serbio",         "serbia",         "serbios",         "serbias",         false},
    {"bulgaria",           "Bulgaria",                "búlgaro",        "búlgara",        "búlgaros",        "búlgaras",        false},
    {"montenegro",         "Montenegro",              "montenegrino",   "montenegrina",   "montenegrinos",   "montenegrinas",   false},
    {"grecia",             "Grecia",                  "griego",         "griega",         "griegos",         "griegas",         false},
    {"rumanía",            "Rumanía",                 "rumano",         "rumana",         "rumanos",         "rumanas",         false},
    {"rumania",            "Rumanía",                 "rumano",         "rumana",         "rumanos",         "rumanas",         false},
    {"bélgica",            "Bélgica",                 "belga",          "belga",          "belgas",          "belgas",          false},
    {"belgica",            "Bélgica",                 "belga",          "belga",          "belgas",          "belgas",          false},
    {"países bajos",       "los Países Bajos",        "neerlandés",     "neerlandesa",    "neerlandeses",    "neerlandesas",    false},
    {"paises bajos",       "los Países Bajos",        "neerlandés",     "neerlandesa",    "neerlandeses",    "neerlandesas",    false},
    {"holanda",            "los Países Bajos",        "neerlandés",     "neerlandesa",    "neerlandeses",    "neerlandesas",    false},
    {"suiza",              "Suiza",                   "suizo",          "suiza",          "suizos",          "suizas",          false},
    {"dinamarca",          "Dinamarca",               "danés",          "danesa",         "daneses",         "danesas",         false},
    {"suecia",             "Suecia",                  "sueco",          "sueca",          "suecos",          "suecas",          false},
    {"noruega",            "Noruega",                 "noruego",        "noruega",        "noruegos",        "noruegas",        false},
    {"luxemburgo",         "Luxemburgo",              "luxemburgués",   "luxemburguesa",  "luxemburgueses",  "luxemburguesas",  false},
    {"albania",            "Albania",                 "albanés",        "albanesa",       "albaneses",       "albanesas",       false},
    {"polonia",            "Polonia",                 "polaco",         "polaca",         "polacos",         "polacas",         false},
    {"finlandia",          "Finlandia",               "finés",          "finesa",         "fineses",         "finesas",         false},
    {"marruecos",          "Marruecos",               "marroquí",       "marroquí",       "marroquíes",      "marroquíes",      false},
    {"egipto",             "Egipto",                  "egipcio",        "egipcia",        "egipcios",        "egipcias",        false},
    {"persia",             "Persia",                  "persa",          "persa",          "persas",          "persas",          false},
    {"estados unidos",     "Estados Unidos",          "estadounidense", "estadounidense", "estadounidenses", "estadounidenses", false},
    {"japón",              "Japón",                   "japonés",        "japonesa",       "japoneses",       "japonesas",       false},
    {"japon",              "Japón",                   "japonés",        "japonesa",       "japoneses",       "japonesas",       false},
};

} // namespace

std::string to_lower_simple(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (char ch : in) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

ComposedNewsText format_nation_eliminated(
    const std::string& victor_name,
    const std::string& defeated_name,
    const std::string& final_province_name,
    std::int32_t naval_spoils_count,
    std::int32_t air_spoils_count,
    bool player_is_victor,
    bool player_is_defeated,
    std::uint64_t seed) {
    const auto gv = resolve_nation_grammar(victor_name);
    const auto gd = resolve_nation_grammar(defeated_name);
    (void)seed;
    ComposedNewsText out;

    out.headline = "Capitulación total: " + gd.name + " desaparece ante " + gv.name;
    out.body = "Con la toma de " + final_province_name + ", " + gv.formal +
               " ha completado la anexión integral " + prep_de(gd.formal) +
               ". El país derrotado queda inhabilitado del conflicto y sus fuerzas terrestres disueltas.";

    if (player_is_victor) {
        out.alert_headline = "¡VICTORIA EN EL CONFLICTO! " + gd.name + " ha sido derrotado";
        char abuf[240];
        if (naval_spoils_count > 0 || air_spoils_count > 0) {
            std::snprintf(abuf, sizeof(abuf),
                          "Anexión completada en %s. Revisa el botín (%d navíos, %d aeronaves) y consolida las provincias ocupadas.",
                          final_province_name.c_str(), naval_spoils_count, air_spoils_count);
        } else {
            std::snprintf(abuf, sizeof(abuf),
                          "Anexión completada en %s. Consolida la moral y repara las provincias ocupadas.",
                          final_province_name.c_str());
        }
        out.alert_body = abuf;
        out.alert_action_hint = "Gestionar botín y provincias ocupadas";
    } else if (player_is_defeated) {
        out.alert_headline = "¡DERROTA TOTAL! Hemos perdido nuestra última provincia";
        out.alert_body = capitalize_es(forces_phrase(gv, seed)) +
                         " han ocupado " + final_province_name +
                         ", poniendo fin a nuestra resistencia.";
        out.alert_action_hint = "Consultar balance final de campaña";
    } else {
        out.alert_headline = gd.name + " capitula ante " + gv.name;
        out.alert_body = out.body;
        out.alert_action_hint = "Ver nuevo equilibrio territorial";
    }
    return out;
}

bool contains_icase(const char* haystack, const char* needle) noexcept {
    if (haystack == nullptr || needle == nullptr || needle[0] == '\0') return false;
    const std::size_t nlen = std::strlen(needle);
    for (std::size_t i = 0U; haystack[i] != '\0'; ++i) {
        std::size_t j = 0U;
        while (j < nlen && haystack[i + j] != '\0') {
            if (std::tolower(static_cast<unsigned char>(haystack[i + j])) !=
                std::tolower(static_cast<unsigned char>(needle[j]))) {
                break;
            }
            ++j;
        }
        if (j == nlen) return true;
    }
    return false;
}

bool starts_with_ci(const std::string& s, const char* prefix) noexcept {
    const std::size_t plen = std::strlen(prefix);
    if (s.size() < plen) return false;
    for (std::size_t i = 0U; i < plen; ++i) {
        if (std::tolower(static_cast<unsigned char>(s[i])) !=
            std::tolower(static_cast<unsigned char>(prefix[i]))) {
            return false;
        }
    }
    return true;
}

std::string terrain_phrase_es(military::TerrainType t) {
    switch (t) {
        case military::TerrainType::Plains:        return "terreno llano";
        case military::TerrainType::Forest:        return "zona boscosa";
        case military::TerrainType::Mountains:     return "alta montaña";
        case military::TerrainType::RiverCrossing: return "paso fluvial";
        case military::TerrainType::Coast:         return "franja costera";
        case military::TerrainType::Urban:         return "sector urbano";
        case military::TerrainType::Island:        return "territorio insular";
        default:                                   return "campo abierto";
    }
}

std::size_t pick(std::uint64_t seed, std::size_t n) noexcept {
    if (n == 0U) return 0U;
    std::uint64_t x = seed ^ 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27U)) * 0x94D049BB133111EBULL;
    x = x ^ (x >> 31U);
    return static_cast<std::size_t>(x % static_cast<std::uint64_t>(n));
}


NationGrammarView resolve_nation_grammar(const std::string& raw_name) {
    NationGrammarView v;
    v.name = raw_name.empty() ? "una potencia" : raw_name;
    v.formal = v.name;
    v.starts_with_el = starts_with_ci(v.formal, "el ");
    v.is_known = false;

    const std::string low = to_lower_simple(raw_name);
    for (const auto& e : kNationDict) {
        if (low.find(e.match) != std::string::npos) {
            v.formal = e.formal;
            v.demonym_ms = e.dem_ms;
            v.demonym_fs = e.dem_fs;
            v.demonym_mp = e.dem_mp;
            v.demonym_fp = e.dem_fp;
            v.starts_with_el = e.starts_el;
            v.is_known = true;
            return v;
        }
    }
    return v;
}

std::string prep_de(const std::string& phrase) {
    if (starts_with_ci(phrase, "el ")) {
        return "del " + phrase.substr(3);
    }
    return "de " + phrase;
}

std::string prep_a(const std::string& phrase) {
    if (starts_with_ci(phrase, "el ")) {
        return "al " + phrase.substr(3);
    }
    return "a " + phrase;
}

std::string forces_phrase(const NationGrammarView& g, std::uint64_t variant_seed) {
    const std::size_t v = pick(variant_seed, 3U);
    if (g.is_known) {
        if (v == 0U) return "las fuerzas " + g.demonym_fp;
        if (v == 1U) return "las tropas " + g.demonym_fp;
        return "el ejército " + g.demonym_ms;
    }
    if (v == 0U) return "las fuerzas " + prep_de(g.formal);
    if (v == 1U) return "las tropas " + prep_de(g.formal);
    return "las unidades " + prep_de(g.formal);
}

std::string government_phrase(const NationGrammarView& g, std::uint64_t variant_seed) {
    const std::size_t v = pick(variant_seed, 3U);
    if (g.is_known) {
        if (v == 0U) return "el Gobierno " + g.demonym_ms;
        if (v == 1U) return "la cancillería " + g.demonym_fs;
        return "el alto mando " + g.demonym_ms;
    }
    if (v == 0U) return "el Gobierno " + prep_de(g.formal);
    if (v == 1U) return "la cancillería " + prep_de(g.formal);
    return "las autoridades " + prep_de(g.formal);
}

std::string plural_count(std::int64_t n, const char* singular, const char* plural) {
    char buf[96];
    std::snprintf(buf, sizeof(buf), "%lld %s",
                  static_cast<long long>(n), (n == 1) ? singular : plural);
    return std::string(buf);
}

std::string capitalize_es(const std::string& s) {
    if (s.empty()) return s;
    std::string out = s;
    const auto c0 = static_cast<unsigned char>(out[0]);
    if (c0 < 0x80U) {
        out[0] = static_cast<char>(std::toupper(c0));
        return out;
    }
    if (out.size() >= 2U && c0 == 0xC3U) {
        const auto c1 = static_cast<unsigned char>(out[1]);
        if (c1 >= 0xA0U && c1 <= 0xB6U) out[1] = static_cast<char>(c1 - 0x20U);
        else if (c1 >= 0xB8U && c1 <= 0xBEU) out[1] = static_cast<char>(c1 - 0x20U);
    }
    return out;
}

const char* resource_lower_es(economy::ResourceId r) noexcept {
    switch (r) {
        case economy::ResourceId::Grain:    return "grano";
        case economy::ResourceId::Fish:     return "pescado";
        case economy::ResourceId::Iron:     return "hierro";
        case economy::ResourceId::Wood:     return "madera";
        case economy::ResourceId::Coal:     return "carbón";
        case economy::ResourceId::Oil:      return "petróleo";
        case economy::ResourceId::Gas:      return "gas";
        case economy::ResourceId::Money:    return "fondos";
        default:                            return "suministros";
    }
}

const char* building_article_es(const char* raw_text) noexcept {
    if (contains_icase(raw_text, "fábrica") || contains_icase(raw_text, "fabrica")) return "una fábrica industrial";
    if (contains_icase(raw_text, "fortaleza"))  return "una fortaleza defensiva";
    if (contains_icase(raw_text, "ferrocarril")) return "una línea ferroviaria";
    if (contains_icase(raw_text, "puerto"))     return "un puerto estratégico";
    if (contains_icase(raw_text, "aeródromo") || contains_icase(raw_text, "aerodromo")) return "un aeródromo militar";
    if (contains_icase(raw_text, "cuartel"))    return "un cuartel";
    if (contains_icase(raw_text, "oficina"))    return "una oficina de reclutamiento";
    if (contains_icase(raw_text, "taller"))     return "un taller";
    return "una infraestructura estratégica";
}

std::string clean_editorial_note(const char* raw) {
    if (raw == nullptr || raw[0] == '\0') return "";
    std::string out;
    const std::size_t len = std::strlen(raw);
    for (std::size_t i = 0U; i < len; ++i) {
        if (raw[i] == '(' && i + 1U < len) {
            // Saltar paréntesis con códigos técnicos como (#12), (cambio #3), (t=...)
            std::size_t close = i + 1U;
            bool technical = false;
            while (close < len && raw[close] != ')') {
                if (raw[close] == '#' || raw[close] == '=') technical = true;
                ++close;
            }
            if (technical && close < len && raw[close] == ')') {
                i = close;
                continue;
            }
        }
        out.push_back(raw[i]);
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) {
        out.pop_back();
    }
    return out;
}

ComposedNewsText format_war_declaration(
    const std::string& aggressor_name,
    const std::string& defender_name,
    bool is_surprise,
    bool player_is_aggressor,
    bool player_is_defender,
    std::uint64_t seed) {
    const auto ga = resolve_nation_grammar(aggressor_name);
    const auto gd = resolve_nation_grammar(defender_name);
    ComposedNewsText out;

    const std::size_t v = pick(seed, 3U);
    if (is_surprise) {
        if (v == 0U) {
            out.headline = "Guerra por sorpresa: " + ga.name + " rompe hostilidades contra " + gd.name;
            out.body = "Sin declaración previa, " + forces_phrase(ga, seed) +
                       " han iniciado operaciones militares contra " + gd.formal +
                       ", alterando gravemente el equilibrio europeo.";
        } else if (v == 1U) {
            out.headline = "Estalla el conflicto sin previo aviso entre " + ga.name + " y " + gd.name;
            out.body = capitalize_es(government_phrase(ga, seed + 1U)) +
                       " ordenó una ofensiva súbita contra posiciones " +
                       (gd.is_known ? gd.demonym_fp : prep_de(gd.formal)) +
                       ". Las cancillerías confirman el estado de guerra.";
        } else {
            out.headline = "Ofensiva inesperada de " + ga.name + " sobre " + gd.name;
            out.body = "Las relaciones diplomáticas quedaron rotas tras el ataque sorpresa lanzado por " +
                       ga.formal + " contra " + gd.formal +
                       ". Ambos países han entrado formalmente en hostilidades.";
        }
    } else {
        if (v == 0U) {
            out.headline = ga.name + " declara oficialmente la guerra " + prep_a(gd.formal);
            out.body = capitalize_es(government_phrase(ga, seed)) +
                       " notificó formalmente la apertura de hostilidades contra " + gd.formal +
                       ". El continente entra en estado de máxima tensión.";
        } else if (v == 1U) {
            out.headline = "Estado de guerra entre " + ga.name + " y " + gd.name;
            out.body = "Fracasada la vía diplomática, " + ga.formal + " y " + gd.formal +
                       " se hallan en guerra abierta. Las respectivas fuerzas armadas ya movilizan efectivos.";
        } else {
            out.headline = "Ruptura total: " + ga.name + " inicia la guerra contra " + gd.name;
            out.body = "Tras el envío de la declaración formal de guerra por parte " +
                       prep_de(ga.formal) + ", " + gd.formal +
                       " afronta un conflicto armado a gran escala.";
        }
    }

    if (player_is_defender) {
        out.alert_headline = is_surprise
            ? ("¡Ataque sorpresa de " + ga.name + " contra nuestra nación!")
            : (ga.name + " nos ha declarado la guerra");
        out.alert_body = is_surprise
            ? ("Nuestras fronteras sufren hostilidades sin aviso previo por parte " + prep_de(ga.formal) +
               ". Active la defensa de inmediato.")
            : (capitalize_es(government_phrase(ga, seed)) +
               " ha formalizado la guerra contra nuestro país. Prepare los frentes y rutas de suministro.");
        out.alert_action_hint = "Revisar frentes y diplomacia";
    } else if (player_is_aggressor) {
        out.alert_headline = "Hostilidades iniciadas contra " + gd.name;
        out.alert_body = "Nuestra nación se encuentra en guerra oficial con " + gd.formal +
                         ". Los acuerdos comerciales bilaterales han quedado suspendidos.";
        out.alert_action_hint = "Coordinar operaciones militares";
    } else {
        out.alert_headline = "Guerra importante en Europa: " + ga.name + " contra " + gd.name;
        out.alert_body = "El estallido entre " + ga.formal + " y " + gd.formal +
                         " puede alterar alianzas, comercio y fronteras en el continente.";
        out.alert_action_hint = "Evaluar impacto diplomático";
    }
    return out;
}

ComposedNewsText format_diplomatic_state(
    const std::string& nation_a_name,
    const std::string& nation_b_name,
    ai::DiplomaticState new_state,
    bool is_betrayal,
    bool is_embargo,
    bool player_involved,
    std::uint64_t seed) {
    const auto ga = resolve_nation_grammar(nation_a_name);
    const auto gd = resolve_nation_grammar(nation_b_name);
    ComposedNewsText out;
    const std::size_t v = pick(seed, 3U);

    if (is_betrayal) {
        out.headline = "Grave ruptura diplomática entre " + ga.name + " y " + gd.name;
        out.body = capitalize_es(government_phrase(ga, seed)) +
                   " ha incumplido los compromisos vigentes con " + gd.formal +
                   ", desencadenando una crisis de confianza internacional.";
        out.alert_headline = player_involved
            ? ("Ruptura de compromisos con " + gd.name)
            : ("Crisis diplomática: " + ga.name + " rompe con " + gd.name);
        out.alert_body = out.body;
        out.alert_action_hint = "Revisar relaciones y guarniciones";
    } else if (new_state == ai::DiplomaticState::Alliance) {
        if (v == 0U) {
            out.headline = ga.name + " y " + gd.name + " sellan una alianza formal";
            out.body = "Los gobiernos " + prep_de(ga.formal) + " y " + prep_de(gd.formal) +
                       " han suscrito un tratado de alianza defensiva y cooperación estratégica.";
        } else {
            out.headline = "Nueva alianza europea entre " + ga.name + " y " + gd.name;
            out.body = "El acercamiento diplomático entre " + ga.formal + " y " + gd.formal +
                       " culmina en un pacto de alianza que reconfigura el equilibrio de poder.";
        }
        out.alert_headline = player_involved
            ? ("Alianza ratificada con " + gd.name)
            : ("Nueva alianza: " + ga.name + " y " + gd.name);
        out.alert_body = out.body;
        out.alert_action_hint = "Consultar compromisos de alianza";
    } else if (new_state == ai::DiplomaticState::NonAggression) {
        out.headline = "Pacto de no agresión entre " + ga.name + " y " + gd.name;
        out.body = capitalize_es(ga.formal) + " y " + gd.formal +
                   " han acordado abstenerse de acciones hostiles mutuas para estabilizar sus fronteras.";
        out.alert_headline = "Pacto de no agresión confirmado";
        out.alert_body = out.body;
        out.alert_action_hint = "Ver estado diplomático";
    } else if (new_state == ai::DiplomaticState::Ceasefire) {
        out.headline = "Alto el fuego acordado entre " + ga.name + " y " + gd.name;
        out.body = "Las partes beligerantes, " + ga.formal + " y " + gd.formal +
                   ", han ordenado el cese temporal de hostilidades mientras prosiguen las conversaciones.";
        out.alert_headline = "Alto el fuego con " + gd.name;
        out.alert_body = out.body;
        out.alert_action_hint = "Revisar posición de las tropas";
    } else if (is_embargo) {
        out.headline = ga.name + " impone un embargo comercial " + prep_a(gd.formal);
        out.body = capitalize_es(government_phrase(ga, seed)) +
                   " ha decretado el cierre de intercambios comerciales con " + gd.formal +
                   ", restringiendo el flujo bilateral de mercancías.";
        out.alert_headline = "Embargo comercial vigente entre " + ga.name + " y " + gd.name;
        out.alert_body = "Los acuerdos comerciales afectados han quedado suspendidos hasta nuevo aviso.";
        out.alert_action_hint = "Buscar socios comerciales alternativos";
    } else {
        out.headline = "Giro diplomático entre " + ga.name + " y " + gd.name;
        out.body = "Las cancillerías " + prep_de(ga.formal) + " y " + prep_de(gd.formal) +
                   " han actualizado su estatus bilateral a «" + ai::diplomatic_state_es(new_state) + "».";
        out.alert_headline = "Cambio diplomático con " + gd.name;
        out.alert_body = out.body;
        out.alert_action_hint = "Abrir diplomacia";
    }
    return out;
}

ComposedNewsText format_diplomatic_agreement(
    const std::string& from_name,
    const std::string& to_name,
    ai::DiplomaticProposalKind kind,
    ai::AgreementOutcome outcome,
    bool player_involved,
    std::uint64_t seed) {
    const auto ga = resolve_nation_grammar(from_name);
    const auto gd = resolve_nation_grammar(to_name);
    const char* kind_es = ai::proposal_kind_es(kind);
    ComposedNewsText out;
    const std::size_t v = pick(seed, 2U);

    if (outcome == ai::AgreementOutcome::Breached) {
        out.headline = ga.name + " incumple el acuerdo de " + kind_es + " con " + gd.name;
        out.body = "La ruptura unilateral del pacto de " + std::string(kind_es) + " entre " +
                   ga.formal + " y " + gd.formal +
                   " ha elevado la desconfianza entre ambas capitales.";
        out.alert_headline = "Tratado incumplido entre " + ga.name + " y " + gd.name;
        out.alert_body = "El acuerdo de " + std::string(kind_es) +
                         " ha sido vulnerado. Revise el impacto en sus alianzas y comercio.";
        out.alert_action_hint = "Inspeccionar tratados vigentes";
    } else if (outcome == ai::AgreementOutcome::Accepted) {
        if (v == 0U) {
            out.headline = ga.name + " y " + gd.name + " ratifican un acuerdo de " + kind_es;
        } else {
            out.headline = "Firma de " + std::string(kind_es) + " entre " + ga.name + " y " + gd.name;
        }
        out.body = "Tras las negociaciones bilaterales, " + ga.formal + " y " + gd.formal +
                   " han formalizado un acuerdo de " + std::string(kind_es) + ".";
        out.alert_headline = player_involved
            ? ("Acuerdo de " + std::string(kind_es) + " aceptado")
            : ("Nuevo acuerdo: " + ga.name + " y " + gd.name);
        out.alert_body = out.body;
        out.alert_action_hint = "Consultar historial diplomático";
    } else if (outcome == ai::AgreementOutcome::Rejected) {
        out.headline = gd.name + " rechaza la propuesta de " + kind_es + " " + prep_de(ga.formal);
        out.body = "Las conversaciones entre " + ga.formal + " y " + gd.formal +
                   " respecto al acuerdo de " + std::string(kind_es) + " concluyeron sin consenso.";
        out.alert_headline = "Propuesta de " + std::string(kind_es) + " rechazada por " + gd.name;
        out.alert_body = "La cancillería de " + gd.formal + " ha declinado nuestra oferta diplomática.";
        out.alert_action_hint = "Replantear negociación";
    } else {
        out.headline = "Concluye el acuerdo de " + std::string(kind_es) + " entre " + ga.name + " y " + gd.name;
        out.body = "El compromiso de " + std::string(kind_es) + " entre " + ga.formal +
                   " y " + gd.formal + " ha dejado de tener vigencia.";
        out.alert_headline = "Acuerdo de " + std::string(kind_es) + " expirado";
        out.alert_body = out.body;
        out.alert_action_hint = "Evaluar renovación";
    }
    return out;
}

ComposedNewsText format_battle(
    const std::string& attacker_name,
    const std::string& defender_name,
    const std::string& province_name,
    military::UnitDomain domain,
    military::TerrainType terrain,
    military::BattleOutcome outcome,
    bool is_ranged_strike,
    bool is_amphibious,
    bool province_captured,
    std::int32_t rounds,
    std::int32_t atk_lost,
    std::int32_t def_lost,
    bool player_is_attacker,
    bool player_is_defender,
    std::uint64_t seed) {
    const auto ga = resolve_nation_grammar(attacker_name);
    const auto gd = resolve_nation_grammar(defender_name);
    const std::size_t v = pick(seed, 3U);
    ComposedNewsText out;

    const std::string terr = terrain_phrase_es(terrain);
    const std::string domain_adj =
        (domain == military::UnitDomain::Naval) ? "combate naval" :
        (domain == military::UnitDomain::Air)   ? "incursión aérea" :
                                                 "enfrentamiento terrestre";

    if (is_ranged_strike) {
        out.headline = (domain == military::UnitDomain::Air)
            ? ("Incursión aérea sobre " + province_name)
            : ("Bombardeo de largo alcance sobre " + province_name);
        out.body = capitalize_es(forces_phrase(ga, seed)) + " ejecutaron un ataque a distancia contra posiciones " +
                   (gd.is_known ? gd.demonym_fp : prep_de(gd.formal)) + " en " + province_name +
                   ". Bajas confirmadas: " + plural_count(atk_lost, "baja atacante", "bajas atacantes") +
                   " y " + plural_count(def_lost, "baja defensora", "bajas defensoras") + ".";
    } else if (is_amphibious) {
        out.headline = "Asalto anfibio en las costas de " + province_name;
        out.body = capitalize_es(forces_phrase(ga, seed)) + " intentaron un desembarco frente a " +
                   gd.formal + " en " + province_name + " (" + terr + "). " +
                   "El saldo fue de " + plural_count(atk_lost, "baja", "bajas") + " para " + ga.name +
                   " y " + plural_count(def_lost, "baja", "bajas") + " para " + gd.name + ".";
    } else {
        if (province_captured) {
            if (v == 0U) {
                out.headline = ga.name + " se impone en " + province_name + " tras dura batalla";
            } else if (v == 1U) {
                out.headline = "Cae " + province_name + " bajo el empuje " + prep_de(ga.formal);
            } else {
                out.headline = "Victoria " + (ga.is_known ? ga.demonym_fs : prep_de(ga.formal)) +
                               " en la batalla de " + province_name;
            }
        } else if (outcome == military::BattleOutcome::DefenderVictory) {
            if (v == 0U) {
                out.headline = gd.name + " resiste el asalto " + prep_de(ga.formal) + " en " + province_name;
            } else {
                out.headline = "Fracasa la ofensiva " + (ga.is_known ? ga.demonym_fs : prep_de(ga.formal)) +
                               " sobre " + province_name;
            }
        } else {
            out.headline = capitalize_es(domain_adj) + " en " + province_name + ": " +
                           military::battle_outcome_es(outcome);
        }

        out.body = "Tras " + plural_count(rounds, "ronda", "rondas") + " de " + domain_adj +
                   " en " + terr + ", el choque entre " + ga.formal + " y " + gd.formal +
                   " dejó " + plural_count(atk_lost, "baja", "bajas") + " en el bando atacante y " +
                   plural_count(def_lost, "baja", "bajas") + " en el defensor" +
                   (province_captured ? ". La plaza cambió de control." : ".");
    }

    if (player_is_defender) {
        out.alert_headline = is_ranged_strike
            ? ("¡Nuestra provincia de " + province_name + " sufre un bombardeo!")
            : ("¡" + ga.name + " ataca nuestras fuerzas en " + province_name + "!");
        out.alert_body = "Nuestras defensas registran " + plural_count(def_lost, "baja", "bajas") +
                         " frente a " + plural_count(atk_lost, "baja enemiga", "bajas enemigas") +
                         (province_captured ? ". Hemos perdido la plaza." : ".");
        out.alert_action_hint = "Inspeccionar guarnición y refuerzos";
    } else if (player_is_attacker) {
        out.alert_headline = province_captured
            ? ("Victoria en " + province_name + ": territorio asegurado")
            : ("Informe de combate en " + province_name);
        out.alert_body = "Resultado: " + std::string(military::battle_outcome_es(outcome)) +
                         ". Bajas propias: " + plural_count(atk_lost, "unidad", "unidades") +
                         "; bajas enemigas: " + plural_count(def_lost, "unidad", "unidades") + ".";
        out.alert_action_hint = "Evaluar estado del ejército";
    }
    return out;
}

ComposedNewsText format_territory_conquest(
    const std::string& victor_name,
    const std::string& loser_name,
    const std::string& province_name,
    bool player_is_victor,
    bool player_is_loser,
    std::uint64_t seed) {
    const auto gv = resolve_nation_grammar(victor_name);
    const auto gl = resolve_nation_grammar(loser_name);
    const std::size_t v = pick(seed, 3U);
    ComposedNewsText out;

    if (v == 0U) {
        out.headline = "Las tropas de " + gv.name + " toman el control de " + province_name;
        out.body = capitalize_es(forces_phrase(gv, seed)) + " han ocupado " + province_name +
                   ", territorio que hasta ahora permanecía bajo soberanía " + prep_de(gl.formal) + ".";
    } else if (v == 1U) {
        out.headline = gv.name + " consolida la conquista de " + province_name;
        out.body = "El avance militar " + prep_de(gv.formal) + " culminó con la entrada en " +
                   province_name + ", desplazando a las guarniciones " +
                   (gl.is_known ? gl.demonym_fp : prep_de(gl.formal)) + ".";
    } else {
        out.headline = "Cambio territorial: " + province_name + " pasa a manos " + prep_de(gv.formal);
        out.body = "Tras los recientes enfrentamientos, la administración de " + province_name +
                   " ha quedado bajo control " + (gv.is_known ? gv.demonym_ms : prep_de(gv.formal)) +
                   ", en detrimento " + prep_de(gl.formal) + ".";
    }

    if (player_is_loser) {
        out.alert_headline = "¡Hemos perdido la provincia de " + province_name + "!";
        out.alert_body = capitalize_es(forces_phrase(gv, seed)) +
                         " han ocupado " + province_name +
                         ". Refuerce las líneas contiguas para evitar nuevos avances.";
        out.alert_action_hint = "Localizar frente y contraatacar";
    } else if (player_is_victor) {
        out.alert_headline = "Provincia conquistada: " + province_name;
        out.alert_body = "Nuestras fuerzas controlan ahora " + province_name +
                         ", anteriormente en poder " + prep_de(gl.formal) +
                         ". Vigile la moral local y la guarnición.";
        out.alert_action_hint = "Revisar orden y guarnición";
    }
    return out;
}

ComposedNewsText format_territory_loss(
    const std::string& loser_name,
    const std::string& victor_name,
    const std::string& province_name,
    bool player_is_loser,
    std::uint64_t seed) {
    const auto gl = resolve_nation_grammar(loser_name);
    const auto gv = resolve_nation_grammar(victor_name);
    ComposedNewsText out;
    out.headline = gl.name + " pierde el control de " + province_name;
    out.body = "La plaza de " + province_name + " ha dejado de pertenecer " +
               prep_a(gl.formal) + " tras la ocupación ejecutada por " +
               forces_phrase(gv, seed) + ".";
    if (player_is_loser) {
        out.alert_headline = "¡Pérdida crítica! " + province_name + " ha caído";
        out.alert_body = "Nuestras tropas se han visto desplazadas de " + province_name +
                         " por " + forces_phrase(gv, seed) +
                         ". Reorganice las defensas fronterizas de inmediato.";
        out.alert_action_hint = "Centrar mapa en el sector";
    }
    return out;
}

ComposedNewsText format_army_destroyed(
    const std::string& owner_name,
    const std::string& enemy_name,
    const std::string& province_name,
    std::int32_t units_lost,
    bool player_lost_army,
    std::uint64_t seed) {
    const auto go = resolve_nation_grammar(owner_name);
    const auto ge = resolve_nation_grammar(enemy_name);
    const std::size_t v = pick(seed, 2U);
    ComposedNewsText out;

    if (v == 0U) {
        out.headline = "Destruida una agrupación " +
                       (go.is_known ? go.demonym_fs : prep_de(go.formal)) +
                       " en " + province_name;
    } else {
        out.headline = "Aniquilación militar en " + province_name + ": golpe " + prep_a(go.formal);
    }
    out.body = "Una formación completa " + prep_de(go.formal) + " (" +
               plural_count(units_lost, "unidad perdida", "unidades perdidas") +
               ") fue neutralizada en " + province_name + " durante los combates contra " +
               ge.formal + ".";

    if (player_lost_army) {
        out.alert_headline = "¡Ejército propio destruido en " + province_name + "!";
        out.alert_body = "Hemos perdido una formación completa (" +
                         plural_count(units_lost, "unidad", "unidades") +
                         ") ante " + forces_phrase(ge, seed) +
                         ". El sector ha quedado debilitado.";
        out.alert_action_hint = "Enviar refuerzos urgentes";
    }
    return out;
}

ComposedNewsText format_capital_event(
    const std::string& nation_name,
    const std::string& old_capital,
    const std::string& new_capital,
    const std::string& captor_name,
    bool was_captured,
    bool player_lost_capital,
    bool player_captured_capital,
    std::uint64_t seed) {
    const auto gn = resolve_nation_grammar(nation_name);
    ComposedNewsText out;
    if (was_captured) {
        const auto gc = resolve_nation_grammar(captor_name);
        out.headline = "Cae " + old_capital + ", capital " + prep_de(gn.formal);
        out.body = capitalize_es(forces_phrase(gc, seed)) + " han entrado en " + old_capital +
                   ", infligiendo un golpe decisivo " + prep_a(gn.formal) +
                   ". La nueva sede gubernamental se establece en " + new_capital + ".";
        if (player_lost_capital) {
            out.alert_headline = "¡EMERGENCIA! Nuestra capital " + old_capital + " ha caído";
            out.alert_body = "El enemigo ha ocupado " + old_capital +
                             ". La sede nacional se ha trasladado a " + new_capital + ".";
            out.alert_action_hint = "Reorganizar defensa nacional";
        } else if (player_captured_capital) {
            out.alert_headline = "¡Capital enemiga capturada: " + old_capital + "!";
            out.alert_body = "Nuestras tropas han tomado la capital " + prep_de(gn.formal) +
                             ", debilitando gravemente su capacidad administrativa.";
            out.alert_action_hint = "Consolidar ocupación";
        } else {
            out.alert_headline = "Caída de capital: " + old_capital + " ocupada por " + gc.name;
            out.alert_body = out.body;
            out.alert_action_hint = "Seguir evolución del conflicto";
        }
    } else {
        out.headline = gn.name + " traslada su capital a " + new_capital;
        out.body = capitalize_es(government_phrase(gn, seed)) +
                   " ha reubicado la sede oficial de " + old_capital + " a " + new_capital + ".";
        out.alert_headline = "Traslado de capital a " + new_capital;
        out.alert_body = out.body;
        out.alert_action_hint = "Revisar administración";
    }
    return out;
}

ComposedNewsText format_revolt(
    const std::string& nation_name,
    const std::string& province_name,
    bool player_involved,
    std::uint64_t seed) {
    const auto gn = resolve_nation_grammar(nation_name);
    const std::size_t v = pick(seed, 2U);
    ComposedNewsText out;
    if (v == 0U) {
        out.headline = "Estalla una revuelta en " + province_name;
    } else {
        out.headline = "Sublevación popular sacude " + province_name + " (" + gn.name + ")";
    }
    out.body = "Las autoridades " + (gn.is_known ? gn.demonym_fp : prep_de(gn.formal)) +
               " afrontan un levantamiento en " + province_name +
               ", fruto del prolongado desgaste en la moral provincial.";
    if (player_involved) {
        out.alert_headline = "¡Revuelta en nuestra provincia de " + province_name + "!";
        out.alert_body = "La población se ha alzado en " + province_name +
                         ". Refuerce la guarnición y mejore la moral para evitar su pérdida.";
        out.alert_action_hint = "Atender provincia afectada";
    }
    return out;
}

ComposedNewsText format_major_construction(
    const std::string& nation_name,
    const std::string& province_name,
    const char* raw_event_text,
    bool player_involved,
    std::uint64_t seed) {
    const auto gn = resolve_nation_grammar(nation_name);
    const char* bldg = building_article_es(raw_event_text);
    const std::size_t v = pick(seed, 2U);
    ComposedNewsText out;
    if (v == 0U) {
        out.headline = "Inauguración de gran obra en " + province_name;
    } else {
        out.headline = gn.name + " concluye infraestructura estratégica en " + province_name;
    }
    out.body = "Los servicios de ingeniería " + prep_de(gn.formal) +
               " han completado " + std::string(bldg) + " en " + province_name +
               ", fortaleciendo la capacidad estratégica de la región.";
    if (player_involved) {
        out.alert_headline = "Obra finalizada en " + province_name;
        out.alert_body = "Se ha completado " + std::string(bldg) + " en " + province_name +
                         ". Sus beneficios ya están operativos.";
        out.alert_action_hint = "Ver ciudad provincial";
    }
    return out;
}

ComposedNewsText format_resource_shortage(
    const std::string& nation_name,
    economy::ResourceId resource,
    std::int64_t deficit,
    bool player_involved,
    std::uint64_t seed) {
    const auto gn = resolve_nation_grammar(nation_name);
    const char* rname = resource_lower_es(resource);
    const std::size_t v = pick(seed, 2U);
    ComposedNewsText out;

    if (v == 0U) {
        out.headline = "Escasez crítica de " + std::string(rname) + " en " + gn.name;
    } else {
        out.headline = "Tensión de abastecimiento de " + std::string(rname) + " en " + gn.name;
    }
    out.body = "Las reservas nacionales " + prep_de(gn.formal) +
               " no lograron cubrir la demanda de " + std::string(rname) +
               ", registrando un déficit de " + plural_count(deficit, "unidad", "unidades") + ".";
    if (player_involved) {
        out.alert_headline = "Escasez crítica de " + std::string(rname);
        out.alert_body = "Nuestro país presenta un déficit de " +
                         plural_count(deficit, "unidad", "unidades") + " de " + std::string(rname) +
                         ". Ajuste el consumo o negocie importaciones.";
        out.alert_action_hint = "Abrir economía o mercado";
    }
    return out;
}

ComposedNewsText format_fiscal_crisis(
    const std::string& nation_name,
    economy::InsolvencyRisk risk,
    std::int64_t daily_balance,
    std::int64_t treasury,
    bool player_involved,
    std::uint64_t seed) {
    const auto gn = resolve_nation_grammar(nation_name);
    const bool insolvent = (risk == economy::InsolvencyRisk::Insolvent);
    const std::size_t v = pick(seed, 2U);
    ComposedNewsText out;

    if (insolvent) {
        out.headline = (v == 0U)
            ? ("Insolvencia fiscal sacude las finanzas " + prep_de(gn.formal))
            : ("La tesorería " + prep_de(gn.formal) + " entra en suspensión de pagos");
    } else {
        out.headline = "Alarma financiera: " + gn.name + " al borde de la insolvencia";
    }

    char buf[256];
    std::snprintf(buf, sizeof(buf),
                  "El balance diario %s se sitúa en %lld frente a unas reservas de tesorería de %lld. "
                  "La situación compromete la estabilidad económica y militar.",
                  prep_de(gn.formal).c_str(),
                  static_cast<long long>(daily_balance),
                  static_cast<long long>(treasury));
    out.body = buf;

    if (player_involved) {
        out.alert_headline = insolvent
            ? "¡Crisis económica grave: insolvencia fiscal!"
            : "Riesgo crítico para la tesorería nacional";
        char abuf[220];
        std::snprintf(abuf, sizeof(abuf),
                      "Balance diario: %lld | Tesorería: %lld. Reduzca gastos, pause obras o exporte excedentes.",
                      static_cast<long long>(daily_balance),
                      static_cast<long long>(treasury));
        out.alert_body = abuf;
        out.alert_action_hint = "Ajustar presupuesto económico";
    }
    return out;
}

ComposedNewsText format_trade_disruption(
    const std::string& player_or_a_name,
    const std::string& partner_name,
    economy::ContractState state,
    economy::AgreementEndReason end_reason,
    economy::ResourceId primary_resource,
    bool is_player_affected,
    std::uint64_t seed) {
    const auto ga = resolve_nation_grammar(player_or_a_name);
    const auto gp = resolve_nation_grammar(partner_name);
    const char* rname = resource_lower_es(primary_resource);
    const std::size_t v = pick(seed, 2U);
    ComposedNewsText out;

    const char* cause = "alteraciones comerciales";
    if (state == economy::ContractState::SuspendedWar || end_reason == economy::AgreementEndReason::WarDeclared) {
        cause = "el estallido de la guerra";
    } else if (state == economy::ContractState::SuspendedEmbargo || end_reason == economy::AgreementEndReason::EmbargoImposed) {
        cause = "un embargo bilateral";
    } else if (state == economy::ContractState::SuspendedBlockade || end_reason == economy::AgreementEndReason::Blockade) {
        cause = "un bloqueo marítimo";
    } else if (state == economy::ContractState::SuspendedShortage || end_reason == economy::AgreementEndReason::MissedPayments) {
        cause = "impagos o falta de existencias";
    } else if (state == economy::ContractState::SuspendedLogistics || end_reason == economy::AgreementEndReason::LogisticsInterrupted) {
        cause = "la interrupción logística de la ruta";
    }

    if (v == 0U) {
        out.headline = "Interrupción comercial entre " + ga.name + " y " + gp.name;
    } else {
        out.headline = "Se suspende el suministro de " + std::string(rname) + " con " + gp.name;
    }
    out.body = "El acuerdo bilateral de " + std::string(rname) + " entre " + ga.formal +
               " y " + gp.formal + " ha quedado suspendido por " + cause + ".";

    if (is_player_affected) {
        out.alert_headline = "Acuerdo comercial suspendido con " + gp.name;
        out.alert_body = "El intercambio de " + std::string(rname) + " con " + gp.formal +
                         " se detuvo debido a " + cause + ".";
        out.alert_action_hint = "Revisar tratados en el Mercado";
    }
    return out;
}

ComposedNewsText format_border_threat(
    const std::string& enemy_name,
    const std::string& player_province,
    const std::string& staging_province,
    std::int32_t enemy_units,
    bool at_war,
    std::uint64_t seed) {
    const auto ge = resolve_nation_grammar(enemy_name);
    (void)seed;
    ComposedNewsText out;
    out.headline = "Concentración militar " +
                   (ge.is_known ? ge.demonym_fs : prep_de(ge.formal)) +
                   " junto a " + player_province;
    out.body = capitalize_es(forces_phrase(ge, seed)) + " reúnen " +
               plural_count(enemy_units, "unidad", "unidades") +
               " en " + staging_province + ", frente a " + player_province + ".";

    out.alert_headline = at_war
        ? ("¡Amenaza inminente sobre " + player_province + "!")
        : ("Concentración militar cerca de " + player_province);
    out.alert_body = "Se detectan " + plural_count(enemy_units, "unidad", "unidades") +
                     " " + (ge.is_known ? ge.demonym_fp : prep_de(ge.formal)) +
                     " en " + staging_province + ", adyacente a nuestra frontera.";
    out.alert_action_hint = "Reforzar la provincia fronteriza";
    return out;
}

ComposedNewsText format_espionage_discovered(
    const std::string& actor_name,
    const std::string& target_name,
    ai::EspionageOpType op_type,
    bool succeeded,
    bool player_is_target,
    bool player_is_actor,
    std::uint64_t seed) {
    const auto ga = resolve_nation_grammar(actor_name);
    const auto gt = resolve_nation_grammar(target_name);
    (void)seed;
    ComposedNewsText out;
    out.headline = "Espionaje descubierto: agentes de " + ga.name + " en " + gt.name;
    out.body = "Los servicios de contraespionaje " + prep_de(gt.formal) +
               " descubrieron una operación de " + std::string(ai::espionage_op_es(op_type)) +
               " atribuida " + prep_a(ga.formal) +
               (succeeded ? ", que llegó a producir daños antes de ser desarticulada."
                          : ", logrando frustrarla antes de causar pérdidas mayores.");

    if (player_is_target) {
        out.alert_headline = "Espionaje descubierto en nuestro territorio";
        out.alert_body = "Agentes " + (ga.is_known ? ga.demonym_mp : prep_de(ga.formal)) +
                         " fueron sorprendidos en una acción de " +
                         std::string(ai::espionage_op_es(op_type)) + ".";
        out.alert_action_hint = "Reforzar contraespionaje";
    } else if (player_is_actor) {
        out.alert_headline = "Operación propia comprometida en " + gt.name;
        out.alert_body = "El contraespionaje " + prep_de(gt.formal) +
                         " detectó nuestra operación de " +
                         std::string(ai::espionage_op_es(op_type)) + ".";
        out.alert_action_hint = "Revisar red de inteligencia";
    }
    return out;
}

ComposedNewsText format_historical_event(
    const std::string& focus_nation_name,
    const char* title,
    const char* source_short,
    const char* effect_summary,
    bool is_hypothetical,
    bool player_involved,
    std::uint64_t seed) {
    const auto gn = resolve_nation_grammar(focus_nation_name);
    const std::string clean_title = (title != nullptr && title[0] != '\0') ? title : "Acontecimiento internacional";
    const std::string clean_eff = clean_editorial_note(effect_summary);
    (void)seed;

    ComposedNewsText out;
    if (is_hypothetical) {
        out.headline = "Escenario HIPOTÉTICO: " + clean_title;
    } else {
        out.headline = clean_title;
    }

    out.body = "Los acontecimientos en torno a " + gn.formal + " han marcado la agenda internacional";
    if (!clean_eff.empty()) {
        out.body += ". Consecuencias registradas: " + clean_eff + ".";
    } else {
        out.body += ".";
    }
    if (source_short != nullptr && source_short[0] != '\0') {
        out.body += " (" + std::string(source_short) + ").";
    }

    if (player_involved) {
        out.alert_headline = is_hypothetical
            ? ("Decisión hipotética: " + clean_title)
            : ("Acontecimiento nacional: " + clean_title);
        out.alert_body = out.body;
        out.alert_action_hint = "Revisar consecuencias políticas";
    }
    return out;
}

} // namespace engine::newspaper::lang
