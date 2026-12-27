#pragma once
#ifndef GAMECORE_H
#define GAMECORE_H

// Rules and drawing for Glow Trail and the solo games (Simon Tilts, Firefly Catcher, Hexa Dodge).
//
// Nothing here depends on Arduino, FastLED or the sensors, so the same code can be compiled and tested off the device.
// games.h adapts it to the Pattern interface. Games advance in fixed steps, so they play the same at any framerate.
//
// Coordinates are in pixel pitches from the center pixel, x right and y DOWN the panel. A "wedge" is one of the six triangles
// between the spokes, numbered clockwise from the lower right. Drawing is integer math: the RP2040 has no FPU.

#include <stdint.h>
#include <string.h>
#include <math.h>

namespace hexagames {

constexpr int kPixels = 271;
constexpr int kRing = 54;      // pixels around the rim
constexpr int kRadius = 9;     // shell number of the rim
constexpr int kUnits = 64;     // integer coordinate units per pixel pitch
constexpr float kRoot3Over2 = 0.8660254f;
constexpr uint8_t kNoWedge = 0xFF;

struct Rgb { uint8_t r, g, b; };
constexpr Rgb kWhite = {255, 255, 255};
constexpr Rgb kUnlitRim = {52, 60, 90};

struct Vec { float x = 0, y = 0; };

static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
static inline uint8_t toByte(float v) { return (uint8_t)(clampf(v, 0.f, 1.f) * 255.f); }
static inline uint8_t mul8(uint8_t a, uint8_t b) { return (uint8_t)(((unsigned)a * b + 127) / 255); }
static inline float length(float x, float y) { return sqrtf(x * x + y * y); }

// outward normals of the six sides, in wedge order
constexpr Vec kNormals[6] = {
  {kRoot3Over2, 0.5f}, {0, 1}, {-kRoot3Over2, 0.5f}, {-kRoot3Over2, -0.5f}, {0, -1}, {kRoot3Over2, -0.5f},
};

static inline int wedgeToward(float x, float y) {
  int best = 0;
  float bestDot = -1e9f;
  for (int w = 0; w < 6; ++w) {
    float dot = kNormals[w].x * x + kNormals[w].y * y;
    if (dot > bestDot) { bestDot = dot; best = w; }
  }
  return best;
}

// distance out along the most-violated side
static inline float reach(float x, float y) {
  float r = 0;
  for (const Vec &n : kNormals) {
    float d = n.x * x + n.y * y;
    if (d > r) r = d;
  }
  return r;
}

// fully saturated color, hue in degrees
static inline Rgb hue(int h) {
  h %= 360;
  if (h < 0) h += 360;
  uint8_t up = (uint8_t)((h % 60) * 255 / 60), down = 255 - up;
  switch (h / 60) {
    case 0:  return {255, up, 0};
    case 1:  return {down, 255, 0};
    case 2:  return {0, 255, up};
    case 3:  return {0, down, 255};
    case 4:  return {up, 0, 255};
    default: return {255, 0, down};
  }
}

// score lights change color every ten
static inline int tensHue(int n) {
  static const int hues[6] = {190, 120, 50, 300, 20, 240};
  return hues[(n / 10) % 6];
}

// mulberry32
struct Rng {
  uint32_t state;
  explicit Rng(uint32_t seed) : state(seed) {}
  uint32_t next() {
    state += 0x6D2B79F5u;
    uint32_t t = state;
    t = (t ^ (t >> 15)) * (t | 1u);
    t ^= t + (t ^ (t >> 7)) * (t | 61u);
    return t ^ (t >> 14);
  }
  int below(int n) { return (int)(((uint64_t)next() * (uint32_t)n) >> 32); }
  float unit() { return (next() >> 8) * (1.f / 16777216.f); } // [0, 1)
  float signedUnit() { return unit() * 2 - 1; }
};

// Where every pixel is. Built once from the board's pixel index -> axial (q, r) map, so wiring order doesn't matter here.
struct Panel {
  struct Cell {
    int16_t x, y;   // kUnits per pitch
    int8_t q, r;
    uint8_t shell;  // hex distance from the center
    uint8_t wedge;  // kNoWedge on the spokes and the center
  };
  Cell cells[kPixels];
  uint16_t ring[kRing]; // rim pixels, clockwise from the top left corner
  uint16_t center = 0;

