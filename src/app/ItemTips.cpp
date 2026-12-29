#include "ItemTips.h"

#include "ui/Tooltip.h"

#include <ms/model/DrumStyles.h>
#include <ms/model/GeneralMidi.h>
#include <ms/model/MrInstruments.h>

#include <algorithm>
#include <array>

namespace ms::app::itemtips
{
    namespace
    {
        struct Text
        {
            const char* id;
            const char* about;   ///< what it is and what it is good for
            const char* tip;     ///< one way to start with it
        };

        struct Named
        {
            const char* spec;
            const char* title;
            const char* about;
            const char* tip;
        };

        // By dsp::toString (EffectType).
        constexpr Text effects[] {
            { "eq", "A simple EQ with low and high cuts, two shelves and a middle bell. Good for quick fixes on any track.",
              "Cut the lows on everything except kick and bass first. It clears mud faster than any boost." },
            { "studioEq", "The big visual EQ: draw the curve while you watch the sound move. It also has bands that react only when a range gets loud.",
              "Start from a preset for your source, then drag the dots. Small moves of 2 to 3 dB are usually enough." },
            { "mrFabPi", "A detailed EQ with up to 24 bands, for precise mixing and mastering. Any band can react to the level.",
              "Use a narrow cut for a ringing note and a wide, gentle boost for tone." },
            { "mrToneEq", "Broad, smooth bass and treble shelves, like the tone controls on a good hi-fi.",
              "Add 1 to 2 dB of Low gain and High gain on a bus or the master for an easy lift." },
            { "mrToneShaper", "One Tone control tilts the sound from dark to bright, and Body fills it out.",
              "Reach for this when a track feels dull or thin and you do not want to draw a curve." },
            { "mrPoorManTec", "A vintage style EQ known for big, soft lows and silky highs.",
              "Raise LF Boost and LF Atten together on a kick or bass: the low end gets deep but stays tight." },
            { "mrSolidEq", "A four-band console EQ with two curves. Quick to dial in on drums, guitars and vocals.",
              "Set HPF first to remove rumble, then shape with one band at a time." },
            { "filter", "Removes the highs above a point you choose. Great for sweeps, builds and pushing a sound into the background.",
              "Automate Cutoff from low to high over 4 or 8 bars to open up into a chorus." },
            { "compressor", "Evens out loud and quiet moments so a track sits still in the mix. Works on almost anything.",
              "Pick a preset for your source, then move Threshold until you see 3 to 6 dB of reduction." },
            { "fetCompressor", "A fast, punchy compressor with bite. Loved on vocals, drums and bass.",
              "Turn Input up until it grabs, then set the level with Output. Higher Attack and Release numbers are faster." },
            { "optoLeveler", "A slow, smooth leveler that follows the phrase. Natural on vocals, bass and acoustic guitar.",
              "Turn Peak reduction up until only the loud words dip, then bring the level back with Gain." },
            { "mrGlue", "Holds a group of tracks together so they sound like one performance. Made for drum, vocal and mix buses.",
              "Aim for 1 to 3 dB of reduction. If the kick makes everything dip, raise SC HPF." },
            { "mrMuComp", "A tube style compressor with a warm, rounded squeeze for buses, vocals and strings.",
              "Use a slow Time Constant on a bus, and lower Mix to blend some of the original back in." },
            { "mrDiodeCrush", "A compressor with grit and weight. Makes drums, bass and rough vocals feel bigger.",
              "Push it hard, then lower Mix until you keep the punch without the crush." },
            { "mrCompero", "Two compressors in a row, each with its own blend of fast, punchy and smooth circuits.",
              "Let stage 1 catch peaks and stage 2 level gently. Two light stages sound more natural than one heavy one." },
            { "mrOss", "A tube limiting amplifier for rich, thick control on vocals, bass and full mixes.",
              "If low notes make the level swing, raise SC HPF so the bass stops driving it." },
            { "mrBritie", "A whole British style channel in one window: preamp, EQ, compressor and limiter.",
              "Work from left to right: preamp for colour, EQ for tone, then a little compression." },
            { "mrMultiComp", "Compresses lows, mids and highs separately, so one range can be tamed without touching the rest.",
              "Solo a band while you set its Thresh, then turn solo off and listen to the whole mix." },
            { "mrVocalRider", "Rides the vocal level for you, like a hand on the fader, so every word is heard.",
              "Put it before the compressor. The compressor then works less and the voice sounds more natural." },
            { "gate", "Closes when the track gets quiet, to remove noise, bleed and room sound between notes.",
              "Raise Threshold until the noise is gone, then lengthen Release so note endings are not cut off." },
            { "limiter", "Catches the highest peaks so your song can be loud without clipping. Usually the last effect on the master.",
              "Set Ceiling to -1 dB for streaming, then raise Input until just the loudest hits are touched." },
            { "deEsser", "Softens sharp S and T sounds in a vocal.",
              "Turn on Listen to find where the S sits, turn it off, then lower Threshold until it stops hurting." },
            { "mrSoother", "Finds harsh or ringing notes and turns them down only while they stick out. Helps vocals, guitars and cymbals.",
              "Raise Depth until the harshness goes, then back off a little so the sound keeps its life." },
            { "transientShaper", "Makes the start of each hit sharper or softer, and its tail longer or shorter.",
              "On drums, raise Attack for punch and lower Sustain to dry up the room." },
            { "softClipper", "Rounds off short peaks to make a sound louder and fatter without the pumping of a limiter.",
              "Try it on the drum bus before the limiter. A little Drive goes a long way." },
            { "spaceReverb", "Six kinds of space, from a small room to a plate, hall or spring, with ducking to keep words clear.",
              "Put it on a return channel with Mix at 100%, then send several tracks to it so they share one space." },
            { "echoDelay", "Echoes with character: clean, analog, tape or lo-fi, in mono, stereo, ping-pong or doubler mode.",
              "Raise Duck so the echo stays low while you sing and blooms in the gaps." },
            { "reverb", "A full reverb for rooms and halls, with detailed control over size, tone and distance.",
              "Add Pre-delay to a vocal so the words stay in front and the space sits behind them." },
            { "delay", "A simple echo that follows the song's tempo, with optional ping-pong.",
              "Turn Sync on and keep Feedback low for one or two repeats that fill gaps without clutter." },
            { "mrSpectralDelay", "Gives lows, mids and highs their own echo times, for wide and moving textures.",
              "Keep Low Feedback short and let the highs repeat longer, so the mix does not get muddy." },
            { "mrGranular", "Breaks the sound into tiny pieces and turns it into a cloud. Great for pads, intros and transitions.",
              "Turn on Capture Hold on a nice moment, then move Position and Pitch to play with it." },
            { "chorus", "Adds gently moving copies for width and shimmer. Lovely on clean guitar, keys and backing vocals.",
              "Use a slow Rate and keep Mix under half, so it widens without sounding out of tune." },
            { "mrDoubler", "Makes one vocal or guitar sound like two or three takes played together, spread left and right.",
              "Press Mono Check before you finish, to be sure the sound does not get thin on a phone." },
            { "mrFlanger", "A sweeping, jet-like swirl for guitars, drums, synths and transitions.",
              "Turn on Tempo sync with a slow rate, and raise Feedback for a stronger sweep." },
            { "mrTremolo", "Pulses the volume, or moves the sound from left to right, in time with the song.",
              "Try a slow auto-pan with low Depth on keys or shakers to add life around the vocal." },
            { "phaser", "A soft, swirling movement for electric piano, guitar and pads.",
              "Keep Rate slow and raise Feedback a little for that classic 70s wash." },
            { "saturator", "Adds warmth and harmonics so a sound feels fuller and easier to hear on small speakers.",
              "Raise Drive on a bass until you can hear it on a phone, then lower Output to match the level." },
            { "mrTape", "The sound of a tape machine: rounder highs, fuller lows and gentle movement.",
              "Choose the slower tape speed for warmth, the faster one for clarity. Keep Wow & flutter low on vocals." },
            { "mrMachinist", "A tube-driven tape machine with a vintage feel, for warmth on tracks, buses and masters.",
              "Set Drive by ear, then switch it off and on. If it only sounds louder, lower Output and compare again." },
            { "mrBoss", "Brings out the middle of a sound with six flavours of saturation. Helps vocals, guitars and snares cut through.",
              "Try each Type at low Drive first, then use Mix to tuck the effect under the original." },
            { "mrLovendor", "Adds extra low harmonics and colour beside the original, for bass, 808s and thin guitars.",
              "Bring up ND Boost until the bass speaks on small speakers, then trim with Master Volume." },
            { "mrAir", "Opens the top end with two dials, and eases off when the sound is already bright.",
              "Start with Air for sparkle on a vocal. Add Presence only if the words still hide." },
            { "mrClarAir", "Two gentle top-end shelves for shine and clarity, in stereo or on the middle and sides separately.",
              "On a master, brighten the sides a touch more than the middle to feel wider without a harsh vocal." },
            { "mrAmp", "A guitar amp and speaker cabinet, from clean to driven. Also great on bass, keys and drums.",
              "Record your guitar dry and choose the Voicing later. Lower Treble if it sounds fizzy." },
            { "pitchShift", "Moves a sound up or down in pitch without changing its timing.",
              "Blend a copy an octave down (-12 Semitones) under a vocal or riff for extra weight." },
            { "mrAutoPitch", "Tunes a vocal to your song's key, from gentle help to a hard, robotic effect.",
              "Check the key first. Use a slow Retune for a natural voice and a fast one for the effect." },
            { "mrDenoise", "Removes steady noise such as hiss, hum and fans from a recording.",
              "Play a part with only the noise, press Learn Noise, then raise Reduction just enough." },
            { "mrTuner", "Shows the note you are playing and how far it is from being in tune.",
              "Put it first on a guitar or bass channel, and turn on Mute to tune silently." },
            { "mrUtility", "Everyday tools: level trim, stereo width, balance, polarity, mono and left-right swap.",
              "Switch on Mono now and then. If a sound disappears, reduce its Width." } };

