#pragma once
#ifndef GAMES_H
#define GAMES_H

// Solo games as patterns. The rules and drawing are in gamecore.h; this feeds them tilt, time and pixels.

#include "patterns.h"
#include "gamecore.h"
#include "gamestore.h"

static_assert(LED_COUNT == hexagames::kPixels, "the games are drawn for the 271-pixel hexa");
static_assert(sizeof(CRGB) == sizeof(hexagames::Rgb), "games draw straight into the CRGB buffer");

static hexagames::Bests gameBests;

static const hexagames::Panel &gamePanel() {
  static hexagames::Panel panel;
  static bool built = false;
  if (!built) {
    built = true;
    panel.build([](int i, int &q, int &r) {
      Axial ax = axial.axialFromPixelIndex(i);
      q = ax.q();
      r = ax.r();
    });
    gameStoreRead(&gameBests);
  }
  return panel;
}

template<class GameType>
class GamePattern : public Pattern {
  static constexpr uint32_t kStepMicros = 1000000 / 120;
  static constexpr float kStepSeconds = kStepMicros * 1e-6f;
  static constexpr uint32_t kMaxBacklogMicros = 100000; // after a stall, drop time rather than fast-forward the game
  static constexpr float kTiltScale = 2.4f;             // full tilt at about 25 degrees
  static constexpr float kNeutralTau = 0.3f;            // s; how fast a new way of holding it is learned as level
  static constexpr float kMaxNeutralG = 0.7f;           // about 45 degrees; steeper than that isn't a playing position

  GameType game;
  hexagames::Vec neutral;
  bool haveNeutral = false;
  uint32_t lastMicros = 0, backlog = 0;

  hexagames::Vec readTilt(float elapsed) {
    // gravityG reads as the direction things fall across the panel, y up; the games use y down
    const vectorf &g = MotionManager::motionFrame.gravityG;
    const float x = g.x, y = -g.y;
    if (game.readsNeutral()) {
      const float k = haveNeutral ? min(1.0f, elapsed / kNeutralTau) : 1.0f;
      haveNeutral = true;
      neutral.x += (x - neutral.x) * k;
      neutral.y += (y - neutral.y) * k;
      const float len = hexagames::length(neutral.x, neutral.y);
      if (len > kMaxNeutralG) {
        neutral.x *= kMaxNeutralG / len;
        neutral.y *= kMaxNeutralG / len;
      }
    }
    hexagames::Vec tilt;
    tilt.x = (x - neutral.x) * kTiltScale;
    tilt.y = (y - neutral.y) * kTiltScale;
    const float len = hexagames::length(tilt.x, tilt.y);
    if (len > 1) {
      tilt.x /= len;
      tilt.y /= len;
    }
    return tilt;
  }

public:
  GamePattern() : game(gamePanel(), gameBests, micros() ^ ((uint32_t)random16() << 16)) {
    fc.takeFPSAssertion(); // the main loop drops to 10fps on a black frame, which would be felt
  }
  ~GamePattern() {
    fc.releaseFPSAssertion();
  }

  void update() {
    const uint32_t now = micros();
    const uint32_t elapsed = lastMicros ? min(now - lastMicros, kMaxBacklogMicros) : kStepMicros;
    lastMicros = now;
    backlog = min(backlog + elapsed, kMaxBacklogMicros);
    if (backlog < kStepMicros) return; // nothing moved; the last frame is still in ctx

    const hexagames::Vec tilt = readTilt(backlog * 1e-6f);
    while (backlog >= kStepMicros) {
      backlog -= kStepMicros;
      game.update(kStepSeconds, tilt);
    }
    hexagames::Frame frame = {reinterpret_cast<hexagames::Rgb *>(&ctx.leds[0])};
    game.draw(frame);

    if (game.bestChanged) {
      game.bestChanged = false;
      const bool ok = gameStoreWrite(gameBests);
      logf("%s: new best, %s", description(), ok ? "saved" : "SAVE FAILED");
    }
  }
};

class GlowTrailPattern : public GamePattern<hexagames::GlowTrail> {
public:
  const char *description() { return "GlowTrail"; }
};

class SimonTiltsPattern : public GamePattern<hexagames::SimonTilts> {
public:
  const char *description() { return "SimonTilts"; }
};

class FireflyCatcherPattern : public GamePattern<hexagames::FireflyCatcher> {
public:
  const char *description() { return "FireflyCatcher"; }
};

class HexaDodgePattern : public GamePattern<hexagames::HexaDodge> {
public:
  const char *description() { return "HexaDodge"; }
};

#endif // GAMES_H