  template<typename AxialForIndex>
  void build(AxialForIndex axialForIndex) {
    static const int8_t steps[6][2] = {{1, 0}, {0, 1}, {-1, 1}, {-1, 0}, {0, -1}, {1, -1}}; // clockwise from the top left corner
    for (int i = 0; i < kPixels; ++i) {
      int q = 0, r = 0;
      axialForIndex(i, q, r);
      Cell &c = cells[i];
      const int s = -q - r;
      const int aq = q < 0 ? -q : q, ar = r < 0 ? -r : r, as = s < 0 ? -s : s;
      c.q = q; c.r = r;
      c.x = (int16_t)lroundf((q + r * 0.5f) * kUnits);
      c.y = (int16_t)lroundf(r * kRoot3Over2 * kUnits);
      c.shell = aq > ar ? (aq > as ? aq : as) : (ar > as ? ar : as);
      c.wedge = (q == 0 || r == 0 || s == 0) ? kNoWedge : wedgeToward(c.x, c.y);
      if (c.shell == 0) center = i;
    }
    int q = 0, r = -kRadius;
    for (int k = 0; k < kRing; ++k) {
      ring[k] = indexAt(q, r);
      q += steps[k / kRadius][0];
      r += steps[k / kRadius][1];
    }
  }
  uint16_t indexAt(int q, int r) const {
    for (int i = 0; i < kPixels; ++i) {
      if (cells[i].q == q && cells[i].r == r) return i;
    }
    return 0;
  }
};

struct Frame {
  Rgb *px;
  void clear() { memset(px, 0, sizeof(Rgb) * kPixels); }
  void set(int i, Rgb c, uint8_t b = 255) { px[i] = {mul8(c.r, b), mul8(c.g, b), mul8(c.b, b)}; }
  void brighten(int i, Rgb c, uint8_t b = 255) {
    Rgb s = {mul8(c.r, b), mul8(c.g, b), mul8(c.b, b)};
    Rgb &d = px[i];
    if (s.r > d.r) d.r = s.r;
    if (s.g > d.g) d.g = s.g;
    if (s.b > d.b) d.b = s.b;
  }
};

// Best results, kept across power cycles by games.h
struct Bests {
  uint32_t simonRounds = 0;
  uint32_t dodgeWalls = 0;
  uint32_t fireflySplitsMS[18] = {0}; // when each catch of the best run happened; last one 0 means no run yet
};

class Game {
public:
  virtual ~Game() {}
  virtual void update(float dt, Vec tilt) = 0; // tilt: the downhill direction, length 0 (level) to 1
  virtual void draw(Frame &f) = 0;
  virtual bool readsNeutral() const { return false; } // true while the way she's holding it should be learned as "level"
  bool bestChanged = false;
protected:
  Game(const Panel &panel, Bests &bests, uint32_t seed) : panel(panel), bests(bests), rng(seed) {}
  const Panel &panel;
  Bests &bests;
  Rng rng;
  float t = 0; // seconds in the current state

  void drawRimBackground(Frame &f) {
    for (uint16_t i : panel.ring) f.set(i, kUnlitRim);
    f.set(panel.center, kWhite, 102);
  }
  uint8_t bestPulse() const { return toByte(.75f + .25f * sinf(t * 6)); }
};

/* ---------- Glow Trail: a ball of light that rolls downhill between springy sides and leaves a fading trail; no score ---------- */

class GlowTrail : public Game {
public:
  GlowTrail(const Panel &p, Bests &b, uint32_t seed) : Game(p, b, seed) {
    memset(life, 0, sizeof(life));
    memset(hues, 0, sizeof(hues));
  }
  Vec pos, vel;
  int bounces = 0;

  void update(float dt, Vec tilt) override {
    t += dt;
    for (float &s : flash) s = s > dt / kFlashSeconds ? s - dt / kFlashSeconds : 0;
    const float pull = hexagames::length(tilt.x, tilt.y) < .06f ? 0 : 20; // ignore a table that isn't quite level
    const float drag = 1 - 1.1f * dt;
    vel.x = (vel.x + tilt.x * pull * dt) * drag;
    vel.y = (vel.y + tilt.y * pull * dt) * drag;
    pos.x += vel.x * dt;
    pos.y += vel.y * dt;
    for (int side = 0; side < 6; ++side) {
      const Vec &n = kNormals[side];
      const float over = n.x * pos.x + n.y * pos.y - kWall;
      if (over <= 0) continue;
      pos.x -= n.x * over;
      pos.y -= n.y * over;
      const float v = n.x * vel.x + n.y * vel.y;
      if (v > 0) { // take out the outward part
        vel.x -= v * n.x;
        vel.y -= v * n.y;
      }
      if (v > 3) { // a real hit rather than resting against the side
        spring(side, v, {tilt.x * pull, tilt.y * pull});
        ++bounces;
        ballHue = (ballHue + 70 + rng.below(70)) % 360;
      }
    }
    leaveTrail((int)(dt * (65535 / kFadeSeconds)));
  }

