#include <ms/dsp/StudioEqPresets.h>

#include <algorithm>

namespace ms::dsp::studioEq
{
    namespace
    {
        using K = PresetBandKind;

        PresetBand lc (float hz, float slope) { return { K::lowCut, hz, 0.0f, slope }; }
        PresetBand hc (float hz, float slope) { return { K::highCut, hz, 0.0f, slope }; }
        PresetBand ls (float hz, float db) { return { K::lowShelf, hz, db, 0.7f }; }
        PresetBand hs (float hz, float db) { return { K::highShelf, hz, db, 0.7f }; }
        PresetBand bell (float hz, float db, float q) { return { K::bell, hz, db, q }; }
        PresetBand dyn (float hz, float range, float q) { return { K::dynamic, hz, range, q }; }
        PresetBand dyn (float hz, float range, float q, float threshold, float attack, float release)
        {
            auto b = dyn (hz, range, q);
            b.threshold = threshold;
            b.attack = attack;
            b.release = release;
            return b;
        }
        PresetBand mid (PresetBand b) { b.place = Place::mid; return b; }
        PresetBand side (PresetBand b) { b.place = Place::side; return b; }
        PresetBand hits (PresetBand b) { b.timing = Timing::hits; return b; }
        PresetBand tails (PresetBand b) { b.timing = Timing::tails; return b; }

