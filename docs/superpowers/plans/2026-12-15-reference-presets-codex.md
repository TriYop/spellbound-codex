# Presets de référence enrichis — Plan 2/3 : Codex (MasterTweak + preset builder)

> **For agentic workers:** REQUIRED SUB-SKILL: Use subagent-driven-development (recommended) or executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Faire de Codex le seul builder de presets : analyse enrichie des pistes, base SQLite versionnée rangée selon XDG avec import de l'ancienne base, ré-analyse reprenable, remplacement sans perte confirmé, recherche de pistes proches d'une sélection, export des presets vers le dossier XDG.

**Architecture:** Les mesures viennent de Common (`v0.20.0`). `core/` produit un `AnalysisSnapshot` enrichi ; `preset_builder/` (hexagonal : `domain/`, `ports/`, `adapters/`, `services/`) garde les pistes en SQLite et calcule la similarité en mémoire derrière un port `TrackIndex`.

**Tech Stack:** C++20, CMake/Ninja, SQLite, doctest, picosha2, Qt6 (GUI seulement).

**Spec:** `Common/docs/superpowers/specs/2026-12-15-reference-presets-design.md`. Prérequis : plan Common terminé, PR mergée, tag `v0.20.0` poussé (`Common/docs/superpowers/plans/2026-12-15-reference-presets-common.md`).

## Global Constraints