  void draw(Frame &f) override {
    f.clear();
    const Rgb c = hue(ballHue);
    const float glow = .92f + .08f * sinf(t * 3);
    const int bx = (int)(pos.x * kUnits), by = (int)(pos.y * kUnits);
    for (int i = 0; i < kPixels; ++i) {
      if (life[i]) f.set(i, hue(hues[i]), life[i] >> 8);
      if (panel.cells[i].shell == kRadius) {
        const uint8_t lit = sideLight(panel.cells[i]);
        if (lit) f.brighten(i, c, lit);
      }
      const int32_t dx = panel.cells[i].x - bx, dy = panel.cells[i].y - by, sq = dx * dx + dy * dy;
      if (sq >= kBallSq) continue;
      const uint8_t w = toByte(1.5f - sqrtf((float)sq) / kUnits); // white-hot in the middle
      const Rgb body = {(uint8_t)(c.r + mul8(255 - c.r, w)), (uint8_t)(c.g + mul8(255 - c.g, w)), (uint8_t)(c.b + mul8(255 - c.b, w))};
      f.brighten(i, body, toByte(glow * sqrtf(1 - (float)sq / kBallSq)));
    }
  }

private:
  static constexpr float kFadeSeconds = 3;
  static constexpr float kBounce = .95f;       // speed a hard hit keeps
  static constexpr float kFlashSeconds = .4f;  // how long a side lights up after a hit
  static constexpr float kWall = 7;                                                    // how far out the ball's center can go
  static constexpr int32_t kBallSq = (int32_t)(2.1f * 2.1f * kUnits * kUnits);
  static constexpr int32_t kTrailSq = (int32_t)(1.9f * 1.9f * kUnits * kUnits);
  uint16_t life[kPixels]; // trail brightness, 65535 when fresh
  int16_t hues[kPixels];
  int ballHue = 190;
  float flash[6] = {0};

  // Launch the ball from a side toward the center, hard enough to get there against the current tilt.
  void spring(int side, float hitSpeed, Vec pull) {
    const float d = hexagames::length(pos.x, pos.y); // never 0: the ball is at a side
    const Vec in = {-pos.x / d, -pos.y / d};
    const float against = -(in.x * pull.x + in.y * pull.y);
    float speed = 8 + (against > 0 ? 1.15f * sqrtf(2 * kWall * against) : 0);
    if (hitSpeed * kBounce > speed) speed = hitSpeed * kBounce;
    vel.x = vel.x * .6f + in.x * speed; // some of the sideways motion carries over
    vel.y = vel.y * .6f + in.y * speed;
    flash[side] = 1;
  }
  uint8_t sideLight(const Panel::Cell &cell) const {
    float best = 0;
    for (int side = 0; side < 6; ++side) {
      if (flash[side] > best && kNormals[side].x * cell.x + kNormals[side].y * cell.y > (kRadius * kRoot3Over2 - .1f) * kUnits) best = flash[side];
    }
    return toByte(best);
  }

  void leaveTrail(int fade) {
    const int bx = (int)(pos.x * kUnits), by = (int)(pos.y * kUnits);
    for (int i = 0; i < kPixels; ++i) {
      life[i] = life[i] > fade ? life[i] - fade : 0;
      const int32_t dx = panel.cells[i].x - bx, dy = panel.cells[i].y - by, sq = dx * dx + dy * dy;
      if (sq >= kTrailSq) continue;
      const uint16_t fresh = (uint16_t)((1 - sqrtf((float)sq) / (1.9f * kUnits)) * 65535);
      if (fresh < life[i]) continue;
      life[i] = fresh;
      hues[i] = ballHue;
    }
  }
};

/* ---------- Simon Tilts: repeat a growing color sequence by tilting toward each wedge ---------- */

class SimonTilts : public Game {
public:
  enum State : uint8_t { show, wait, good, bad, score };
  static constexpr int kStartLength = 2;
  static constexpr int kMaxLength = 64;

  SimonTilts(const Panel &p, Bests &b, uint32_t seed) : Game(p, b, seed) { reset(); }

  State state = show;
  uint8_t sequence[kMaxLength];
  int length = 0, index = 0;
  bool armed = false; // has been level since the last pick
  int rounds() const { return length - kStartLength; }
  bool readsNeutral() const override { return state == show; }
  bool confirming() const { return flash > 0; } // blinking to say a pick registered