        std::vector<Preset> makePresets()
        {
            // The first 23 are the curves of the presets plan; the seven Mid and side, Hits and tails ones use free
            // bands (ADR-0108). The 129 after them are the owner's own preset files (ADR-0225), and the last one belongs to the Snap chain (ADR-0231). Append only.
            return {
                { "analog-midrange", "Analog Midrange", "Midrange", "Rounded lows, a softer low-mid and a touch of forward presence.",
                  { lc (25, 12), bell (60, 2, 0.7f), bell (180, -1.5f, 1.2f), bell (2500, 1, 0.8f) } },
                { "analog-warm", "Analog Warm", "Character", "A gentle low-mid lift with a softened upper mid, like a warm tape pass.",
                  { bell (90, 1.5f, 0.9f), bell (220, 0.8f, 1), bell (3200, -1, 1.4f) } },
                { "bass-boost", "Bass Boost", "Low end", "Fuller lows and more bite on top, with the boxy range pulled back.",
                  { bell (60, 3, 0.8f), bell (110, 2, 1.8f), bell (400, -2.5f, 1.2f), bell (4000, 1.5f, 0.6f) } },
                { "clear-bass", "Clear Bass", "Low end", "Deep but tidy lows: rumble gone, body kept, a little definition added.",
                  { lc (30, 24), ls (100, 2), bell (300, -1, 1), bell (1500, 0.8f, 1) } },
                { "clear-midrange", "Clear Midrange", "Midrange", "A smooth, wide mid lift for clarity, with the low end eased back.",
                  { ls (80, -1.5f), bell (700, 1, 0.7f), bell (2000, -0.5f, 2), hs (6000, 1) } },
                { "control-low-end", "Control Low End", "Low end", "Rumble cut with a steep filter, punch kept just above it, a little air on top.",
                  { lc (35, 24), bell (70, 1.5f, 1.2f), bell (250, -0.5f, 1), hs (5000, 1.5f) } },
                { "digital-high-end", "Digital High End", "High end", "A clean modern top with a narrow notch for low-mid mud.",
                  { lc (60, 24), bell (450, -2, 2), hs (4000, 1.5f) } },
                { "digital-warm", "Digital Warm", "Character", "Warmth by subtraction: upper-mid edges trimmed, nothing added.",
                  { bell (50, 0.8f, 0.8f), bell (400, -1, 0.8f), bell (2000, -0.8f, 2), bell (5000, -1, 2) } },
                { "gentle-high-end", "Gentle High End", "High end", "A soft lift up top with one harsh spot tamed.",
                  { bell (150, 1, 1.5f), bell (1200, -1.8f, 3), hs (8000, 1) } },
                { "gentle-polish", "Gentle Polish", "Character", "All-round sweetening for a mix bus: sub trimmed, lows warmed, air added.",
                  { lc (25, 12), bell (100, 1.2f, 0.9f), bell (400, -0.8f, 1), hs (10000, 1) } },
                { "lead-vocal", "Lead Vocal", "Instrument", "Two boxy resonances removed and the voice brought forward.",
                  { lc (90, 12), bell (280, -1.5f, 2.5f), bell (480, -1.2f, 3), hs (5000, 1.2f) } },
                { "sheen", "Sheen", "High end", "Silky air above 10 kHz without adding hiss in the presence range.",
                  { hs (10000, 2), bell (4500, -0.5f, 1.5f) } },
                { "subtle-high-end", "Subtle High End", "High end", "A gentle top lift with mud cleared low down.",
                  { lc (30, 24), bell (500, -1.2f, 2.5f), hs (5000, 0.8f) } },
                { "subtle-midrange", "Subtle Midrange", "Midrange", "A light mid lift; the 2.5 kHz band only dips when it gets loud.",
                  { bell (800, 0.8f, 0.7f), dyn (2500, -2, 2) } },
                { "vintage-midrange", "Vintage Midrange", "Character", "Warm, forward mids with an upper edge softened and the top rolled off.",
                  { bell (100, 1, 1), bell (1000, 1.5f, 0.6f), bell (4000, -1.5f, 1.2f), hc (16000, 12) } },
                { "warm-low-and-high-end", "Warm Low and High End", "Character", "A gentle smile: warm lows, a little air, low mids eased.",
                  { ls (90, 1.8f), bell (300, -0.8f, 1), hs (9000, 1.5f) } },
                { "enhance-focus", "Enhance Focus", "Mid and side", "Centre only: body and presence for the middle, sides left alone.",
                  { mid (bell (200, 1, 1.5f)), mid (bell (500, -1.8f, 1.5f)), mid (bell (2500, 0.8f, 0.6f)) } },
                { "rich-midrange", "Rich Midrange", "Mid and side", "A fuller, clearer centre with presence that opens the sides a little.",
                  { mid (bell (120, 1.5f, 1.2f)), mid (bell (600, -2, 1.2f)), mid (bell (3000, 1.2f, 0.7f)), side (hs (4000, 1)) } },
                { "richness-and-depth", "Richness and Depth", "Mid and side", "Deep centre lows and wide, airy sides for depth.",
                  { mid (ls (80, 1.5f)), mid (bell (3000, -1, 1)), side (hs (10000, 1.5f)) } },
                { "tight-bass", "Tight Bass", "Mid and side", "Mono-style lows: side below 120 Hz removed, centre bass firmed up.",
                  { mid (bell (55, 1, 1)), mid (bell (140, -0.8f, 1.2f)), side (lc (120, 24)) } },
                { "kick-thump", "Kick Thump", "Hits and tails", "Hits only: more low thump on each attack, the tail untouched.",
                  { hits (bell (60, 5, 1.4f)) } },
                { "sustained-highs", "Sustained Highs", "Hits and tails", "Opens the top of sustained notes; attacks stay as they are.",
                  { tails (hs (3000, 3)) } },
                { "transient-smile", "Transient Smile", "Hits and tails", "More punch and click on hits only, sustain left smooth.",
                  { hits (ls (80, 2)), hits (hs (6000, 2)) } },
                // Tracks: a starting point per instrument. Cleanup goes before the compressor, Tone after it, Complete does both.
                { "track-acoustic-guitar-band-strum-cleanup", "Acoustic Guitar - Band Strum - Cleanup", "Tracks", "Before compression. Above bass and drums. Check pick noise and any downstream air boost.",
                  { lc (130, 12), bell (320, -2.25f, 0.95f) } },
                { "track-acoustic-guitar-band-strum-complete", "Acoustic Guitar - Band Strum - Complete", "Tracks", "Single EQ. Above bass and drums. Check pick noise and any downstream air boost.",
                  { lc (130, 12), bell (320, -2.25f, 0.95f), hs (8500, 1.5f) } },
                { "track-acoustic-guitar-band-strum-tone", "Acoustic Guitar - Band Strum - Tone", "Tracks", "After compression. Above bass and drums. Check pick noise and any downstream air boost.",
                  { hs (8500, 1.5f) } },
                { "track-acoustic-guitar-solo-detail-cleanup", "Acoustic Guitar - Solo Detail - Cleanup", "Tracks", "Before compression. For exposed fingerpicking. Check low E and string squeaks.",
                  { lc (75, 12), bell (290, -1.75f, 1) } },
                { "track-acoustic-guitar-solo-detail-complete", "Acoustic Guitar - Solo Detail - Complete", "Tracks", "Single EQ. For exposed fingerpicking. Check low E and string squeaks.",
                  { lc (75, 12), bell (290, -1.75f, 1), bell (3700, 1.25f, 1), hs (9500, 0.75f) } },
                { "track-acoustic-guitar-solo-detail-tone", "Acoustic Guitar - Solo Detail - Tone", "Tracks", "After compression. For exposed fingerpicking. Check low E and string squeaks.",
                  { bell (3700, 1.25f, 1), hs (9500, 0.75f) } },
                { "track-acoustic-guitar-under-vocal-cleanup", "Acoustic Guitar - Under Vocal - Cleanup", "Tracks", "Before compression. Pair with Vocal - Lead Warm. Keep the words clear without losing the strum.",
                  { lc (90, 12), bell (280, -2, 1) } },
                { "track-acoustic-guitar-under-vocal-complete", "Acoustic Guitar - Under Vocal - Complete", "Tracks", "Single EQ. Pair with Vocal - Lead Warm. Keep the words clear without losing the strum.",
                  { lc (90, 12), bell (280, -2, 1), bell (3200, -2, 0.95f), hs (8000, 1) } },
                { "track-acoustic-guitar-under-vocal-tone", "Acoustic Guitar - Under Vocal - Tone", "Tracks", "After compression. Pair with Vocal - Lead Warm. Keep the words clear without losing the strum.",
                  { bell (3200, -2, 0.95f), hs (8000, 1) } },
                { "track-bass-low-foundation-cleanup", "Bass - Low Foundation - Cleanup", "Tracks", "Before compression. Pair with Kick Drum - Tight Punch. Check sustained notes for boom.",
                  { lc (25, 12), bell (105, -1.25f, 1.6f) } },
                { "track-bass-low-foundation-complete", "Bass - Low Foundation - Complete", "Tracks", "Single EQ. Pair with Kick Drum - Tight Punch. Check sustained notes for boom.",
                  { lc (25, 12), bell (65, 2, 1.35f), bell (105, -1.25f, 1.6f), bell (950, 1.5f, 0.95f) } },
                { "track-bass-low-foundation-tone", "Bass - Low Foundation - Tone", "Tracks", "After compression. Pair with Kick Drum - Tight Punch. Check sustained notes for boom.",
                  { bell (65, 2, 1.35f), bell (950, 1.5f, 0.95f) } },
                { "track-bass-note-definition-cleanup", "Bass - Note Definition - Cleanup", "Tracks", "Before compression. Pair with Kick Drum - Deep Thump. Check the low notes and small-speaker detail.",
                  { lc (28, 12), bell (60, -1.5f, 1.6f) } },
                { "track-bass-note-definition-complete", "Bass - Note Definition - Complete", "Tracks", "Single EQ. Pair with Kick Drum - Deep Thump. Check the low notes and small-speaker detail.",
                  { lc (28, 12), bell (60, -1.5f, 1.6f), bell (100, 2, 1.4f), bell (1300, 1.75f, 0.9f) } },
                { "track-bass-note-definition-tone", "Bass - Note Definition - Tone", "Tracks", "After compression. Pair with Kick Drum - Deep Thump. Check the low notes and small-speaker detail.",
                  { bell (100, 2, 1.4f), bell (1300, 1.75f, 0.9f) } },
                { "track-electric-guitar-lead-bite-cleanup", "Electric Guitar - Lead Bite - Cleanup", "Tracks", "Before compression. For featured lines. Reduce bite if the amp already sounds bright.",
                  { lc (80, 12), bell (410, -1.5f, 1.1f) } },
                { "track-electric-guitar-lead-bite-complete", "Electric Guitar - Lead Bite - Complete", "Tracks", "Single EQ. For featured lines. Reduce bite if the amp already sounds bright.",
                  { lc (80, 12), bell (410, -1.5f, 1.1f), bell (3900, 1.75f, 1) } },
                { "track-electric-guitar-lead-bite-tone", "Electric Guitar - Lead Bite - Tone", "Tracks", "After compression. For featured lines. Reduce bite if the amp already sounds bright.",
                  { bell (3900, 1.75f, 1) } },
                { "track-electric-guitar-under-vocal-cleanup", "Electric Guitar - Under Vocal - Cleanup", "Tracks", "Before compression. Leave room for Lead Warm. Ease the dip during instrumental passages.",
                  { lc (100, 12), bell (310, -1.5f, 1) } },
                { "track-electric-guitar-under-vocal-complete", "Electric Guitar - Under Vocal - Complete", "Tracks", "Single EQ. Leave room for Lead Warm. Ease the dip during instrumental passages.",
                  { lc (100, 12), bell (310, -1.5f, 1), bell (3200, -2, 0.9f) } },
                { "track-electric-guitar-under-vocal-tone", "Electric Guitar - Under Vocal - Tone", "Tracks", "After compression. Leave room for Lead Warm. Ease the dip during instrumental passages.",
                  { bell (3200, -2, 0.9f) } },
                { "track-keys-organ-clarity-cleanup", "Keys - Organ Clarity - Cleanup", "Tracks", "Before compression. With a separate bassist. Ease the boost if key clicks distract.",
                  { lc (90, 12), bell (275, -2, 1) } },
                { "track-keys-organ-clarity-complete", "Keys - Organ Clarity - Complete", "Tracks", "Single EQ. With a separate bassist. Ease the boost if key clicks distract.",
                  { lc (90, 12), bell (275, -2, 1), bell (4800, 1, 1) } },
                { "track-keys-organ-clarity-tone", "Keys - Organ Clarity - Tone", "Tracks", "After compression. With a separate bassist. Ease the boost if key clicks distract.",
                  { bell (4800, 1, 1) } },
                { "track-keys-rhodes-tine-cleanup", "Keys - Rhodes Tine - Cleanup", "Tracks", "Before compression. Keep the bell tone audible. Check the longest pedal holds.",
                  { lc (70, 12), bell (260, -1.5f, 1) } },
                { "track-keys-rhodes-tine-complete", "Keys - Rhodes Tine - Complete", "Tracks", "Single EQ. Keep the bell tone audible. Check the longest pedal holds.",
                  { lc (70, 12), bell (260, -1.5f, 1), bell (4400, 1.25f, 1) } },
                { "track-keys-rhodes-tine-tone", "Keys - Rhodes Tine - Tone", "Tracks", "After compression. Keep the bell tone audible. Check the longest pedal holds.",
                  { bell (4400, 1.25f, 1) } },
                { "track-kick-drum-deep-thump-cleanup", "Kick Drum - Deep Thump - Cleanup", "Tracks", "Before compression. Pair with Bass - Note Definition. Tune the low bell to the drum.",
                  { lc (30, 12), bell (290, -2, 1.5f) } },
                { "track-kick-drum-deep-thump-complete", "Kick Drum - Deep Thump - Complete", "Tracks", "Single EQ. Pair with Bass - Note Definition. Tune the low bell to the drum.",
                  { lc (30, 12), bell (60, 2.5f, 1.35f), bell (290, -2, 1.5f), bell (4900, 1.5f, 1) } },
                { "track-kick-drum-deep-thump-tone", "Kick Drum - Deep Thump - Tone", "Tracks", "After compression. Pair with Bass - Note Definition. Tune the low bell to the drum.",
                  { bell (60, 2.5f, 1.35f), bell (4900, 1.5f, 1) } },
                { "track-kick-drum-tight-punch-cleanup", "Kick Drum - Tight Punch - Cleanup", "Tracks", "Before compression. Pair with Bass - Low Foundation. Check the attack against the snare.",
                  { lc (32, 12), bell (65, -1, 1.6f), bell (380, -2, 1.7f) } },
                { "track-kick-drum-tight-punch-complete", "Kick Drum - Tight Punch - Complete", "Tracks", "Single EQ. Pair with Bass - Low Foundation. Check the attack against the snare.",
                  { lc (32, 12), bell (65, -1, 1.6f), bell (380, -2, 1.7f), bell (105, 2, 1.35f), bell (3500, 1.5f, 1) } },
                { "track-kick-drum-tight-punch-tone", "Kick Drum - Tight Punch - Tone", "Tracks", "After compression. Pair with Bass - Low Foundation. Check the attack against the snare.",
                  { bell (105, 2, 1.35f), bell (3500, 1.5f, 1) } },
                { "track-piano-band-rhythm-cleanup", "Piano - Band Rhythm - Cleanup", "Tracks", "Before compression. For rhythmic chords with bass. Switch to Under Vocal if lyrics get buried.",
                  { lc (115, 12), bell (300, -2, 0.9f) } },
                { "track-piano-band-rhythm-complete", "Piano - Band Rhythm - Complete", "Tracks", "Single EQ. For rhythmic chords with bass. Switch to Under Vocal if lyrics get buried.",
                  { lc (115, 12), bell (300, -2, 0.9f), bell (4300, 1.5f, 0.95f) } },
                { "track-piano-band-rhythm-tone", "Piano - Band Rhythm - Tone", "Tracks", "After compression. For rhythmic chords with bass. Switch to Under Vocal if lyrics get buried.",
                  { bell (4300, 1.5f, 0.95f) } },
                { "track-piano-solo-natural-cleanup", "Piano - Solo Natural - Cleanup", "Tracks", "Before compression. Keep the lowest notes. Skip Cleanup if the piano already sounds lean.",
                  { bell (310, -0.75f, 0.9f) } },
                { "track-piano-solo-natural-complete", "Piano - Solo Natural - Complete", "Tracks", "Single EQ. Keep the lowest notes. Skip Cleanup if the piano already sounds lean.",
                  { bell (310, -0.75f, 0.9f), bell (7000, 1.25f, 0.85f) } },
                { "track-piano-solo-natural-tone", "Piano - Solo Natural - Tone", "Tracks", "After compression. Keep the lowest notes. Skip Cleanup if the piano already sounds lean.",
                  { bell (7000, 1.25f, 0.85f) } },
                { "track-piano-under-vocal-cleanup", "Piano - Under Vocal - Cleanup", "Tracks", "Before compression. Pair with Vocal - Lead Warm. Listen for left-hand weight during held chords.",
                  { lc (70, 12), bell (250, -1.5f, 1) } },
                { "track-piano-under-vocal-complete", "Piano - Under Vocal - Complete", "Tracks", "Single EQ. Pair with Vocal - Lead Warm. Listen for left-hand weight during held chords.",
                  { lc (70, 12), bell (250, -1.5f, 1), bell (3200, -2.25f, 0.95f), bell (7000, 1, 1) } },
                { "track-piano-under-vocal-tone", "Piano - Under Vocal - Tone", "Tracks", "After compression. Pair with Vocal - Lead Warm. Listen for left-hand weight during held chords.",
                  { bell (3200, -2.25f, 0.95f), bell (7000, 1, 1) } },
                { "track-snare-bright-crack-cleanup", "Snare - Bright Crack - Cleanup", "Tracks", "Before compression. For dense guitars. Check cymbal bleed with the overheads up.",
                  { lc (95, 12), bell (360, -1.5f, 1.2f) } },
                { "track-snare-bright-crack-complete", "Snare - Bright Crack - Complete", "Tracks", "Single EQ. For dense guitars. Check cymbal bleed with the overheads up.",
                  { lc (95, 12), bell (360, -1.5f, 1.2f), bell (4600, 2, 1), hs (8000, 1) } },
                { "track-snare-bright-crack-tone", "Snare - Bright Crack - Tone", "Tracks", "After compression. For dense guitars. Check cymbal bleed with the overheads up.",
                  { bell (4600, 2, 1), hs (8000, 1) } },
                { "track-snare-full-body-cleanup", "Snare - Full Body - Cleanup", "Tracks", "Before compression. For a thin snare. Move the 195 Hz bell to the tuning of the drum.",
                  { lc (80, 12), bell (460, -1.5f, 1.8f) } },
                { "track-snare-full-body-complete", "Snare - Full Body - Complete", "Tracks", "Single EQ. For a thin snare. Move the 195 Hz bell to the tuning of the drum.",
                  { lc (80, 12), bell (195, 2, 1.3f), bell (460, -1.5f, 1.8f), bell (4200, 1.25f, 1) } },
                { "track-snare-full-body-tone", "Snare - Full Body - Tone", "Tracks", "After compression. For a thin snare. Move the 195 Hz bell to the tuning of the drum.",
                  { bell (195, 2, 1.3f), bell (4200, 1.25f, 1) } },
                { "track-vocal-backing-stack-cleanup", "Vocal - Backing Stack - Cleanup", "Tracks", "Before compression. Keep harmonies behind Lead Warm. Lower the cutoff on low parts.",
                  { lc (150, 12), bell (360, -1, 1.1f) } },
                { "track-vocal-backing-stack-complete", "Vocal - Backing Stack - Complete", "Tracks", "Single EQ. Keep harmonies behind Lead Warm. Lower the cutoff on low parts.",
                  { lc (150, 12), bell (360, -1, 1.1f), bell (3200, -1.75f, 0.9f), hs (10000, 0.75f) } },
                { "track-vocal-backing-stack-tone", "Vocal - Backing Stack - Tone", "Tracks", "After compression. Keep harmonies behind Lead Warm. Lower the cutoff on low parts.",
                  { bell (3200, -1.75f, 0.9f), hs (10000, 0.75f) } },
                { "track-vocal-lead-clear-cleanup", "Vocal - Lead Clear - Cleanup", "Tracks", "Before compression. For a higher lead. Lower the filter if quiet notes lose weight. Check S sounds.",
                  { lc (100, 12), bell (420, -2, 1.1f) } },
                { "track-vocal-lead-clear-complete", "Vocal - Lead Clear - Complete", "Tracks", "Single EQ. For a higher lead. Lower the filter if quiet notes lose weight. Check S sounds.",
                  { lc (100, 12), bell (420, -2, 1.1f), bell (4600, 1.5f, 1), hs (11000, 1) } },
                { "track-vocal-lead-clear-tone", "Vocal - Lead Clear - Tone", "Tracks", "After compression. For a higher lead. Lower the filter if quiet notes lose weight. Check S sounds.",
                  { bell (4600, 1.5f, 1), hs (11000, 1) } },
                { "track-vocal-lead-warm-cleanup", "Vocal - Lead Warm - Cleanup", "Tracks", "Before compression. Pair with Piano or Acoustic Guitar - Under Vocal. Ease air if breaths jump forward.",
                  { lc (80, 12), bell (350, -1.5f, 1.1f) } },
                { "track-vocal-lead-warm-complete", "Vocal - Lead Warm - Complete", "Tracks", "Single EQ. Pair with Piano or Acoustic Guitar - Under Vocal. Ease air if breaths jump forward.",
                  { lc (80, 12), bell (350, -1.5f, 1.1f), bell (3200, 1.25f, 0.9f), hs (12000, 1.5f) } },
                { "track-vocal-lead-warm-tone", "Vocal - Lead Warm - Tone", "Tracks", "After compression. Pair with Piano or Acoustic Guitar - Under Vocal. Ease air if breaths jump forward.",
                  { bell (3200, 1.25f, 0.9f), hs (12000, 1.5f) } },
                // Genres: One part in one style of song.
                { "genre-acoustic-guitar", "Acoustic - Guitar", "Genres", "Single EQ. Leave space for the acoustic vocal. Check finger noise.",
                  { lc (82, 12), bell (260, -1.5f, 1.15f), bell (2850, -1.75f, 1), hs (8200, 1) } },
                { "genre-acoustic-harmony", "Acoustic - Harmony", "Genres", "Single EQ. Keep harmony words behind the lead. Lower the filter for a low duet.",
                  { lc (130, 12), bell (2850, -1.25f, 1), hs (9500, 0.5f) } },
                { "genre-acoustic-vocal", "Acoustic - Vocal", "Genres", "Single EQ. For a close singer over fingerpicking. Check breaths in the gaps.",
                  { lc (78, 12), bell (300, -1.25f, 1), bell (2850, 1.5f, 0.95f), hs (12000, 0.75f) } },
                { "genre-cinematic-piano", "Cinematic - Piano", "Genres", "Single EQ. Keep the piano in front of the strings. Check the deepest notes.",
                  { lc (35, 12), bell (280, -0.75f, 1), bell (2350, 1, 1), bell (7400, 1, 0.9f) } },
                { "genre-cinematic-strings", "Cinematic - Strings", "Genres", "Single EQ. For ensemble support. Lower the cutoff if cellos carry the bass.",
                  { lc (68, 12), bell (350, -1, 1), bell (2350, -1.5f, 0.9f), hs (10500, 0.75f) } },
                { "genre-country-acoustic", "Country - Acoustic", "Genres", "Single EQ. Give the singer room. Ease the shelf on bright strings.",
                  { lc (105, 12), bell (290, -1.5f, 1), bell (2600, -1.5f, 1), hs (7600, 1.25f) } },
                { "genre-country-vocal", "Country - Vocal", "Genres", "Single EQ. Keep the lower register full. Check the words against the acoustic.",
                  { lc (75, 12), bell (400, -1, 1.2f), bell (2600, 1.25f, 1), hs (10000, 1) } },
                { "genre-electronic-pop-kick", "Electronic Pop - Kick", "Genres", "Single EQ. Choose a short kick above sustained sub bass. Tune with the synth.",
                  { lc (28, 12), bell (96, 2, 1.4f), bell (300, -1.75f, 1.4f), bell (5200, 1.25f, 1) } },
                { "genre-electronic-pop-synth-bass", "Electronic Pop - Synth Bass", "Genres", "Single EQ. For bass below the kick. Check headroom on the lowest held note.",
                  { lc (22, 12), bell (53, 1.25f, 1.3f), bell (96, -1.5f, 1.6f), bell (840, 1.25f, 1) } },
                { "genre-folk-mandolin", "Folk - Mandolin", "Genres", "Single EQ. Keep the chop above the vocal. Ease the lift if the pick distracts.",
                  { lc (128, 12), bell (540, -1, 1.15f), bell (2200, -1.5f, 1), bell (6400, 0.75f, 1) } },
                { "genre-folk-vocal", "Folk - Vocal", "Genres", "Single EQ. Keep the story clear above a picking pattern. Check lower words.",
                  { lc (72, 12), bell (410, -0.75f, 1.15f), bell (2200, 1, 0.95f), hs (10200, 0.5f) } },
                { "genre-modern-pop-bass", "Modern Pop - Bass", "Genres", "Single EQ. Keep the bass audible above the kick. Check the hook on small speakers.",
                  { lc (26, 12), bell (58, -1.5f, 1.6f), bell (98, 1.75f, 1.35f), bell (1250, 1.5f, 0.95f) } },
                { "genre-modern-pop-kick", "Modern Pop - Kick", "Genres", "Single EQ. Give the kick the lower octave. Tune the 58 Hz bell with the bass.",
                  { lc (28, 12), bell (58, 2, 1.35f), bell (340, -2, 1.5f), bell (4700, 1.5f, 1) } },
                { "genre-modern-pop-vocal", "Modern Pop - Vocal", "Genres", "Single EQ. Check consonants with bright hats and stacked vocals.",
                  { lc (90, 12), bell (320, -1.5f, 1.1f), bell (4100, 1.5f, 0.95f), hs (10500, 1.5f) } },
                { "genre-piano-ballad-piano", "Piano Ballad - Piano", "Genres", "Single EQ. Keep the left hand audible. Ease the presence dip for solo passages.",
                  { lc (45, 12), bell (260, -0.75f, 1), bell (3100, -1.75f, 0.95f), bell (7200, 0.75f, 1) } },
                { "genre-piano-ballad-strings", "Piano Ballad - Strings", "Genres", "Single EQ. Bring the strings up behind the lyric. Check the lowest cello line.",
                  { lc (105, 12), bell (470, -0.75f, 1), bell (3200, -1.25f, 0.85f) } },
                { "genre-piano-ballad-vocal", "Piano Ballad - Vocal", "Genres", "Single EQ. Keep low phrases close. Pair with the piano dip at 3.1 kHz.",
                  { lc (75, 12), bell (330, -1, 1.1f), bell (3100, 1.25f, 0.95f), hs (11500, 1) } },
                { "genre-pop-ballad-pad", "Pop Ballad - Pad", "Genres", "Single EQ. Open a gap for the lyric. Raise the pad slowly under the piano.",
                  { lc (145, 12), bell (550, -0.75f, 0.95f), bell (3400, -1.5f, 0.8f) } },
                { "genre-pop-ballad-piano", "Pop Ballad - Piano", "Genres", "Single EQ. Support the lead above a bass line. Check sustained chords.",
                  { lc (92, 12), bell (330, -1, 1), bell (3500, -2, 1), bell (6900, 1, 1) } },
                { "genre-pop-ballad-vocal", "Pop Ballad - Vocal", "Genres", "Single EQ. Lift the chorus words. Check the combined air lift after saturation.",
                  { lc (85, 12), bell (390, -1.25f, 1.15f), bell (3500, 1.5f, 1), hs (11500, 1.25f) } },
                { "genre-pop-rock-guitar", "Pop Rock - Guitar", "Genres", "Single EQ. For rhythm doubles. Check in mono before deepening the dip.",
                  { lc (105, 12), bell (380, -1.5f, 1), bell (2950, -2, 0.95f), bell (5600, 0.75f, 1) } },
                { "genre-pop-rock-snare", "Pop Rock - Snare", "Genres", "Single EQ. Keep crack above the lyric. Check the full kit for cymbal spill.",
                  { lc (85, 12), bell (205, 1.5f, 1.3f), bell (510, -1.5f, 1.6f), bell (4800, 1.75f, 1) } },
                { "genre-pop-rock-vocal", "Pop Rock - Vocal", "Genres", "Single EQ. Check the lyric when both guitars enter.",
                  { lc (85, 12), bell (370, -1, 1.2f), bell (2950, 1.75f, 0.95f), hs (11000, 1) } },
                { "genre-rock-bass", "Rock - Bass", "Genres", "Single EQ. Keep bass lines readable under guitars. Match the kick frequency.",
                  { lc (30, 12), bell (68, -1.5f, 1.55f), bell (110, 1.5f, 1.25f), bell (1050, 2, 1) } },
                { "genre-rock-guitar", "Rock - Guitar", "Genres", "Single EQ. Keep rhythm definition below the beater. Check cabinet bite.",
                  { lc (95, 12), bell (325, -1.5f, 1), bell (1450, 1, 1), bell (3850, -1.25f, 1.5f) } },
                { "genre-rock-kick", "Rock - Kick", "Genres", "Single EQ. Follow the kick under distorted guitars. Check beater fatigue.",
                  { lc (30, 12), bell (68, 2, 1.25f), bell (410, -2, 1.7f), bell (3750, 2, 1) } },
                { "genre-soul-rnb-rhodes", "Soul RnB - Rhodes", "Genres", "Single EQ. Keep the tine above the lead. Check chords below middle C.",
                  { lc (68, 12), bell (230, -1, 1.1f), bell (2450, -1.5f, 0.95f), bell (5100, 0.75f, 1) } },
                { "genre-soul-rnb-vocal", "Soul RnB - Vocal", "Genres", "Single EQ. Keep a rounded low register. Check soft breaths between lines.",
                  { lc (70, 12), bell (370, -0.75f, 1), bell (2450, 1, 1), hs (12500, 1.25f) } },
                { "genre-unplugged-guitar", "Unplugged - Guitar", "Genres", "Single EQ. Leave room for the live voice. Listen for room bleed in mono.",
                  { lc (78, 12), bell (240, -1, 1.1f), bell (3300, -1, 0.95f) } },
                { "genre-unplugged-vocal", "Unplugged - Vocal", "Genres", "Single EQ. Natural live lead. Lower the cutoff for a deep voice.",
                  { lc (68, 12), bell (315, -0.75f, 1.1f), bell (3300, 0.75f, 1) } },
                // Dynamic: One band that moves only when the sound gets loud; the threshold is a starting point.
                { "dynamic-acoustic-guitar-body-boom", "Acoustic Guitar - Body Boom", "Dynamic", "Dedicated EQ. Set threshold by ear. Play the fullest open chord. Stop before the bass strings sound hollow.",
                  { dyn (235, -3, 1.6f, -30, 16, 185) } },
                { "dynamic-acoustic-guitar-pick-edge", "Acoustic Guitar - Pick Edge", "Dynamic", "Dedicated EQ. Set threshold by ear. Catch hard downstrokes. Let light picking pass unchanged.",
                  { dyn (3400, -2.5f, 1.5f, -36, 2, 80) } },
                { "dynamic-backing-vocal-stack-buildup", "Backing Vocal - Stack Buildup", "Dynamic", "Dedicated EQ. Set threshold by ear. Use on the harmony bus. Check the part when only one voice sings.",
                  { dyn (340, -2, 1, -30, 22, 180) } },
                { "dynamic-bass-fret-clack", "Bass - Fret Clack", "Dynamic", "Dedicated EQ. Set threshold by ear. Check slides and accents. Preserve enough attack for small speakers.",
                  { dyn (2650, -2.5f, 1.8f, -36, 2, 75) } },
                { "dynamic-bass-uneven-notes", "Bass - Uneven Notes", "Dynamic", "Dedicated EQ. Set threshold by ear. Find the loudest note and tune the detector to it. Compare adjacent notes.",
                  { dyn (115, -3.5f, 2.3f, -25, 22, 155) } },
                { "dynamic-electric-guitar-amp-fizz", "Electric Guitar - Amp Fizz", "Dynamic", "Dedicated EQ. Set threshold by ear. Place after the amp. Tune against the brightest sustained chord.",
                  { dyn (3950, -2.5f, 2.4f, -33, 5, 105) } },
                { "dynamic-kick-low-bloom", "Kick - Low Bloom", "Dynamic", "Dedicated EQ. Set threshold by ear. Keep the initial impact. Shorten release if the next hit loses weight.",
                  { dyn (78, -3, 1.8f, -24, 24, 115) } },
                { "dynamic-organ-mid-grind", "Organ - Mid Grind", "Dynamic", "Dedicated EQ. Set threshold by ear. Listen on full drawbar chords. Keep the quieter verse clear.",
                  { dyn (1850, -2, 1.4f, -31, 15, 165) } },
                { "dynamic-piano-hammer-edge", "Piano - Hammer Edge", "Dynamic", "Dedicated EQ. Set threshold by ear. Check loud octaves. Raise threshold until soft notes stay open.",
                  { dyn (4450, -2, 1.6f, -36, 3, 100) } },
                { "dynamic-piano-pedal-buildup", "Piano - Pedal Buildup", "Dynamic", "Dedicated EQ. Set threshold by ear. Compare pedal down with short chords. Keep the first strike full.",
                  { dyn (290, -3, 1.15f, -29, 45, 265) } },
                { "dynamic-rhodes-bark", "Rhodes - Bark", "Dynamic", "Dedicated EQ. Set threshold by ear. Control hard accents while keeping the bell of softer notes.",
                  { dyn (1120, -2.5f, 1.8f, -32, 8, 140) } },
                { "dynamic-snare-ring", "Snare - Ring", "Dynamic", "Dedicated EQ. Set threshold by ear. Find the ringing pitch in the decay and move the band there.",
                  { dyn (970, -4, 5, -34, 7, 145) } },
                { "dynamic-vocal-belt-edge", "Vocal - Belt Edge", "Dynamic", "Dedicated EQ. Set threshold by ear. Loop the loudest lyric. Back off when consonants lose clarity.",
                  { dyn (3600, -3, 2, -35, 4, 95) } },
                { "dynamic-vocal-close-mic", "Vocal - Close Mic", "Dynamic", "Dedicated EQ. Set threshold by ear. Check close vowels. Raise threshold if soft lines lose chest weight.",
                  { dyn (180, -3, 1.3f, -29, 18, 170) } },
                { "dynamic-vocal-sibilance", "Vocal - Sibilance", "Dynamic", "Dedicated EQ. Set threshold by ear. Tune to S sounds. Check existing de-essers before adding more reduction.",
                  { dyn (7200, -3, 2.5f, -39, 1, 65) } },
                // Quick fixes: One problem, one small move.
                { "fix-bring-forward", "Bring Forward", "Quick fixes", "Dedicated EQ. For a buried part. Check the competing track level first.",
                  { bell (2550, 1.25f, 0.95f) } },
                { "fix-clear-low-mid-mud", "Clear Low Mid Mud", "Quick fixes", "Dedicated EQ. Try on the busiest backing part first. Leave body on the lead.",
                  { bell (305, -1.75f, 0.9f) } },
                { "fix-ease-nasal-tone", "Ease Nasal Tone", "Quick fixes", "Dedicated EQ. Tune to the vowel or instrument. Preserve diction.",
                  { bell (1050, -1.5f, 1.8f) } },
                { "fix-gentle-air", "Gentle Air", "Quick fixes", "Dedicated EQ. Check hiss and breaths. Avoid stacking with an air processor.",
                  { hs (12500, 1.25f) } },
                { "fix-narrow-ring", "Narrow Ring", "Quick fixes", "Dedicated EQ. Move the notch to a confirmed persistent ring. Skip if no ring is audible.",
                  { bell (930, -2.5f, 6) } },
                { "fix-pull-back-fizz", "Pull Back Fizz", "Quick fixes", "Dedicated EQ. Check distorted guitar in context. Preserve pick detail.",
                  { bell (5900, -1.5f, 1.7f) } },
                { "fix-reduce-bass-boom", "Reduce Bass Boom", "Quick fixes", "Dedicated EQ. Move to the loud note. Try Dynamic if only one note blooms.",
                  { bell (145, -2, 1.5f) } },
                { "fix-restore-body", "Restore Body", "Quick fixes", "Dedicated EQ. Check any existing high-pass first. Stop if bass notes blur.",
                  { bell (195, 1.25f, 1) } },
                { "fix-reveal-detail", "Reveal Detail", "Quick fixes", "Dedicated EQ. Listen for new string or mouth noise before committing.",
                  { bell (6300, 1, 0.95f) } },
                { "fix-room-for-bass", "Room for Bass", "Quick fixes", "Dedicated EQ. Use on kick when bass owns this range. Keep enough punch.",
                  { bell (105, -1.5f, 1.4f) } },
                { "fix-room-for-kick", "Room for Kick", "Quick fixes", "Dedicated EQ. Use on bass. Move the dip to the actual kick fundamental.",
                  { bell (65, -1.75f, 1.55f) } },
                { "fix-room-for-lead", "Room for Lead", "Quick fixes", "Dedicated EQ. Use on one accompaniment at a time with the singer playing.",
                  { bell (3150, -1.75f, 0.85f) } },
                { "fix-soften-boxiness", "Soften Boxiness", "Quick fixes", "Dedicated EQ. Sweep around the hollow sound. Stop before the source thins.",
                  { bell (470, -1.75f, 1.3f) } },
                { "fix-soften-bright-top", "Soften Bright Top", "Quick fixes", "Dedicated EQ. Use on a consistently bright track. Check cymbal tails.",
                  { hs (9200, -1.5f) } },
                { "fix-tame-upper-mid-edge", "Tame Upper Mid Edge", "Quick fixes", "Dedicated EQ. Try on a consistently sharp source. Check quiet phrases.",
                  { bell (3650, -1.5f, 1.45f) } },
                // Danyel OZ: The owner's own set.
                { "danyel-oz-acoustic-chorus-strum", "Acoustic - Chorus Strum", "Danyel OZ", "Single EQ. Add motion under Open Chorus. Check pick attack with the snare.",
                  { lc (112, 12), bell (310, -1.5f, 1), bell (3250, -1.5f, 1), hs (7900, 1) } },
                { "danyel-oz-acoustic-fingerpicked", "Acoustic - Fingerpicked", "Danyel OZ", "Single EQ. Alternate with Bare Room behind Quiet Verse. Keep finger detail.",
                  { lc (76, 12), bell (245, -1.25f, 1), bell (2650, -1.25f, 1.1f), hs (8700, 0.75f) } },
                { "danyel-oz-bass-warm-pulse", "Bass - Warm Pulse", "Danyel OZ", "Single EQ. Pair with Soft Heartbeat. Keep low notes even under the piano.",
                  { lc (27, 12), bell (63, -1.25f, 1.55f), bell (104, 1.5f, 1.35f), bell (910, 1.25f, 1) } },
                { "danyel-oz-electric-answer-lines", "Electric - Answer Lines", "Danyel OZ", "Single EQ. For fills between phrases. Check the transition back to the singer.",
                  { lc (88, 12), bell (420, -1, 1.2f), bell (1850, 1, 1), bell (3200, -0.75f, 1) } },
                { "danyel-oz-harmony-soft-answer", "Harmony - Soft Answer", "Danyel OZ", "Single EQ. For answering phrases behind Quiet Verse. Keep the words distinct.",
                  { lc (125, 12), bell (2750, -1.5f, 0.95f), hs (10500, 0.5f) } },
                { "danyel-oz-kick-soft-heartbeat", "Kick - Soft Heartbeat", "Danyel OZ", "Single EQ. Keep the pulse under Warm Pulse without a sharp beater.",
                  { lc (28, 12), bell (63, 1.75f, 1.3f), bell (355, -1.5f, 1.4f), bell (3050, 0.5f, 1) } },
                { "danyel-oz-piano-bare-room", "Piano - Bare Room", "Danyel OZ", "Single EQ. Pair with Quiet Verse. Preserve the last low note under the lyric.",
                  { lc (32, 12), bell (235, -0.5f, 1), bell (2650, -1.25f, 1), bell (6700, 0.75f, 1) } },
                { "danyel-oz-piano-wide-chords", "Piano - Wide Chords", "Danyel OZ", "Single EQ. Support Open Chorus. Check the last sustained chord in mono.",
                  { lc (88, 12), bell (290, -1.25f, 1), bell (3250, -1.75f, 0.95f), bell (6800, 1, 0.95f) } },
                { "danyel-oz-snare-brushed-lift", "Snare - Brushed Lift", "Danyel OZ", "Single EQ. For gentle choruses. Keep brush texture below the vocal air.",
                  { lc (78, 12), bell (185, 1, 1.3f), bell (465, -1, 1.5f), hs (7400, 0.75f) } },
                { "danyel-oz-vocal-low-register", "Vocal - Low Register", "Danyel OZ", "Single EQ. Retain the lowest note. Reduce the dip if the chest tone recedes.",
                  { lc (58, 12), bell (215, -1, 1.25f), bell (1750, 0.75f, 1), hs (9500, 0.75f) } },
                { "danyel-oz-vocal-open-chorus", "Vocal - Open Chorus", "Danyel OZ", "Single EQ. Pair with Wide Chords. Listen for edge on the highest vowel.",
                  { lc (82, 12), bell (365, -1, 1), bell (3250, 1.25f, 0.95f), hs (11200, 1) } },
                { "danyel-oz-vocal-quiet-verse", "Vocal - Quiet Verse", "Danyel OZ", "Single EQ. Keep the storyteller close. Compare soft words with bypass.",
                  { lc (68, 12), bell (295, -0.75f, 1.2f), bell (2650, 0.75f, 1), hs (12000, 0.75f) } },
                // Percussion chains (ADR-0231).
                { "snap-body", "Snap Body", "Instrument", "Body for thin finger snaps, with the piercing range eased. Made for the Snap chain.",
                  { lc (300, 12), bell (1250, 2, 1.2f), bell (4200, -2.5f, 2.5f), hs (11000, 1) } },
            };
        }
    }

