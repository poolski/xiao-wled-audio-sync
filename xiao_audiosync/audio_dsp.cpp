// Port of the sender side of WLED's AudioReactive usermod, v16.0.1
// (usermods/audioreactive/audio_reactive.cpp: runMicFilter, FFTcode integer path (as on the ESP32-C3,
// plus block scaling) with flat-top window,
// 22050 Hz band mapping, postProcessFFTResults, detectSamplePeak, getSample, agcAvg).
// WLED is licensed under the EUPL-1.2. https://github.com/wled/WLED
//
// Changes from WLED: one instance instead of globals; time comes from the sample count; the volume
// filters run in 2 ms steps per block (as WLED's main loop does); the spectrum EQ multiplies the FFT bins
// before the band mapping, while peak detection, FFT_Magnitude and FFT_MajorPeak use the bins before the EQ.
#include "audio_dsp.h"

#include "fft_int.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
constexpr float kPi = 3.14159265358979f;
static_assert(kBins == AudioDsp::kBlock / 2, "EQ curve covers the useful FFT half");
constexpr float kFftDownscale = 0.46f;  // flat-top window @ 22 kHz
constexpr bool kLimiterOn = true;
constexpr float kLog256 = 5.54517744f;  // WLED LOG_256
constexpr uint8_t kMaxVol = 31;
constexpr uint8_t kBinNum = 8;
constexpr unsigned long kPeakDelayMs = 50;
constexpr int kSampleRateInt = 22050;

constexpr float kFftResultPink[kBands] = {1.70f, 1.71f, 1.73f, 1.78f, 1.68f, 1.56f, 1.55f, 1.63f,
                                          1.79f, 1.62f, 1.80f, 2.06f, 2.47f, 3.35f, 6.83f, 9.55f};

// AGC presets: normal, vivid, lazy
constexpr double kAgcSampleDecay[3] = {0.9994f, 0.9985f, 0.9997f};
constexpr float kAgcZoneLow[3] = {32, 28, 36};
constexpr float kAgcZoneHigh[3] = {240, 240, 248};
constexpr float kAgcZoneStop[3] = {336, 448, 304};
constexpr float kAgcTarget0[3] = {112, 144, 164};
constexpr float kAgcTarget0Up[3] = {88, 64, 116};
constexpr float kAgcTarget1[3] = {220, 224, 216};
constexpr double kAgcFollowFast[3] = {1 / 192.f, 1 / 128.f, 1 / 256.f};
constexpr double kAgcFollowSlow[3] = {1 / 6144.f, 1 / 4096.f, 1 / 8192.f};
constexpr double kAgcControlKp[3] = {0.6f, 1.5f, 0.65f};
constexpr double kAgcControlKi[3] = {1.7f, 1.85f, 1.2f};
constexpr float kAgcSampleSmooth[3] = {1 / 12.f, 1 / 6.f, 1 / 16.f};

float mapf(float x, float inMin, float inMax, float outMin, float outMax) {
  return (x - inMin) * (outMax - outMin) / (inMax - inMin) + outMin;
}

}  // namespace

AudioDsp::AudioDsp() {
  for (int i = 0; i < kBins; i++) curve_[i] = 1.0f;
  for (int i = 0; i < kBands; i++) barTrim_[i] = 1.0f;
  for (int i = 0; i < kBands; i++) balanceGain_[i] = 1.0f;
  // esp-dsp dsps_wind_flat_top_f32
  const float lenMult = 1.0f / (kBlock - 1);
  for (int i = 0; i < kBlock; i++) {
    window_[i] = 0.21557895f - 0.41663158f * std::cos(i * 2 * kPi * lenMult) +
                 0.277263158f * std::cos(i * 4 * kPi * lenMult) - 0.083578947f * std::cos(i * 6 * kPi * lenMult) +
                 0.006947368f * std::cos(i * 8 * kPi * lenMult);
    window16_[i] = (int16_t)(window_[i] * 32767.0f);
  }
  set_params(Params{});
}