  void update(float dt, Vec tilt) override {
    t += dt;
    if (flash > 0) flash -= dt;
    switch (state) {
      case show:
        if (t > kLeadIn + length * stepTime()) go(wait);
        break;
      case wait:
        if (index < length) updatePick(dt, tilt);
        else if (flash <= 0) go(good); // let the last pick's blink finish first
        break;
      case good:
        if (t > 1.1f) grow();
        break;
      case bad:
        if (t > 2) go(score);
        break;
      case score:
        if (t > 3.5f) reset();
        break;
    }
  }

  void draw(Frame &f) override {
    f.clear();
    if (state == score) {
      drawScore(f);
      return;
    }
    const int lit = state == show ? showing() : -1;
    // frame constants, so the per-pixel work is integer
    const uint8_t pulse = toByte(.55f + .45f * sinf(t * 9));
    uint8_t ripple[kRadius + 1];
    if (state == good) {
      for (int s = 0; s <= kRadius; ++s) ripple[s] = toByte(.25f + .75f * clampf(1 - fabsf(s - t * 14) / 3.5f, 0, 1));
    }
    const int filled = 1 + (int)(hold * 8);
    for (int i = 0; i < kPixels; ++i) {
      const Panel::Cell &c = panel.cells[i];
      if (c.wedge == kNoWedge) continue;
      uint8_t b = 0;
      switch (state) {
        case show: b = c.wedge == lit ? 255 : 77; break;
        case wait:
          if (flash > 0 && c.wedge == flashWedge) { // a registered pick blinks white while the rest of the board drops back
            f.set(i, kWhite);
            continue;
          }
          b = armed && flash <= 0 ? 107 : 50; // stays dim until the toy is level and ready for the next pick
          if (c.wedge == pick && c.shell <= filled) b = 255;
          break;
        case good: b = ripple[c.shell]; break;
        case bad: b = c.wedge == sequence[index] ? pulse : 0; break;
        default: break;
      }
      f.set(i, color(c.wedge), b);
    }
    if (state == wait && armed && flash <= 0) f.set(panel.center, kWhite, toByte(.6f + .35f * sinf(t * 5)));
  }

private:
  static constexpr float kLeadIn = .6f;
  static constexpr float kConfirm = .18f;
  int pick = -1, flashWedge = -1;
  float hold = 0, flash = 0;

  static Rgb color(int wedge) {
    static const Rgb colors[6] = {{255, 0, 0}, {255, 220, 0}, {0, 255, 0}, {0, 210, 255}, {70, 70, 255}, {255, 0, 190}};
    return colors[wedge];
  }
  void go(State s) { state = s; t = 0; }
  void reset() {
    length = 0;
    grow();
    grow();
  }
  void grow() {
    if (length < kMaxLength) {
      int w;
      do {
        w = rng.below(6);
      } while (length > 0 && w == sequence[length - 1]);
      sequence[length++] = w;
    }
    index = 0;
    hold = 0;
    flash = 0;
    pick = -1;
    armed = false;
    go(show);
  }
  float stepTime() const {
    float s = .74f - length * .06f;
    return s < .3f ? .3f : s;
  }
  int showing() const {
    const float since = t - kLeadIn, step = stepTime();
    if (since < 0) return -1;
    const int i = (int)(since / step);
    return (i < length && since - i * step < step * .72f) ? sequence[i] : -1;
  }
  void updatePick(float dt, Vec tilt) {
    const float amount = length_(tilt);
    if (amount < .25f) {
      armed = true;
      hold = 0;
      pick = -1;
    } else if (armed && amount > .4f) {
      const int w = wedgeToward(tilt.x, tilt.y);
      if (w != pick) {
        pick = w;
        hold = 0;
      }
      hold += dt / .5f;
      if (hold < 1) return;
      armed = false;
      hold = 0;
      pick = -1;
      if (w == sequence[index]) {
        flash = kConfirm;
        flashWedge = w;
        ++index;
      } else {
        if ((uint32_t)rounds() > bests.simonRounds) {
          bests.simonRounds = rounds();
          bestChanged = true;
        }
        go(bad);
      }
    } else if (armed) {
      hold = 0;
    }
  }
  static float length_(Vec v) { return hexagames::length(v.x, v.y); }
  void drawScore(Frame &f) {
    drawRimBackground(f);
    int n = (int)(t / .18f);
    if (n > rounds()) n = rounds();
    if (n > 13) n = 13;
    for (int k = 0; k < n; ++k) {
      for (int j = 0; j < 3; ++j) f.set(panel.ring[k * 4 + j], hue(k * 28));
    }
    if (bests.simonRounds) f.set(panel.ring[(bests.simonRounds > 13 ? 13 : bests.simonRounds) * 4 - 1], kWhite, bestPulse());
  }
};

/* ---------- Firefly Catcher: roll the ball into 18 fireflies, racing the best run ---------- */

class FireflyCatcher : public Game {
public:
  enum State : uint8_t { ready, play, win, score };
  static constexpr int kGoal = 18;
  static constexpr int kFlies = 3;

