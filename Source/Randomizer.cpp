#include "Randomizer.h"

namespace pl::rnd
{
int randomLoadedSlot (int loadedMask, juce::Random& r)
{
    int ids[kNumSlots]; int n = 0;
    for (int i = 0; i < kNumSlots; ++i) if (loadedMask & (1 << i)) ids[n++] = i;
    if (n == 0) return r.nextInt (kNumSlots);
    return ids[r.nextInt (n)];
}

static int clampLen (int length) { return juce::jlimit (1, kMaxSteps, length); }

void slots (Pattern& p, int length, int loadedMask, juce::Random& r, float restChance, bool poly)
{
    length = clampLen (length);
    // Prefer runs: with some chance keep the previous slot, which sounds more musical.
    int prev = randomLoadedSlot (loadedMask, r);
    for (int i = 0; i < length; ++i)
    {
        int s;
        if (r.nextFloat() < restChance)       s = -1;
        else if (r.nextFloat() < 0.35f)       s = prev;
        else                                  s = randomLoadedSlot (loadedMask, r);
        if (i == 0 && s < 0) s = prev;        // always start on a hit
        p[i].slot = s;
        int layers = 0;
        if (poly && s >= 0)
        {
            // stack 1-2 extra loops on some steps
            const int extra = r.nextFloat() < 0.35f ? (r.nextFloat() < 0.3f ? 2 : 1) : 0;
            for (int e = 0; e < extra; ++e)
            {
                const int l = randomLoadedSlot (loadedMask, r);
                if (l != s) layers |= (1 << l);
            }
        }
        p[i].layers = layers;
        if (s >= 0) prev = s;
    }
}

int randomOffset (juce::Random& r)
{
    // repeats of earlier slices (-1, -2, -4) and jumps ahead/back by beats sound the most musical
    static const int choices[] { -1, -1, -2, -2, -4, -4, 1, 2, 4, -8, 8, 3, -3, 6, -6 };
    return choices[r.nextInt (15)];
}

void offsets (Pattern& p, int length, juce::Random& r)
{
    length = clampLen (length);
    for (int i = 0; i < length; ++i)
        p[i].offset = r.nextFloat() < 0.5f ? 0 : randomOffset (r);
}

void reverse (Pattern& p, int length, juce::Random& r, float density)
{
    length = clampLen (length);
    for (int i = 0; i < length; ++i) p[i].reverse = r.nextFloat() < density;
}

void ratchets (Pattern& p, int length, juce::Random& r)
{
    length = clampLen (length);
    for (int i = 0; i < length; ++i)
    {
        const float x = r.nextFloat();
        p[i].ratchet = x < 0.72f ? 1 : x < 0.88f ? 2 : x < 0.95f ? 3 : 4;
    }
}

void probability (Pattern& p, int length, juce::Random& r)
{
    length = clampLen (length);
    static const float choices[] { 1.0f, 1.0f, 1.0f, 0.85f, 0.7f, 0.5f, 0.3f };
    for (int i = 0; i < length; ++i) p[i].prob = choices[r.nextInt (7)];
}

void gates (Pattern& p, int length, juce::Random& r)
{
    length = clampLen (length);
    static const float choices[] { 1.0f, 1.0f, 1.0f, 0.75f, 0.5f, 0.25f, 0.12f };
    for (int i = 0; i < length; ++i) p[i].gate = choices[r.nextInt (7)];
}

void gains (Pattern& p, int length, juce::Random& r)
{
    length = clampLen (length);
    for (int i = 0; i < length; ++i)
        p[i].gain = (i % 4 == 0) ? 1.0f : juce::jlimit (0.3f, 1.0f, 0.55f + r.nextFloat() * 0.45f);
}

int randomPitch (juce::Random& r)
{
    static const int choices[] { 12, -12, 7, -5, 5, 3, -2, 2, -7, 10 };
    return choices[r.nextInt (10)];
}

void pitches (Pattern& p, int length, juce::Random& r, float density)
{
    length = clampLen (length);
    for (int i = 0; i < length; ++i) p[i].pitch = r.nextFloat() < density ? randomPitch (r) : 0;
}

void fxRow (Pattern& p, int length, int fx, juce::Random& r, float density)
{
    length = clampLen (length);
    const int bit = 1 << fx;
    // Effects in short bursts sound better than salt-and-pepper: random runs.
    int i = 0;
    while (i < length)
    {
        const bool on = r.nextFloat() < density;
        const int run = 1 + r.nextInt (on ? 4 : 6);
        for (int k = 0; k < run && i < length; ++k, ++i)
        {
            int m = p[i].fxMask.load();
            p[i].fxMask = on ? (m | bit) : (m & ~bit);
        }
    }
}

void fxMatrix (Pattern& p, int length, juce::Random& r)
{
    static const float density[kNumFx] { 0.25f, 0.2f, 0.15f, 0.12f, 0.2f, 0.15f };
    for (int f = 0; f < kNumFx; ++f) fxRow (p, length, f, r, density[f]);
}


/** Reorders steps: new step j = old step perm[j]. Step values are moved untouched (the Offset lane
    keeps its values). A moved step remembers its original position in the hidden `origin`
    field, so it still plays the audio it played before - the rearrangement is audible. */
static void applyPermutation (Pattern& p, int length, const int* perm)
{
    Step tmp[kMaxSteps];
    for (int j = 0; j < length; ++j)
    {
        tmp[j].copyFrom (p[perm[j]]);
        const int o = tmp[j].origin.load();
        const int from = o >= 0 ? o : perm[j];
        tmp[j].origin = (from == j) ? -1 : from;
    }
    for (int j = 0; j < length; ++j) p[j].copyFrom (tmp[j]);
}

static void identity (int* perm, int length) { for (int i = 0; i < length; ++i) perm[i] = i; }

void shuffle (Pattern& p, int length, juce::Random& r)
{
    length = clampLen (length);
    int perm[kMaxSteps]; identity (perm, length);
    for (int i = length - 1; i > 0; --i) std::swap (perm[i], perm[r.nextInt (i + 1)]);
    applyPermutation (p, length, perm);
}

void rotate (Pattern& p, int length, int by)
{
    length = clampLen (length);
    by = ((by % length) + length) % length;
    if (by == 0) return;
    int perm[kMaxSteps];
    for (int j = 0; j < length; ++j) perm[j] = ((j - by) % length + length) % length;
    applyPermutation (p, length, perm);
}

void reversePattern (Pattern& p, int length)
{
    length = clampLen (length);
    int perm[kMaxSteps];
    for (int j = 0; j < length; ++j) perm[j] = length - 1 - j;
    applyPermutation (p, length, perm);
}

/** A scramble order for one lane: Amount 1 = full shuffle, lower = that share of random swaps. */
static void scramblePerm (int* perm, int length, juce::Random& r, float amount)
{
    identity (perm, length);
    if (amount >= 0.999f)
    {
        for (int i = length - 1; i > 0; --i) std::swap (perm[i], perm[r.nextInt (i + 1)]);
        return;
    }
    const int swaps = juce::jmax (1, juce::roundToInt (amount * (float) length));
    for (int k = 0; k < swaps; ++k)
    {
        const int i = r.nextInt (length);
        int j = r.nextInt (length - 1);
        if (j >= i) ++j;
        std::swap (perm[i], perm[j]);
    }
}

template <typename T>
static void scrambleLane (Pattern& p, int length, juce::Random& r, float amount, std::atomic<T> Step::* field)
{
    int perm[kMaxSteps];
    scramblePerm (perm, length, r, amount);
    T vals[kMaxSteps];
    for (int j = 0; j < length; ++j) vals[j] = (p[perm[j]].*field).load();
    for (int j = 0; j < length; ++j) (p[j].*field).store (vals[j]);
}

void mutate (Pattern& p, int length, int /*loadedMask*/, juce::Random& r, float amount)
{
    // Every lane is scrambled on its own: a ratchet, pitch, gate... can land on any step,
    // independent of what the other lanes do. Amount = how scrambled (1 = fully).
    length = clampLen (length);
    if (amount <= 0.0f || length < 2) return;

    // Slot lane: loop(s) + the audio chunk they play travel together, so the chops really move.
    {
        int perm[kMaxSteps];
        scramblePerm (perm, length, r, amount);
        int slot[kMaxSteps], layers[kMaxSteps], from[kMaxSteps];
        for (int j = 0; j < length; ++j)
        {
            const auto& st = p[perm[j]];
            slot[j] = st.slot.load();
            layers[j] = st.layers.load();
            const int o = st.origin.load();
            from[j] = o >= 0 ? o : perm[j];
        }
        for (int j = 0; j < length; ++j)
        {
            p[j].slot = slot[j];
            p[j].layers = layers[j];
            p[j].origin = from[j] == j ? -1 : from[j];
        }
    }
    scrambleLane (p, length, r, amount, &Step::offset);
    scrambleLane (p, length, r, amount, &Step::pitch);
    scrambleLane (p, length, r, amount, &Step::reverse);
    scrambleLane (p, length, r, amount, &Step::ratchet);
    scrambleLane (p, length, r, amount, &Step::prob);
    scrambleLane (p, length, r, amount, &Step::gate);
    scrambleLane (p, length, r, amount, &Step::gain);

    // FX matrix: each effect row scrambled on its own
    for (int f = 0; f < kNumFx; ++f)
    {
        int perm[kMaxSteps];
        scramblePerm (perm, length, r, amount);
        bool bits[kMaxSteps];
        for (int j = 0; j < length; ++j) bits[j] = (p[perm[j]].fxMask.load() & (1 << f)) != 0;
        for (int j = 0; j < length; ++j)
        {
            const int m = p[j].fxMask.load();
            p[j].fxMask = bits[j] ? (m | (1 << f)) : (m & ~(1 << f));
        }
    }
}

void everything (Pattern& p, int length, int loadedMask, juce::Random& r, bool poly)
{
    slots (p, length, loadedMask, r, 0.12f, poly);
    offsets (p, length, r);
    reverse (p, length, r, 0.15f);
    ratchets (p, length, r);
    probability (p, length, r);
    gates (p, length, r);
    gains (p, length, r);
    pitches (p, length, r, 0.2f);
    fxMatrix (p, length, r);
}

void resetToSlot (Pattern& p, int slot)
{
    for (int i = 0; i < kMaxSteps; ++i) p[i].setDefault (slot);
}
} // namespace pl::rnd
