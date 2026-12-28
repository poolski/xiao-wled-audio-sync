// Application state shared by the main loop and the web server: settings, DSP, calibration.
// Web handlers change settings under app_settings_lock() and then call app_settings_changed(); the main
// loop applies the change (DSP params, EQ curve, sync targets) and saves it to NVS 2 s later.
#pragma once
#include <mutex>

#include "audio_dsp.h"
#include "calibrator.h"
#include "settings.h"

void app_begin();
void app_loop();

Settings& app_settings();
std::mutex& app_settings_lock();
void app_settings_changed();

void app_calibration_start();
void app_calibration_reset();  // cancels a run and clears the stored correction

struct CalStatus {
  Calibrator::State state;
  float progress;
  const char* message;
};
CalStatus app_calibration_status();

// Latest values for the live view, produced in the main loop at 10 Hz.
struct LiveFrame {
  AudioDsp::Output out;  // peak is true if any peak happened since the last frame
  float energy[kBands];
  float spectrumRaw[kBins];        // FFT magnitudes as measured
  float spectrumCorrected[kBins];  // with the EQ and calibration curve applied
};