  FireflyCatcher(const Panel &p, Bests &b, uint32_t seed) : Game(p, b, seed) { reset(); }

  struct Fly { float x, y, angle, phase; uint8_t color; };
  State state = ready;
  Fly flies[kFlies];
  Vec pos, vel;
  int caught = 0;
  float time = 0;

  void update(float dt, Vec tilt) override {
    t += dt;
    for (Wave &w : waves) {
      if (w.age >= 0 && (w.age += dt) > .8f) w.age = -1;
    }
    switch (state) {
      case win:
        if (t > 4) {
          go(score);
        } else if (t < 3.2f && (int)(t * 3.2f) != (int)((t - dt) * 3.2f)) {
          float x = rng.signedUnit() * 5, y = rng.signedUnit() * 5;
          addWave(x, y, rng.below(kColors));
        }
        return;
      case score:
        if (t > 5.5f) reset();
        return;
      case ready:
        if (t < .5f || hexagames::length(tilt.x, tilt.y) < .15f) return;
        go(play); // the clock starts on the first tilt
        break;
      case play: break;
    }
    time += dt;
    roll(dt, tilt);
    for (int i = 0; i < kFlies; ++i) {
      Fly &fly = flies[i];
      wander(fly, dt);
      const float dx = fly.x - pos.x, dy = fly.y - pos.y;
      if (dx * dx + dy * dy < 1.8f * 1.8f) {
        ballColor = fly.color;
        colors[caught] = fly.color;
        splits[caught++] = (uint32_t)(time * 1000);
        addWave(fly.x, fly.y, fly.color);
        if (caught == kGoal) {
          finish();
          return;
        }
        spawn(i, kFlies);
      }
    }
  }

  void draw(Frame &f) override {
    f.clear();
    if (state == score) {
      drawScore(f);
      return;
    }
    drawRim(f);
    if (state != win) {
      for (const Fly &fly : flies) drawFly(f, fly);
    }
    for (const Wave &w : waves) {
      if (w.age >= 0) drawWave(f, w);
    }
    if (state != win) drawBall(f);
  }

  // rim light the best run had reached by now, -1 without one
  int ghost() const {
    if (!bests.fireflySplitsMS[kGoal - 1]) return -1;
    const uint32_t now = (uint32_t)(time * 1000);
    uint32_t from = 0;
    for (int k = 0; k < kGoal; ++k) {
      const uint32_t to = bests.fireflySplitsMS[k];
      if (now < to) return k * 3 + (int)((now - from) * 3 / (to - from));
      from = to;
    }
    return kRing - 1;
  }

private:
  static constexpr int kColors = 5;
  static constexpr uint8_t kBallWhite = 0xFF;
  struct Wave { float x = 0, y = 0, age = -1; uint8_t color = 0; };
  Wave waves[4];
  uint8_t nextWave = 0;
  uint8_t colors[kGoal];
  uint32_t splits[kGoal];
  uint8_t ballColor = kBallWhite;

