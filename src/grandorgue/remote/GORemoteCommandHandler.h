/*
 * Copyright 2026 GrandOrgue contributors (see AUTHORS)
 * License GPL-2.0 or later
 * (https://www.gnu.org/licenses/old-licenses/gpl-2.0.html).
 */

#ifndef GOREMOTECOMMANDHANDLER_H
#define GOREMOTECOMMANDHANDLER_H

#include <optional>
#include <string>
#include <vector>

#include <wx/string.h>

#include "model/pipe-config/GOPipeVoicing.h"

class GOAudioDeviceConfig;
class GOPipeConfigNode;

namespace YAML {
class Node;
}

/**
 * Executes the commands of the remote control protocol: one JSON object per
 * line in, one JSON object per line out. It knows nothing about sockets, so it
 * is tested without a network.
 *
 * Every request is an object with "cmd" and an optional "id" that is echoed in
 * the response. A response is {"id": ..., "ok": true, ...} or
 * {"id": ..., "ok": false, "error": "..."}.
 *
 * Pipes, ranks and windchests are addressed by a path: an array whose items are
 * either the name or the 0-based index of a child, starting below the organ
 * root, as the tree command shows them. An empty path is the organ root.
 */
class GORemoteCommandHandler {
public:
  /** What the commands act on. Implemented by the server for the live organ */
  class Target {
  public:
    virtual ~Target() = default;

    /** @return the root of the pipe config tree, nullptr if no organ is open */
    virtual GOPipeConfigNode *GetRootPipeConfigNode() = 0;

    /** @return the name of the open organ, empty if none */
    virtual wxString GetOrganName() = 0;

    /** @return the names of the audio groups that pipes can be routed to */
    virtual std::vector<wxString> GetAudioGroups() = 0;

    /**
     * Saves the organ settings as Save in the Organ settings dialog does
     * @return whether it has been saved
     */
    virtual bool SaveOrgan() = 0;

    /**
     * Called after a command has changed pipe settings or audio groups, so that
     * the local windows show the new values
     */
    virtual void OnPipesChanged() = 0;

    /**
     * @return the audio output devices with their audio group to channel
     *   matrix, as in the Audio Output settings
     */
    virtual std::vector<GOAudioDeviceConfig> &GetAudioDeviceConfigs() = 0;

    /**
     * Applies the audio output matrix to the running organ without stopping
     * it
     * @return false if it can only be applied by restarting the organ
     */
    virtual bool ApplyAudioOutputs() = 0;

    /**
     * Writes the GrandOrgue settings (including the audio output matrix) to
     * the settings file
     */
    virtual void SaveConfig() = 0;
  };

  /** The state of one connected client */
  struct Session {
    /** Has the client sent the right token? Always true without a token */
    bool isAuthorized = false;

    /** The pipes selected by the client with the select command */
    GOPipeVoicing voicing;
  };

private:
  Target &r_target;

  /** The token that a client must send first. Empty means no token */
  wxString m_token;

  /**
   * Finds the node at a path
   * @param path the YAML sequence of names and indices
   * @return the node, nullptr if the path is invalid or no organ is open
   */
  GOPipeConfigNode *FindNode(const YAML::Node &path);

  /**
   * Executes one parsed request
   * @param request the request object
   * @param ioSession the session of the client
   * @param outResult the JSON members to add to a successful response,
   *   starting with a comma, or the error message
   * @return whether the command has succeeded
   */
  bool Execute(
    const YAML::Node &request, Session &ioSession, std::string &outResult);

public:
  /**
   * @param target what the commands act on
   * @param token the token that a client must send with the auth command
   *   before any other command. Empty means that no token is needed
   */
  GORemoteCommandHandler(Target &target, const wxString &token);

  /** @return a new session, already authorized if no token is needed */
  Session CreateSession() const;

  /**
   * Must be called for every session before the organ is closed or another
   * organ is loaded: the selected pipes are forgotten
   */
  static void ForgetOrgan(Session &ioSession);

  /**
   * Executes one request line
   * @param line the JSON object, without the line end
   * @param ioSession the session of the client
   * @return the JSON response, without the line end
   */
  std::string HandleLine(const std::string &line, Session &ioSession);

  /**
   * Converts a setting name of the protocol to the selector
   * @param name gain, manual_tuning, auto_tuning_correction or tone_balance
   * @return the selector, empty if the name is unknown
   */
  static std::optional<GOPipeVoicing::ChangedSettingSelector> settingFromName(
    const std::string &name);

  /**
   * Quotes a string for JSON
   * @param value the UTF-8 string
   * @return the string with the quotes and escapes
   */
  static std::string quoteJson(const std::string &value);
};

#endif /* GOREMOTECOMMANDHANDLER_H */
