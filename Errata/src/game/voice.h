// =============================================================================
//  ERRATA - game/voice.h
//  EVERY BUG HAS A VOICE: a short melody for the piezo, composed from its
//  genome, that only that Bug sings.
//
//  WHAT A VOICE IS. Five to eight notes on a pentatonic scale - the scale with
//  no semitone in it, so any walk over it sounds like a tune rather than a
//  mistake - and the genes the Bug already carries decide its character:
//
//    gene_body_size    the REGISTER. A big body sings lower. (Until this file
//                      the gene had no reader outside the sprite's one-pixel
//                      swell; it is the most audible thing a genome has now.)
//    gene_metabolism   the TEMPO. A fast metabolism sings quick notes.
//    gene_temperament  the LEAPS. A calm Bug steps; a fiery one jumps.
//    gene_sociability  the LENGTH. A sociable Bug has more to say.
//    gene_mutations    a QUIRK. A well-mutated Bug bends one note flat.
//    lineage_id        the OPENING. The first two notes come from the dynasty
//                      alone. A child inherits one parent's lineage (the other
//                      6 % found a new one - genome.cpp's "NUEVA ESTIRPE"), so
//                      a family starts its songs the same way and goes
//                      somewhere different after.
//
//  Everything else - which notes, which are held - is drawn from a xorshift
//  seeded by the genome's own bytes, so the same Bug sings the same song on
//  every device, for ever, and two Bugs of one species do not.
//
//  THE MOOD CHANGES THE SONG, NOT THE SINGER.
//    VOICE_HAPPY    major pentatonic, and the last note RESOLVES to the tonic.
//    VOICE_SAD      minor pentatonic, slower, shorter, and it ends FALLING.
//                   Sick, or happiness below VOICE_SAD_HAPPINESS.
//    VOICE_CORRUPT  the happy song, recognisably, with every other note pushed
//                   a semitone sharp - off the scale - and a glitch blip in the
//                   middle. Corruption (spec section 55) is the Bug's voice
//                   going wrong, which is the whole point of the mechanic.
//  An asleep or fainted Bug does not sing: voice_mood_of() says VOICE_NONE.
//
//  NOT AN SFX. hardware/audio.h's vocabulary is seven effects with spec-18
//  duration bands; a voice is a different thing - one per Bug, composed at run
//  time - and it travels through audio_play_notes(), the engine's one tune
//  slot, rather than widening that vocabulary.
//
//  PURE: stdint, the genome accessors, the Bug record and the corruption
//  predicate. No Arduino, no heap, no float, no global RNG stream - the draw is
//  local to voice_compose() and seeded from its arguments, so it moves no other
//  stream in the firmware. tests/test_voice.cpp drives it and then plays the
//  result through the REAL tone engine.
// =============================================================================
#ifndef ER_GAME_VOICE_H
#define ER_GAME_VOICE_H

#include <stdint.h>

#include "../core/nt_types.h"          // Genome
#include "../persistence/save_schema.h" // BugInstance

#define VOICE_NOTES_MAX      10u   // 8 sung + the corrupt blip + headroom
#define VOICE_SAD_HAPPINESS  30000L  // milli-points: below this the song is sad
// The longest any voice may be, every mood, every genome. Swept by the test.
#define VOICE_MAX_MS         2000u

enum VoiceMood : uint8_t {
  VOICE_NONE = 0,     // asleep, fainted, or no Bug: nothing is sung
  VOICE_HAPPY,
  VOICE_SAD,
  VOICE_CORRUPT,
  VOICE_MOOD_COUNT
};

struct VoiceTune {
  uint8_t  n;                       // 0 = nothing to sing
  uint16_t hz[VOICE_NOTES_MAX];     // never 0: a voice has no rests
  uint16_t ms[VOICE_NOTES_MAX];     // > 0
};

// How this Bug feels about singing right now. Corruption outranks sadness:
// a corrupted Bug that is also sick still sings the corrupted song, because
// that is the state the player has to do something about.
VoiceMood voice_mood_of(const BugInstance& p);

// Compose `p`'s song in `mood`. Deterministic in (genome, mood). Returns false
// and leaves out.n == 0 for VOICE_NONE or an out-of-range mood.
bool voice_compose(const Genome& g, uint8_t mood, VoiceTune& out);

// Sum of out.ms[], for tests and for a caller that wants to wait it out.
uint16_t voice_duration_ms(const VoiceTune& t);

#endif  // ER_GAME_VOICE_H