  static Rgb flyColor(int c) {
    static const Rgb list[kColors] = {{255, 190, 0}, {0, 255, 90}, {255, 40, 150}, {0, 190, 255}, {190, 60, 255}};
    return list[c];
  }
  void go(State s) { state = s; t = 0; }
  void reset() {
    go(ready);
    pos = Vec();
    vel = Vec();
    caught = 0;
    time = 0;
    ballColor = kBallWhite;
    for (Wave &w : waves) w.age = -1;
    for (int i = 0; i < kFlies; ++i) spawn(i, i);
  }
  void addWave(float x, float y, int color) {
    Wave &w = waves[nextWave];
    nextWave = (nextWave + 1) % 4;
    w.x = x; w.y = y; w.age = 0; w.color = color;
  }
  // place fly i away from the ball and the other flies, in a color none of them has. Only the first `live` flies exist.
  void spawn(int i, int live) {
    float x = 0, y = 0;
    for (int tries = 0; tries < 200; ++tries) {
      x = rng.signedUnit() * 6.5f;
      y = rng.signedUnit() * 6;
      if (reach(x, y) > 5.6f || hexagames::length(x - pos.x, y - pos.y) < 5) continue;
      bool clear = true;
      for (int k = 0; k < live; ++k) {
        if (k != i && hexagames::length(flies[k].x - x, flies[k].y - y) < 4) clear = false;
      }
      if (clear) break;
    }
    int color;
    bool taken;
    do {
      color = rng.below(kColors);
      taken = false;
      for (int k = 0; k < live; ++k) taken |= (k != i && flies[k].color == color);
    } while (taken);
    flies[i] = {x, y, rng.unit() * 6.283f, rng.unit() * 6.283f, (uint8_t)color};
  }
  void roll(float dt, Vec tilt) {
    const float drag = 1 - 1.3f * dt;
    vel.x = (vel.x + tilt.x * 24 * dt) * drag;
    vel.y = (vel.y + tilt.y * 24 * dt) * drag;
    pos.x += vel.x * dt;
    pos.y += vel.y * dt;
    for (const Vec &n : kNormals) {
      const float over = n.x * pos.x + n.y * pos.y - 6.3f;
      if (over <= 0) continue;
      pos.x -= n.x * over;
      pos.y -= n.y * over;
      const float v = n.x * vel.x + n.y * vel.y;
      if (v > 0) {
        vel.x -= 1.5f * v * n.x;
        vel.y -= 1.5f * v * n.y;
      }
    }
  }
  void wander(Fly &fly, float dt) {
    fly.angle += (rng.unit() - .5f) * dt * 8;
    const float x = fly.x + cosf(fly.angle) * dt * .9f, y = fly.y + sinf(fly.angle) * dt * .9f;
    if (reach(x, y) < 6) {
      fly.x = x;
      fly.y = y;
    } else {
      fly.angle += 3.14159f;
    }
  }
  void finish() {
    const uint32_t best = bests.fireflySplitsMS[kGoal - 1];
    if (!best || splits[kGoal - 1] < best) {
      memcpy(bests.fireflySplitsMS, splits, sizeof(splits));
      bestChanged = true;
    }
    go(win);
  }

