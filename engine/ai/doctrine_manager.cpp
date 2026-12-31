#include "engine/ai/doctrine_manager.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace engine::ai {

namespace {

std::string trim_copy(const std::string& s) {
    std::size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start])) != 0) {
        ++start;
    }
    std::size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1])) != 0) {
        --end;
    }
    return s.substr(start, end - start);
}

std::string to_lower_copy(const std::string& s) {
    std::string out = s;
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

std::string unquote_json(const std::string& raw) {
    std::string s = trim_copy(raw);
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') {
        s = s.substr(1, s.size() - 2);
    }
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            const char n = s[i + 1];
            if (n == '"' || n == '\\' || n == '/') {
                out.push_back(n);
                ++i;
                continue;
            }
            if (n == 'n') {
                out.push_back(' ');
                ++i;
                continue;
            }
        }
        out.push_back(s[i]);
    }
    return out;
}

std::string extract_json_string(const std::string& obj, const char* key) {
    const std::string needle = std::string("\"") + key + "\"";
    std::size_t pos = obj.find(needle);
    if (pos == std::string::npos) return {};
    pos = obj.find(':', pos + needle.size());
    if (pos == std::string::npos) return {};
    ++pos;
    while (pos < obj.size() && std::isspace(static_cast<unsigned char>(obj[pos])) != 0) ++pos;
    if (pos >= obj.size() || obj[pos] != '"') return {};
    const std::size_t start = pos;
    ++pos;
    while (pos < obj.size()) {
        if (obj[pos] == '\\' && pos + 1 < obj.size()) {
            pos += 2;
            continue;
        }
        if (obj[pos] == '"') {
            return unquote_json(obj.substr(start, pos - start + 1));
        }
        ++pos;
    }
    return {};
}

std::int32_t extract_json_int(const std::string& obj, const char* key, std::int32_t fallback) noexcept {
    const std::string needle = std::string("\"") + key + "\"";
    std::size_t pos = obj.find(needle);
    if (pos == std::string::npos) return fallback;
    pos = obj.find(':', pos + needle.size());
    if (pos == std::string::npos) return fallback;
    ++pos;
    while (pos < obj.size() && std::isspace(static_cast<unsigned char>(obj[pos])) != 0) ++pos;
    bool neg = false;
    if (pos < obj.size() && obj[pos] == '-') {
        neg = true;
        ++pos;
    }
    std::int32_t val = 0;
    bool any = false;
    while (pos < obj.size() && std::isdigit(static_cast<unsigned char>(obj[pos])) != 0) {
        any = true;
        val = val * 10 + static_cast<std::int32_t>(obj[pos] - '0');
        ++pos;
    }
    if (!any) return fallback;
    return neg ? -val : val;
}

std::vector<std::string> split_csv_line(const std::string& line) {
    std::vector<std::string> cols;
    std::string cur;
    bool in_quotes = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (c == '"') {
            in_quotes = !in_quotes;
        } else if (c == ',' && !in_quotes) {
            cols.push_back(trim_copy(cur));
            cur.clear();
        } else {
            cur.push_back(c);
        }
    }
    cols.push_back(trim_copy(cur));
    return cols;
}

} // namespace

DoctrineCategory DoctrineManager::parse_category(const std::string& text) noexcept {
    const std::string low = to_lower_copy(text);
    if (low.find("econ") != std::string::npos) return DoctrineCategory::Economy;
    if (low.find("def") != std::string::npos) return DoctrineCategory::Defense;
    if (low.find("off") != std::string::npos || low.find("ofen") != std::string::npos) {
        return DoctrineCategory::Offense;
    }
    if (low.find("dip") != std::string::npos) return DoctrineCategory::Diplomacy;
    if (low.find("log") != std::string::npos) return DoctrineCategory::Logistics;
    if (low.find("nav") != std::string::npos || low.find("anf") != std::string::npos) {
        return DoctrineCategory::Naval;
    }
    if (low.find("int") != std::string::npos || low.find("esp") != std::string::npos) {
        return DoctrineCategory::Intelligence;
    }
    return DoctrineCategory::Defense;
}

bool DoctrineManager::upsert_entry(const DoctrineEntry& entry) {
    if (entry.name.empty()) {
        return false;
    }
    for (DoctrineEntry& existing : entries_) {
        if ((entry.id != 0 && existing.id == entry.id) || existing.name == entry.name) {
            existing = entry;
            return true;
        }
    }
    if (entries_.size() >= kMaxDoctrinePrinciples) {
        return false;
    }
    entries_.push_back(entry);
    return true;
}