void AudioDsp::set_params(const Params& p) {
  std::lock_guard<std::mutex> lock(mutex_);
  params_ = p;
  if (params_.agcMode > 3) params_.agcMode = 0;
  params_.riseMs = std::clamp<uint16_t>(params_.riseMs, 10, 500);
  params_.fallMs = std::clamp<uint16_t>(params_.fallMs, 50, 2000);
  if (params_.scale > 3) params_.scale = 3;
  params_.balance = std::min<uint8_t>(params_.balance, 100);
  params_.balanceS = std::clamp<uint8_t>(params_.balanceS, 5, 60);
  constexpr float kBlockMs = 1000.0f * kBlock / kSampleRate;
  riseKeep_ = std::exp(-kBlockMs / params_.riseMs);
  fallKeep_ = std::exp(-kBlockMs / params_.fallMs);
  balanceA_ = 1.0f - std::exp(-kBlockMs / (1000.0f * params_.balanceS));
  if (params_.balance == 0)
    for (float& g : balanceGain_) g = 1.0f;
}

void AudioDsp::balance_gains(float out[kBands]) const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::memcpy(out, balanceGain_, sizeof(balanceGain_));
}

namespace {
// Inverse of scale_band() for bar > 0: the smoothed band value that gives this bar.
float unscale_band(float bar, int i, uint8_t mode) {
  switch (mode) {
    case 1:
      return (std::exp(bar * kLog256 / 255.0f / (0.85f + float(i) / 18.0f)) + 8.0f) / 0.42f;
    case 2:
      return (bar / (0.85f + float(i) / 1.8f) + 4.0f) / 0.30f;
    case 3: {
      const float r = bar * 16.0f / 255.0f / (0.85f + float(i) / 4.5f);
      return (r * r + 6.0f) / 0.38f;
    }
    default:
      return bar + 4.0f;
  }
}
}  // namespace

namespace {
float balance_band_gain(float lvl, float lvlDb, float meanDb, float target, float strength, int b, uint8_t mode) {
  float gainDb = strength * 20.0f * std::log10(unscale_band(target, b, mode) / lvl);
  const float below = meanDb - lvlDb;
  if (below > 18.0f && gainDb > 0) gainDb *= std::clamp((30.0f - below) / 12.0f, 0.0f, 1.0f);
  gainDb = std::clamp(gainDb, -12.0f, 12.0f);
  return std::pow(10.0f, gainDb / 20.0f);
}
}  // namespace

void compute_balance_gains(const float level[kBands], float strength, uint8_t mode, float out[kBands]) {
  float maxLevel = 0;
  for (int b = 0; b < kBands; b++) maxLevel = std::max(maxLevel, level[b]);
  if (maxLevel <= 0) {
    for (int b = 0; b < kBands; b++) out[b] = 1.0f;
    return;
  }
  const float minLevel = maxLevel * 1e-4f;  // -80 dB: keeps an empty band from dragging the mean down
  float meanDb = 0, target = 0;
  for (int b = 0; b < kBands; b++) {
    meanDb += 20.0f * std::log10(std::max(level[b], minLevel)) / kBands;
    target += std::max(scale_band(level[b], b, mode), 0.0f) / kBands;
  }
  if (target <= 1.0f) target = 1.0f;
  for (int b = 0; b < kBands; b++) {
    const float lvl = std::max(level[b], minLevel);
    out[b] = balance_band_gain(lvl, 20.0f * std::log10(lvl), meanDb, target, strength, b, mode);
  }
}

bool BalanceSolver::step(const float level[kBands], float strength, uint8_t mode, float out[kBands]) {
  constexpr int kHalf = kBands / 2, kPerGainStep = kBands / (kSteps - 2);
  if (step_ == 0) {
    float maxLevel = 0;
    for (int b = 0; b < kBands; b++) maxLevel = std::max(maxLevel, level[b]);
    if (maxLevel <= 0) {
      for (int b = 0; b < kBands; b++) out[b] = 1.0f;
      return true;
    }
    const float minLevel = maxLevel * 1e-4f;
    for (int b = 0; b < kBands; b++) level_[b] = std::max(level[b], minLevel);
    for (int b = 0; b < kBands; b++) rawLevel_[b] = level[b];
    strength_ = strength;
    mode_ = mode;
  }
  if (step_ < 2) {  // dB level and bar of half of the bands
    for (int b = step_ * kHalf; b < (step_ + 1) * kHalf; b++) {
      db_[b] = 20.0f * std::log10(level_[b]);
      bar_[b] = std::max(scale_band(rawLevel_[b], b, mode_), 0.0f);
    }
    if (step_ == 1) {
      meanDb_ = 0;
      target_ = 0;
      for (int b = 0; b < kBands; b++) {
        meanDb_ += db_[b] / kBands;
        target_ += bar_[b] / kBands;
      }
      if (target_ <= 1.0f) target_ = 1.0f;
    }
  } else {  // gains of a quarter of the bands
    const int first = (step_ - 2) * kPerGainStep;
    for (int b = first; b < first + kPerGainStep; b++)
      gain_[b] = balance_band_gain(level_[b], db_[b], meanDb_, target_, strength_, b, mode_);
  }
  if (++step_ < kSteps) return false;
  step_ = 0;
  std::memcpy(out, gain_, sizeof(gain_));
  return true;
}

