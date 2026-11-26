// =============================================================================
//  ERRATA - game/voice.cpp
//  See voice.h. PURE translation unit: integer arithmetic over a table.
// =============================================================================
#include "voice.h"

#include <string.h>

#include "corruption.h"
#include "genome.h"

// -----------------------------------------------------------------------------
//  THE PITCHES. Twenty-five equal-tempered semitones from A5 (880 Hz) to A7
//  (3520 Hz), rounded to the hertz. That window is where the existing effects
//  already live (hardware/audio.cpp spans 880..3600 outside BUZZ), and it is
//  where a small piezo is loud: below it the disc barely moves, above it the
//  notes turn into clicks. Written out rather than computed, because the stat
//  and sound paths carry no floating point and a table is the integer answer.
// -----------------------------------------------------------------------------
static const uint16_t kSemi[] = {
   880,  932,  988, 1047, 1109, 1175, 1245, 1319, 1397, 1480, 1568, 1661,
  1760, 1865, 1976, 2093, 2217, 2349, 2489, 2637, 2794, 2960, 3136, 3322,
  3520,
};
#define SEMI_COUNT ((uint8_t)(sizeof kSemi / sizeof kSemi[0]))
static_assert(sizeof kSemi / sizeof kSemi[0] == 25, "two octaves and one note");

// The two pentatonic scales, as semitones above the tonic. DEGREE 5 is the
// octave. A melody walks degrees 0..DEG_MAX.
static const uint8_t kMajor[5] = { 0, 2, 4, 7, 9 };
static const uint8_t kMinor[5] = { 0, 3, 5, 7, 10 };
#define DEG_MAX 6u                 // tonic .. the second above the octave

// The highest tonic that keeps every reachable note inside kSemi, including
// the corrupt half-step on top: degree 6 is 14 semitones on the major scale
// and 15 on the minor one, plus 1 sharp, so 25 - 1 - 16 = 8.
#define ROOT_MAX 8u
static_assert(ROOT_MAX + 15u + 1u < 25u, "a voice could run off the pitch table");

// The glitch blip a corrupted voice carries in its middle: the same extreme
// SFX_GLITCH reaches for, short enough to read as a crackle and not a note.
#define VOICE_BLIP_HZ 3400u
#define VOICE_BLIP_MS 20u

// -----------------------------------------------------------------------------
//  THE MOOD
// -----------------------------------------------------------------------------
VoiceMood voice_mood_of(const BugInstance& p)
{
  if (p.status & (uint8_t)(PBS_ASLEEP | PBS_FAINTED)) return VOICE_NONE;
  if (cor_is_corrupted(p))                            return VOICE_CORRUPT;
  if (p.status & (uint8_t)PBS_SICK)                   return VOICE_SAD;
  if (p.care[CARE_HAPPINESS] < (int32_t)VOICE_SAD_HAPPINESS) return VOICE_SAD;
  return VOICE_HAPPY;
}

// -----------------------------------------------------------------------------
//  THE COMPOSER
// -----------------------------------------------------------------------------
static uint32_t xs32(uint32_t& x)
{
  x ^= x << 13; x ^= x >> 17; x ^= x << 5;
  return x;
}

static uint16_t pitch(uint8_t root, const uint8_t* scale, uint8_t deg, uint8_t sharp)
{
  const uint8_t semi = (uint8_t)(root + scale[deg % 5u] + 12u * (deg / 5u) + sharp);
  return kSemi[(semi < SEMI_COUNT) ? semi : (uint8_t)(SEMI_COUNT - 1u)];
}