  void drawRim(Frame &f) {
    const int g = state == win ? -1 : ghost();
    const int spin = (int)(t * 160);
    for (int k = 0; k < kRing; ++k) {
      if (state == win) f.set(panel.ring[k], hue(k * 360 / kRing + spin));
      else if (k == g) f.set(panel.ring[k], kWhite);
      else if (k / 3 < caught) f.set(panel.ring[k], flyColor(colors[k / 3]), 158);
      else f.set(panel.ring[k], kUnlitRim);
    }
  }
  void drawFly(Frame &f, const Fly &fly) {
    const int fx = (int)(fly.x * kUnits), fy = (int)(fly.y * kUnits);
    int nearest = 0;
    int32_t nearestSq = INT32_MAX;
    for (int i = 0; i < kPixels; ++i) {
      const int32_t dx = panel.cells[i].x - fx, dy = panel.cells[i].y - fy, sq = dx * dx + dy * dy;
      if (sq < nearestSq) { nearestSq = sq; nearest = i; }
    }
    const float b = .86f + .14f * sinf(t * 3.2f + fly.phase);
    const uint8_t core = toByte(b), halo = toByte(.3f + (b - .72f) * 1.4f);
    const Panel::Cell &c = panel.cells[nearest];
    for (int i = 0; i < kPixels; ++i) {
      const int dq = panel.cells[i].q - c.q, dr = panel.cells[i].r - c.r, ds = -dq - dr;
      if (dq < -1 || dq > 1 || dr < -1 || dr > 1 || ds < -1 || ds > 1) continue;
      f.brighten(i, flyColor(fly.color), i == nearest ? core : halo);
    }
  }
  void drawWave(Frame &f, const Wave &w) {
    const int wx = (int)(w.x * kUnits), wy = (int)(w.y * kUnits);
    const float radius = w.age * 11, fade = 1 - w.age / .85f;
    const float inner = radius > 1.5f ? radius - 1.5f : 0, outer = radius + 1.5f;
    const int32_t innerSq = (int32_t)(inner * inner * kUnits * kUnits), outerSq = (int32_t)(outer * outer * kUnits * kUnits);
    for (int i = 0; i < kPixels; ++i) {
      if (state != win && panel.cells[i].shell == kRadius) continue; // the rim is the score
      const int32_t dx = panel.cells[i].x - wx, dy = panel.cells[i].y - wy, sq = dx * dx + dy * dy;
      if (sq < innerSq || sq > outerSq) continue;
      const float d = sqrtf((float)sq) / kUnits;
      f.brighten(i, flyColor(w.color), toByte((1 - fabsf(d - radius) / 1.5f) * fade));
    }
  }
  void drawBall(Frame &f) {
    const int bx = (int)(pos.x * kUnits), by = (int)(pos.y * kUnits);
    const Rgb base = ballColor == kBallWhite ? kWhite : flyColor(ballColor);
    const float glow = state == ready ? .8f + .2f * sinf(t * 5) : 1;
    constexpr int32_t kEdgeSq = (int32_t)(2.1f * kUnits * 2.1f * kUnits);
    for (int i = 0; i < kPixels; ++i) {
      if (panel.cells[i].shell == kRadius) continue;
      const int32_t dx = panel.cells[i].x - bx, dy = panel.cells[i].y - by, sq = dx * dx + dy * dy;
      if (sq >= kEdgeSq) continue;
      const uint8_t hot = toByte(1.3f - sqrtf((float)sq) / kUnits);
      const Rgb c = {(uint8_t)(base.r + mul8(255 - base.r, hot)), (uint8_t)(base.g + mul8(255 - base.g, hot)), (uint8_t)(base.b + mul8(255 - base.b, hot))};
      f.set(i, c, toByte(sqrtf(1 - (float)sq / kEdgeSq) * glow));
    }
  }
  // one light per second, starting a second lap after 54, with the best time in white
  void drawScore(Frame &f) {
    drawRimBackground(f);
    int n = (int)(t * 30);
    if (n > (int)time) n = (int)time;
    if (n > 2 * kRing) n = 2 * kRing;
    for (int k = 0; k < n; ++k) {
      if (k == kRing) {
        for (uint16_t i : panel.ring) f.set(i, kWhite, 102);
      }
      f.set(panel.ring[k % kRing], hue(tensHue(k)));
    }
    int best = (int)(bests.fireflySplitsMS[kGoal - 1] / 1000);
    if (best > 2 * kRing) best = 2 * kRing;
    f.set(panel.ring[best > 0 ? (best - 1) % kRing : 0], kWhite, bestPulse());
  }
};

/* ---------- Hexa Dodge: slip through the gap in each closing wall ---------- */

class HexaDodge : public Game {
public:
  enum State : uint8_t { ready, play, hit, score };
  static constexpr int kWalls = 3;
  static constexpr float kLane = 3.4641016f; // center to the middle of a side, four shells out

  HexaDodge(const Panel &p, Bests &b, uint32_t seed) : Game(p, b, seed) { reset(); }

  struct Wall { float r = 0; uint8_t gap = 0; bool done = false, live = false; int number = 0; };
  State state = ready;
  Wall walls[kWalls];
  Vec pos;
  int dodged = 0;
  bool readsNeutral() const override { return state == ready; }

  const Wall *nextWall() const {
    const Wall *next = nullptr;
    for (const Wall &w : walls) {
      if (w.live && !w.done && (!next || w.r < next->r)) next = &w;
    }
    return next;
  }

  void update(float dt, Vec tilt) override {
    t += dt;
    if (state == hit) {
      if (t > 1.5f) go(score);
      return;
    }
    if (state == score) {
      if (t > 4.5f) reset();
      return;
    }
    Vec target;
    if (hexagames::length(tilt.x, tilt.y) > .3f) {
      const Vec &n = kNormals[wedgeToward(tilt.x, tilt.y)];
      target.x = n.x * kLane;
      target.y = n.y * kLane;
    }
    const float ease = clampf(16 * dt, 0, 1);
    pos.x += (target.x - pos.x) * ease;
    pos.y += (target.y - pos.y) * ease;
    if (state == ready) {
      if (t > 1) {
        go(play);
        spawn();
      }
      return;
    }
    float outermost = 0;
    const float travel = speed() * dt;
    for (Wall &w : walls) {
      if (!w.live) continue;
      w.r -= travel;
      if (!w.done && w.r <= 4.5f) {
        if (lane() != w.gap) {
          lose(w);
          return;
        }
        w.done = true;
        ++dodged;
      }
      if (w.r <= .5f) w.live = false;
      else if (w.r > outermost) outermost = w.r;
    }
    if (outermost < 3.5f) spawn();
  }