- Base : `<userRoot>/preset_builder.db`, avec `userRoot` = `SpellboundDirs::userRoot` de Common (Linux : `~/.local/share/spellbound/`). Presets exportés dans `SpellboundDirs::userPresets()`.
- Ancienne base `~/.config/MixAdvice/preset_builder.db` : importée **une seule fois, en lecture seule, jamais modifiée**. Tester l'import sur des copies et des fixtures, jamais sur le fichier de l'utilisateur.
- Identité d'une piste = hash SHA-256 de son contenu (`TrackId::hash`), jamais le chemin.
- Schéma versionné par `PRAGMA user_version`, migrations ordonnées, chacune dans une transaction.
- Ré-analyse : reprenable, parallèle, une piste dont le fichier est absent reste « en attente » sans erreur.
- Remplacement sans perte : correspondance titre + artiste (insensible à la casse) et durée à ±3 s ; **jamais sans confirmation** ; les appartenances aux presets sont conservées.
- Similarité : en mémoire, port `TrackIndex`. Pas de serveur ni de base vectorielle.
- Agrégation à l'export : moyenne des valeurs présentes ; un champ optionnel est absent si aucune piste ne l'a (choix du concepteur).
- Pin Common : passer de `v0.5.0` à `v0.20.0` (saut de plusieurs versions : compiler et tester d'abord seul, tâche 1).
- TDD, hexagonal, pas de copyleft. Un ticket GitHub par tâche, PR (pas de merge local).

## Review Focus

- Disque externe absent pendant la ré-analyse : aucune erreur, pistes en attente, rapport clair.
- Fichier à l'ancien chemin dont le contenu a changé (hash différent) : non ré-analysé silencieusement, signalé.
- Import lancé deux fois : aucune duplication (idempotent).
- Base source verrouillée ou corrompue : message d'erreur, base cible intacte.
- Interruption (annulation, plantage) en milieu de ré-analyse : reprise sans perte ni doublon.
- Piste sans titre/artiste dans les tags : jamais proposée en remplacement automatique.
- Sélection de départ vide ou d'une seule piste : `nearestToSelection` définie, pas de division par zéro.
- Preset dont aucune piste n'a les nouveaux champs : XML exporté au format v1 équivalent (champs optionnels omis).

---

### Task 1: Pin Common v0.20.0 et analyse enrichie

**Files:**
- Modify: `CMakeLists.txt:85` (`GIT_TAG v0.5.0` → `v0.20.0`), `core/src/analysis.cpp`, `core/include/mastertweak/analysis.hpp`, `core/src/preset.cpp`, `core/include/mastertweak/preset.hpp`
- Test: `tests/test_analysis.cpp`, `tests/test_preset.cpp`

**Interfaces:**
- Consumes: `audioplugins::common::analysis::{LoudnessAnalyser, StereoWidthAccumulator, plrDb, AnalysisSnapshot (champs optionnels)}`.
- Produces: `AnalysisSnapshot analyseFile(const AudioFile&)` remplit désormais `integratedLufs`, `truePeakDbtp`, `plrDb`, et `bands[i].widthDb` (largeur mesurée dans chaque bande après `SevenBandSplitter`). `core/include/mastertweak/analysis.hpp` définit aujourd'hui son propre `mt::AnalysisSnapshot`/`BandStats` : remplacer ces définitions par des alias de celles de Common (`using AnalysisSnapshot = audioplugins::common::analysis::AnalysisSnapshot;`), sinon ajouter les mêmes champs optionnels ; dans les deux cas `deriveAdvice` de Common doit continuer à recevoir le même type.

- [ ] **Step 1: Write the failing tests** — dans `test_analysis.cpp` : `analyse_sine_reports_integrated_lufs` (sinus stéréo −23 dBFS crête, 10 s : `integratedLufs` = −23,0 ± 0,3), `analyse_true_peak_of_fs4_sine`, `analyse_dual_mono_width_is_minus60_in_every_populated_band`, `analyse_silence_has_no_optional_fields`, `analyse_wide_noise_has_width_above_dual_mono` (bruits indépendants L/R : `widthDb` > −10 dans les bandes 1 à 5).
- [ ] **Step 2: Run to verify failure** — `cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug && cmake --build build --parallel && ctest --test-dir build -R analysis --output-on-failure`. Attendu : compile OK après le bump (corriger les ruptures d'API de `v0.5.0` → `v0.20.0` d'abord, sans changer de comportement), tests nouveaux en échec.
- [ ] **Step 3: Implement** : bump du tag, correction des ruptures éventuelles (garder la suite existante verte avant d'ajouter quoi que ce soit), puis enrichissement de `analyseFile`.
- [ ] **Step 4: Run to verify pass** — `ctest --test-dir build --output-on-failure` ; toute la suite passe.
- [ ] **Step 5: Commit** — `feat(core): analyse loudness, true peak, PLR and per-band width via Common v0.20.0`.

### Task 2: Domaine et schéma SQLite versionné

**Files:**
- Modify: `preset_builder/include/preset_builder/domain/track.hpp`, `preset_builder/include/preset_builder/adapters/database.hpp`, `preset_builder/src/adapters/database.cpp`, `preset_builder/src/adapters/sqlite_track_repository.cpp`
- Create: `preset_builder/include/preset_builder/adapters/schema_migrations.hpp`, `preset_builder/src/adapters/schema_migrations.cpp`
- Test: `tests/test_preset_builder.cpp` (ou nouveau `tests/test_schema_migrations.cpp`)

**Interfaces:**
- Produces:
  - `enum class Codec { Unknown, Lossy, Lossless };` — `Track` gagne `Codec codec; double durationSec = 0; bool needsReanalysis = false;`
  - `TrackAnalysis` gagne les optionnels : `integratedLufs, plrDb, truePeakDbtp` et `std::array<std::optional<float>,7> bandWidthDb`.
  - `int Database::schemaVersion() const;` ; `void migrate(Database&)` applique les migrations manquantes (version 1 = schéma C++ actuel ; version 2 = colonnes `codec`, `duration_s`, `needs_reanalysis`, `integrated_lufs`, `plr_db`, `true_peak_db`, `band_width_db`).
  - `Database::defaultPath()` → `currentDirs().userRoot / "preset_builder.db"` (crée le dossier).

- [ ] **Step 1: Write the failing tests** : `fresh_db_is_latest_version`, `v1_db_migrates_to_v2_preserving_rows` (base v1 construite dans le test avec une piste), `migration_is_idempotent`, `failed_migration_rolls_back` (injecter une migration qui échoue : `user_version` inchangé), `track_roundtrip_with_optional_fields_absent_and_present`, `legacy_python_schema_is_detected_and_refused` (table `tracks` avec `file_path` : `Database` lève une erreur explicite « ancienne base : utiliser l'import »).
- [ ] **Step 2: Run to verify failure** — `ctest --test-dir build -R "schema|preset_builder" --output-on-failure`.
- [ ] **Step 3: Implement** : liste ordonnée de migrations ; détection du schéma Python par présence de la colonne `file_path`. Les listes de colonnes optionnelles sont stockées en texte (`band_width_db` = 7 valeurs séparées par `;`, vide pour absent).
- [ ] **Step 4: Run to verify pass.**
- [ ] **Step 5: Commit** — `feat(preset-builder): versioned sqlite schema with loudness, width and codec columns`.

### Task 3: Import de l'ancienne base

**Files:**
- Create: `preset_builder/include/preset_builder/services/legacy_import_service.hpp`, `preset_builder/src/services/legacy_import_service.cpp`
- Test: `tests/test_legacy_import.cpp` (+ enregistrement dans `tests/CMakeLists.txt`)

**Interfaces:**
- Consumes: `Database`, `TrackRepository`, `PresetRepository` (existants), Task 2.
- Produces:
  ```cpp
  struct ImportReport { int tracks = 0, presets = 0, links = 0, skippedDuplicates = 0; std::string error; };
  class LegacyImportService {
  public:
      static std::string defaultLegacyPath();   // ~/.config/MixAdvice/preset_builder.db
      ImportReport import(const std::string& legacyDbPath, TrackRepository&, PresetRepository&,
                          std::function<void(int)> progress = {}) const;
  };
  ```
- Règles : ouverture `SQLITE_OPEN_READONLY` ; chaque piste importée avec `needsReanalysis = true`, `codec = Unknown` (déduit de l'extension du chemin : `flac wav aiff aif` = Lossless, sinon Lossy) ; l'identifiant devient le `file_hash` ; les liens preset-piste passent par le hash ; une piste dont le hash est déjà présente est comptée dans `skippedDuplicates`.

- [ ] **Step 1: Write the failing tests** (fixture : fonction qui construit une base au schéma Python dans un fichier temporaire, 3 pistes, 1 preset, 2 liens) : `imports_tracks_presets_and_links`, `imported_tracks_need_reanalysis`, `import_twice_is_idempotent` (seconde passe : 0 piste ajoutée, 3 doublons), `source_file_is_unchanged` (hash du fichier source identique avant/après), `missing_source_returns_error_and_leaves_target_intact`, `corrupt_source_returns_error`, `codec_inferred_from_extension`, `track_without_hash_is_skipped_and_counted`.
- [ ] **Step 2: Run to verify failure.**
- [ ] **Step 3: Implement** dans une transaction sur la base cible ; la progression est notifiée toutes les 100 pistes.
- [ ] **Step 4: Run to verify pass.**
- [ ] **Step 5: Commit** — `feat(preset-builder): one-shot read-only import of the legacy python database`.

### Task 4: Ré-analyse reprenable

**Files:**
- Create: `preset_builder/include/preset_builder/services/reanalysis_service.hpp`, `preset_builder/src/services/reanalysis_service.cpp`
- Modify: `preset_builder/include/preset_builder/ports/track_repository.hpp` (+ `std::vector<Track> listNeedingReanalysis()`, `void updateAnalysis(const TrackId&, const TrackAnalysis&, double durationSec)`), `preset_builder/src/adapters/sqlite_track_repository.cpp`
- Test: `tests/test_reanalysis_service.cpp`

**Interfaces:**
- Consumes: `mt::analyseFile`, `mt::readAudioFile` (io.hpp), `sha256File` (ingest_service, à extraire en fonction partagée `pb::sha256File(const std::string&)` dans un en-tête dédié).
- Produces:
  ```cpp
  struct ReanalysisReport { int done = 0, missingFile = 0, hashMismatch = 0, failed = 0; };
  class ReanalysisService {
  public:
      ReanalysisReport run(TrackRepository&, std::function<void(int done, int total)> progress,
                           const std::atomic<bool>& cancel) const;
  };
  ```
- Règles : une piste dont le fichier est absent n'est pas touchée (`needsReanalysis` reste vrai) ; hash du fichier différent de `TrackId::hash` → `hashMismatch`, piste non modifiée ; succès → nouveaux champs écrits, `needsReanalysis = false` ; chaque piste écrite dans sa propre transaction (reprise sûre) ; calcul en parallèle (`hardware_concurrency`), écriture sérialisée.

- [ ] **Step 1: Write the failing tests** (fichiers WAV synthétiques générés dans un dossier temporaire) : `analyses_pending_tracks_and_clears_flag`, `missing_file_stays_pending_and_is_counted`, `changed_file_is_reported_not_analysed`, `cancel_stops_early_and_second_run_finishes` (annulation après 2 pistes, relance : toutes terminées, aucune ré-analysée deux fois), `already_analysed_tracks_are_not_touched`, `progress_reaches_total`.
- [ ] **Step 2: Run to verify failure.**
- [ ] **Step 3: Implement** ; `sha256File` extrait sans changer `IngestService` (ses tests existants restent verts).
- [ ] **Step 4: Run to verify pass.**
- [ ] **Step 5: Commit** — `feat(preset-builder): resumable parallel re-analysis`.

### Task 5: Détection du sans-perte et remplacement confirmé

**Files:**
- Modify: `preset_builder/src/services/ingest_service.cpp` (codec et durée à l'ingestion), `preset_builder/include/preset_builder/ports/track_repository.hpp` (+ `std::vector<Track> findByMetadata(const std::string& title, const std::string& artist)`, `void remove(const TrackId&)`), `preset_builder/include/preset_builder/ports/preset_repository.hpp` (+ `void replaceTrackInPresets(const TrackId& from, const TrackId& to)`)
- Create: `preset_builder/include/preset_builder/services/supersede_service.hpp`, `preset_builder/src/services/supersede_service.cpp`
- Test: `tests/test_supersede_service.cpp`

**Interfaces:**
- Produces:
  ```cpp
  class SupersedeService {
  public:
      std::vector<Track> findCandidates(const Track& newLossless, const TrackRepository&) const;
      void apply(const TrackId& oldLossy, const TrackId& newLossless, TrackRepository&, PresetRepository&) const;
  };
  ```
- `findCandidates` : seulement si `newLossless.codec == Lossless`, titre et artiste présents et égaux (insensible à la casse), candidat `Lossy`, |durée − durée| ≤ 3 s. `apply` : déplace les appartenances (`replaceTrackInPresets`), puis supprime l'ancienne entrée, dans une transaction. L'ingestion ne remplace **rien** elle-même.

- [ ] **Step 1: Write the failing tests** : `finds_lossy_twin_within_3s`, `ignores_duration_gap_over_3s`, `ignores_missing_title_or_artist`, `case_insensitive_match`, `lossy_new_track_has_no_candidates`, `apply_moves_preset_memberships_and_deletes_old`, `apply_does_not_duplicate_when_both_already_in_preset`, `ingest_sets_codec_and_duration` (WAV et MP3/FLAC de test si disponibles, sinon extension seule).
- [ ] **Step 2: Run to verify failure.**
- [ ] **Step 3: Implement** ; `Codec` déduit de l'extension (`flac wav aiff aif` = Lossless).
- [ ] **Step 4: Run to verify pass.**
- [ ] **Step 5: Commit** — `feat(preset-builder): lossless supersede candidates and confirmed replacement`.

### Task 6: `TrackIndex` et similarité enrichie

**Files:**
- Create: `preset_builder/include/preset_builder/ports/track_index.hpp`, `preset_builder/include/preset_builder/adapters/in_memory_track_index.hpp`, `preset_builder/src/adapters/in_memory_track_index.cpp`
- Modify: `preset_builder/src/services/similarity_service.cpp` (`distance`), `preset_builder/include/preset_builder/services/similarity_service.hpp`
- Test: `tests/test_similarity_service.cpp`, `tests/test_track_index.cpp`

**Interfaces:**
- Produces:
  ```cpp
  struct Neighbor { TrackId id; float distToCentroid = 0; float distToNearestSeed = 0; };
  class TrackIndex {
  public:
      virtual ~TrackIndex() = default;
      virtual std::vector<Neighbor> nearestToSelection(const std::vector<TrackId>& seeds, size_t k) const = 0;
  };
  class InMemoryTrackIndex : public TrackIndex { public: explicit InMemoryTrackIndex(std::vector<Track>); … };
  ```
- `SimilarityService::distance` : les 14 composantes actuelles inchangées (rétro-compatibilité des tests) ; si les **deux** pistes ont la donnée, s'ajoutent quatre termes normalisés : largeur par bande (écart / 20 dB, moyenne sur les bandes communes, un terme), PLR (/ 10 dB), LRA (/ 10 LU), LUFS intégré (/ 10 LU). Barycentre = moyenne des vecteurs de caractéristiques des graines ; les graines sont exclues des résultats ; classement par `distToCentroid` croissante.

- [ ] **Step 1: Write the failing tests** : `distance_unchanged_when_new_fields_absent` (valeur identique à l'ancienne), `distance_grows_with_plr_gap` (deux pistes identiques sauf PLR +10 → distance = 1,0 au carré ajouté : √(Σ²) vérifiée à la main), `centroid_query_ranks_by_distance_to_mean` (3 graines autour de 0, candidats à 0,1 / 0,5 / 2,0 dans une dimension : ordre attendu), `seeds_excluded_from_results`, `single_seed_equals_nearest_neighbour`, `empty_seeds_returns_empty`, `k_larger_than_catalog_returns_all`, `dist_to_nearest_seed_is_reported`.
- [ ] **Step 2: Run to verify failure.**
- [ ] **Step 3: Implement** : vecteur de caractéristiques construit à partir de `TrackAnalysis`, dimensions optionnelles utilisées seulement si présentes chez la graine **et** le candidat.
- [ ] **Step 4: Run to verify pass** — `test_similarity_service` existant reste vert.
- [ ] **Step 5: Commit** — `feat(preset-builder): TrackIndex port, in-memory selection-based neighbours, enriched distance`.

### Task 7: Export vers le dossier XDG

**Files:**
- Modify: `preset_builder/src/services/export_service.cpp`, `preset_builder/include/preset_builder/services/export_service.hpp`, `core/src/preset.cpp` (`resolvePreset`, `enumeratePresets` via `loadPresetLibrary`), `cli/` (chemins de presets), `gui/PresetBuilderDialog.cpp:27` (chemin de base via `Database::defaultPath()`)
- Test: `tests/test_preset_builder.cpp`, `tests/test_preset.cpp`

**Interfaces:**
- Produces : `std::string ExportService::exportPreset(const Preset&, const std::vector<Track>&, const std::string& dir) const` — retourne le chemin écrit ; nom de fichier = nom du preset assaini (`[A-Za-z0-9._-]`, reste remplacé par `_`) + `.xml` ; écriture via `PresetIO::save` de Common ; schéma `2.0`.
- Agrégats : statistiques existantes (`PresetStats`) pour les champs historiques ; moyennes pour `integratedLufs`, `plrDb`, `lraLu`, `truePeakDbtp`, `bandWidthDb[i]` sur les pistes qui ont la valeur, champ absent sinon.

- [ ] **Step 1: Write the failing tests** : `export_writes_v2_xml_in_dir`, `export_omits_optional_fields_when_no_track_has_them`, `export_averages_only_tracks_with_value` (2 pistes sur 3 ont le PLR : moyenne des 2), `file_name_is_sanitised` (`"Rock/Pop: 90's"` → pas de séparateur de chemin), `export_overwrites_same_preset_file`, `resolve_preset_finds_user_dir_then_system` (`SpellboundDirs` injecté), `exported_preset_loads_in_loadPresetLibrary`.
- [ ] **Step 2: Run to verify failure.**
- [ ] **Step 3: Implement** ; les chemins `executableDir/presets` et `~/.config/MixAdvice/Presets` ne sont plus cherchés directement : tout passe par `loadPresetLibrary(currentDirs())` (le repli legacy est dans Common).
- [ ] **Step 4: Run to verify pass** — toute la suite verte.
- [ ] **Step 5: Commit** — `feat(preset-builder): export enriched presets to the XDG library`.

### Task 8: Interface et commandes

**Files:**
- Modify: `gui/PresetBuilderDialog.cpp` (+ en-tête), `cli/` (sous-commandes)
- Test : manuel + tests des services déjà couverts ; un test CLI de fumée dans `tests/test_cli_smoke.cpp` si le dépôt en a déjà un, sinon ajouter `tests/test_cli_smoke.cpp`.

**Interfaces:**
- Produces (CLI) : `mastertweak library import-legacy [--from PATH]`, `mastertweak library reanalyse [--jobs N]`, `mastertweak library supersede --list`. Codes de sortie : 0 succès, 1 erreur, 2 terminé mais pistes en attente.
- GUI : bouton « Importer l'ancienne base », bouton « Ré-analyser » avec progression et Annuler, boîte de confirmation de remplacement (liste des paires ancienne → nouvelle, case par paire, rien de coché par défaut), bouton « Sélectionner les pistes proches » à partir de la sélection courante (appelle `TrackIndex::nearestToSelection`).

- [ ] **Step 1: Write the failing test** — `cli_import_legacy_reports_counts` (fixture Task 3, sortie contient « 3 pistes »), `cli_reanalyse_exit_code_2_when_pending_remains`.
- [ ] **Step 2: Run to verify failure.**
- [ ] **Step 3: Implement** la CLI (CLI11, déjà vendored) puis les widgets Qt ; les widgets ne contiennent aucune logique métier (délégation aux services).
- [ ] **Step 4: Run to verify pass** — puis lancer la GUI : `./build/gui/MasterTweak`, vérifier à la main import, annulation de ré-analyse, boîte de remplacement.
- [ ] **Step 5: Commit** — `feat(codex): library import, re-analysis, supersede and similar-selection UI`.

### Task 9: Documentation et PR

- [ ] **Step 1:** Mettre à jour `CLAUDE.md` (builder, chemins XDG, base versionnée, suppression de la mention du `preset-builder` Python) et `README.md`.
- [ ] **Step 2:** `cmake --build build --parallel && ctest --test-dir build --output-on-failure` ; tout passe.
- [ ] **Step 3:** `gh pr create`, vérifier la CI Linux par `gh run list`.
- [ ] **Step 4 (manuel, disque branché) :** copier `~/.config/MixAdvice/preset_builder.db` vers un fichier de travail, importer, ré-analyser sur la copie, vérifier les comptes (11 505 pistes, 19 presets, 973 liens) avant de relancer sur la vraie base.
