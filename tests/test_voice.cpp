// =============================================================================
//  ERRATA host tests - test_voice.cpp
//
//  EVERY BUG HAS A VOICE (game/voice.h), and this file holds the composer to
//  each sentence of that header - then plays the result through THE REAL tone
//  engine (hardware/audio.cpp) and a recording sink, because a tune that is
//  composed correctly and never reaches the pin is the house defect again.
//
//  WHAT IS NOT HERE: whether it sounds nice. No piezo is fitted to any board
//  this firmware has run on (docs/bench.md). What can be proved is that every
//  note is on the scale it claims, every song ends the way its mood says, the
//  genes move what the header says they move, and nothing ever runs long.
// =============================================================================
#include "nt_test.h"

#include <string.h>

#include "core/config.h"
#include "game/genome.h"
#include "game/voice.h"
#include "hardware/audio.h"
#include "persistence/save_schema.h"

static_assert(VOICE_NOTES_MAX <= AUDIO_TUNE_MAX,
              "a composed voice must fit the engine's one tune slot");

// -----------------------------------------------------------------------------
//  FIXTURES
// -----------------------------------------------------------------------------
static Genome genome_of(uint32_t seed)
{
  genome_seed(seed);
  return genome_genesis();
}

// The semitone index of a frequency in voice.cpp's table, by search, so the
// test reads pitches back as SEMITONES without re-typing the table.
static int semi_of(uint16_t hz)
{
  static const uint16_t A5 = 880u;
  if (hz < A5) return -1;
  // Equal temperament: walk up by the ratio 2^(1/12) ~ 1.0595, in integers.
  // 64-bit on purpose: f * 10595 passes 2^32 by the eighth semitone.
  uint64_t f = (uint64_t)A5 * 10000u;
  for (int s = 0; s <= 24; ++s) {
    const uint64_t lo = f - f / 120u, hi = f + f / 120u;   // +-0.8 %, under a quarter-tone
    const uint64_t x = (uint64_t)hz * 10000u;
    if (x >= lo && x <= hi) return s;
    f = (f * 10595u) / 10000u;
  }
  return -1;
}

static bool on_scale(int semi_above_root, bool minor)
{
  static const int MAJ[5] = { 0, 2, 4, 7, 9 };
  static const int MIN[5] = { 0, 3, 5, 7, 10 };
  const int* sc = minor ? MIN : MAJ;
  const int r = ((semi_above_root % 12) + 12) % 12;
  for (int i = 0; i < 5; ++i) if (sc[i] == r) return true;
  return false;
}

static int root_of(const Genome& g) { return 8 - (int)gene_body_size(g); }

static void mk_bug(BugInstance& p, uint32_t seed)
{
  memset(&p, 0, sizeof p);
  p.magic      = (uint16_t)BUG_MAGIC;
  p.layout_ver = (uint8_t)BUG_LAYOUT_VER;
  p.species_id = 1u;
  p.id         = 0x1000u + seed;
  p.level      = 5u;
  p.genome     = genome_of(seed);
  for (uint8_t i = 0; i < (uint8_t)ER_CARE_COUNT; ++i) p.care[i] = (int32_t)ER_CARE_MILLI_MAX;
}

// -----------------------------------------------------------------------------
//  1. THE COMPOSER
// -----------------------------------------------------------------------------
TEST(the_same_bug_always_sings_the_same_song_and_two_bugs_rarely_share_one) {
  VoiceTune a, b;
  const Genome g = genome_of(0xC0FFEEu);
  CHECK(voice_compose(g, VOICE_HAPPY, a));
  CHECK(voice_compose(g, VOICE_HAPPY, b));
  CHECK_EQ(memcmp(&a, &b, sizeof a), 0);

  // 200 Bugs, 200 songs: count the collisions by exact comparison.
  static VoiceTune t[200];
  for (int i = 0; i < 200; ++i) CHECK(voice_compose(genome_of(0x51A0u + (uint32_t)i), VOICE_HAPPY, t[i]));
  int same = 0;
  for (int i = 0; i < 200; ++i)
    for (int j = i + 1; j < 200; ++j)
      if (memcmp(&t[i], &t[j], sizeof t[i]) == 0) same++;
  printf("  %d identical pairs among 200 random voices\n", same);
  CHECK(same <= 2);
}