        // By Mr Instruments family id, without its "mr.".
        constexpr Text mrInstruments[] {
            { "ivory", "A soft felt piano for quiet verses and late-night ballads.",
              "Raise Felt for a closer, gentler touch, and lower Key noise if you hear too much of the action." },
            { "cedar", "A warm fingerpicked acoustic guitar. A natural bed for singer-songwriter songs.",
              "Play broken chords rather than blocks, and move Position to go from round to bright." },
            { "pocket", "A round electric bass played with the fingers. Sits easily under most songs.",
              "Lock it to the kick pattern. Raise Mute for shorter, tighter notes." },
            { "silk", "A small, close string section for tender chords and countermelodies.",
              "Hold long notes and raise Legato so they melt into each other." },
            { "airwood", "A breathy flute and woodwind voice for gentle melodies and intros.",
              "Leave space between phrases, as a player would breathe. Air sets how much breath you hear." },
            { "crown", "A warm horn section for swells, stabs and big choruses.",
              "Use short stabs to answer the vocal, or raise Swell for slow builds." },
            { "prism", "A bright, glassy synth that changes shape as it plays.",
              "Automate Frame slowly to keep long notes interesting." },
            { "lowline", "A long, deep 808 for trap, R&B and modern pop.",
              "Overlap two notes and raise Glide for slides. Shorten Decay when the bass line is busy." },
            { "live-room", "An acoustic drum kit with brushes and a natural room. Suits ballads, folk and jazz.",
              "Raise Room for a live feel, or lower it to keep the drums close and dry." },
            { "vienna", "A bright concert grand with a hall around it, for big and emotional moments.",
              "Lower Room when a vocal joins, so the words stay clear." },
            { "tines", "A mellow electric piano for soul, R&B and lo-fi.",
              "Add a little Tremolo and Chorus for movement, and play harder to bring out the Bark." },
            { "vowels", "Stacked backing voices singing oohs, for depth behind a lead vocal.",
              "Double the chords of the chorus quietly. Move Vowel to change the shape of the sound." },
            { "nocturne", "A dark, low orchestra for cinematic intros and tension.",
              "Play low, slow notes and leave the high range free for the melody." },
            { "fingertips", "Short, rubbery plucked strings for light patterns and hooks.",
              "Use quick repeating notes, and add Echo to fill the gaps." },
            { "splice", "A drum loop slicer for chopped, broken beats.",
              "Move Start and End to find a new groove, then add Swing." },
            { "pixel", "A retro game sound with square tones, for playful hooks.",
              "Fast arpeggios suit it best. Duty changes the tone from thin to hollow." },
            { "voltage", "A warm analog style lead for melodies and simple riffs.",
              "Raise Glide a little so notes slide into each other, and open Cutoff in the chorus." },
            { "colossus", "A heavy synth bass with a hard edge, for drops and dark pop.",
              "Keep the notes low and simple. Raise Depth for more growl." },
            { "patina", "A worn vintage keyboard with a soft wobble. Nostalgic and gentle.",
              "Great for intros and bridges. Lower Drive to keep it clean behind a vocal." },
            { "neon-mile", "A wide retro pad for night-drive choruses and synthwave.",
              "Hold slow chords and lower Width if the mix feels crowded." },
            { "cassette", "Dusty lo-fi keys with a tape feel, for chill beats and quiet verses.",
              "Pair it with a soft drum loop, and raise Drive for more dust." },
            { "daylight", "A soft lo-fi piano with a taped sound. Easy to sing over.",
              "Play sparse chords in the middle of the keyboard and let them ring." },
            { "velour", "Warm vintage strings and orchestra for soul and cinematic pop.",
              "Use it to lift the last chorus. Balance the Strings and Brass controls to taste." },
            { "chroma", "A gospel style organ with a spinning speaker.",
              "Raise Rotary for the big moments. The 16 ft and 8 ft controls add body." },
            { "crates", "A dusty loop slicer for hip-hop beats.",
              "Change Pitch a little and raise Crush for an old sampler feel." },
            { "backbeat", "A punchy hip-hop drum kit with a loose, human feel.",
              "Place the snare slightly late, and use Crush lightly for grit." },
            { "orbit", "A dreamy choir pad that floats behind the song.",
              "Fade it in before the chorus. Raise Shimmer for more sparkle on top." },
            { "amethyst", "Smooth, velvety electric keys for R&B and slow jams.",
              "Use rich chords such as sevenths and ninths, and add Chorus for width." },
            { "fracture", "A cracked, industrial bass for dark and aggressive tracks.",
              "Short notes hit hardest. Lower Drive if it covers the kick." },
            { "concrete", "A hard, distorted 808 that stays audible on small speakers.",
              "Keep the kick short so the two do not fight, and use Harmonics for bite." },
            { "night-run", "A metallic bell for phonk and dark trap melodies.",
              "Write a short pattern of 4 to 6 notes and repeat it. Shorten Decay for a cowbell feel." },
            { "overtake", "A rolling, growling bass for drum and bass.",
              "Hold long notes and move Filter over time to make it roll." },
            { "current", "A smooth, watery pad for liquid drum and bass and calm verses.",
              "Let the chords last two bars or more, and raise Motion for a gentle flow." },
            { "polar", "An icy, evolving texture for cinematic openings.",
              "One held note is often enough. Raise Drift to make it wander." },
            { "summit", "A bright, wide lead for uplifting dance choruses.",
              "Raise Unison for size, then lower it in the verse so the drop feels bigger." },
            { "halo", "A sparkling pattern synth: hold a chord and it plays the notes for you.",
              "Hold three or four notes and change Octaves to spread them higher." },
            { "fragments", "Glitchy, broken textures for transitions and strange details.",
              "Use it in short moments. High Scatter gives more chaos." },
            { "tunnel", "A resonant acid pattern for techno and tense builds.",
              "Automate Filter upward over 8 bars, and raise Accent for more bite." },
            { "strobe", "A gated rave stab that pulses with the beat.",
              "Hold a chord and adjust Gate to make the pulse shorter or longer." },
            { "candy", "A glossy, bubbly lead for hyperpop and playful hooks.",
              "Play high and fast, and add Warp for a more elastic tone." },
            { "tide", "A deep, slow pad that rises and falls like water.",
              "Put it low in the mix under a sparse verse. Bloom sets how slowly it opens." },
            { "particle", "A crystalline, science fiction synth with a metallic edge.",
              "Use it for accents and short motifs. Move Warp to find new colours." },
            { "lab", "A clean, precise lead made of two tones.",
              "Good for melodies that must cut through. Raise Drift for a little warmth." },
            { "canopy", "Organic, glassy textures for nature scenes and ambient songs.",
              "Layer it quietly under acoustic guitar or piano for depth." },
            { "meridian", "A melodic arpeggio that lifts a song toward the chorus.",
              "Hold a chord, then open Filter slowly during the build." },
            { "upright", "An intimate upright piano, like playing in your living room. Made for songwriting.",
              "Leave a little Key noise in. It makes the part feel real." },
            { "six-wire", "A clean electric guitar for arpeggios, rhythm and soft rock.",
              "Add Chorus for a dreamy verse, or Drive for the chorus." },
            { "fingerstyle", "A muted, vintage bass with a soft touch, for soul, folk and lo-fi.",
              "Keep notes short and leave gaps. Raise Sub if it feels light." },
            { "rosin", "Expressive violin and cello with a warm vibrato, for solos and emotional lines.",
              "Write one melody at a time instead of chords, and raise Vibrato on the held notes." },
            { "reed", "A soft tenor sax for late-night fills and solos.",
              "Answer the vocal with short phrases, and leave room to breathe." },
            { "songbook", "A clear stage piano that works for almost any song.",
              "Start here when you write. Swap it for another piano once the song is done." },
            { "skyline", "A wide, shining pad with a city-at-night feel.",
              "Bring it in for the chorus, and use Air to add or remove brightness." },
            { "hitbox", "A tight, papery snare and percussion hit.",
              "Layer it with your main snare for extra snap. Tune matches it to the song." },
            { "circuit", "A shifting electronic synth with a modular feel.",
              "Short repeated notes show off its movement. Raise Motion for more change." },
            { "pendulum", "A dark, offbeat arpeggio for melodic techno.",
              "Hold a minor chord, and add Swing to loosen the pulse." },
            { "droplet", "A short, glassy pluck that shines in a busy mix.",
              "Use it for the hook on top of the chords, with a little Echo." },
            { "subnote", "A pure, clean sub bass. You feel it more than you hear it.",
              "Double your bass line an octave lower and keep it simple. Check it on headphones." },
            { "undertow", "A deep bass with slow, wobbling movement.",
              "Rate sets the speed of the wobble. Leave long notes so you can hear it." },
            { "atlas", "A flexible digital synth that can be a lead, a pad or a pluck.",
              "Turn Frame first: it changes the whole character of the sound." },
            { "vhs", "An 80s style brass lead for synthwave hooks.",
              "Play simple, bold melodies, and raise Drift for a worn tape feel." },
            { "mutant", "An aggressive, talking bass for dubstep and heavy drops.",
              "Automate Formant to make it speak. Use it for a few bars at a time." },
            { "twin-stars", "A lush, dreamy pad with distant voices.",
              "Hold open chords under a quiet verse and let the tail carry into the next line." },
            { "foundation", "A solid club bass with weight and punch.",
              "Play on the offbeat, between the kicks, for a clean low end." },
            { "spring", "A bouncy, elastic bass for jump-up drum and bass.",
              "Short notes and quick jumps suit it. Raise Glide for more stretch." },
            { "shadow", "A dark, quiet drone for tension and cinematic scenes.",
              "Hold one low note under a verse, and fade it out when the chorus hits." } };

