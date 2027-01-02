#pragma once

// Aggregator for the dsp layer. Add headers below.
//
// st::dsp — real-time-safe DSP building blocks shared by ST plugins.
//   ../core/Simd.h Double2 / Float4: exact side-by-side arithmetic for inner loops
//   FastMath.h     exp / log / tanh / pow for sample loops (no calls, vectorises)
//   Analog.h       tube, transistor, diode, tape and iron stages for saturation (antialiased, with moving bias)
//   Utils.h        dB helpers, LinearSmoother, pan law, mid/side, buffer sanitiser
//   Filters.h      Biquad (RBJ), Svf (TPT), OnePole, DcBlocker, TiltFilter
//   Crossover.h    N-band Linkwitz-Riley crossover (LR2/LR4/LR8)
//   Dynamics.h     UpDownCompressor (upward + downward)
//   Oversampler.h  runtime-switchable 1x..64x linear-phase oversampling
//   Delay.h        integer DelayLine (latency compensation)
//   Envelope.h     EnvelopeFollower
//   LoudnessMatch.h  measured make-up gain: as loud after the processing as before
//   LevelRider.h   rides the level of a voice, phrase by phrase
//   EqDesign.h     analog-matched parametric EQ bands (bell/shelf/cut/notch/BP/tilt/AP), EqCascade
//   Convolver.h    partitioned FFT convolver (mono/diagonal/2x2), with or without latency, lock-free IR swap
//   Stft.h         streaming STFT (sqrt-Hann WOLA, hop N/4) with per-frame spectral callback
//
// Denormal policy: block-level process() methods install juce::ScopedNoDenormals
// themselves; per-sample processSample() calls expect the caller to have one in scope.

#include "Utils.h"
#include "FastMath.h"
#include "Analog.h"
#include "Filters.h"
#include "Crossover.h"
#include "Dynamics.h"
#include "Oversampler.h"
#include "Delay.h"
#include "Envelope.h"
#include "LoudnessMatch.h"
#include "LevelRider.h"
#include "Reverb.h"
#include "EqDesign.h"
#include "Convolver.h"
#include "Stft.h"