TEST(no_voice_is_ever_empty_too_long_off_the_table_or_past_the_slot) {
  int longest = 0, shortest = 1 << 30;
  for (uint32_t s = 0; s < 3000u; ++s) {
    const Genome g = genome_of(0xB00u + s);
    for (uint8_t m = (uint8_t)VOICE_HAPPY; m < (uint8_t)VOICE_MOOD_COUNT; ++m) {
      VoiceTune t;
      CHECK(voice_compose(g, m, t));
      CHECK(t.n >= 4u && t.n <= (uint8_t)VOICE_NOTES_MAX);
      for (uint8_t i = 0; i < t.n; ++i) {
        CHECK(t.hz[i] >= 880u && t.hz[i] <= 3520u);
        CHECK(t.ms[i] > 0u);
      }
      const int d = (int)voice_duration_ms(t);
      CHECK(d <= (int)VOICE_MAX_MS);
      if (d > longest) longest = d;
      if (d < shortest) shortest = d;
    }
  }
  printf("  voices run %d..%d ms over 3000 genomes x 3 moods\n", shortest, longest);
  CHECK(shortest >= 300);                 // long enough to be a phrase, not a beep
}

TEST(nothing_is_composed_for_a_bug_that_is_not_singing) {
  VoiceTune t;
  t.n = 7u;
  CHECK(!voice_compose(genome_of(1u), VOICE_NONE, t));
  CHECK_EQ((int)t.n, 0);
  CHECK(!voice_compose(genome_of(1u), VOICE_MOOD_COUNT, t));
  CHECK_EQ((int)t.n, 0);
}

TEST(a_happy_song_is_major_pentatonic_and_comes_home_to_the_tonic) {
  for (uint32_t s = 0; s < 500u; ++s) {
    const Genome g = genome_of(0x4A99u + s);
    VoiceTune t;
    CHECK(voice_compose(g, VOICE_HAPPY, t));
    const int root = root_of(g);
    const bool quirk = gene_mutations(g) >= 4u;
    for (uint8_t i = 0; i < t.n; ++i) {
      const int st = semi_of(t.hz[i]);
      CHECK(st >= 0);
      // The quirk's blue note is the third note bent one semitone flat; it is
      // the one licensed exception, so it is checked against the scale moved.
      const int rel = st - root + ((quirk && i == 2u) ? 1 : 0);
      if (!on_scale(rel, false)) {
        fprintf(stderr, "    seed %u note %u: %d semis above root %d\n",
                (unsigned)s, (unsigned)i, rel, root);
      }
      CHECK(on_scale(rel, false));
    }
    const int last = semi_of(t.hz[t.n - 1u]) - root;
    CHECK(last == 0 || last == 12);        // home: the tonic or its octave
    CHECK(t.ms[t.n - 1u] > t.ms[0]);       // and held
  }
}

TEST(a_sad_song_is_minor_slower_and_ends_falling_without_coming_home) {
  for (uint32_t s = 0; s < 500u; ++s) {
    const Genome g = genome_of(0x5ADu + s);
    VoiceTune h, t;
    CHECK(voice_compose(g, VOICE_HAPPY, h));
    CHECK(voice_compose(g, VOICE_SAD, t));
    const int root = root_of(g);
    const bool quirk = gene_mutations(g) >= 4u;
    for (uint8_t i = 0; i < t.n; ++i) {
      const int rel = semi_of(t.hz[i]) - root + ((quirk && i == 2u) ? 1 : 0);
      CHECK(on_scale(rel, true));
    }
    const int last = semi_of(t.hz[t.n - 1u]) - root;
    const int prev = semi_of(t.hz[t.n - 2u]) - root;
    CHECK(last < prev);                    // falling
    CHECK(last != 0 && last != 12);        // and never home
    CHECK(t.n <= h.n);                     // with less to say
    CHECK(t.ms[0] > h.ms[0]);              // and slower
  }
}

TEST(a_corrupted_song_is_the_happy_one_gone_sharp_with_a_crackle) {
  for (uint32_t s = 0; s < 300u; ++s) {
    const Genome g = genome_of(0xC044u + s);
    VoiceTune h, c;
    CHECK(voice_compose(g, VOICE_HAPPY, h));
    CHECK(voice_compose(g, VOICE_CORRUPT, c));
    CHECK_EQ((int)c.n, (int)h.n + 1);      // the same song plus one blip
    uint8_t j = 0;
    int blips = 0;
    for (uint8_t i = 0; i < c.n; ++i) {
      if (c.ms[i] == 20u && c.hz[i] == 3400u) { blips++; continue; }
      CHECK(j < h.n);
      if (j >= h.n) break;
      CHECK_EQ((int)c.ms[i], (int)h.ms[j]);           // the rhythm survives
      const int up = semi_of(c.hz[i]) - semi_of(h.hz[j]);
      CHECK_EQ(up, (j & 1u) ? 1 : 0);                 // every other note, a semitone sharp
      j++;
    }
    CHECK_EQ(blips, 1);
    CHECK_EQ((int)j, (int)h.n);
  }
}

