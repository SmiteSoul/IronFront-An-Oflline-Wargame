# Unificación y separación territorial del mapa histórico de 1908

Registro técnico completo de las operaciones topológicas aplicadas sobre **`data/europa_1908.ifgeo`** (`IFGEO002`, CRC32 `0xAC2E8145`, `712.2 KB`) y el proyector geográfico (`engine/geo/geo_projector.cpp`).

## 1. Criterios aplicados

1. **Separación de territorios desconectados viables:** Toda subregión sin conexión terrestre ni continuidad próxima con su núcleo administrativo —y con entidad superficial suficiente para funcionar como provincia independiente— se separó con nombre histórico de 1908 y recursos propios (ejemplo paradigmático: **Palatinado y Sarre** separado de **Múnich / Reino de Baviera**; **Aragón** separado de **Andalucía y Murcia**).
2. **Reasignación de polígonos mal agrupados:** Se corrigieron polígonos auxiliares capturados por umbrales rectangulares que creaban bloques lejanos desconectados (p. ej. Zaragoza/Teruel y Ciudad Real en Andalucía, Zamora en Vascongadas, Liguria occidental en Toscana, Cerdeña norte en Lacio).
3. **Fusión de micro-fragmentos y núcleos super pequeños:** Se absorbieron enclaves diminutos (`<= 6 px` / `< 600 km²`) y el núcleo continental no soberano diminuto (**Hohenzollern**, `9 px` dentro de Wurtemberg) en su provincia terrestre contigua de mayor perímetro compartido.
4. **Excepción estricta — Islas preservadas:** Ninguna isla o archipiélago separado por mar se fusiona con el continente; las islas mayores aisladas reciben provincia propia (**Córcega**, **Gotland**, **Cerdeña** unificada, **Archipélago Egeo** restaurado) y se conservan íntegras **Malta**, **Creta**, **Chipre** e islas menores.
5. **Excepción estricta — Entidades históricamente vitales:** Se preservan soberanías y entidades de gran relevancia en 1908 (**Luxemburgo**, **Alsacia y Lorena** reintegrada al Imperio alemán, **Montenegro**, **Creta**, **Chipre**, **Malta**, **Mecklemburgo-Strelitz**, **Oldenburgo**).

## 2. Resumen cuantitativo tras el proceso

- **Entidades Nivel 1 (países, imperios, protectorados y territorios):** `30`
- **Divisiones Nivel 2 totales (provincias jugables):** `146` (`48` históricas/verificadas-reconstruidas, `98` auxiliares)
- **Operaciones documentadas aplicadas:** `22`

## 3. Registro detallado de cambios realizados

| Tipo | Territorios afectados | Descripción |
|---|---|---|
| `L1-FIX` | Imperio alemán / República francesa | Restaurada la frontera de 1908 en Alsacia y Lorena (el trazado de 1919 en Francia se sustituye por el límite occidental histórico de OHM_2690945). |
| `L1-FIX` | Imperio otomano | Incorporados los 19 polígonos insulares del Archipélago Egeo al Nivel 1 otomano de 1908. |
| `SPLIT` | Reino de Baviera -> Palatinado y Sarre | Separado el exclave occidental del Palatinado/Sarre (~5856 km²) sin conexión terrestre con Múnich. |
| `SPLIT` | Andalucía y Murcia -> Aragón (auxiliar) | Separado el territorio aragonés (~32485 km²) ubicado a >350 km al noreste de Andalucía. |
| `SPLIT-ISLAND` | Ródano, Alpes y Provenza -> Córcega (auxiliar) | Separada la isla de Córcega (~8893 km²) como provincia insular autónoma. |
| `SPLIT` | Anatolia central / Konya -> Sinaí y Áqaba (auxiliar) | Separado el sector meridional (~56354 km²) desconectado al sur del Levante. |
| `SPLIT` | Mesopotamia / Frontera árabe -> Hiyaz septentrional (auxiliar) | Separado el corredor de Tabuk/Hiyaz N. (~227865 km²). |
| `SPLIT-ISLAND` | Götaland -> Gotland (auxiliar) | Separada la isla báltica de Gotland (~2984 km²). |
| `SPLIT` | Noruega septentrional -> Finnmark (auxiliar) | Separado el sector nororiental de Finnmark/Varanger (~33 px) desconectado en 69°N. |
| `REASSIGN` | Andalucía y Murcia -> Castilla y Extremadura | Reasignados 2 polígonos de Ciudad Real / La Mancha para continuidad con Nueva Castilla. |
| `REASSIGN` | Vascongadas y Navarra -> Castilla y Extremadura | Reasignado bloque occidental desconectado (Zamora, 1 polígono) y ajustado nombre a Vascongadas y Navarra. |
| `REASSIGN` | Toscana, Umbría y Marcas -> Piamonte, Liguria y Lombardía | Reasignados 5 polígonos de Liguria (incluida Génova) y Cuneo hacia Piamonte, Liguria y Lombardía. |
| `REASSIGN-ISLAND` | Lacio y Abruzos -> Cerdeña (auxiliar) | Unificado el norte de Cerdeña (1 polígono) con el resto de la isla de Cerdeña. |
| `REASSIGN` | Anatolia occidental -> Macedonia y Tracia otomana | Reasignado enclave europeo en Rumelia (1 polígono) a Macedonia y Tracia. |
| `REASSIGN` | Ática, Peloponeso -> Tesalia y Grecia N. | Conectada Etolia-Acarnania (1 polígono) con Grecia continental N. y retirados 4 polígonos del Dodecaneso/Samos cubiertos por el Archipélago Egeo otomano. |
| `REASSIGN` | Serbia meridional -> Serbia septentrional | Reasignado bloque occidental de Zlatibor (1 polígono) para eliminar desconexión. |
| `REASSIGN` | Moldavia rumana -> Valaquia | Reasignado sector transcarpático occidental (1 polígono) a Valaquia. |
| `MERGE-EXCLAVE` | Gran Ducado de Oldenburgo -> Schleswig-Holstein / Rin | Absorbidos exclaves menores de Lübeck-Eutin (1) y Birkenfeld (1). |
| `MERGE-EXCLAVE` | Mecklemburgo-Strelitz -> Mecklemburgo-Schwerin | Absorbido exclave menor de Ratzeburg (1). |
| `MERGE-EXCLAVE` | Rin / Hesse-Nassau | Absorbidos micro-exclaves de Wetzlar (2), Schaumburg (1), Schmalkalden (1) y 3 micropuntos. |
| `MERGE-EXCLAVE` | Gran Ducado de Hesse -> Gran Ducado de Baden | Absorbido micro-exclave de Wimpfen (1). |
| `MERGE-CORE` | Provincia de Hohenzollern -> Reino de Wurtemberg | Fusionado el núcleo diminuto de Hohenzollern (~9 px / ~1 165 km², enclave rodeado al 82 % por Wurtemberg) en el Reino de Wurtemberg. |