void DoctrineManager::load_builtin_doctrine() {
    entries_.clear();
    entries_.reserve(16);

    auto add = [&](std::uint16_t id,
                   DoctrineCategory cat,
                   const char* name,
                   const char* desc,
                   const char* source,
                   const char* author,
                   const char* date,
                   const char* context,
                   const char* precond,
                   const char* benefits,
                   const char* risks,
                   const char* limits,
                   const char* examples,
                   std::int32_t priority,
                   std::int32_t confidence,
                   std::int32_t score_mod,
                   const char* rule_key) {
        DoctrineEntry e;
        e.id = id;
        e.category = cat;
        e.name = name;
        e.description = desc;
        e.source = source;
        e.author_or_institution = author;
        e.publication_date = date;
        e.context = context;
        e.preconditions = precond;
        e.expected_benefits = benefits;
        e.risks = risks;
        e.limitations = limits;
        e.examples = examples;
        e.priority = priority;
        e.confidence_pct = confidence;
        e.score_modifier = score_mod;
        e.rule_key = rule_key;
        upsert_entry(e);
    };

    // Principios extraídos y verificados de docs/doctrina_estrategica/
    add(1, DoctrineCategory::Economy, "Solvencia antes que reclutamiento",
        "Preservar reservas mínimas de alimentos y dinero antes de crear nuevas unidades con mantenimiento recurrente.",
        "02_guias_jugadores_y_estrategia_economica.md", "Biblioteca IRON FRONT", "2026-01",
        "Gestión económica diaria y ciclos de consumo", "food_shortage o economic_crisis",
        "Evita desgaste de salud y pérdida de moral por impago", "Menor ritmo temporal de expansión militar",
        "Puede omitirse brevemente ante amenaza mortal sobre la capital",
        "Suspender reclutamiento si el mantenimiento supera el 75% de ingresos", 96, 92, 32, "avoid_bankrupt_recruit");

    add(2, DoctrineCategory::Economy, "Prioridad energética y alimentaria",
        "Identificar provincias con déficit de grano, petróleo o carbón y asegurar fuentes internas o pactos.",
        "02_guias_jugadores_y_estrategia_economica.md", "Biblioteca IRON FRONT", "2026-01",
        "Planificación estratégica a medio plazo", "food_shortage o energy_shortage",
        "Sostiene la economía de guerra y la eficiencia mecanizada", "Riesgo de fricción diplomática si se busca por conquista",
        "Requiere reservas suficientes para sostener la campaña",
        "Priorizar regiones productoras de alimentos o combustible al expandirse", 86, 88, 22, "secure_scarce_resource");

    add(3, DoctrineCategory::Defense, "Defensa en profundidad de la capital",
        "Mantener guarnición protectora y reservas próximas a la capital o núcleo industrial ante ataques repentinos.",
        "04_diplomacia_y_errores_frecuentes.md", "Doctrina Supremacy 1914", "2026-01",
        "Capital o centro industrial en frontera o bajo amenaza", "capital_threatened",
        "Evita la caída brusca de moral nacional por pérdida de capital", "Inmoviliza tropas lejos del frente ofensivo",
        "En paz lejana solo requiere una guarnición reducida",
        "Retener reserva estratégica cuando un rival concentra tropas cerca de la capital", 98, 95, 36, "protect_capital");

    add(4, DoctrineCategory::Defense, "No abandonar fronteras vecinas",
        "Conservar cobertura mínima en fronteras adyacentes incluso durante campañas ofensivas o pactos temporales.",
        "04_diplomacia_y_errores_frecuentes.md", "Doctrina Supremacy 1914", "2026-01",
        "Campaña activa o tensión fronteriza", "at_war o flanking_exposed",
        "Impide rupturas rápidas y reduce el impacto de traiciones", "Divide parcialmente la masa ofensiva",
        "En naciones insulares pequeñas se traduce en vigilancia costera",
        "Dejar guarnición de retaguardia antes de avanzar sobre provincia enemiga", 85, 89, 20, "guard_flanks");

    add(5, DoctrineCategory::Defense, "Retirada táctica ante desventaja severa",
        "Replegar fuerzas superadas o con baja moral hacia terreno amigo para reorganizarlas y evitar aniquilación.",
        "03_estrategia_militar_y_tacticas.md", "Doctrina militar clásica", "2026-01",
        "Combate desfavorable sin refuerzos inmediatos", "outnumbered",
        "Conserva tropas experimentadas para contraataque posterior", "Cede temporalmente territorio fronterizo",
        "No recomendable si no existe provincia amiga de repliegue",
        "Retirar infantería con moral baja cuando el enemigo duplica fuerza", 89, 90, 26, "tactical_retreat");

    add(6, DoctrineCategory::Offense, "Superioridad local y concentración",
        "Evitar goteo de tropas aisladas; concentrar pilas coordinadas de 20 a 30 unidades antes de asaltar.",
        "03_estrategia_militar_y_tacticas.md", "Doctrina Supremacy 1914", "2026-01",
        "Ofensiva sobre posición enemiga defendida", "has_superiority",
        "Multiplica la relación de bajas a favor del atacante", "Consume tiempo de reunión antes del ataque",
        "No justifica retrasar la liberación de la capital propia",
        "Fusionar destacamentos pequeños antes de marchar hacia objetivo enemigo", 91, 92, 26, "local_superiority");

    add(7, DoctrineCategory::Offense, "Control de tamaño de pila (regla 20/50)",
        "Evitar superar el umbral de rendimientos decrecientes en una sola pila; dividir excesos en grupos coordinados.",
        "01_manuales_oficiales_y_mecanicas.md", "Manual oficial de referencia", "2026-01",
        "Ejércitos terrestres muy numerosos", "oversized_stack",
        "Maximiza daño efectivo total y reduce vulnerabilidad a área", "Exige mayor coordinación entre columnas",
        "Solo aporta ventaja cuando se dispone de al menos dos ejes de aproximación",
        "Dividir pilas de más de 34 unidades en dos cuerpos de 17 a 22", 80, 91, 18, "split_oversized_stack");

    add(8, DoctrineCategory::Offense, "Evaluación de reservas enemigas",
        "No lanzar ofensiva profunda sin estimar las reservas del enemigo y disponer de respaldo propio.",
        "03_estrategia_militar_y_tacticas.md", "Biblioteca IRON FRONT", "2026-01",
        "Inicio o ampliación de campaña ofensiva", "!has_reserves",
        "Previene quedar sin fuerza ante un contraataque enemigo", "Reduce agresividad en escenarios inciertos",
        "En colapso total enemigo se puede presionar sin reserva plena",
        "Cancelar avance si todas las tropas propias quedan comprometidas", 84, 86, -24, "require_reserves_for_offense");

    add(9, DoctrineCategory::Diplomacy, "Evitar guerras en dos frentes",
        "Buscar treguas, no agresión o alianzas con rivales secundarios mientras exista otro frente activo.",
        "04_diplomacia_y_errores_frecuentes.md", "Doctrina diplomática", "2026-01",
        "Evaluación de tratados o declaración de guerra", "multi_front o !has_reserves",
        "Concentra recursos y ejércitos en una sola amenaza prioritaria", "Aceptar condiciones moderadas del segundo rival",
        "Si ambos atacan simultáneamente exige defensa estratégica escalonada",
        "Proponer pacto de no agresión antes de concentrarse en un frente", 95, 94, 30, "avoid_two_fronts");

    add(10, DoctrineCategory::Diplomacy, "Declaración formal y reputación internacional",
        "Evitar ataques sorpresa sin declaración previa para no hundir la popularidad internacional y atraer coaliciones hostiles.",
        "04_diplomacia_y_errores_frecuentes.md", "Manual Supremacy 1914", "2026-01",
        "Inicio de conflicto diplomático", "surprise_attack o low_popularity",
        "Mantiene abierta la vía comercial y reduce guerras en cascada", "Elimina el breve factor sorpresa inicial",
        "Las personalidades oportunistas toleran mayor riesgo reputacional",
        "Declarar formalmente la guerra o buscar pacto antes de invadir", 87, 90, -28, "penalize_surprise_war");

    add(11, DoctrineCategory::Diplomacy, "Alianzas ante amenaza común",
        "Cooperar con naciones estables que compartan frontera o rival común cuando la fuerza propia resulte inferior.",
        "04_diplomacia_y_errores_frecuentes.md", "Biblioteca IRON FRONT", "2026-01",
        "Inferioridad militar frente a potencia expansionista", "outnumbered",
        "Equilibra el poder regional y asegura flancos secundarios", "Riesgo de traición si no se vigila la confianza",
        "Evitar alianzas con agresores de muy baja reputación",
        "Solicitar derecho de paso o alianza al rival de tu enemigo principal", 83, 85, 22, "ally_against_threat");

    add(12, DoctrineCategory::Logistics, "Protección de líneas de abastecimiento",
        "Priorizar rutas seguras y provincias contiguas evitando bolsillos aislados sin suministro ni salida.",
        "03_estrategia_militar_y_tacticas.md", "Principios de logística", "2026-01",
        "Avance territorial o defensa de salientes", "flanking_exposed",
        "Mantiene alta la moral y organización durante campañas largas", "Limita penetraciones profundas arriesgadas",
        "Se exceptúan ataques rápidos para cerrar un cerco",
        "Asegurar provincia puente antes de profundizar en retaguardia enemiga", 82, 87, 16, "protect_supply_lines");

    add(13, DoctrineCategory::Naval, "Seguridad de convoyes anfibios",
        "Confirmar capacidad de transporte, ruta marítima libre de tierra y baja amenaza naval antes de embarcar.",
        "03_estrategia_militar_y_tacticas.md", "Doctrina naval y anfibia", "2026-01",
        "Invasión de islas o territorios separados por mar", "target_has_escort_threat",
        "Evita la pérdida catastrófica de ejércitos embarcados", "Retrasa desembarcos hasta asegurar escolta",
        "No impide cruces breves en mares completamente controlados",
        "Cancelar embarque cuando la flota rival supera la fuerza naval local", 94, 93, -30, "naval_convoy_safety");

    add(14, DoctrineCategory::Naval, "Ventana favorable de desembarco",
        "Ejecutar asaltos anfibios solo cuando la ruta marítima sea válida y existan tropas suficientes para vencer la penalización costera.",
        "03_estrategia_militar_y_tacticas.md", "Biblioteca IRON FRONT", "2026-01",
        "Asalto anfibio listo", "amphibious_ready",
        "Aumenta la probabilidad de establecer cabeza de playa estable", "Exige mantener transportes activos cerca del frente",
        "Requiere costa accesible en el grafo marítimo",
        "Embarcar contingente completo cuando la capacidad de transporte lo permita", 86, 89, 24, "amphibious_readiness");

    add(15, DoctrineCategory::Intelligence, "Reconocimiento antes de comprometer fuerzas",
        "Invertir en reconocimiento militar y económico para reducir incertidumbre sobre fronteras antes de ofensivas o pactos.",
        "04_diplomacia_y_errores_frecuentes.md", "Doctrina de inteligencia", "2026-01",
        "Incógnitas sobre vecinos fuertes o frontera activa", "at_war o !has_superiority",
        "Mejora la precisión del motor de decisiones sin depender de conjeturas", "Coste monetario y riesgo moderado de detección",
        "No realizar espionaje ofensivo durante crisis financiera grave",
        "Ejecutar reconocimiento militar sobre la provincia más amenazada", 81, 86, 20, "recon_first");

    add(16, DoctrineCategory::Intelligence, "Contraespionaje en núcleo industrial",
        "Mantener cobertura de contraespionaje cuando la tensión diplomática crece para evitar sabotajes y fuga de datos.",
        "01_manuales_oficiales_y_mecanicas.md", "Manual de referencia", "2026-01",
        "Tensión diplomática alta o guerra activa", "at_war o capital_threatened",
        "Reduce probabilidad de éxito enemigo y captura agentes hostiles", "Retorna menos información ofensiva que el reconocimiento",
        "Baja prioridad durante paz estable sin rivales cercanos",
        "Activar contraespionaje si la capital o fábricas están expuestas", 77, 84, 16, "counter_intel_defense");

    add(17, DoctrineCategory::Defense, "Protección de retaguardia y trampa costera",
        "Conservar guarnición mínima en costas y fronteras secundarias incluso en ofensiva; batir desembarcos desde fortalezas.",
        "03_estrategia_militar_y_tacticas.md", "Doctrina veterana Supremacy 1914", "2026-01",
        "Campaña ofensiva o costas expuestas", "at_war o flanking_exposed",
        "Evita invasiones sorpresa por fronteras secundarias o playas vacías", "Retiene una reserva defensiva atrás",
        "Requiere equilibrar reservas entre frente principal y costas",
        "Dejar 3-5 uds en fronteras neutrales y puertos clave antes de atacar", 95, 93, 28, "rear_and_coastal_guard");

    add(18, DoctrineCategory::Offense, "Patrulla aérea y salto de aeródromos",
        "Usar cazas en intercepción de sectores críticos y bombarderos en patrulla sobre pilas sin antiaérea, adelantando aeródromos.",
        "03_estrategia_militar_y_tacticas.md", "Doctrina veterana Supremacy 1914", "2026-01",
        "Superioridad aérea en fase media/tardía", "at_war y !economic_crisis",
        "Destruye convoyes y artillería enemiga con bajas mínimas", "Consume petróleo/gas en patrulla continua",
        "Replegar bombarderos si el objetivo presenta cruceros o cazas",
        "Construir aeródromo avanzado tras la primera línea y rebasar alas", 88, 90, 22, "air_patrol_leapfrog");

    add(19, DoctrineCategory::Naval, "Escolta naval, submarinos y bloqueo costero",
        "Proteger transportes y acorazados con cruceros ligeros, patrullar accesos con submarinos y bombardear costas hostiles.",
        "03_estrategia_militar_y_tacticas.md", "Doctrina naval Supremacy 1914", "2026-01",
        "Potencia con salida al mar o amenaza anfibia", "amphibious_ready o target_has_escort_threat",
        "Evita hundimientos de convoyes y destruye flotas sin escolta", "Exige inversión en puertos y fábricas costeras",
        "Retirar buques capitales si operan sin cobertura antiaérea/ASW",
        "Patrullar estrechos con submarino y bombardear guarniciones costeras con acorazado", 90, 91, 24, "naval_escort_screen");

    add(20, DoctrineCategory::Offense, "Asedio a distancia, globos y asalto sincronizado",
        "Emplazar globos detrás del frente, proteger artillería y cañón ferroviario sin cuerpo a cuerpo y sincronizar ataques.",
        "03_estrategia_militar_y_tacticas.md", "Doctrina veterana Supremacy 1914", "2026-01",
        "Asedio sobre fortalezas y frentes estabilizados", "at_war",
        "Ablanda fortalezas y pilas rivales sin desgaste propio", "Requiere pantalla de infantería delante",
        "Evitar avanzar cañones sin escolta contra posiciones ocupadas",
        "Sincronizar 2-3 pilas tras ablandamiento de artillería guiada por globo", 89, 91, 24, "standoff_siege_sync");
}