// THE GENES DO WHAT THE HEADER SAYS. One genome, one gene moved, the rest held.
TEST(a_bigger_body_sings_lower_a_faster_metabolism_sings_quicker) {
  Genome g = genome_of(0x6E4Eu);
  VoiceTune small, big;
  gene_set_body_size(g, 0u); CHECK(voice_compose(g, VOICE_HAPPY, small));
  gene_set_body_size(g, 7u); CHECK(voice_compose(g, VOICE_HAPPY, big));
  CHECK_EQ(semi_of(small.hz[0]) - semi_of(big.hz[0]), 7);   // same song, a fifth lower

  VoiceTune slow, fast;
  gene_set_metabolism(g, 0u);  CHECK(voice_compose(g, VOICE_HAPPY, slow));
  gene_set_metabolism(g, 15u); CHECK(voice_compose(g, VOICE_HAPPY, fast));
  CHECK(voice_duration_ms(fast) < voice_duration_ms(slow));
  CHECK_EQ((int)slow.ms[0], 120);
  CHECK_EQ((int)fast.ms[0], 60);
}

TEST(a_sociable_bug_has_more_to_say) {
  Genome g = genome_of(0x50C1u);
  VoiceTune shy, chatty;
  gene_set_sociability(g, 0u);  CHECK(voice_compose(g, VOICE_HAPPY, shy));
  gene_set_sociability(g, 15u); CHECK(voice_compose(g, VOICE_HAPPY, chatty));
  CHECK_EQ((int)shy.n, 5);
  CHECK_EQ((int)chatty.n, 8);
}

TEST(a_family_opens_its_songs_the_same_way) {
  // Same lineage, everything else different: the first two notes agree.
  int same_open = 0, diff_rest = 0;
  for (uint32_t s = 0; s < 100u; ++s) {
    Genome a = genome_of(0xFA00u + s), b = genome_of(0xFB00u + s);
    b.lineage_id = a.lineage_id;
    gene_set_body_size(b, gene_body_size(a));   // same register, or the notes move
    VoiceTune ta, tb;
    CHECK(voice_compose(a, VOICE_HAPPY, ta));
    CHECK(voice_compose(b, VOICE_HAPPY, tb));
    if (ta.hz[0] == tb.hz[0] && ta.hz[1] == tb.hz[1]) same_open++;
    if (memcmp(ta.hz, tb.hz, sizeof ta.hz) != 0) diff_rest++;
  }
  CHECK_EQ(same_open, 100);
  CHECK(diff_rest >= 90);                       // and then they go their own way
}

// -----------------------------------------------------------------------------
//  2. THE MOOD
// -----------------------------------------------------------------------------
TEST(the_mood_is_asleep_corrupt_sad_or_happy_in_that_order) {
  BugInstance p;
  mk_bug(p, 7u);
  CHECK_EQ((int)voice_mood_of(p), (int)VOICE_HAPPY);

  p.care[CARE_HAPPINESS] = (int32_t)VOICE_SAD_HAPPINESS - 1;
  CHECK_EQ((int)voice_mood_of(p), (int)VOICE_SAD);
  p.care[CARE_HAPPINESS] = (int32_t)VOICE_SAD_HAPPINESS;
  CHECK_EQ((int)voice_mood_of(p), (int)VOICE_HAPPY);

  p.status = (uint8_t)PBS_SICK;
  CHECK_EQ((int)voice_mood_of(p), (int)VOICE_SAD);
  p.status = (uint8_t)(PBS_SICK | PBS_CORRUPTED);
  p.corrupt_until_epoch = 1800000000u;
  CHECK_EQ((int)voice_mood_of(p), (int)VOICE_CORRUPT);   // corruption outranks it
  p.status = (uint8_t)(PBS_CORRUPTED | PBS_ASLEEP);
  CHECK_EQ((int)voice_mood_of(p), (int)VOICE_NONE);      // asleep outranks everything
  p.status = (uint8_t)PBS_FAINTED;
  CHECK_EQ((int)voice_mood_of(p), (int)VOICE_NONE);
}

// -----------------------------------------------------------------------------
//  3. THE PIN: the composed song, through the real engine, note for note
// -----------------------------------------------------------------------------
#define REC_MAX 64
static uint16_t g_rec[REC_MAX];
static uint8_t  g_rec_n = 0;
static bool     g_muted = false;
static void rec_on(uint16_t hz, uint8_t duty) { (void)duty; if (g_rec_n < REC_MAX) g_rec[g_rec_n++] = hz; }
static void rec_off(void) { if (g_rec_n < REC_MAX) g_rec[g_rec_n++] = 0u; }
static const AudioSink kRec = { rec_on, rec_off };
static bool muted_hook(void) { return g_muted; }