  void draw(Frame &f) override {
    f.clear();
    if (state == score) {
      drawScore(f);
      return;
    }
    if (state == hit) {
      drawWall(f, hitWall, 153);
      drawBlast(f);
      drawPlayer(f, {255, 0, 0}, toByte(1.4f - t));
      return;
    }
    for (const Wall &w : walls) {
      if (w.live) drawWall(f, w, 255);
    }
    drawPlayer(f, kWhite, state == ready ? toByte(.7f + .3f * sinf(t * 6)) : 255);
  }

private:
  Wall hitWall;
  int gap = 0, made = 0;

  void go(State s) { state = s; t = 0; }
  void reset() {
    go(ready);
    dodged = 0;
    made = 0;
    pos = Vec();
    for (Wall &w : walls) w.live = false;
    gap = rng.below(6);
  }
  float speed() const { // shells per second
    const float s = 3.8f + dodged * .14f;
    return s > 18 ? 18 : s;
  }
  int lane() const { return hexagames::length(pos.x, pos.y) > 2.2f ? wedgeToward(pos.x, pos.y) : -1; }
  void spawn() {
    for (Wall &w : walls) {
      if (w.live) continue;
      gap = (gap + (made < 5 ? (rng.below(2) ? 5 : 1) : 1 + rng.below(5))) % 6; // the first few gaps are next door
      w.r = 10;
      w.gap = gap;
      w.done = false;
      w.live = true;
      w.number = made++;
      return;
    }
  }
  void lose(const Wall &w) {
    hitWall = w;
    if ((uint32_t)dodged > bests.dodgeWalls) {
      bests.dodgeWalls = dodged;
      bestChanged = true;
    }
    go(hit);
  }
  void drawWall(Frame &f, const Wall &w, uint8_t b) {
    const int shell = (int)(w.r + .5f);
    const Rgb c = hue(tensHue(w.number));
    const uint8_t trail = mul8(b, 115);
    const bool guide = w.number < 3 && !w.done && state == play; // the first three walls show the way
    for (int i = 0; i < kPixels; ++i) {
      const Panel::Cell &cell = panel.cells[i];
      if (cell.wedge == w.gap) {
        if (guide && cell.shell < shell) f.brighten(i, c, 77);
      } else if (cell.shell == shell) {
        f.brighten(i, c, b);
      } else if (cell.shell == shell + 1) {
        f.brighten(i, c, trail);
      }
    }
  }
  void drawPlayer(Frame &f, Rgb c, uint8_t b) {
    const int px = (int)(pos.x * kUnits), py = (int)(pos.y * kUnits);
    constexpr int32_t kEdgeSq = (int32_t)(1.35f * kUnits * 1.35f * kUnits), kCoreSq = (int32_t)(.6f * kUnits * .6f * kUnits);
    for (int i = 0; i < kPixels; ++i) {
      const int32_t dx = panel.cells[i].x - px, dy = panel.cells[i].y - py, sq = dx * dx + dy * dy;
      if (sq < kEdgeSq) f.set(i, c, sq < kCoreSq ? b : mul8(b, 184));
    }
  }
  void drawBlast(Frame &f) {
    const int px = (int)(pos.x * kUnits), py = (int)(pos.y * kUnits);
    const float radius = t * 13, fade = clampf(1.3f - t, 0, 1);
    const float inner = radius > 2.5f ? radius - 2.5f : 0, outer = radius + 2.5f;
    const int32_t innerSq = (int32_t)(inner * inner * kUnits * kUnits), outerSq = (int32_t)(outer * outer * kUnits * kUnits);
    for (int i = 0; i < kPixels; ++i) {
      const int32_t dx = panel.cells[i].x - px, dy = panel.cells[i].y - py, sq = dx * dx + dy * dy;
      if (sq < innerSq || sq > outerSq) continue;
      f.brighten(i, {255, 30, 0}, toByte((1 - fabsf(sqrtf((float)sq) / kUnits - radius) / 2.5f) * fade));
    }
  }
  // one light per wall, with the best score in white
  void drawScore(Frame &f) {
    drawRimBackground(f);
    int n = (int)(t / .05f);
    if (n > dodged) n = dodged;
    if (n > kRing) n = kRing;
    for (int k = 0; k < n; ++k) f.set(panel.ring[k], hue(tensHue(k)));
    if (bests.dodgeWalls) f.set(panel.ring[(bests.dodgeWalls > kRing ? kRing : bests.dodgeWalls) - 1], kWhite, bestPulse());
  }
};

} // namespace hexagames

#endif // GAMECORE_H