        // Built-in instruments, by picker spec.
        constexpr Named builtIns[] {
            { "drummer:studio", "Mr Drummer", "Drum pads for making beats, by mouse or with your MIDI pads. Has 32 pads in two banks, starter kits and starter beats.",
              "Load a starter kit and a beat, then drag one pad onto another to swap their drums. Your beat follows." },
            { "kick", "Kick", "The low thump that carries the beat. Punchy and medium length, for most styles.",
              "Type kick in the browser search to find more styles, such as 808 sub and Tight." },
            { "snare", "Snare", "The crack on beats 2 and 4 that drives the song.",
              "Type snare in the browser search to find more styles, such as Brush, Rim and Fat." },
            { "clap", "Clap", "A bright hand clap for pop, dance and R&B.",
              "Layer it with the snare in the chorus to make the backbeat bigger." },
            { "hat", "Closed hat", "A short, crisp tick that keeps time.",
              "Make every second hit softer, so the pattern feels played and not programmed." },
            { "openHat", "Open hat", "A longer, splashy hat that lifts the groove.",
              "Place it just before the snare or between the kicks, and not too often." },
            { "tom", "Tom", "A round, pitched drum for fills and rolling patterns.",
              "Use it in the last bar before a new section to announce the change." },
            { "synth:bass", "Bass synth", "A round bass with a sub underneath and a plucky start.",
              "Follow the root notes of your chords, and leave a gap where the kick lands." },
            { "synth:keys", "Keys", "Soft electric keys for chords and quiet melodies.",
              "Good for sketching a song. Play in the middle of the keyboard to stay clear of the bass." },
            { "synth:lead", "Lead", "A bright, buzzing lead for hooks and solos.",
              "Play one note at a time and add a little delay for space." },
            { "synth:pad", "Pad", "A slow, wide pad that fills the space behind a vocal.",
              "Hold each chord for a full bar, and keep it lower in the mix than you think." } };