static void fresh(bool muted)
{
  g_muted = muted;
  audio_bind_volume(nullptr);
  audio_bind(&kRec, &muted_hook);
  audio_begin();
  g_rec_n = 0;
}
static void pump(uint32_t& t, uint32_t ms)
{
  for (uint32_t i = 0; i < ms; ++i) { audio_service(t); ++t; }
}

TEST(the_voice_reaches_the_pin_note_for_note_and_leaves_it_idle) {
  fresh(false);
  VoiceTune v;
  CHECK(voice_compose(genome_of(0x51C0u), VOICE_CORRUPT, v));
  CHECK(audio_play_notes(v.hz, v.ms, v.n));
  CHECK(audio_tune_busy());
  uint32_t t = 0;
  pump(t, (uint32_t)voice_duration_ms(v) + 10u);
  CHECK(!audio_busy());
  CHECK(!audio_tune_busy());                     // the slot is free again
  CHECK_EQ((int)g_rec_n, (int)v.n + 1);          // every note, then one tone_off
  for (uint8_t i = 0; i < v.n && i < g_rec_n; ++i) CHECK_EQ((int)g_rec[i], (int)v.hz[i]);
  CHECK(g_rec_n > 0 && g_rec[g_rec_n - 1u] == 0u);
}

TEST(the_note_lengths_are_the_composed_ones) {
  fresh(false);
  VoiceTune v;
  CHECK(voice_compose(genome_of(0x7177u), VOICE_SAD, v));
  CHECK(audio_play_notes(v.hz, v.ms, v.n));
  uint32_t t = 0;
  // Sample after each composed note ends: the engine must have moved exactly
  // one note further every time.
  pump(t, 1u);                                   // the first note starts at 0
  uint32_t edge = 0;
  for (uint8_t i = 0; i + 1u < v.n; ++i) {
    edge += v.ms[i];
    pump(t, edge - t + 1u);
    CHECK_EQ((int)g_rec_n, (int)i + 2);
  }
}

TEST(a_muted_device_does_not_sing_and_nothing_waits_for_unmute) {
  fresh(true);
  VoiceTune v;
  CHECK(voice_compose(genome_of(3u), VOICE_HAPPY, v));
  CHECK(!audio_play_notes(v.hz, v.ms, v.n));
  CHECK(!audio_tune_busy());
  g_muted = false;
  uint32_t t = 0;
  pump(t, 2000u);
  CHECK_EQ((int)g_rec_n, 0);
}

TEST(one_voice_at_a_time_and_a_bad_tune_is_refused_whole) {
  fresh(false);
  VoiceTune a, b;
  CHECK(voice_compose(genome_of(10u), VOICE_HAPPY, a));
  CHECK(voice_compose(genome_of(11u), VOICE_HAPPY, b));
  CHECK(audio_play_notes(a.hz, a.ms, a.n));
  CHECK(!audio_play_notes(b.hz, b.ms, b.n));     // the slot is taken
  CHECK(audio_play(SFX_BEEP));                   // effects still queue behind it
  uint32_t t = 0;
  pump(t, (uint32_t)voice_duration_ms(a) + (uint32_t)sfx_duration_ms(SFX_BEEP) + 20u);
  CHECK(!audio_busy());
  CHECK(audio_play_notes(b.hz, b.ms, b.n));      // and free once it has finished

  audio_stop();                                  // a stop frees it too, queued or not
  CHECK(!audio_tune_busy());

  uint16_t hz[3] = { 1000u, 0u, 1200u }, ms[3] = { 50u, 50u, 50u };
  CHECK(!audio_play_notes(hz, ms, 3u));          // a voice has no rests
  hz[1] = 1100u; ms[2] = 0u;
  CHECK(!audio_play_notes(hz, ms, 3u));
  CHECK(!audio_play_notes(hz, ms, 0u));
  CHECK(!audio_play_notes(hz, ms, (uint8_t)(AUDIO_TUNE_MAX + 1u)));
  CHECK(!audio_tune_busy());
}

TEST(stopping_mid_song_silences_the_pin_at_once) {
  fresh(false);
  VoiceTune v;
  CHECK(voice_compose(genome_of(12u), VOICE_HAPPY, v));
  CHECK(audio_play_notes(v.hz, v.ms, v.n));
  uint32_t t = 0;
  pump(t, (uint32_t)v.ms[0] + 5u);              // into the second note
  g_muted = true;                               // the mute arrives mid-song
  pump(t, 1u);
  CHECK(!audio_busy());
  CHECK(!audio_tune_busy());
  CHECK(g_rec_n > 0 && g_rec[g_rec_n - 1u] == 0u);
}