float AudioDsp::riseKeep() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return riseKeep_;
}

float AudioDsp::fallKeep() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return fallKeep_;
}

// WLED v16.0.1 audio_reactive.cpp lines 678-710.
float scale_band(float r, int i, uint8_t mode) {
  switch (mode) {
    case 1:
      r *= 0.42f;
      r -= 8.0f;
      r = r > 1.0f ? std::log(r) : 0.0f;
      r *= 0.85f + (float(i) / 18.0f);
      return mapf(r, 0.0f, kLog256, 0.0f, 255.0f);
    case 2:
      r *= 0.30f;
      r -= 4.0f;
      if (r < 1.0f) r = 0.0f;
      return r * (0.85f + (float(i) / 1.8f));
    case 3:
      r *= 0.38f;
      r -= 6.0f;
      r = r > 1.0f ? std::sqrt(r) : 0.0f;
      r *= 0.85f + (float(i) / 4.5f);
      return mapf(r, 0.0f, 16.0f, 0.0f, 255.0f);
    default:
      return r - 4.0f;
  }
}

void AudioDsp::set_eq_curve(const float curve[kBins]) {
  std::lock_guard<std::mutex> lock(mutex_);
  std::memcpy(curve_, curve, sizeof(curve_));
}

void AudioDsp::set_bar_trim_db(const float trimDb[kBands]) {
  std::lock_guard<std::mutex> lock(mutex_);
  for (int i = 0; i < kBands; i++) barTrim_[i] = std::pow(10.0f, trimDb[i] / 20.0f);
}

void AudioDsp::spectrum(float raw[kBins], float corrected[kBins]) const {
  std::lock_guard<std::mutex> lock(mutex_);
  for (int i = 0; i < kBins; i++) {
    raw[i] = spec_[i];
    corrected[i] = spec_[i] * curve_[i];
  }
}

AudioDsp::Output AudioDsp::output() {
  std::lock_guard<std::mutex> lock(mutex_);
  const bool agc = params_.agcMode > 0;
  Output o;
  o.sampleRaw = agc ? rawSampleAgc_ : sampleRaw_;
  o.sampleSmth = agc ? sampleAgc_ : sampleAvg_;
  o.peak = udpSamplePeak_;
  udpSamplePeak_ = false;
  std::memcpy(o.bands, fftResult_, sizeof(o.bands));
  o.fftMagnitude = myMagnitude_;
  o.fftMajorPeak = fftMajorPeak_;
  return o;
}

void AudioDsp::band_energy_averages(float out[kBands]) const {
  std::lock_guard<std::mutex> lock(mutex_);
  for (int b = 0; b < kBands; b++) out[b] = bandCount_ ? (float)(bandSum_[b] / bandCount_) : 0.0f;
}

void AudioDsp::band_energies(float out[kBands]) const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::copy(bandEnergy_, bandEnergy_ + kBands, out);
}

float AudioDsp::input_peak() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return inputPeak_;
}

void AudioDsp::reset_band_averages() {
  std::lock_guard<std::mutex> lock(mutex_);
  std::fill(bandSum_, bandSum_ + kBands, 0.0);
  bandCount_ = 0;
  inputPeak_ = 0;
  std::fill(noiseSum_, noiseSum_ + kBands, 0.0);
  noiseCount_ = 0;
  levelPeak_ = 0;
}

void AudioDsp::noise_measurements(float bandOut[kBands], float* levelPeak) const {
  std::lock_guard<std::mutex> lock(mutex_);
  for (int b = 0; b < kBands; b++) bandOut[b] = noiseCount_ ? (float)(noiseSum_[b] / noiseCount_) : 0.0f;
  *levelPeak = levelPeak_;
}

