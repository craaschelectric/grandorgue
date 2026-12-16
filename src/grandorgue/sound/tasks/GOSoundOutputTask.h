/*
 * Copyright 2006 Milan Digital Audio LLC
 * Copyright 2009-2026 GrandOrgue contributors (see AUTHORS)
 * License GPL-2.0 or later
 * (https://www.gnu.org/licenses/old-licenses/gpl-2.0.html).
 */

#ifndef GOSOUNDOUTPUTTASK_H
#define GOSOUNDOUTPUTTASK_H

#include <atomic>
#include <vector>

#include "sound/reverb/GOSoundReverb.h"

#include "GOSoundBufferTaskBase.h"

class GOSoundOutputTask : public GOSoundBufferTaskBase {
private:
  /**
   * Linear [channelI * m_OutputCount + groupChannelI] factors. Atomic so that
   * SetScaleFactors() can change them while the audio threads are running.
   */
  std::vector<std::atomic<float>> m_ScaleFactors;
  std::vector<GOSoundBufferTaskBase *> m_Outputs;
  unsigned m_OutputCount;
  std::vector<float> m_MeterInfo;
  GOSoundReverb *m_Reverb;

  bool DoRun(GOSchedulerThread *pThread) override;

public:
  GOSoundOutputTask(
    unsigned channels,
    std::vector<float> scaleFactors,
    unsigned samplesPerBuffer);
  ~GOSoundOutputTask();

  void SetOutputs(std::vector<GOSoundBufferTaskBase *> outputs);

  /** @return the number of linear scale factors (channels * group outputs) */
  unsigned GetNScaleFactors() const { return m_ScaleFactors.size(); }

  /**
   * Replaces the linear scale factors while the engine may be running. Each
   * factor is stored atomically, so the next period uses the new mix without
   * suspending the engine.
   * @param scaleFactors the new factors, of the same size as the old ones
   */
  void SetScaleFactors(const std::vector<float> &scaleFactors);

  bool IsEmpty() const override;

  void CompleteRound() override { Run(); }
  void EnsureBufferReady(
    bool isToComplete, GOSchedulerThread *pThread = nullptr) override;

  void DiscardContent() override;

  void SetupReverb(
    const GOSoundReverb::ReverbConfig &config,
    unsigned nSamplesPerBuffer,
    unsigned sampleRate);

  const std::vector<float> &GetMeterInfo();
  void ResetMeterInfo();
};

#endif
