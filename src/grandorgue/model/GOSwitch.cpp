/*
 * Copyright 2006 Milan Digital Audio LLC
 * Copyright 2009-2025 GrandOrgue contributors (see AUTHORS)
 * License GPL-2.0 or later
 * (https://www.gnu.org/licenses/old-licenses/gpl-2.0.html).
 */

#include "GOSwitch.h"

#include <wx/intl.h>

#include "GOEnclosure.h"
#include "GOOrganModel.h"

GOSwitch::GOSwitch(GOOrganModel &organModel)
  : GODrawstop(organModel, OBJECT_TYPE_SWITCH) {}

void GOSwitch::OnDrawstopStateChanged(bool) {
  if (!m_FollowingEnclosures.empty()) {
    // the volumes of the windchests depend on the positions in effect
    r_OrganModel.UpdateVolume();
    for (GOEnclosure *pEnclosure : m_FollowingEnclosures)
      pEnclosure->OnEffectivePositionChanged();
  }
}

void GOSwitch::AssociateWithManual(int manualN, unsigned indexInManual) {
  m_AssociatedManualN = m_AssociatedManualN < -1 ? manualN : -1;
  m_IndexInManual = m_AssociatedManualN >= 0 ? indexInManual : 0;
}
