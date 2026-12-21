/*
 * Copyright 2026 GrandOrgue contributors (see AUTHORS)
 * License GPL-2.0 or later
 * (https://www.gnu.org/licenses/old-licenses/gpl-2.0.html).
 */

#include "GORemoteLoadMonitor.h"

#include <algorithm>

#include "GORemoteControlServer.h"

GORemoteLoadMonitor::GORemoteLoadMonitor(
  GOProgressMonitor &monitor, GORemoteControlServer &server)
  : r_monitor(monitor),
    r_server(server),
    m_max(0),
    m_FinishedMax(0),
    m_PhaseMax(0) {}

void GORemoteLoadMonitor::Setup(
  long max, const wxString &title, const wxString &msg) {
  m_max = max;
  m_FinishedMax = 0;
  m_PhaseMax = max;
  r_monitor.Setup(max, title, msg);
}

void GORemoteLoadMonitor::Reset(long max, const wxString &msg) {
  m_FinishedMax += m_PhaseMax;
  m_PhaseMax = max;
  m_max += max;
  r_monitor.Reset(max, msg);
}

bool GORemoteLoadMonitor::Update(unsigned value, const wxString &msg) {
  const long percent
    = m_max > 0 ? 100 * (m_FinishedMax + (long)value) / m_max : 0;

  r_server.OnLoadProgress((unsigned)std::clamp(percent, 0L, 99L));
  return r_monitor.Update(value, msg);
}

void GORemoteLoadMonitor::ReportError(const wxString &msg) {
  r_server.OnLoadError(msg);
  r_monitor.ReportError(msg);
}