bool DoctrineManager::rule_applies(
    const std::string& rule_key,
    const DoctrineEvalContext& ctx) const noexcept {
    if (rule_key == "avoid_bankrupt_recruit") return ctx.economic_crisis || ctx.food_shortage;
    if (rule_key == "secure_scarce_resource") return ctx.food_shortage || ctx.energy_shortage;
    if (rule_key == "protect_capital") return ctx.capital_threatened;
    if (rule_key == "guard_flanks") return ctx.at_war || ctx.flanking_exposed;
    if (rule_key == "tactical_retreat") return ctx.outnumbered;
    if (rule_key == "local_superiority") return ctx.has_superiority;
    if (rule_key == "split_oversized_stack") return ctx.oversized_stack;
    if (rule_key == "require_reserves_for_offense") return !ctx.has_reserves;
    if (rule_key == "avoid_two_fronts") return ctx.multi_front || !ctx.has_reserves;
    if (rule_key == "penalize_surprise_war") return ctx.surprise_attack || ctx.low_popularity;
    if (rule_key == "ally_against_threat") return ctx.outnumbered;
    if (rule_key == "protect_supply_lines") return ctx.flanking_exposed;
    if (rule_key == "naval_convoy_safety") return ctx.target_has_escort_threat;
    if (rule_key == "amphibious_readiness") return ctx.amphibious_ready && !ctx.target_has_escort_threat;
    if (rule_key == "recon_first") return ctx.at_war || !ctx.has_superiority;
    if (rule_key == "counter_intel_defense") return ctx.at_war || ctx.capital_threatened;
    if (rule_key == "rear_and_coastal_guard") return ctx.at_war || ctx.flanking_exposed || ctx.capital_threatened;
    if (rule_key == "air_patrol_leapfrog") return ctx.at_war && !ctx.economic_crisis;
    if (rule_key == "naval_escort_screen") return ctx.amphibious_ready || ctx.target_has_escort_threat || ctx.at_war;
    if (rule_key == "standoff_siege_sync") return ctx.at_war;
    return false;
}

