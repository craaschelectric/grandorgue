/*
 * Copyright 2026 GrandOrgue contributors (see AUTHORS)
 * License GPL-2.0 or later
 * (https://www.gnu.org/licenses/old-licenses/gpl-2.0.html).
 */

#include "GORemoteControlServer.h"

#include <set>

#include <wx/intl.h>
#include <wx/log.h>
#include <wx/socket.h>

#include "config/GOConfig.h"
#include "sound/GOSoundSystem.h"

#include "GOOrganController.h"
#include "model/GOEnclosure.h"

namespace {

const int ID_REMOTE_SERVER = 1;
const int ID_REMOTE_CLIENT = 2;

} // namespace

GORemoteControlServer::GORemoteControlServer(
  GOConfig &config,
  GOSoundSystem &soundSystem,
  std::function<void()> fOnPipesChanged,
  std::function<bool()> fRestartSound)
  : r_config(config),
    r_SoundSystem(soundSystem),
    p_OrganController(nullptr),
    f_OnPipesChanged(fOnPipesChanged),
    f_RestartSound(fRestartSound),
    m_handler(*this, config.RemoteControlToken()),
    m_IsAutoSaveHeld(false) {
  Bind(
    wxEVT_SOCKET,
    &GORemoteControlServer::OnServerEvent,
    this,
    ID_REMOTE_SERVER);
  Bind(
    wxEVT_SOCKET,
    &GORemoteControlServer::OnClientEvent,
    this,
    ID_REMOTE_CLIENT);
}

GORemoteControlServer::~GORemoteControlServer() {
  while (!mo_clients.empty())
    CloseClient(mo_clients.begin()->first);
  if (o_server)
    o_server.release()->Destroy();
}

bool GORemoteControlServer::EnsureStarted() {
  const unsigned port = r_config.RemoteControlPort();

  if (!o_server && port > 0) {
    wxIPV4address address;
    const wxString hostName = r_config.RemoteControlAddress();

    address.Hostname(hostName.IsEmpty() ? wxString(wxT("0.0.0.0")) : hostName);
    address.Service(port);

    auto oServer
      = std::make_unique<wxSocketServer>(address, wxSOCKET_REUSEADDR);

    if (oServer->IsOk()) {
      oServer->SetEventHandler(*this, ID_REMOTE_SERVER);
      oServer->SetNotify(wxSOCKET_CONNECTION_FLAG);
      oServer->Notify(true);
      o_server = std::move(oServer);
      wxLogMessage(
        _("Remote control is listening on %s port %u"),
        address.IPAddress(),
        port);
    } else {
      wxLogWarning(_("Remote control could not listen on port %u"), port);
      oServer.release()->Destroy();
    }
  }
  return (bool)o_server;
}

void GORemoteControlServer::SetOrganController(
  GOOrganController *pOrganController) {
  for (auto &entry : mo_clients)
    GORemoteCommandHandler::ForgetOrgan(entry.second->session);
  // A hold belongs to the organ that is being closed
  m_IsAutoSaveHeld = false;
  p_OrganController = pOrganController;
  if (pOrganController)
    m_LoadStatus.state = GORemoteCommandHandler::LoadState::LOADED;
  else if (m_LoadStatus.state != GORemoteCommandHandler::LoadState::FAILED)
    m_LoadStatus = {};
}

void GORemoteControlServer::OnLoadStarted() {
  m_LoadStatus = {GORemoteCommandHandler::LoadState::LOADING, 0, wxEmptyString};
}

void GORemoteControlServer::OnLoadProgress(unsigned percent) {
  const auto now = std::chrono::steady_clock::now();

  m_LoadStatus.percent = percent;
  if (now - m_LastServeTime >= LOADING_SERVE_INTERVAL) {
    std::vector<wxSocketBase *> mpClosedSockets;

    m_LastServeTime = now;
    AcceptClients();
    for (auto &entry : mo_clients)
      if (!ReadClient(*entry.second))
        mpClosedSockets.push_back(entry.first);
    for (wxSocketBase *pSocket : mpClosedSockets)
      CloseClient(pSocket);
  }
}

void GORemoteControlServer::OnLoadError(const wxString &error) {
  m_LoadStatus.state = GORemoteCommandHandler::LoadState::FAILED;
  m_LoadStatus.error = error;
}

void GORemoteControlServer::UpdateAutoSaveHold() {
  bool isHoldWanted = false;

  for (const auto &entry : mo_clients)
    isHoldWanted = isHoldWanted || entry.second->session.voicing.HasVoicedPipes();
  if (p_OrganController && isHoldWanted != m_IsAutoSaveHeld) {
    // Releasing lets the autosave write the voicing that was not saved
    if (isHoldWanted)
      p_OrganController->HoldAutoSave();
    else
      p_OrganController->ReleaseAutoSave();
    m_IsAutoSaveHeld = isHoldWanted;
  }
}

