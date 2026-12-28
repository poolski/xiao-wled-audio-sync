// Pink-noise calibration run: 1 s settle, then 10 s of band-energy averaging, then compute_calibration.
// Pure state machine; the caller owns the DSP (flat curve while running, averages reset on ResetAverages).
#pragma once
#include <cstdint>

#include "eq.h"

class Calibrator {
 public:
  enum class State { Idle, Running, Done, Error };
  enum class Step { None, ResetAverages, Finish };
  static constexpr uint32_t kSettleMs = 1000;
  static constexpr uint32_t kMeasureMs = 10000;

  void start(uint32_t nowMs);
  void cancel();
  Step update(uint32_t nowMs);
  // Call on Step::Finish. Returns true and fills outCalDb on success; otherwise state() is Error.
  bool finish(const float bandEnergy[kBands], float inputPeak, float outCalDb[kBands]);

  State state() const { return state_; }
  float progress(uint32_t nowMs) const;  // 0..1 while running
  const char* message() const { return message_; }

 private:
  State state_ = State::Idle;
  bool averaging_ = false;
  uint32_t startMs_ = 0;
  const char* message_ = "";
};