DoctrineAdvice DoctrineManager::evaluate_context(
    DoctrineCategory category,
    const DoctrineEvalContext& ctx) const {
    DoctrineAdvice advice;
    std::int32_t strongest_abs = 0;

    for (const DoctrineEntry& e : entries_) {
        if (e.category != category) continue;
        if (!rule_applies(e.rule_key, ctx)) continue;

        // Ponderación por confianza y prioridad sin reglas absolutas.
        const std::int32_t weighted =
            (e.score_modifier * e.confidence_pct) / 100;
        advice.total_modifier += weighted;
        ++advice.matched_count;

        const std::int32_t mag = (weighted >= 0) ? weighted : -weighted;
        if (mag >= strongest_abs) {
            strongest_abs = mag;
            advice.primary_principle = e.name;
            advice.explanation_es = e.description;
        }
    }

    if (advice.total_modifier > 60) advice.total_modifier = 60;
    if (advice.total_modifier < -60) advice.total_modifier = -60;
    return advice;
}

std::size_t DoctrineManager::load_from_json_text(const std::string& json_text) {
    std::size_t imported = 0;
    std::size_t search_pos = json_text.find("\"principles\"");
    if (search_pos == std::string::npos) {
        search_pos = 0;
    }

    std::size_t pos = json_text.find('{', search_pos);
    // Si empezamos en el objeto raíz con "principles", avanzar al interior del array.
    const std::size_t arr_pos = json_text.find('[', search_pos);
    if (arr_pos != std::string::npos) {
        pos = json_text.find('{', arr_pos);
    }

    while (pos != std::string::npos) {
        std::size_t end = pos + 1;
        int depth = 1;
        bool in_str = false;
        while (end < json_text.size() && depth > 0) {
            const char c = json_text[end];
            if (c == '\\' && in_str && end + 1 < json_text.size()) {
                end += 2;
                continue;
            }
            if (c == '"') {
                in_str = !in_str;
            } else if (!in_str) {
                if (c == '{') ++depth;
                else if (c == '}') --depth;
            }
            ++end;
        }
        if (depth != 0) break;

        const std::string obj = json_text.substr(pos, end - pos);
        const std::string name = extract_json_string(obj, "name");
        if (!name.empty()) {
            DoctrineEntry e;
            e.id = static_cast<std::uint16_t>(std::max(0, extract_json_int(obj, "id", 0)));
            e.category = parse_category(extract_json_string(obj, "category"));
            e.name = name;
            e.description = extract_json_string(obj, "description");
            e.source = extract_json_string(obj, "source");
            e.author_or_institution = extract_json_string(obj, "author");
            e.publication_date = extract_json_string(obj, "date");
            e.context = extract_json_string(obj, "context");
            e.preconditions = extract_json_string(obj, "preconditions");
            e.expected_benefits = extract_json_string(obj, "benefits");
            e.risks = extract_json_string(obj, "risks");
            e.limitations = extract_json_string(obj, "limitations");
            e.examples = extract_json_string(obj, "examples");
            e.priority = std::clamp(extract_json_int(obj, "priority", 50), 1, 100);
            e.confidence_pct = std::clamp(extract_json_int(obj, "confidence", 80), 0, 100);
            e.score_modifier = std::clamp(extract_json_int(obj, "score_modifier", 0), -40, 40);
            e.rule_key = extract_json_string(obj, "rule_key");
            if (upsert_entry(e)) {
                ++imported;
            }
        }
        pos = json_text.find('{', end);
    }
    return imported;
}

