/*
 * Copyright 2026 GrandOrgue contributors (see AUTHORS)
 * License GPL-2.0 or later
 * (https://www.gnu.org/licenses/old-licenses/gpl-2.0.html).
 */

#ifndef GOREMOTECONTROLSERVER_H
#define GOREMOTECONTROLSERVER_H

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

  /** The open organ, nullptr if none */
  GOOrganController *p_OrganController;

  /** Called after a command has changed pipes, to refresh the local windows */
  std::function<void()> f_OnPipesChanged;

  GORemoteCommandHandler m_handler;

  std::unique_ptr<wxSocketServer> o_server;

  /** The connected clients by their sockets */
  std::map<wxSocketBase *, std::unique_ptr<Client>> mo_clients;

  // GORemoteCommandHandler::Target
  GOPipeConfigNode *GetRootPipeConfigNode() override;
  wxString GetOrganName() override;
  std::vector<wxString> GetAudioGroups() override;
  bool SaveOrgan() override;
  void OnPipesChanged() override;
  std::vector<GOAudioDeviceConfig> &GetAudioDeviceConfigs() override;
  bool ApplyAudioOutputs() override;
  void SaveConfig() override;

  void OnServerEvent(wxSocketEvent &event);
  void OnClientEvent(wxSocketEvent &event);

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
   * @param fOnPipesChanged called after a command has changed pipes
   */
  GORemoteControlServer(
    GOConfig &config, std::function<void()> fOnPipesChanged);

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
   * closed: the pipes selected by the clients are forgotten
   * @param pOrganController the open organ or nullptr
   */
  void SetOrganController(GOOrganController *pOrganController);
};

#endif /* GOREMOTECONTROLSERVER_H */
