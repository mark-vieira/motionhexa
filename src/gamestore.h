#pragma once
#ifndef GAMESTORE_H
#define GAMESTORE_H

// Persistent best results for the solo games. Shares the EEPROM library's flash sector with the compass calibration, which owns
// the front of it: see kPersistStoreSize in compassstore.h.

#include <Arduino.h>
#include <EEPROM.h>
#include "compassstore.h"
#include "gamecore.h"

struct GameBestsRecord {
  uint32_t magic;
  uint32_t version;
  hexagames::Bests bests;
  uint32_t checksum; // sum of all preceding 32-bit words
};

static constexpr uint32_t kGameStoreMagic = 0x474D4231; // 'GMB1'
static constexpr uint32_t kGameStoreVersion = 1;
static constexpr size_t kGameStoreOffset = 128;
static_assert(sizeof(CompassBiasRecord) <= kGameStoreOffset, "compass record overlaps the game record");
static_assert(kGameStoreOffset + sizeof(GameBestsRecord) <= kPersistStoreSize, "game record doesn't fit in the store");

static inline uint32_t gameStoreChecksum(const GameBestsRecord &rec) {
  const uint32_t *w = reinterpret_cast<const uint32_t *>(&rec);
  uint32_t sum = 0;
  for (size_t i = 0; i < offsetof(GameBestsRecord, checksum) / sizeof(uint32_t); ++i) {
    sum += w[i];
  }
  return sum;
}

static inline bool gameStoreRead(hexagames::Bests *out) {
  GameBestsRecord rec;
  memcpy(&rec, _EEPROM_start + kGameStoreOffset, sizeof(rec));
  if (rec.magic != kGameStoreMagic || rec.version != kGameStoreVersion || rec.checksum != gameStoreChecksum(rec)) return false;
  *out = rec.bests;
  return true;
}

// CORE0 ONLY, and it parks core1 for ~50ms, so only call it between rounds.
static inline bool gameStoreWrite(const hexagames::Bests &bests) {
  GameBestsRecord rec;
  rec.magic = kGameStoreMagic;
  rec.version = kGameStoreVersion;
  rec.bests = bests;
  rec.checksum = gameStoreChecksum(rec);
  EEPROM.begin(kPersistStoreSize);
  EEPROM.put(kGameStoreOffset, rec);
  return EEPROM.commit();
}

#endif // GAMESTORE_H