GOPipeConfigNode *GORemoteControlServer::GetRootPipeConfigNode() {
  return p_OrganController ? &p_OrganController->GetRootPipeConfigNode()
                           : nullptr;
}

wxString GORemoteControlServer::GetOrganName() {
  return p_OrganController ? p_OrganController->GetOrganName() : wxString();
}

bool GORemoteControlServer::IsSoundOpen() { return r_SoundSystem.IsOpen(); }

float GORemoteControlServer::GetExternalTuning() {
  return p_OrganController ? p_OrganController->GetExternalTuning() : 0;
}

std::vector<wxString> GORemoteControlServer::GetAudioGroups() {
  return r_config.GetAudioGroups();
}

bool GORemoteControlServer::SaveOrgan() {
  return p_OrganController && p_OrganController->Save();
}

void GORemoteControlServer::PrepareAudioGroupRouting(
  GOPipeConfigNode &node, const wxString &effectiveAudioGroup) {
  if (p_OrganController) {
    std::set<unsigned> windchestNs;
    std::set<std::pair<unsigned, unsigned>> windchestGroups;
    const unsigned audioGroupId = r_config.GetAudioGroupId(effectiveAudioGroup);

    p_OrganController->CollectWindchestsForNode(node, windchestNs);
    for (unsigned windchestN : windchestNs)
      windchestGroups.insert({windchestN, audioGroupId});
    p_OrganController->EnsureSoundRoutingFor(windchestGroups);
  }
}

void GORemoteControlServer::OnPipesChanged() {
  if (f_OnPipesChanged)
    f_OnPipesChanged();
}

std::vector<GOAudioDeviceConfig> &GORemoteControlServer::
  GetAudioDeviceConfigs() {
  return r_config.GetAudioDeviceConfig();
}

bool GORemoteControlServer::ApplyAudioOutputs() {
  return !p_OrganController || p_OrganController->ApplyAudioOutputConfig();
}

void GORemoteControlServer::SaveConfig() { r_config.Flush(); }

std::vector<GORemoteCommandHandler::EnclosureInfo> GORemoteControlServer::
  GetEnclosures() {
  std::vector<GORemoteCommandHandler::EnclosureInfo> enclosures;

  if (p_OrganController)
    for (const GOEnclosure *pEnclosure : p_OrganController->GetEnclosures())
      enclosures.push_back(
        {pEnclosure->GetName(),
         pEnclosure->GetOwnEnclosureValue(),
         pEnclosure->GetEnclosureValue(),
         pEnclosure->IsFollowing()});
  return enclosures;
}

unsigned GORemoteControlServer::GetSampleRate() {
  return r_config.SampleRate();
}

unsigned GORemoteControlServer::GetSamplesPerBuffer() {
  return r_config.SamplesPerBuffer();
}

std::vector<GORemoteCommandHandler::AudioDeviceInfo> GORemoteControlServer::
  ListAudioDevices() {
  std::vector<GORemoteCommandHandler::AudioDeviceInfo> devices;

  // Listing opens and closes every device, so the sound is closed for it
  for (const GOSoundDevInfo &devInfo :
       r_SoundSystem.GetAudioDevices(r_config.GetSoundPortsConfig()))
    devices.push_back(
      {devInfo.GetFullName(), devInfo.GetChannels(), devInfo.IsDefault()});
  if (f_RestartSound)
    f_RestartSound();
  return devices;
}

bool GORemoteControlServer::ApplyAudioSetup(
  const std::vector<wxString> &audioGroups,
  unsigned sampleRate,
  unsigned samplesPerBuffer,
  const std::vector<GORemoteCommandHandler::AudioDeviceSetup> &devices,
  std::string &outError) {
  const std::vector<GOSoundDevInfo> availableDevices
    = r_SoundSystem.GetAudioDevices(r_config.GetSoundPortsConfig());
  const std::vector<GOAudioDeviceConfig> &oldConfigs
    = r_config.GetAudioDeviceConfig();
  std::vector<GOAudioDeviceConfig> newConfigs;

  for (const GORemoteCommandHandler::AudioDeviceSetup &device : devices) {
    GOAudioDeviceNode node;
    bool isFound = false;

    // A device that is configured already keeps its name pattern
    for (const GOAudioDeviceConfig &oldConfig : oldConfigs)
      if (!isFound && oldConfig.GetLogicalName() == device.name) {
        node = oldConfig;
        isFound = true;
      }
    for (const GOSoundDevInfo &devInfo : availableDevices)
      if (!isFound && devInfo.GetFullName() == device.name) {
        if (device.channels.size() > devInfo.GetChannels())
          outError = "the device " + std::string(device.name.utf8_str())
            + " has only " + std::to_string(devInfo.GetChannels())
            + " channels";
        GOSoundSystem::FillDeviceNamePattern(devInfo, node);
        isFound = true;
      }
    if (!isFound)
      outError
        = "no audio device is named " + std::string(device.name.utf8_str());
    node.SetDesiredLatenct(device.latencyMs);

    GOAudioDeviceConfig &newConfig
      = newConfigs.emplace_back(node, (uint8_t)device.channels.size());

    for (unsigned nChannels = device.channels.size(), channelI = 0;
         channelI < nChannels;
         channelI++)
      for (const auto &route : device.channels[channelI]) {
        newConfig.SetOutputVolume(
          channelI, route.GetName(), true, route.GetLeft());
        newConfig.SetOutputVolume(
          channelI, route.GetName(), false, route.GetRight());
      }
  }
  if (outError.empty()) {
    r_config.SetAudioGroups(audioGroups);
    r_config.SampleRate(sampleRate);
    r_config.SamplesPerBuffer(samplesPerBuffer);
    r_config.SetAudioDeviceConfig(newConfigs);
  }
  // Listing the devices has closed the sound: open it again in any case
  return f_RestartSound && f_RestartSound();
}