void AudioDsp::process_block(const float* samples, size_t n) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (n != (size_t)kBlock) return;
  std::memcpy(buf_, samples, sizeof(buf_));
  for (int i = 0; i < kBlock; i++) inputPeak_ = std::max(inputPeak_, std::fabs(buf_[i]));

  // FFTcode(): band-pass the samples, then take the block's peak as the mic level.
  mic_filter(buf_, kBlock);
  float maxSample = 0;
  for (int i = 0; i < kBlock; i++) {
    if (buf_[i] <= (32767 - 1024) && buf_[i] >= (-32768 + 1024))
      maxSample = std::max(maxSample, std::fabs(buf_[i]));
  }
  micDataReal_ = maxSample;

  // WLED's main loop runs getSample()/agcAvg() once per 2 ms of elapsed time.
  const double blockMs = kBlock * 1000.0 / kSampleRate;
  loopRemainderMs_ += blockMs;
  while (loopRemainderMs_ >= 2.0) {
    nowMs_ += 2.0;
    loopRemainderMs_ -= 2.0;
    get_sample();
    agc_avg((unsigned long)nowMs_);
  }

  fft_and_bands();

  const bool agc = params_.agcMode > 0;
  const float volumeSmth = agc ? sampleAgc_ : sampleAvg_;
  myMagnitude_ = fftMagnitude_;
  if (agc) myMagnitude_ *= multAgc_;
  if (volumeSmth < 1) myMagnitude_ = 0.001f;

}

// runMicFilter(): FIR high-cut (~20 kHz) and IIR low-cut (~90 Hz).
void AudioDsp::mic_filter(float* s, int n) {
  constexpr float alpha = 0.0256f;
  constexpr float beta1 = 0.85f;
  constexpr float beta2 = (1.0f - beta1) / 2.0f;
  for (int i = 0; i < n; i++) {
    float high;
    if (i < n - 1)
      high = beta1 * s[i] + beta2 * lastVals_[0] + beta2 * s[i + 1];
    else
      high = beta1 * s[i] + beta2 * lastVals_[0] + beta2 * lastVals_[1];
    lastVals_[1] = lastVals_[0];
    lastVals_[0] = s[i];
    s[i] = high;
    lowfilt_ += alpha * (s[i] - lowfilt_);
    s[i] = s[i] - lowfilt_;
  }
}

void AudioDsp::fft_and_bands() {
  const unsigned long now = (unsigned long)nowMs_;

  // WLED skips the FFT while the noise gate is closed; it runs here anyway for the noise floor.
  // Fixed-point FFT as WLED uses on chips without an FPU. Unlike WLED, the block is first shifted up so
  // that its peak fills the int16 range; otherwise quiet rooms lose most bins to rounding.
  {
    float sum = 0;
    for (int i = 0; i < kBlock; i++) sum += buf_[i];
    const float mean = sum / kBlock;
    float peak = 0;
    for (int i = 0; i < kBlock; i++) peak = std::max(peak, std::fabs(buf_[i] - mean));
    int shift = 0;
    while (shift < 15 && peak * (float)(1 << (shift + 1)) < 32767.0f) shift++;
    const float scale = (float)(1 << shift);
    for (int i = 0; i < kBlock; i++) {
      const int32_t x = std::clamp((int32_t)std::lround((buf_[i] - mean) * scale), (int32_t)-32768, (int32_t)32767);
      fftBuf_[2 * i] = (int16_t)((x * window16_[i]) >> 15);
      fftBuf_[2 * i + 1] = 0;
    }
    fft_sc16(fftBuf_, kBlock);
    const float toFloat = 512.0f / scale;  // WLED: integer magnitude * 512 matches the float FFT
    spec_[0] = 0;
    for (int i = 1; i < kBins; i++) {
      const int32_t re = fftBuf_[2 * i], im = fftBuf_[2 * i + 1];
      spec_[i] = (float)isqrt32((uint32_t)(re * re) + (uint32_t)(im * im)) * toFloat;
    }
    const BandRange* r = band_ranges();
    for (int b = 0; b < kBands; b++) {
      float sum = 0;
      for (int i = r[b].from; i <= r[b].to; i++) sum += spec_[i];
      noiseSum_[b] += sum * 0.0625f / float(r[b].to - r[b].from + 1) * r[b].factor;
    }
    noiseCount_++;
  }

  if (sampleAvg_ > 0.25f) {
    mag_[0] = 0;
    fftMajorPeak_ = 0;
    fftMagnitude_ = 0;
    for (int i = 1; i < kBins; i++) {
      mag_[i] = spec_[i];
      if (mag_[i] > fftMagnitude_) {
        fftMagnitude_ = mag_[i];
        fftMajorPeak_ = (float)(i * (kSampleRateInt / kBlock));
      }
    }
    fftMajorPeak_ = std::clamp(fftMajorPeak_, 1.0f, 11025.0f);
  } else {
    std::fill(mag_, mag_ + kBins, 0.0f);
    fftMajorPeak_ = 1;
    fftMagnitude_ = 0.001f;
  }

  if (std::fabs(sampleAvg_) > 0.5f) {
    const BandRange* r = band_ranges();
    for (int b = 0; b < kBands; b++) {
      float sum = 0;
      for (int i = r[b].from; i <= r[b].to; i++) sum += mag_[i] * curve_[i];
      fftCalc_[b] = sum * 0.0625f / float(r[b].to - r[b].from + 1) * r[b].factor;  // fftAddAvg()
      bandEnergy_[b] = fftCalc_[b];
      bandSum_[b] += fftCalc_[b];
    }
    bandCount_++;
  } else {
    for (int b = 0; b < kBands; b++) {
      fftCalc_[b] *= 0.85f;
      if (fftCalc_[b] < 4.0f) fftCalc_[b] = 0.0f;
    }
  }

  post_process(std::fabs(sampleAvg_) > 0.25f);

  // autoResetPeak() + detectSamplePeak()
  if (sampleAvg_ > 1 && kMaxVol > 0 && kBinNum > 4 && mag_[kBinNum] > kMaxVol && (now - timeOfPeak_) > 100) {
    timeOfPeak_ = now;
    udpSamplePeak_ = true;
  }
  (void)kPeakDelayMs;
}