std::size_t DoctrineManager::load_from_csv_text(const std::string& csv_text) {
    std::istringstream ss(csv_text);
    std::string line;
    std::size_t imported = 0;
    bool first_line = true;

    while (std::getline(ss, line)) {
        line = trim_copy(line);
        if (line.empty() || line[0] == '#') continue;
        if (first_line) {
            first_line = false;
            const std::string low = to_lower_copy(line);
            if (low.find("id,") == 0 || low.find("category") != std::string::npos) {
                continue; // Omitir cabecera
            }
        }
        const auto cols = split_csv_line(line);
        if (cols.size() < 4) continue;
        DoctrineEntry e;
        e.id = static_cast<std::uint16_t>(std::max(0, std::atoi(cols[0].c_str())));
        e.category = parse_category(cols[1]);
        e.name = cols[2];
        e.description = cols[3];
        if (cols.size() > 4) e.source = cols[4];
        if (cols.size() > 5) e.priority = std::clamp(std::atoi(cols[5].c_str()), 1, 100);
        if (cols.size() > 6) e.confidence_pct = std::clamp(std::atoi(cols[6].c_str()), 0, 100);
        if (cols.size() > 7) e.score_modifier = std::clamp(std::atoi(cols[7].c_str()), -40, 40);
        if (cols.size() > 8) e.rule_key = cols[8];
        if (upsert_entry(e)) {
            ++imported;
        }
    }
    return imported;
}

