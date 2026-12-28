#include "calibrator.h"

#include <algorithm>

void Calibrator::start(uint32_t nowMs) {
  state_ = State::Running;
  averaging_ = false;
  startMs_ = nowMs;
  message_ = "Measuring";
}

void Calibrator::cancel() {
  state_ = State::Idle;
  message_ = "";
}

Calibrator::Step Calibrator::update(uint32_t nowMs) {
  if (state_ != State::Running) return Step::None;
  const uint32_t t = nowMs - startMs_;
  if (!averaging_ && t >= kSettleMs) {
    averaging_ = true;
    return Step::ResetAverages;
  }
  if (averaging_ && t >= kSettleMs + kMeasureMs) {
    state_ = State::Idle;  // finish() sets Done or Error
    return Step::Finish;
  }
  return Step::None;
}

bool Calibrator::finish(const float bandEnergy[kBands], float inputPeak, float outCalDb[kBands]) {
  switch (compute_calibration(bandEnergy, inputPeak, outCalDb)) {
    case CalResult::Ok:
      state_ = State::Done;
      message_ = "Calibrated";
      return true;
    case CalResult::TooQuiet:
      state_ = State::Error;
      message_ = "Too quiet: play the pink noise louder or move the speaker closer";
      return false;
    case CalResult::Clipping:
    default:
      state_ = State::Error;
      message_ = "Too loud: the microphone clipped; turn the pink noise down";
      return false;
  }
}

float Calibrator::progress(uint32_t nowMs) const {
  if (state_ != State::Running) return state_ == State::Done ? 1.0f : 0.0f;
  return std::clamp((float)(nowMs - startMs_) / (float)(kSettleMs + kMeasureMs), 0.0f, 1.0f);
}
