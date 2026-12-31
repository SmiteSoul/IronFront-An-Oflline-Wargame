#ifndef ENGINE_AI_DOCTRINE_MANAGER_HPP
#define ENGINE_AI_DOCTRINE_MANAGER_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "engine/ai/ai_types.hpp"

namespace engine::ai {

/// Resultado de consultar la biblioteca de doctrina para una decisión concreta.
struct DoctrineAdvice {
    std::int32_t total_modifier = 0;
    std::uint32_t matched_count = 0;
    std::string primary_principle;
    std::string explanation_es;
};

/// Biblioteca estructurada y sin conexión de doctrina estratégica para la IA.
/// Permite cargar principios integrados o importados desde JSON, CSV o texto clave=valor.
class DoctrineManager {
public:
    DoctrineManager() = default;

    /// Carga la biblioteca base compilada offline (derivada de docs/doctrina_estrategica).
    void load_builtin_doctrine();

    void clear() noexcept { entries_.clear(); }

    /// Añade o actualiza un principio estructurado (evita duplicados por id o nombre).
    bool upsert_entry(const DoctrineEntry& entry);

    /// Importación estructurada offline (sin acceso a red).
    std::size_t load_from_json_text(const std::string& json_text);
    std::size_t load_from_csv_text(const std::string& csv_text);
    std::size_t load_from_kv_text(const std::string& kv_text);
    std::size_t load_from_file(const std::string& file_path);

    /// Evalúa todos los principios aplicables a una categoría según el contexto real.
    DoctrineAdvice evaluate_context(
        DoctrineCategory category,
        const DoctrineEvalContext& ctx) const;

    const std::vector<DoctrineEntry>& entries() const noexcept { return entries_; }
    std::size_t count() const noexcept { return entries_.size(); }
    const DoctrineEntry* find_by_id(std::uint16_t id) const noexcept;
    std::uint64_t compute_checksum() const noexcept;

private:
    bool rule_applies(const std::string& rule_key, const DoctrineEvalContext& ctx) const noexcept;
    static DoctrineCategory parse_category(const std::string& text) noexcept;

    std::vector<DoctrineEntry> entries_;
};

} // namespace engine::ai

#endif // ENGINE_AI_DOCTRINE_MANAGER_HPP
