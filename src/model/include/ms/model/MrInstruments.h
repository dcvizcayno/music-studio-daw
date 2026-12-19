#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ms::model::instruments
{
    inline constexpr int currentSchemaVersion = 1;
    inline constexpr int macroCount = 8;
    inline constexpr int postFilterModeCount = 22;
    inline constexpr int editorFamilyCount = 24;

    /** Shared synthesis / playback renderer categories. Never registers 258 audio processors. */
    enum class RendererKind : int
    {
        multisample = 0,
        modeledStrings = 1,
        subtractive = 2,
        fmAm = 3,
        wavetable = 4,
        percussion = 5,
        soundFont = 6,
        legacySynth = 7,
        legacyDrums = 8,
        legacySampler = 9
    };

    /** 24 musical editor families (Mr-Instruments-Build-and-QA.md §4). */
    enum class EditorFamily : int
    {
        concertPiano = 0,
        electricKeys,
        organ,
        acousticGuitar,
        electricGuitar,
        bassGuitar,
        sub808,
        drumKit,
        percussion,
        loopSlicer,
        bowedStrings,
        pluckedVoices,
        brass,
        winds,
        vocalEnsemble,
        malletsBells,
        leadSynth,
        atmospheres,
        wavetable,
        bassSynth,
        patternSynth,
        chipSynth,
        soundDesign,
        orchestralLayers
    };

    /** Explicit playback quality tier honored by live, freeze and offline export. */
    enum class QualityMode : int
    {
        eco = 0,
        balanced = 1,
        studio = 2
    };

    /** 22 stable post-mix filter modes (Mr-Instruments-Build-and-QA.md §5). */
    enum class PostFilterMode : int
    {
        lp6 = 0,
        lp12a,
        lp12b,
        lp24a,
        lp24b,
        hp6,
        hp12a,
        hp12b,
        hp24,
        bp12a,
        bp12b,
        lowShelf,
        highShelf,
        notch,
        peak,
        phaserA,
        phaserB,
        phaserC,
        vowel,
        combPos,
        combNeg,
        allpass
    };

    enum class EchoMode : int
    {
        monoDualTap = 0,
        stereo = 1,
        pingPong = 2
    };

    enum class DynamicsMode : int
    {
        patch = 0,
        limiter = 1,
        softSat = 2,
        hardSat = 3,
        distortion = 4
    };

    enum class ArpDirection : int
    {
        up = 0,
        down = 1,
        upDown = 2,
        asPlayed = 3,
        chord = 4
    };

    enum class LedgerScope : int
    {
        existingBranded = 0,
        originalLead = 1,
        gmProgram = 2,
        drumShortcut = 3,
        gsKit = 4
    };

    struct MacroSpec
    {
        const char* roleId = "";
        const char* label = "";
        const char* units = "%";
        float minVal = 0.0f;
        float defaultVal = 0.5f;
        float maxVal = 100.0f;
        float skew = 1.0f;
        const char* help = "";
    };

    struct LeadDefinition
    {
        const char* ledgerId = "";         ///< "P01" .. "P65"
        const char* familyId = "";         ///< "mr.ivory" .. "mr.shadow"
        const char* patchId = "";          ///< "mr.ivory.felt-at-midnight.v1"
        const char* displayName = "";      ///< "Mr Ivory"
        const char* exampleName = "";      ///< "Felt at midnight"
        int phase = 1;                     ///< 1 (13 leads), 2 (16 leads), 3 (36 leads)
        EditorFamily editor = EditorFamily::concertPiano;
        RendererKind renderer = RendererKind::multisample;
        int ecoVoices = 8;
        const char* supportingFamilies = "";
        const char* tags = "";
        std::array<const char*, macroCount> macroLabels {};
        std::array<float, macroCount> defaultMacros {};   ///< normalized 0..1 musical defaults
        float defaultCutoffHz = 8000.0f;
        float defaultResonance = 0.18f;
        float defaultAttackSec = 0.008f;
        float defaultDecaySec = 0.35f;
        float defaultSustain = 0.72f;
        float defaultReleaseSec = 0.25f;
        float defaultEchoMix = 0.0f;
        float defaultSpaceMix = 0.18f;
        float defaultDrive = 0.10f;
        PostFilterMode defaultPostFilter = PostFilterMode::lp12a;
        std::uint32_t colour = 0xff7c5cffu;
    };

    struct PatchPreset
    {
        std::string patchId;
        std::string name;
        std::string familyId;
        std::string tags;
        std::array<float, macroCount> macros {};
        float voiceCutoffHz = 8000.0f;
        float voiceResonance = 0.18f;
        float ampAttack = 0.008f;
        float ampDecay = 0.35f;
        float ampSustain = 0.72f;
        float ampRelease = 0.25f;
        bool echoOn = false;
        float echoMix = 0.0f;
        bool spaceOn = true;
        float spaceMix = 0.18f;
        bool dynamicsOn = false;
        float dynamicsDrive = 0.10f;
        PostFilterMode postFilter = PostFilterMode::lp12a;
        bool postFilterOn = false;
        float postFilterCutoffHz = 12000.0f;
        bool arpOn = false;
    };

    /** One row of the 258-row immutable inventory (5 existing + 65 leads + 128 GM + 47 drum keys + 13 GS kits). */
    struct InventoryRow
    {
        std::string ledgerId;         ///< N01..N05, P01..P65, G001..G128, D35..D81, K000..K127
        LedgerScope scope = LedgerScope::originalLead;
        int phase = 1;
        std::string displayName;
        std::string designation;
        std::string runtimeId;        ///< "mr.ivory", "gm:0:0", "gm:128:0#35", "gm:128:40", "legacy:poly", etc.
        EditorFamily editor = EditorFamily::concertPiano;
        RendererKind renderer = RendererKind::multisample;
        int bank = -1;                ///< 0 or 128 for SoundBank rows, -1 otherwise
        int program = -1;             ///< 0..127 for SoundBank rows, -1 otherwise
        int drumNote = -1;            ///< 35..81 for D35..D81 shortcuts, -1 otherwise
        int ecoVoices = 8;
    };

    /** Persistent state for an InstrumentKind::mrInstrument rack entry. */
    struct MrInstrumentState
    {
        [[nodiscard]] bool operator== (const MrInstrumentState&) const = default;

        int schemaVersion = currentSchemaVersion;
        std::string familyId = "mr.pocket";
        std::string patchId = "mr.pocket.roundwound.v1";
        std::string contentRevision = "1.0.0";
        std::string contentHash;

        QualityMode quality = QualityMode::balanced;

        std::array<float, macroCount> macros { 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f };
        std::array<float, macroCount> bankA  { 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f };
        std::array<float, macroCount> bankB  { 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f };
        bool bankBActive = false;

        // Section locks retained across preset switches.
        bool lockPitch = false;
        bool lockFilter = false;
        bool lockEnvelopes = false;
        bool lockFx = false;

        // Tuning & source voice shaping.
        int transposeSemitones = 0;    ///< -24..+24
        float tuneCents = 0.0f;        ///< -100..+100
        float ampAttack = 0.008f;      ///< 0.0005..5.0 s
        float ampHold = 0.0f;          ///< 0..2.0 s
        float ampDecay = 0.35f;        ///< 0.005..8.0 s
        float ampSustain = 0.72f;      ///< 0..1
        float ampRelease = 0.25f;      ///< 0.005..10.0 s

        float fltAttack = 0.005f;
        float fltHold = 0.0f;
        float fltDecay = 0.30f;
        float fltSustain = 0.40f;
        float fltRelease = 0.20f;
        float voiceCutoffHz = 8000.0f; ///< 40..20000 Hz
        float voiceResonance = 0.18f;  ///< 0..0.95
        float voiceEnvAmount = 0.25f;  ///< -1..+1

        // Post-mix stereo bus filter (22 modes).
        bool postFilterOn = false;
        PostFilterMode postFilter = PostFilterMode::lp12a;
        float postFilterCutoffHz = 12000.0f;
        float postFilterRes = 0.15f;
        float postFilterGainDb = 0.0f;

        // Echo.
        bool echoOn = false;
        EchoMode echoMode = EchoMode::stereo;
        float echoTimeMs = 280.0f;     ///< 10..2000 ms
        bool echoSync = true;
        int echoDiv = 2;               ///< 0:1/16, 1:1/8, 2:1/8D, 3:1/4, 4:1/4D, 5:1/2
        float echoFeedback = 0.32f;    ///< 0..0.92
        float echoMix = 0.22f;         ///< 0..1
        float echoDamping = 0.35f;     ///< 0..1
        float echoMod = 0.10f;         ///< 0..1

        // Space (algorithmic reverb).
        bool spaceOn = true;
        float spaceDecay = 0.45f;      ///< 0.05..0.98
        float spaceSize = 0.55f;       ///< 0.1..1.0
        float spaceMix = 0.18f;        ///< 0..1
        float spaceDamping = 0.40f;    ///< 0..1
        float spaceModDepth = 0.15f;   ///< 0..1
        float spaceModRate = 0.40f;    ///< 0.05..5.0 Hz

        // Dynamics & output trim.
        bool dynamicsOn = false;
        DynamicsMode dynamicsMode = DynamicsMode::patch;
        float dynamicsDrive = 0.15f;   ///< 0..1
        float dynamicsMix = 1.0f;      ///< 0..1
        float outputTrimDb = 0.0f;     ///< -24..+12 dB

        // Host-clock Arpeggiator / Pattern generator.
        bool arpOn = false;
        int arpDiv = 1;                ///< 0:1/32, 1:1/16, 2:1/8, 3:1/4
        ArpDirection arpDir = ArpDirection::up;
        float arpSwing = 0.0f;         ///< 0..0.5
        float arpGate = 0.75f;         ///< 0.1..1.0
        int arpOctaves = 1;            ///< 1..4

        bool active = true;
        std::uint32_t seed = 0x51a7f321u;
        bool missingDefinition = false;   ///< true when familyId is unknown/uninstalled: silent placeholder, state kept
        std::string unknownFieldsJson;    ///< preserved opaque JSON for forward-compatible schema fields
    };

    /** Offline content package manifest entry and validator (I17). */
    struct ManifestFileEntry
    {
        std::string relativePath;
        std::uint64_t bytes = 0;
        std::string sha256;
    };

    struct ContentManifest
    {
        std::string packageId;
        std::string patchId;
        int schemaVersion = 1;
        std::string contentRevision;
        int minEngineVersion = 1;
        int maxEngineVersion = 99;
        std::string creator;
        std::string license;
        std::string credit;
        std::string noticeFile;
        std::vector<ManifestFileEntry> files;
    };

    struct ValidationResult
    {
        bool ok = true;
        std::vector<std::string> errors;
    };

    struct InventoryCounts
    {
        int total = 0;
        int existingBranded = 0;
        int originalLeads = 0;
        int phase1Leads = 0;
        int phase2Leads = 0;
        int phase3Leads = 0;
        int gmPrograms = 0;
        int drumShortcuts = 0;
        int gsKits = 0;
    };

    // Stable string conversions.
    [[nodiscard]] const char* rendererName (RendererKind) noexcept;
    [[nodiscard]] const char* rendererId (RendererKind) noexcept;
    [[nodiscard]] std::optional<RendererKind> rendererFromId (std::string_view) noexcept;

    [[nodiscard]] const char* editorFamilyName (EditorFamily) noexcept;
    [[nodiscard]] const char* editorFamilyId (EditorFamily) noexcept;

    [[nodiscard]] const char* qualityId (QualityMode) noexcept;
    [[nodiscard]] const char* qualityName (QualityMode) noexcept;
    [[nodiscard]] QualityMode qualityFromId (std::string_view) noexcept;

    [[nodiscard]] const char* postFilterId (PostFilterMode) noexcept;
    [[nodiscard]] const char* postFilterName (PostFilterMode) noexcept;
    [[nodiscard]] std::optional<PostFilterMode> postFilterFromId (std::string_view) noexcept;
    [[nodiscard]] const std::array<PostFilterMode, postFilterModeCount>& allPostFilterModes() noexcept;

    [[nodiscard]] const char* echoModeId (EchoMode) noexcept;
    [[nodiscard]] const char* echoModeName (EchoMode) noexcept;
    [[nodiscard]] EchoMode echoModeFromId (std::string_view) noexcept;

    [[nodiscard]] const char* dynamicsModeId (DynamicsMode) noexcept;
    [[nodiscard]] const char* dynamicsModeName (DynamicsMode) noexcept;
    [[nodiscard]] DynamicsMode dynamicsModeFromId (std::string_view) noexcept;

    [[nodiscard]] const char* arpDirectionId (ArpDirection) noexcept;
    [[nodiscard]] const char* arpDirectionName (ArpDirection) noexcept;
    [[nodiscard]] ArpDirection arpDirectionFromId (std::string_view) noexcept;

    // Registry accessors (immutable, deterministic, zero audio-thread allocation).
    [[nodiscard]] const std::vector<LeadDefinition>& leads();
    [[nodiscard]] const LeadDefinition* findLeadByFamily (std::string_view familyId) noexcept;
    [[nodiscard]] const LeadDefinition* findLeadByLedger (std::string_view ledgerId) noexcept;
    [[nodiscard]] const LeadDefinition* findLeadByPatch (std::string_view patchId) noexcept;

    /** Exact 258-row immutable inventory. */
    [[nodiscard]] const std::vector<InventoryRow>& inventory();
    [[nodiscard]] InventoryCounts inventoryCounts() noexcept;
    [[nodiscard]] ValidationResult validateRegistry();

    /** Exact 13 sparse GS kit program numbers in bank 128. */
    [[nodiscard]] const std::array<int, 13>& gsKitPrograms() noexcept;
    /** Exact 47 GM percussion note numbers (35..81) and display names. */
    [[nodiscard]] const char* drumShortcutName (int midiNote) noexcept;

    /** Musical preset bank for a family (lead example + supporting complementary patches). */
    [[nodiscard]] std::vector<PatchPreset> presetsForFamily (std::string_view familyId);

    /** Builds default state for a lead family (or silent missingDefinition placeholder if unknown). */
    [[nodiscard]] MrInstrumentState defaultStateForFamily (std::string_view familyId);
    /** Applies a preset onto state while honoring section locks (Pitch, Filter, Envelopes, FX). */
    void applyPresetRespectingLocks (MrInstrumentState& state, const PatchPreset& preset);
    /** Clamps all numeric fields to safe DSP ranges without altering unknownFieldsJson. */
    void clampState (MrInstrumentState& state) noexcept;

    /** Semantic automation parameter IDs (never bound by knob order). */
    [[nodiscard]] std::string macroParamId (int index);
    [[nodiscard]] std::optional<int> parseMacroParamId (std::string_view paramId) noexcept;
    [[nodiscard]] std::vector<std::string> semanticParamIds();

    /** Validates an offline content manifest (rejects absolute paths, traversal, bad hashes, unknown schema). */
    [[nodiscard]] ValidationResult validateManifest (const ContentManifest& m, int hostEngineVersion = 1);
}
