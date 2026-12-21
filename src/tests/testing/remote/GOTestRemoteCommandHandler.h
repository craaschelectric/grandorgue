/*
 * Copyright 2026 GrandOrgue contributors (see AUTHORS)
 * License GPL-2.0 or later
 * (https://www.gnu.org/licenses/old-licenses/gpl-2.0.html).
 */

#ifndef GOTESTREMOTECOMMANDHANDLER_H
#define GOTESTREMOTECOMMANDHANDLER_H

#include "GOTest.h"

class GOTestRemoteCommandHandler : public GOCommonControllerTest {
private:
  std::string name = "GOTestRemoteCommandHandler";

  /* With a token, every command but auth is refused until the right token
   * has been sent */
  void TestTokenIsRequired();

  /* The commands that need an organ fail without one; status and groups
   * work */
  void TestNoOrgan();

  /* status reports the load state, its progress and error, and other commands
   * are refused while the organ is loading */
  void TestLoadStatus();

  /* tree lists the windchests and ranks with the notes of their pipes */
  void TestTree();

  /* select by names and indices, then get and set change the pipes at once
   * and refresh the local windows */
  void TestSelectGetSet();

  /* ramp, delta_all and revert */
  void TestRampDeltaRevert();

  /* route sets the audio group of a node and release_tail its release tail;
   * an unknown group or a too long tail is refused */
  void TestRoute();

  /* save calls the target; bad JSON and unknown commands are errors */
  void TestSaveAndErrors();

  /* outputs lists the audio group to channel matrix, channel_gain changes it
   * and applies it live, save_config writes the settings */
  void TestOutputMatrix();

  /**
   * Checks that audio_devices lists the devices and that audio_setup checks
   * and hands over the groups, the rates and the device channels
   */
  void TestAudioSetup();

public:
  GOTestRemoteCommandHandler() {}
  virtual ~GOTestRemoteCommandHandler();
  virtual void run();
  std::string GetName() override { return name; }
};

#endif
