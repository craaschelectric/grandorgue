/*
 * Copyright 2026 GrandOrgue contributors (see AUTHORS)
 * License GPL-2.0 or later
 * (https://www.gnu.org/licenses/old-licenses/gpl-2.0.html).
 */

#ifndef GOREMOTECONTROLSERVER_H
#define GOREMOTECONTROLSERVER_H

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <string>

#include <wx/event.h>

#include "GORemoteCommandHandler.h"

class wxSocketBase;
class wxSocketEvent;
class wxSocketServer;

class GOConfig;
class GOOrganController;
class GOSoundSystem;

/**
 * The TCP server of the remote control protocol. Every line that a client
 * sends is one JSON request, and every response is one line. The server runs
 * on the main thread with event-driven sockets, the same thread as the voicing
 * window, so the commands change the pipes as the window does.
 *
 * The server is off when the RemoteControlPort setting is 0.
 */
class GORemoteControlServer : public wxEvtHandler,
                              private GORemoteCommandHandler::Target {
private:
  /** The longest request line accepted. A longer line closes the client */
  static constexpr size_t MAX_LINE_LENGTH = 65536;

  /** The most unsent response bytes kept for a client that does not read */
  static constexpr size_t MAX_PENDING_OUTPUT = 4 * 1024 * 1024;

  /** How often the clients are served while an organ is being loaded */
  static constexpr std::chrono::milliseconds LOADING_SERVE_INTERVAL{250};

  /** One connected client */
  struct Client {
    /** The socket. Not owned: it is destroyed with Destroy() */
    wxSocketBase *pSocket;

    /** The received bytes that do not form a full line yet */
    std::string inBuffer;

    /** The response bytes that the socket has not accepted yet */
    std::string outBuffer;

    GORemoteCommandHandler::Session session;
  };

  GOConfig &r_config;
  GOSoundSystem &r_SoundSystem;

  /** The open organ, nullptr if none */
  GOOrganController *p_OrganController;

  GORemoteCommandHandler::LoadStatus m_LoadStatus;

  /** When the clients were last served from OnLoadProgress() */
  std::chrono::steady_clock::time_point m_LastServeTime;

  /** Called after a command has changed pipes, to refresh the local windows */
  std::function<void()> f_OnPipesChanged;
  /**
   * Closes the sound and opens it again with the current settings, starting
   * the loaded organ again. Returns whether the sound is open
   */
  std::function<bool()> f_RestartSound;

  GORemoteCommandHandler m_handler;

  std::unique_ptr<wxSocketServer> o_server;

  /** The connected clients by their sockets */
  std::map<wxSocketBase *, std::unique_ptr<Client>> mo_clients;

  /**
   * Does this server hold the autosave of p_OrganController? It is held while
   * a client has voiced pipes selected, so that their voicing reaches the
   * settings file only through the save command
   */
  bool m_IsAutoSaveHeld;

  /** Holds or releases the autosave as the clients' selections need */
  void UpdateAutoSaveHold();

  // GORemoteCommandHandler::Target
  GOPipeConfigNode *GetRootPipeConfigNode() override;
  wxString GetOrganName() override;
  GORemoteCommandHandler::LoadStatus GetLoadStatus() override {
    return m_LoadStatus;
  }
  bool IsSoundOpen() override;
  std::vector<wxString> GetAudioGroups() override;
  bool SaveOrgan() override;
  float GetExternalTuning() override;
  void OnPipesChanged() override;
  void PrepareAudioGroupRouting(
    GOPipeConfigNode &node, const wxString &effectiveAudioGroup) override;
  std::vector<GOAudioDeviceConfig> &GetAudioDeviceConfigs() override;
  bool ApplyAudioOutputs() override;
  void SaveConfig() override;
  std::vector<GORemoteCommandHandler::EnclosureInfo> GetEnclosures() override;
  unsigned GetSampleRate() override;
  unsigned GetSamplesPerBuffer() override;
  std::vector<GORemoteCommandHandler::AudioDeviceInfo> ListAudioDevices()
    override;
  bool ApplyAudioSetup(
    const std::vector<wxString> &audioGroups,
    unsigned sampleRate,
    unsigned samplesPerBuffer,
    const std::vector<GORemoteCommandHandler::AudioDeviceSetup> &devices,
    std::string &outError) override;

  void OnServerEvent(wxSocketEvent &event);
  void OnClientEvent(wxSocketEvent &event);

  /** Accepts every client that waits for a connection */
  void AcceptClients();

  /**
   * Reads what a client has sent and answers every complete line
   * @param client the client
   * @return false if the client must be closed
   */
  bool ReadClient(Client &client);

  /**
   * Writes as much of the pending responses as the socket accepts now. If some
   * remain, the socket notifies when it can take more
   * @param client the client
   * @return false if the client must be closed
   */
  bool FlushClient(Client &client);

  /** Closes a client and forgets it */
  void CloseClient(wxSocketBase *pSocket);

public:
  /**
   * @param config the settings with the port, the address and the token
   * @param soundSystem the sound system, for listing the audio devices
   * @param fOnPipesChanged called after a command has changed pipes
   * @param fRestartSound closes the sound and opens it again with the
   *   current settings and the loaded organ; returns whether it is open
   */
  GORemoteControlServer(
    GOConfig &config,
    GOSoundSystem &soundSystem,
    std::function<void()> fOnPipesChanged,
    std::function<bool()> fRestartSound);

  ~GORemoteControlServer() override;

  /**
   * Starts listening if the port setting is not 0 and it is not listening yet
   * @return whether it is listening
   */
  bool EnsureStarted();

  /** @return whether it is listening */
  bool IsListening() const { return (bool)o_server; }

  /**
   * Must be called when an organ has been loaded and with nullptr before it is
   * closed: the pipes selected by the clients are forgotten. The load state
   * becomes loaded with an organ. Without one it becomes none, unless the load
   * has failed
   * @param pOrganController the open organ or nullptr
   */
  void SetOrganController(GOOrganController *pOrganController);

  /** Must be called before an organ is loaded */
  void OnLoadStarted();

  /**
   * Stores the progress and answers the clients. The main thread does not
   * process socket events while it loads an organ, so this has to be called
   * regularly from there
   * @param percent the progress, 0 to 99
   */
  void OnLoadProgress(unsigned percent);

  /**
   * Must be called when the load has failed or is incomplete. If the organ
   * opens nevertheless, SetOrganController() makes the state loaded and the
   * reason is kept
   * @param error the reason
   */
  void OnLoadError(const wxString &error);
};

#endif /* GOREMOTECONTROLSERVER_H */