## 4. Nuevas provincias creadas y su economía (1908 / Supremacy)

| Provincia | Entidad soberana (1908) | Origen territorial | Recurso principal | Recurso secundario |
|---|---|---|---|---|
| **Palatinado y Sarre** | Imperio alemán | Separado de Reino de Baviera (Múnich) | Carbón (22) | Hierro (16) — **Doble** |
| **Aragón (auxiliar)** | Reino de España | Separado de Andalucía y Murcia | Grano (18) | — |
| **Córcega (auxiliar)** | República francesa | Separado de Ródano, Alpes y Provenza | Madera (14) | — |
| **Sinaí y Áqaba (auxiliar)** | Imperio otomano | Separado de Anatolia central / Konya | Comercio (12) | — |
| **Hiyaz septentrional (auxiliar)** | Imperio otomano | Separado de Mesopotamia / Frontera árabe | Comercio (14) | — |
| **Gotland (auxiliar)** | Reino de Suecia | Separado de Götaland | Pesca (14) | — |
| **Finnmark (auxiliar)** | Reino de Noruega | Separado de Noruega septentrional | Pesca (14) | — |

## 5. Verificación de componentes múltiples residuales en `960×490`

Tras las fusiones automáticas de micro-slivers terrestres en `geo_projector.cpp`, **todas** las provincias continentales quedan en 1 bloque continuo y únicamente conservan múltiples componentes aquellas provincias formadas por **islas / archipiélagos reales**:

| Provincia | País | Componentes insulares | Detalle |
|---|---|---:|---|
| Archipélago Egeo | Imperio otomano | 13 | 48 px (27.33°, 36.66°); 22 px (26.18°, 39.22°); 12 px (25.96°, 38.45°); 10 px (25.16°, 39.99°); 8 px (26.32°, 36.54°); +8 islotes menores |
| Escocia | Reino Unido | 2 | 635 px (-4.09°, 56.66°); 3 px (-5.71°, 55.57°) |
| Islas danesas (auxiliar) | Reino de Dinamarca | 3 | 70 px (11.71°, 55.39°); 13 px (10.58°, 55.25°); 6 px (14.85°, 55.18°) |
| Jutlandia (auxiliar) | Reino de Dinamarca | 2 | 200 px (9.35°, 56.07°); 60 px (9.47°, 57.22°) |
| Lacio y Abruzos (auxiliar) | Reino de Italia | 2 | 327 px (14.42°, 41.59°); 1 px (14.35°, 40.68°) |
| Macedonia y Tracia otomana (auxiliar) | Imperio otomano | 2 | 556 px (23.97°, 41.46°); 4 px (23.33°, 40.09°) |
| Rusia septentrional (auxiliar) | Imperio ruso | 2 | 9148 px (39.86°, 64.71°); 1 px (35.26°, 62.08°) |
| Schleswig-Holstein | Imperio alemán | 3 | 182 px (9.59°, 54.38°); 4 px (9.76°, 55.03°); 2 px (11.12°, 54.49°) |
| Ática, Peloponeso e Islas (auxiliar) | Reino de Grecia | 12 | 160 px (22.32°, 37.61°); 8 px (24.89°, 37.80°); 8 px (25.23°, 37.11°); 3 px (24.85°, 37.46°); 3 px (24.42°, 36.80°); +7 islotes menores |