std::size_t DoctrineManager::load_from_kv_text(const std::string& kv_text) {
    std::istringstream ss(kv_text);
    std::string line;
    DoctrineEntry current;
    bool has_fields = false;
    std::size_t imported = 0;

    auto flush = [&]() {
        if (has_fields && !current.name.empty()) {
            if (upsert_entry(current)) {
                ++imported;
            }
        }
        current = DoctrineEntry{};
        has_fields = false;
    };

    while (std::getline(ss, line)) {
        line = trim_copy(line);
        if (line.empty() || line[0] == '#') continue;
        if (line == "---") {
            flush();
            continue;
        }
        const std::size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = to_lower_copy(trim_copy(line.substr(0, eq)));
        const std::string v = trim_copy(line.substr(eq + 1));
        has_fields = true;
        if (k == "id") current.id = static_cast<std::uint16_t>(std::max(0, std::atoi(v.c_str())));
        else if (k == "category" || k == "categoria") current.category = parse_category(v);
        else if (k == "name" || k == "nombre") current.name = v;
        else if (k == "description" || k == "descripcion") current.description = v;
        else if (k == "source" || k == "fuente") current.source = v;
        else if (k == "author" || k == "autor") current.author_or_institution = v;
        else if (k == "date" || k == "fecha") current.publication_date = v;
        else if (k == "context" || k == "contexto") current.context = v;
        else if (k == "preconditions" || k == "condiciones") current.preconditions = v;
        else if (k == "benefits" || k == "beneficios") current.expected_benefits = v;
        else if (k == "risks" || k == "riesgos") current.risks = v;
        else if (k == "limitations" || k == "limitaciones") current.limitations = v;
        else if (k == "examples" || k == "ejemplos") current.examples = v;
        else if (k == "priority" || k == "prioridad") current.priority = std::clamp(std::atoi(v.c_str()), 1, 100);
        else if (k == "confidence" || k == "confianza") current.confidence_pct = std::clamp(std::atoi(v.c_str()), 0, 100);
        else if (k == "score_modifier" || k == "modificador") current.score_modifier = std::clamp(std::atoi(v.c_str()), -40, 40);
        else if (k == "rule_key" || k == "regla") current.rule_key = v;
    }
    flush();
    return imported;
}

