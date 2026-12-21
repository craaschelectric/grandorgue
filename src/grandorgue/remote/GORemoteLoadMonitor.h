/*
 * Copyright 2026 GrandOrgue contributors (see AUTHORS)
 * License GPL-2.0 or later
 * (https://www.gnu.org/licenses/old-licenses/gpl-2.0.html).
 */

#ifndef GOREMOTELOADMONITOR_H
#define GOREMOTELOADMONITOR_H

#include "loader/GOProgressMonitor.h"

class GORemoteControlServer;

/**
 * Passes the loading progress on to another monitor (the progress dialog) and
 * tells the remote control server about it as well
 */
class GORemoteLoadMonitor : public GOProgressMonitor {
private:
  GOProgressMonitor &r_monitor;
  GORemoteControlServer &r_server;

  /** The sum of the maximums of all phases since Setup() */
  long m_max;

  /** The sum of the maximums of the finished phases */
  long m_FinishedMax;

  /** The maximum of the current phase */
  long m_PhaseMax;

public:
  /**
   * @param monitor the monitor that gets every call
   * @param server the remote control server
   */
  GORemoteLoadMonitor(
    GOProgressMonitor &monitor, GORemoteControlServer &server);

  void Setup(
    long max,
    const wxString &title,
    const wxString &msg = wxEmptyString) override;
  void Reset(long max, const wxString &msg = wxEmptyString) override;
  bool Update(unsigned value, const wxString &msg) override;
  void ReportError(const wxString &msg) override;
};

#endif /* GOREMOTELOADMONITOR_H */