void GORemoteControlServer::OnServerEvent(wxSocketEvent &event) {
  if (event.GetSocketEvent() == wxSOCKET_CONNECTION)
    AcceptClients();
}

void GORemoteControlServer::AcceptClients() {
  if (o_server) {
    wxSocketBase *pSocket;

    while ((pSocket = o_server->Accept(false))) {
      auto oClient = std::make_unique<Client>();

      oClient->pSocket = pSocket;
      oClient->session = m_handler.CreateSession();
      pSocket->SetFlags(wxSOCKET_NOWAIT);
      pSocket->SetEventHandler(*this, ID_REMOTE_CLIENT);
      pSocket->SetNotify(wxSOCKET_INPUT_FLAG | wxSOCKET_LOST_FLAG);
      pSocket->Notify(true);
      mo_clients[pSocket] = std::move(oClient);
    }
  }
}

void GORemoteControlServer::OnClientEvent(wxSocketEvent &event) {
  wxSocketBase *pSocket = event.GetSocket();
  const auto foundIt = mo_clients.find(pSocket);

  if (foundIt != mo_clients.end()) {
    const wxSocketNotify notify = event.GetSocketEvent();
    const bool isToKeep
      = (notify == wxSOCKET_INPUT && ReadClient(*foundIt->second))
      || (notify == wxSOCKET_OUTPUT && FlushClient(*foundIt->second));

    if (!isToKeep)
      CloseClient(pSocket);
  }
}

bool GORemoteControlServer::ReadClient(Client &client) {
  wxSocketBase &socket = *client.pSocket;
  char buffer[4096];
  bool isOk = true;
  bool hasMore = true;

  while (isOk && hasMore) {
    socket.Read(buffer, sizeof(buffer));

    const unsigned nRead = socket.LastReadCount();

    hasMore = nRead == sizeof(buffer);
    client.inBuffer.append(buffer, nRead);

    size_t lineEnd = client.inBuffer.find('\n');

    while (isOk && lineEnd != std::string::npos) {
      std::string line = client.inBuffer.substr(0, lineEnd);

      client.inBuffer.erase(0, lineEnd + 1);
      if (!line.empty() && line.back() == '\r')
        line.pop_back();
      if (!line.empty()) {
        client.outBuffer += m_handler.HandleLine(line, client.session) + "\n";
        UpdateAutoSaveHold();
        isOk = FlushClient(client);
      }
      lineEnd = client.inBuffer.find('\n');
    }
    isOk = isOk && client.inBuffer.size() <= MAX_LINE_LENGTH;
  }
  return isOk;
}

bool GORemoteControlServer::FlushClient(Client &client) {
  wxSocketBase &socket = *client.pSocket;
  bool isOk = true;
  bool canWriteMore = true;

  while (isOk && canWriteMore && !client.outBuffer.empty()) {
    socket.Write(client.outBuffer.data(), client.outBuffer.size());

    const unsigned nWritten = socket.LastWriteCount();

    client.outBuffer.erase(0, nWritten);
    canWriteMore = nWritten > 0;
    isOk = !socket.Error() || socket.LastError() == wxSOCKET_WOULDBLOCK;
  }
  // Ask for wxSOCKET_OUTPUT only while something waits to be sent
  socket.SetNotify(
    wxSOCKET_INPUT_FLAG | wxSOCKET_LOST_FLAG
    | (client.outBuffer.empty() ? 0 : wxSOCKET_OUTPUT_FLAG));
  return isOk && client.outBuffer.size() <= MAX_PENDING_OUTPUT;
}

void GORemoteControlServer::CloseClient(wxSocketBase *pSocket) {
  mo_clients.erase(pSocket);
  UpdateAutoSaveHold();
  pSocket->Notify(false);
  pSocket->Destroy();
}