void AudioDsp::post_process(bool noiseGateOpen) {
  const bool agc = params_.agcMode > 0;
  const bool balance = params_.balance > 0;
  if (balance) balanceSolver_.step(balanceLevel_, params_.balance / 100.0f, params_.scale, balanceGain_);
  for (int i = 0; i < kBands; i++) {
    if (noiseGateOpen) {
      fftCalc_[i] *= kFftResultPink[i];
      if (params_.scale > 0) fftCalc_[i] *= kFftDownscale;
      fftCalc_[i] *= agc ? multAgc_
                         : ((float)params_.gain / 40.0f * (float)params_.inputLevel / 128.0f + 1.0f / 16.0f);
      if (fftCalc_[i] < 0) fftCalc_[i] = 0;
      if (balance) {
        balanceLevel_[i] += balanceA_ * (fftCalc_[i] - balanceLevel_[i]);
        fftCalc_[i] *= balanceGain_[i];
      }
    }

    const float keep = fftCalc_[i] > fftAvg_[i] ? riseKeep_ : fallKeep_;
    fftAvg_[i] = fftCalc_[i] * (1.0f - keep) + keep * fftAvg_[i];
    fftCalc_[i] = std::clamp(fftCalc_[i], 0.0f, 1023.0f);
    fftAvg_[i] = std::clamp(fftAvg_[i], 0.0f, 1023.0f);

    float result = scale_band(kLimiterOn ? fftAvg_[i] : fftCalc_[i], i, params_.scale);

    if (agc) {
      float postGain = (float)params_.inputLevel / 128.0f;
      if (postGain < 1.0f) postGain = ((postGain - 1.0f) * 0.8f) + 1.0f;
      result *= postGain;
    }
    result *= barTrim_[i];
    fftResult_[i] = (uint8_t)std::clamp((int)result, 0, 255);
  }
}

// getSample(): smoothed, squelched and gain-adjusted volume from the block peak.
void AudioDsp::get_sample() {
  const float weighting = 0.2f;
  const int preset = params_.agcMode > 0 ? params_.agcMode - 1 : 0;
  const unsigned long now = (unsigned long)nowMs_;

  int micIn = int(micDataReal_);
  micLev_ += (micDataReal_ - micLev_) / 12288.0f;
  if (micIn < micLev_) micLev_ = ((micLev_ * 31.0f) + micDataReal_) / 32.0f;

  const float micInNoDC = std::fabs(micDataReal_ - (float)micLev_);
  levelSmth_ = weighting * micInNoDC + (1.0f - weighting) * levelSmth_;
  levelPeak_ = std::max(levelPeak_, levelSmth_);
  expAdjF_ = (weighting * micInNoDC + (1.0f - weighting) * expAdjF_);
  expAdjF_ = std::fabs(expAdjF_);
  expAdjF_ = (expAdjF_ <= params_.squelch) ? 0 : expAdjF_;
  if ((params_.squelch == 0) && (expAdjF_ < 0.25f)) expAdjF_ = 0;

  const float tmpSample = expAdjF_;
  float sampleAdj = tmpSample * params_.gain / 40.0f * params_.inputLevel / 128.0f + tmpSample / 16.0f;
  sampleReal_ = tmpSample;
  sampleAdj = std::fmax(std::fmin(sampleAdj, 255.0f), 0.0f);
  sampleRaw_ = (int16_t)sampleAdj;

  if ((sampleMax_ < sampleReal_) && (sampleReal_ > 0.5f)) {
    sampleMax_ = sampleMax_ + 0.5f * (sampleReal_ - sampleMax_);
    if ((now - timeOfPeak_ > 80) && (sampleAvg_ > 1)) {  // binNum (8) < 12 always holds
      timeOfPeak_ = now;
      udpSamplePeak_ = true;
    }
  } else {
    if ((multAgc_ * sampleMax_ > kAgcZoneStop[preset]) && (params_.agcMode > 0))
      sampleMax_ += 0.5f * (sampleReal_ - sampleMax_);
    else
      sampleMax_ *= kAgcSampleDecay[preset];
  }
  if (sampleMax_ < 0.5f) sampleMax_ = 0.0f;

  sampleAvg_ = ((sampleAvg_ * 15.0f) + sampleAdj) / 16.0f;
  sampleAvg_ = std::fabs(sampleAvg_);
}

