// Calibration runs: 1 s settle, then averaging (10 s of pink noise, or 5 s of silence for the noise floor),
// then finish() or finish_silence(). Pure state machine; the caller owns the DSP (flat curve while running,
// averages reset on ResetAverages).
#pragma once
#include <cstdint>

#include "eq.h"

class Calibrator {
 public:
  enum class State { Idle, Running, Done, Error };
  enum class Step { None, ResetAverages, Finish };
  enum class Mode { Pink, Silence };
  static constexpr uint32_t kSettleMs = 1000;
  static constexpr uint32_t kMeasureMs = 10000;
  static constexpr uint32_t kSilenceMs = 5000;

  void start(uint32_t nowMs, Mode mode = Mode::Pink);
  void cancel();
  Step update(uint32_t nowMs);
  // Call on Step::Finish of a pink run. Returns true and fills outCalDb on success; otherwise state() is
  // Error. noiseFloor: see compute_calibration.
  bool finish(const float bandEnergy[kBands], float inputPeak, float outCalDb[kBands],
              const float* noiseFloor = nullptr);
  // Call on Step::Finish of a silence run. Returns false (state() Error) if the input clipped.
  bool finish_silence(float inputPeak);

  State state() const { return state_; }
  Mode mode() const { return mode_; }
  float progress(uint32_t nowMs) const;  // 0..1 while running
  const char* message() const { return message_; }

 private:
  uint32_t measure_ms() const { return mode_ == Mode::Silence ? kSilenceMs : kMeasureMs; }

  State state_ = State::Idle;
  Mode mode_ = Mode::Pink;
  bool averaging_ = false;
  uint32_t startMs_ = 0;
  char message_[112] = "";
};