        // General MIDI programs 0 to 127.
        constexpr std::array<const char*, 128> programs {
            "A natural concert piano for any style.",
            "A brighter piano that cuts through a busy mix.",
            "An electric grand with a slightly metallic tone.",
            "A slightly out-of-tune saloon piano with old-time charm.",
            "A warm electric piano for soul and ballads.",
            "A brighter, bell-like electric piano, at home in 80s pop.",
            "A plucked baroque keyboard for a classical touch.",
            "A funky, percussive keyboard for tight rhythm parts.",
            "A soft, delicate bell keyboard for magical moments.",
            "Small, bright metal bars that sparkle above the mix.",
            "A gentle music box for lullabies and memories.",
            "Mellow metal bars with a slow shimmer, for jazz and dreamy pop.",
            "Warm wooden bars, good for light patterns.",
            "Dry, bright wooden bars for quick, playful lines.",
            "Large church-like bells for dramatic accents.",
            "Hammered strings with a folk character.",
            "A classic organ for soul, rock and gospel.",
            "An organ with a sharp click at the start of each note.",
            "A gritty organ that holds its own beside guitars.",
            "A grand pipe organ for solemn, powerful moments.",
            "A small, wheezy organ with a homely feel.",
            "A folk accordion for waltzes and street scenes.",
            "A lonely harmonica for folk, blues and country.",
            "A tango accordion full of drama.",
            "A soft, round guitar for bossa nova and gentle ballads.",
            "A bright acoustic guitar for strumming and picking.",
            "A mellow, dark guitar for jazz chords.",
            "A clean electric guitar for arpeggios and rhythm.",
            "Short, muted guitar notes for tight grooves.",
            "A guitar pushed into light crunch, for rock and blues.",
            "A heavy, distorted guitar for power chords and leads.",
            "Glassy, bell-like guitar tones for details.",
            "A woody double bass for jazz, folk and acoustic songs.",
            "An electric bass played with the fingers. The safe choice for most songs.",
            "An electric bass played with a pick, with more attack for rock and pop.",
            "A smooth, singing bass that slides between notes.",
            "A snappy slap bass for funk.",
            "A second slap bass with a different bite.",
            "A round synth bass for pop and dance.",
            "A sharper synth bass with more edge.",
            "A solo violin for high, emotional melodies.",
            "A darker, warmer cousin of the violin.",
            "A deep, human-sounding string solo.",
            "The lowest orchestral string, for weight and drama.",
            "Trembling strings that build tension.",
            "Short plucked strings for light, playful rhythm.",
            "A flowing harp for runs and gentle chords.",
            "Tuned orchestral drums for big moments.",
            "A full string section for warm chords and swells.",
            "A slower, softer string section for backgrounds.",
            "Synth strings with an 80s shine.",
            "A softer set of synth strings for pads.",
            "A choir singing \"aah\", for lift and emotion.",
            "Soft voices singing \"ooh\", for gentle backing.",
            "A synthetic voice between a choir and a pad.",
            "A single dramatic hit from a whole orchestra.",
            "A bold, bright trumpet for melodies and fanfares.",
            "A full, sliding brass voice for warmth and power.",
            "A deep brass bass for marches and playful parts.",
            "A covered, smoky trumpet for jazz and film scenes.",
            "A noble, round horn for heroic or tender lines.",
            "A full brass section for stabs and big choruses.",
            "A bright synth brass for 80s hooks.",
            "A softer synth brass for chords.",
            "A high, singing sax for smooth melodies.",
            "A lively sax for pop and jazz solos.",
            "A warm, breathy sax for late-night solos.",
            "A deep, growling sax for low riffs.",
            "A clear, plaintive reed for solo lines.",
            "A darker oboe with a pastoral feel.",
            "A low, woody reed for bass lines and humour.",
            "A smooth, flexible reed for jazz and classical lines.",
            "A tiny, very high flute for sparkle on top.",
            "A clear, airy flute for gentle melodies.",
            "A simple, innocent wooden flute.",
            "Breathy pipes for folk and nature scenes.",
            "The soft sound of blowing across a bottle.",
            "A Japanese bamboo flute with a strong breath.",
            "A human whistle for catchy, friendly hooks.",
            "A round clay flute with a storybook feel.",
            "A hollow square lead, like an early video game.",
            "A bright, buzzing lead for dance and pop.",
            "A soft, breathy lead with a steam-organ feel.",
            "A lead with a puff of air at the start of each note.",
            "A sharp lead with a guitar-like edge.",
            "A lead that sounds close to a voice.",
            "A lead that plays two notes a fifth apart, for instant power.",
            "A lead and a bass in one sound.",
            "A glassy, floating pad with a soft attack.",
            "A soft, warm pad. The easy choice behind a vocal.",
            "A wide, bright synth pad for 80s chords.",
            "A pad with a gentle choir inside.",
            "A glassy pad that sounds bowed.",
            "A pad with a cold, metallic shine.",
            "An airy, heavenly pad.",
            "A pad that opens and closes slowly.",
            "Falling, bell-like drops for mood.",
            "A wide, slow texture for film-like scenes.",
            "Bright crystal tones for sparkle.",
            "A soft mix of plucks and air for backgrounds.",
            "A shining, bright texture for lift.",
            "A strange, uneasy texture for dark scenes.",
            "Notes that repeat and fade into the distance.",
            "A space-age texture for electronic music.",
            "A ringing Indian string instrument full of colour.",
            "A bright, plucky string for country and folk.",
            "A sharp, three-stringed Japanese lute.",
            "A graceful Japanese zither for flowing lines.",
            "A small thumb piano, soft and woody.",
            "Loud, droning pipes for Celtic themes.",
            "A lively folk violin for dance tunes.",
            "A piercing reed for ceremonial colour.",
            "A tiny bell for small accents.",
            "Two-tone metal bells for Latin and African rhythm.",
            "Bright Caribbean pans for sunny songs.",
            "A short wooden knock for rhythm.",
            "A huge Japanese drum for cinematic impact.",
            "Tuned toms for fills and rolling patterns.",
            "An electronic drum with a falling pitch.",
            "A cymbal played backwards, to lead into a new section.",
            "The squeak of fingers on guitar strings, for realism.",
            "A puff of air, for texture.",
            "Waves on the shore, for atmosphere.",
            "Birdsong for scenes and intros.",
            "An old telephone ringing.",
            "A helicopter passing overhead.",
            "A clapping audience.",
            "A single gunshot effect." };