    const std::vector<Preset>& presets()
    {
        static const auto list = makePresets();
        return list;
    }

    const Preset* findPreset (std::string_view id)
    {
        for (const auto& p : presets())
            if (p.id == id)
                return &p;
        return nullptr;
    }

    const std::vector<std::string>& presetGroups()
    {
        static const std::vector<std::string> groups { "Low end", "Midrange", "High end", "Character", "Instrument", "Mid and side", "Hits and tails",
                                                       "Tracks", "Genres", "Dynamic", "Quick fixes", "Danyel OZ" };
        return groups;
    }

    std::vector<float> valuesFor (const Preset& p, float keepOutputDb)
    {
        const auto& s = specs();
        std::vector<float> v;
        v.reserve (s.size());
        for (const auto& spec : s)
            v.push_back (spec.defaultValue);
        auto set = [&] (int index, float value)
        {
            if (index >= 0 && static_cast<size_t> (index) < v.size())
                v[static_cast<size_t> (index)] = std::clamp (value, s[static_cast<size_t> (index)].min, s[static_cast<size_t> (index)].max);
        };
        set (outputIndex, keepOutputDb);

        std::vector<PresetBand> bells;
        int nextFree = 0;
        for (const auto& b : p.bands)
        {
            if (b.needsFreeBand())
            {
                if (nextFree >= freeBandCount || b.kind == K::dynamic)
                    continue;   // a preset with more is a mistake the tests catch
                const auto f = nextFree++;
                const auto shape = b.kind == K::lowCut ? Shape::lowCut : b.kind == K::highCut ? Shape::highCut
                                 : b.kind == K::lowShelf ? Shape::lowShelf : b.kind == K::highShelf ? Shape::highShelf : Shape::bell;
                const bool cut = shape == Shape::lowCut || shape == Shape::highCut;
                set (freeShapeIndex (f), static_cast<float> (shape));
                set (freeFreqIndex (f), b.hz);
                set (freeGainIndex (f), cut ? 0.0f : b.db);
                set (freeQIndex (f), cut || shape == Shape::lowShelf || shape == Shape::highShelf ? 1.0f : b.q);
                set (freeSlopeIndex (f), cut ? (b.q >= 48.0f ? 2.0f : b.q >= 24.0f ? 1.0f : 0.0f) : 0.0f);
                set (freePlaceIndex (f), static_cast<float> (b.place));
                set (freeTimingIndex (f), static_cast<float> (b.timing));
                continue;
            }
            switch (b.kind)
            {
                case K::lowCut:    set (lowCutIndex, b.hz);  if (b.q >= 24.0f) set (steepIndex, 1.0f); break;
                case K::highCut:   set (highCutIndex, b.hz); if (b.q >= 24.0f) set (steepIndex, 1.0f); break;
                case K::lowShelf:  set (freqIndex (0), b.hz); set (gainIndex (0), b.db); break;
                case K::highShelf: set (freqIndex (bandCount - 1), b.hz); set (gainIndex (bandCount - 1), b.db); break;
                case K::dynamic:   set (dynFreqIndex, b.hz); set (dynRangeIndex, b.db); set (dynQIndex, b.q);
                                   set (dynThresholdIndex, b.threshold); set (dynAttackIndex, b.attack); set (dynReleaseIndex, b.release); break;
                case K::bell:      bells.push_back (b); break;
            }
        }
        std::sort (bells.begin(), bells.end(), [] (const PresetBand& a, const PresetBand& b) { return a.hz < b.hz; });
        // Five bells at most (bands 2 to 6). A preset with more is a mistake the tests catch.
        for (size_t i = 0; i < bells.size() && i < static_cast<size_t> (bandCount - 2); ++i)
        {
            const auto band = static_cast<int> (i) + 1;
            set (freqIndex (band), bells[i].hz);
            set (gainIndex (band), bells[i].db);
            set (qIndex (band), bells[i].q);
        }
        return v;
    }
}