std::size_t DoctrineManager::load_from_file(const std::string& file_path) {
    std::ifstream in(file_path, std::ios::binary);
    if (!in.is_open()) {
        return 0;
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    const std::string content = buffer.str();
    const std::string low = to_lower_copy(file_path);
    if (low.size() >= 5 && low.substr(low.size() - 5) == ".json") {
        return load_from_json_text(content);
    }
    if (low.size() >= 4 && low.substr(low.size() - 4) == ".csv") {
        return load_from_csv_text(content);
    }
    return load_from_kv_text(content);
}

const DoctrineEntry* DoctrineManager::find_by_id(std::uint16_t id) const noexcept {
    for (const DoctrineEntry& e : entries_) {
        if (e.id == id) return &e;
    }
    return nullptr;
}

std::uint64_t DoctrineManager::compute_checksum() const noexcept {
    std::uint64_t h = 14695981039346656037ULL;
    auto mix = [&](std::uint64_t v) {
        h ^= v;
        h *= 1099511628211ULL;
    };
    mix(entries_.size());
    for (const DoctrineEntry& e : entries_) {
        mix(e.id);
        mix(static_cast<std::uint64_t>(e.category));
        mix(static_cast<std::uint64_t>(e.priority));
        mix(static_cast<std::uint64_t>(e.confidence_pct));
        mix(static_cast<std::uint64_t>(static_cast<std::uint32_t>(e.score_modifier)));
    }
    return h;
}

} // namespace engine::ai