// agcAvg(): PI controller for the AGC multiplier.
void AudioDsp::agc_avg(unsigned long timeNow) {
  const int preset = params_.agcMode > 0 ? params_.agcMode - 1 : 0;
  const float lastMultAgc = multAgc_;
  float multAgcTemp = multAgc_;
  float tmpAgc;

  if (lastSoundAgc_ != params_.agcMode) controlIntegrated_ = 0.0;

  if (timeNow - agcLastTime_ > 2) {
    agcLastTime_ = timeNow;

    if ((std::fabs(sampleReal_) < 2.0f) || (sampleMax_ < 1.0)) {
      if (std::fabs(controlIntegrated_) < 0.01)
        controlIntegrated_ = 0.0;
      else
        controlIntegrated_ *= 0.91;
    } else {
      tmpAgc = sampleReal_ * multAgc_;
      if (tmpAgc <= kAgcTarget0Up[preset])
        multAgcTemp = kAgcTarget0[preset] / sampleMax_;
      else
        multAgcTemp = kAgcTarget1[preset] / sampleMax_;
    }
    if (multAgcTemp > 32.0f) multAgcTemp = 32.0f;
    if (multAgcTemp < 1.0f / 64.0f) multAgcTemp = 1.0f / 64.0f;

    const float controlError = multAgcTemp - lastMultAgc;

    if (((multAgcTemp > 0.085f) && (multAgcTemp < 6.5f)) && (multAgc_ * sampleMax_ < kAgcZoneStop[preset]))
      controlIntegrated_ += controlError * 0.002 * 0.25;
    else
      controlIntegrated_ *= 0.9;

    tmpAgc = sampleReal_ * lastMultAgc;
    if ((tmpAgc > kAgcZoneHigh[preset]) || (tmpAgc < params_.squelch + kAgcZoneLow[preset])) {
      multAgcTemp = lastMultAgc + kAgcFollowFast[preset] * kAgcControlKp[preset] * controlError;
      multAgcTemp += kAgcFollowFast[preset] * kAgcControlKi[preset] * controlIntegrated_;
    } else {
      multAgcTemp = lastMultAgc + kAgcFollowSlow[preset] * kAgcControlKp[preset] * controlError;
      multAgcTemp += kAgcFollowSlow[preset] * kAgcControlKi[preset] * controlIntegrated_;
    }

    if (multAgcTemp > 32.0f) multAgcTemp = 32.0f;
    if (multAgcTemp < 1.0f / 64.0f) multAgcTemp = 1.0f / 64.0f;
  }

  tmpAgc = sampleReal_ * multAgcTemp;
  if (std::fabs(sampleReal_) < 2.0f) tmpAgc = 0.0f;
  if (tmpAgc > 255) tmpAgc = 255.0f;
  if (tmpAgc < 1) tmpAgc = 0.0f;

  multAgc_ = multAgcTemp;
  rawSampleAgc_ = (int16_t)(0.8f * tmpAgc + 0.2f * (float)rawSampleAgc_);
  if (std::fabs(tmpAgc) < 1.0f)
    sampleAgc_ = 0.5f * tmpAgc + 0.5f * sampleAgc_;
  else
    sampleAgc_ += kAgcSampleSmooth[preset] * (tmpAgc - sampleAgc_);

  sampleAgc_ = std::fabs(sampleAgc_);
  lastSoundAgc_ = params_.agcMode;
}