bool voice_compose(const Genome& g, uint8_t mood, VoiceTune& out)
{
  memset(&out, 0, sizeof out);
  if (mood == (uint8_t)VOICE_NONE || mood >= (uint8_t)VOICE_MOOD_COUNT) return false;

  const bool sad     = (mood == (uint8_t)VOICE_SAD);
  const bool corrupt = (mood == (uint8_t)VOICE_CORRUPT);
  const uint8_t* scale = sad ? kMinor : kMajor;

  // --- the character, gene by gene (voice.h has the table) -----------------
  const uint8_t body = gene_body_size(g);                       // 0..7
  const uint8_t root = (uint8_t)(ROOT_MAX - (body > ROOT_MAX ? ROOT_MAX : body));
  const uint8_t met  = gene_metabolism(g);                      // 0..15
  uint16_t base_ms   = (uint16_t)(120u - 4u * met);             // 120..60
  const uint8_t leap = (uint8_t)(1u + gene_temper_class(g) / 2u);  // 1..2 degrees
  uint8_t n = (uint8_t)(5u + (gene_sociability(g) >> 2));        // 5..8
  const bool quirk = gene_mutations(g) >= 4u;

  // SAD: slower and with less to say. The cap keeps every mood under
  // VOICE_MAX_MS for every genome; the test sweeps it rather than trusting it.
  if (sad) { base_ms = (uint16_t)(base_ms + base_ms / 2u); if (n > 5u) n = (uint8_t)(n - 2u); }

  // --- the opening: the dynasty's, and nobody else's -----------------------
  uint8_t deg[8];
  deg[0] = (uint8_t)(g.lineage_id % 3u);                 // tonic, 2nd or 3rd degree
  deg[1] = (uint8_t)(2u + ((g.lineage_id >> 8) % 3u));   // somewhere above it

  // --- the rest: a walk drawn from the genome's own bytes ------------------
  // Seeded from every gene word and the lineage, so two Bugs of one species and
  // one lineage still diverge after the opening. Never 0: xorshift has a fixed
  // point there.
  uint32_t x = g.lineage_id ^ ((uint32_t)g.g0 << 16) ^ (uint32_t)g.g1
             ^ ((uint32_t)g.g2 << 7) ^ 0x9E3779B9u;
  if (x == 0u) x = 0x6D2B79F5u;
  for (uint8_t i = 2u; i < n; ++i) {
    const uint32_t r = xs32(x);
    const uint8_t step = (uint8_t)(1u + (r % leap));
    int16_t d = (int16_t)deg[i - 1u] + (((r >> 8) & 1u) ? (int16_t)step : (int16_t)-step);
    if (d < 0) d = (int16_t)-d;                           // reflect off the floor
    if (d > (int16_t)DEG_MAX) d = (int16_t)(2 * (int16_t)DEG_MAX - d);  // and the ceiling
    deg[i] = (uint8_t)d;
  }

  // --- the ending, which is the mood ---------------------------------------
  // HAPPY and CORRUPT resolve to whichever tonic is nearer, the low one or the
  // octave. SAD ends one degree BELOW the note before it - falling, and never
  // home: a sad song does not get to resolve.
  if (sad) {
    // Room to fall: a penultimate note on the tonic or the degree above it is
    // lifted two degrees, so the last note can be BELOW it without being the
    // tonic. And the octave is a tonic too, so a fall onto it goes one further.
    if (deg[n - 2u] < 2u) deg[n - 2u] = (uint8_t)(deg[n - 2u] + 2u);
    uint8_t last = (uint8_t)(deg[n - 2u] - 1u);          // 1..5
    if (last == 5u) last = 4u;
    deg[n - 1u] = last;                                 // 1..4: low, and never home
  } else {
    deg[n - 1u] = (deg[n - 2u] >= 3u) ? 5u : 0u;
  }

  // --- the rhythm ------------------------------------------------------------
  // At most two notes are held double, drawn from the same walk, and the last
  // is always held: a held last note is what makes five beeps a phrase.
  uint8_t longs = 0;
  uint8_t k = 0;
  for (uint8_t i = 0; i < n; ++i) {
    uint16_t ms = base_ms;
    if (i + 1u == n) {
      ms = (uint16_t)(base_ms * 3u);
    } else if (i > 0u && longs < 2u && (xs32(x) & 3u) == 0u) {
      ms = (uint16_t)(base_ms * 2u);
      longs++;
    }
    // The quirk: one note bent a semitone FLAT on a well-mutated Bug - a blue
    // note, the third of the song, the same place every time it sings.
    // root >= 1 always (ROOT_MAX - body, body <= 7), so root - 1 cannot wrap.
    const uint8_t bent = (uint8_t)((quirk && i == 2u && deg[i] > 0u && root > 0u) ? 1u : 0u);
    // The corruption: every other note a semitone SHARP, off the scale.
    const uint8_t sharp = (uint8_t)((corrupt && (i & 1u)) ? 1u : 0u);
    uint16_t hz = pitch(root, scale, deg[i], sharp);
    if (bent) hz = pitch((uint8_t)(root - 1u), scale, deg[i], sharp);
    out.hz[k] = hz;
    out.ms[k] = ms;
    k++;
    if (corrupt && i + 1u == n / 2u) {          // the crackle, mid-song
      out.hz[k] = (uint16_t)VOICE_BLIP_HZ;
      out.ms[k] = (uint16_t)VOICE_BLIP_MS;
      k++;
    }
  }
  out.n = k;
  return true;
}

uint16_t voice_duration_ms(const VoiceTune& t)
{
  uint32_t sum = 0;
  for (uint8_t i = 0; i < t.n && i < (uint8_t)VOICE_NOTES_MAX; ++i) sum += t.ms[i];
  return (uint16_t)(sum > 0xFFFFu ? 0xFFFFu : sum);
}