        // One tip for each General MIDI family of eight programs.
        constexpr std::array<const char*, 16> families {
            "Play the chords with the left hand low and the melody high, and leave the middle free for the voice.",
            "Use it sparingly on top of the chords. A few notes are enough.",
            "Hold the chords and change one note at a time, so they connect smoothly.",
            "Play the notes of a chord one after another, slightly apart, for a more natural feel.",
            "Follow the root of each chord first, then add passing notes. Keep it to one note at a time.",
            "Long notes suit solo lines. Make a few notes louder than others so it breathes.",
            "Spread the chord over two octaves and keep it quiet behind the vocal.",
            "Use short stabs between vocal lines, and save long notes for the chorus.",
            "Leave gaps for breath, and keep solos to one note at a time.",
            "Play one note at a time, and leave a rest where a player would breathe.",
            "Keep the melody simple and add a little delay for space.",
            "Hold the chords for a bar or more, and cut the lows so it does not cover the bass.",
            "Use it quietly under an intro or a bridge. A little is enough.",
            "Let it carry a short theme, then rest, so it stays special.",
            "Try it as an accent on the first beat of a new section.",
            "Place it once where the story needs it, and add reverb so it sits in the scene." };

        // General MIDI drum kits, by program.
        constexpr Text kits[] {
            { "0", "A clean, all-round drum kit for pop, rock and demos.",
              "Start with kick on beats 1 and 3 and snare on 2 and 4, then add hats." },
            { "1", "The standard kit with a different set of drums. Swap to it when the first one does not fit.",
              "Compare the two while the beat loops, and keep the one that suits the vocal." },
            { "2", "A third version of the standard kit, for another flavour of the same style.",
              "Compare it with the other standard kits while the beat loops." },
            { "8", "Drums in a natural room, for a live band feel.",
              "Go easy on extra reverb. The room is already in the sound." },
            { "16", "Big, heavy drums for rock and anthems.",
              "Give the snare space. Fewer notes sound bigger." },
            { "24", "Punchy electronic drums for pop and dance.",
              "Keep the pattern tight on the grid, and add Swing if it feels stiff." },
            { "25", "The classic drum machine sound: long kick, ticking hats and a crisp clap.",
              "Let the long kick carry the low end, and keep the bass line out of its way." },
            { "26", "Tight club drums for house and dance.",
              "Put the kick on every beat and the open hat between the kicks." },
            { "32", "A lighter, more open kit for jazz and soft songs.",
              "Let the ride lead, and vary how hard each note is played." },
            { "40", "Snares played with brushes, for ballads and quiet songs.",
              "Play softly and leave plenty of space around the vocal." },
            { "48", "Concert drums, cymbals and timpani for film-like parts.",
              "Use rolls that grow louder to lead into a new section." },
            { "56", "Sound effects spread over the keys, not a normal drum kit.",
              "Click through the keys in the piano roll to find a sound, then place it once." },
            { "127", "Drums in the style of a late 80s sound module.",
              "Good for retro game and early pop moods." } };

        template <size_t n>
        const Text* find (const Text (&list)[n], const juce::String& id)
        {
            const auto* end = list + n;
            const auto* it = std::find_if (list, end, [&id] (const Text& t) { return id == t.id; });
            return it != end ? it : nullptr;
        }

        Tip make (const juce::String& title, const juce::String& about, const char* tip)
        {
            return { title, about + "\nTip: " + tip };
        }

        Tip make (const juce::String& title, const Text* text)
        {
            return text != nullptr ? make (title, text->about, text->tip) : Tip {};
        }

        /** "gm:<bank>:<program>": a General MIDI sound or drum kit. */
        Tip forGeneralMidi (const juce::String& spec)
        {
            const auto parts = juce::StringArray::fromTokens (spec, ":", {});
            if (parts.size() != 3)
                return {};
            const auto bank = parts[1].getIntValue(), program = parts[2].getIntValue();
            const juce::String title (model::gm::soundName (bank, program));
            if (bank == model::gm::drumBank)
                return make (title, find (kits, juce::String (program)));
            if (bank != 0 || program < 0 || program > 127)
                return {};
            return make (title, programs[static_cast<size_t> (program)], families[static_cast<size_t> (model::gm::familyOf (program))]);
        }

        /** "kick:808", "snare:brush": a built-in drum in a style (ADR-0095). */
        Tip forDrumStyle (const juce::String& spec)
        {
            const auto id = spec.fromFirstOccurrenceOf (":", false, false).toStdString();
            for (const auto kind : { model::InstrumentKind::kick, model::InstrumentKind::snare })
                if (spec.startsWith (juce::String (model::toString (kind)) + ":"))
                    if (const auto* style = model::drums::findStyle (kind, id))
                    {
                        const bool kick = kind == model::InstrumentKind::kick;
                        return make (juce::String (kick ? "Kick " : "Snare ") + juce::String (style->name).toLowerCase(), style->description,
                                     kick ? "Play it together with the bass before you decide. The two share the same space."
                                          : "Try it against the vocal in the chorus. That is where the snare matters most.");
                    }
            return {};
        }
    }

    Tip forEffect (dsp::EffectType type)
    {
        return make (dsp::displayName (type), find (effects, dsp::toString (type)));
    }

    Tip forSound (const juce::String& spec)
    {
        for (const auto& b : builtIns)
            if (spec == b.spec)
                return make (b.title, b.about, b.tip);
        if (spec.startsWith ("gm:"))
            return forGeneralMidi (spec);
        if (spec.startsWith ("mr:"))
        {
            const auto family = spec.substring (3);
            if (const auto* lead = model::instruments::findLeadByFamily (family.toStdString()))
                return make (juce::String (lead->displayName) + juce::String::fromUTF8 (" \xc2\xb7 ") + lead->exampleName,
                             find (mrInstruments, family.fromFirstOccurrenceOf ("mr.", false, false)));
            return {};
        }
        return forDrumStyle (spec);
    }

    juce::String tooltipText (const Tip& tip)
    {
        return tip.isEmpty() ? juce::String() : ui::tooltip::join ({ tip.title, tip.body });
    }
}
