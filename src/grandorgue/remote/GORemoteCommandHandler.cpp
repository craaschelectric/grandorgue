/*
 * Copyright 2026 GrandOrgue contributors (see AUTHORS)
 * License GPL-2.0 or later
 * (https://www.gnu.org/licenses/old-licenses/gpl-2.0.html).
 */

#include "GORemoteCommandHandler.h"

#include <cstdio>
#include <cstdlib>

#include <yaml-cpp/yaml.h>

#include "model/pipe-config/GOPipeConfigNode.h"

namespace {

const char *const ERROR_NO_ORGAN = "no organ is open";
const char *const ERROR_NO_SELECTION = "no pipes are selected";

std::string format_number(double value) {
  char buffer[32];

  std::snprintf(buffer, sizeof(buffer), "%.6g", value);
  return buffer;
}

std::string to_utf8(const wxString &str) {
  const wxScopedCharBuffer utf8 = str.utf8_str();

  return std::string(utf8.data(), utf8.length());
}

std::string format_optional(const std::optional<float> &value) {
  return value ? format_number(*value) : std::string("null");
}

/**
 * Appends a node and its non-pipe descendants as JSON. The pipes of a node
 * are listed as their midi notes only, because an organ has thousands of them
 */
void append_tree_json(GOPipeConfigNode &node, std::string &ioJson) {
  std::string notes;
  std::string children;

  for (unsigned nChildren = node.GetChildCount(), childI = 0;
       childI < nChildren;
       childI++) {
    GOPipeConfigNode *pChild = node.GetChild(childI);

    if (pChild) {
      const std::optional<unsigned> midiNote = pChild->GetMidiNoteNumber();

      if (midiNote) {
        notes += notes.empty() ? "" : ",";
        notes += std::to_string(*midiNote);
      } else {
        children += children.empty() ? "" : ",";
        append_tree_json(*pChild, children);
      }
    }
  }
  ioJson += "{\"name\":"
    + GORemoteCommandHandler::quoteJson(to_utf8(node.GetName()));
  ioJson += ",\"audio_group\":"
    + GORemoteCommandHandler::quoteJson(
              to_utf8(node.GetPipeConfig().GetAudioGroup()));
  ioJson += ",\"effective_audio_group\":"
    + GORemoteCommandHandler::quoteJson(to_utf8(node.GetEffectiveAudioGroup()));
  ioJson += ",\"notes\":[" + notes + "]";
  ioJson += ",\"children\":[" + children + "]}";
}

std::string format_notes(const std::vector<unsigned> &midiNotes) {
  std::string json;

  for (unsigned midiNote : midiNotes) {
    json += json.empty() ? "" : ",";
    json += std::to_string(midiNote);
  }
  return "[" + json + "]";
}

} // namespace

GORemoteCommandHandler::GORemoteCommandHandler(
  Target &target, const wxString &token)
  : r_target(target), m_token(token) {}

GORemoteCommandHandler::Session GORemoteCommandHandler::CreateSession() const {
  Session session;

  session.isAuthorized = m_token.IsEmpty();
  return session;
}

void GORemoteCommandHandler::ForgetOrgan(Session &ioSession) {
  ioSession.voicing.SetVoicedNodes({});
}

std::optional<GOPipeVoicing::ChangedSettingSelector> GORemoteCommandHandler::
  settingFromName(const std::string &name) {
  std::optional<GOPipeVoicing::ChangedSettingSelector> selector;

  if (name == "gain")
    selector = GOPipeVoicing::SETTING_GAIN;
  else if (name == "manual_tuning")
    selector = GOPipeVoicing::SETTING_MANUAL_TUNING;
  else if (name == "auto_tuning_correction")
    selector = GOPipeVoicing::SETTING_AUTO_TUNING_CORRECTION;
  else if (name == "tone_balance")
    selector = GOPipeVoicing::SETTING_TONE_BALANCE;
  return selector;
}

std::string GORemoteCommandHandler::quoteJson(const std::string &value) {
  std::string json = "\"";

  for (const char c : value) {
    switch (c) {
    case '"':
      json += "\\\"";
      break;
    case '\\':
      json += "\\\\";
      break;
    case '\n':
      json += "\\n";
      break;
    case '\r':
      json += "\\r";
      break;
    case '\t':
      json += "\\t";
      break;
    default:
      if ((unsigned char)c < 0x20) {
        char buffer[8];

        std::snprintf(buffer, sizeof(buffer), "\\u%04x", (unsigned)c);
        json += buffer;
      } else
        json += c;
    }
  }
  return json + "\"";
}

GOPipeConfigNode *GORemoteCommandHandler::FindNode(const YAML::Node &path) {
  GOPipeConfigNode *pNode = r_target.GetRootPipeConfigNode();

  if (!path.IsSequence())
    pNode = nullptr;
  for (unsigned nItems = pNode ? path.size() : 0, itemI = 0;
       pNode && itemI < nItems;
       itemI++) {
    const YAML::Node item = path[itemI];
    const std::string text = item.as<std::string>();
    GOPipeConfigNode *pFound = nullptr;
    unsigned long index = 0;
    char *pEnd = nullptr;

    // A number is the index of the child, any other text its name
    index = std::strtoul(text.c_str(), &pEnd, 10);
    if (!text.empty() && pEnd && *pEnd == '\0' && item.Tag() != "!")
      pFound
        = index < pNode->GetChildCount() ? pNode->GetChild(index) : nullptr;
    else
      for (unsigned nChildren = pNode->GetChildCount(), childI = 0;
           !pFound && childI < nChildren;
           childI++) {
        GOPipeConfigNode *pChild = pNode->GetChild(childI);

        if (pChild && to_utf8(pChild->GetName()) == text)
          pFound = pChild;
      }
    pNode = pFound;
  }
  return pNode;
}

bool GORemoteCommandHandler::Execute(
  const YAML::Node &request, Session &ioSession, std::string &outResult) {
  const std::string cmd
    = request["cmd"] ? request["cmd"].as<std::string>() : std::string();
  const bool hasOrgan = r_target.GetRootPipeConfigNode();
  GOPipeVoicing &voicing = ioSession.voicing;
  bool isOk = false;
  bool hasChangedPipes = false;

  outResult.clear();
  if (cmd == "auth") {
    isOk = request["token"]
      && wxString::FromUTF8(request["token"].as<std::string>()) == m_token;
    ioSession.isAuthorized = ioSession.isAuthorized || isOk;
    if (!isOk)
      outResult = "wrong token";
  } else if (!ioSession.isAuthorized)
    outResult = "not authorized: send auth first";
  else if (cmd == "status") {
    isOk = true;
    outResult = ",\"organ\":"
      + (hasOrgan ? quoteJson(to_utf8(r_target.GetOrganName()))
                  : std::string("null"))
      + ",\"selected_notes\":" + format_notes(voicing.GetVoicedMidiNotes());
  } else if (cmd == "groups") {
    std::string groups;

    for (const wxString &group : r_target.GetAudioGroups()) {
      groups += groups.empty() ? "" : ",";
      groups += quoteJson(to_utf8(group));
    }
    isOk = true;
    outResult = ",\"groups\":[" + groups + "]";
  } else if (!hasOrgan)
    outResult = ERROR_NO_ORGAN;
  else if (cmd == "tree") {
    std::string tree;

    append_tree_json(*r_target.GetRootPipeConfigNode(), tree);
    isOk = true;
    outResult = ",\"tree\":" + tree;
  } else if (cmd == "select") {
    const YAML::Node paths = request["nodes"];
    std::vector<GOPipeConfigNode *> mpNodes;
    bool areAllFound = paths && paths.IsSequence();

    for (unsigned nPaths = areAllFound ? paths.size() : 0, pathI = 0;
         areAllFound && pathI < nPaths;
         pathI++) {
      GOPipeConfigNode *pNode = FindNode(paths[pathI]);

      areAllFound = pNode;
      if (pNode)
        mpNodes.push_back(pNode);
    }
    if (areAllFound) {
      voicing.SetVoicedNodes(mpNodes);
      isOk = true;
      outResult = ",\"notes\":" + format_notes(voicing.GetVoicedMidiNotes());
    } else
      outResult = "nodes must be a list of existing node paths";
  } else if (cmd == "route") {
    GOPipeConfigNode *pNode
      = request["node"] ? FindNode(request["node"]) : nullptr;
    const wxString group = request["group"]
      ? wxString::FromUTF8(request["group"].as<std::string>())
      : wxString();
    bool isKnownGroup = group.IsEmpty();

    for (const wxString &existing : r_target.GetAudioGroups())
      isKnownGroup = isKnownGroup || existing == group;
    if (!pNode)
      outResult = "node must be an existing node path";
    else if (!request["group"] || !isKnownGroup)
      outResult = "group must be an audio group name or empty to inherit";
    else {
      pNode->GetPipeConfig().SetAudioGroup(group);
      isOk = true;
      hasChangedPipes = true;
      outResult = ",\"effective_audio_group\":"
        + quoteJson(to_utf8(pNode->GetEffectiveAudioGroup()));
    }
  } else if (cmd == "save") {
    isOk = r_target.SaveOrgan();
    if (!isOk)
      outResult = "the organ settings could not be saved";
  } else if (!voicing.HasVoicedPipes())
    outResult = cmd == "get" || cmd == "set" || cmd == "set_all"
        || cmd == "delta_all" || cmd == "ramp" || cmd == "delta_ramp"
        || cmd == "revert"
      ? ERROR_NO_SELECTION
      : "unknown command";
  else if (cmd == "revert") {
    voicing.RevertVoicedPipeSettings();
    isOk = true;
    hasChangedPipes = true;
  } else {
    const std::optional<GOPipeVoicing::ChangedSettingSelector> selector
      = request["setting"]
      ? settingFromName(request["setting"].as<std::string>())
      : std::nullopt;

    if (!selector)
      outResult = cmd == "get" || cmd == "set" || cmd == "set_all"
          || cmd == "delta_all" || cmd == "ramp" || cmd == "delta_ramp"
        ? "setting must be gain, manual_tuning, auto_tuning_correction or "
          "tone_balance"
        : "unknown command";
    else if (cmd == "get") {
      const std::vector<unsigned> voicedNotes = voicing.GetVoicedMidiNotes();
      std::vector<unsigned> midiNotes = voicedNotes;
      std::string values;

      if (request["notes"] && request["notes"].IsSequence())
        midiNotes = request["notes"].as<std::vector<unsigned>>();
      for (unsigned midiNote : midiNotes) {
        bool isVoiced = false;

        for (unsigned voicedNote : voicedNotes)
          isVoiced = isVoiced || voicedNote == midiNote;
        if (isVoiced) {
          values += values.empty() ? "" : ",";
          values += "{\"note\":" + std::to_string(midiNote) + ",\"value\":"
            + format_optional(voicing.TakeSettingValueFromMidiNote(
              midiNote, *selector));
          if (*selector == GOPipeVoicing::SETTING_TONE_BALANCE) {
            const std::optional<int> effective
              = voicing.TakeEffectiveToneBalanceFromMidiNote(midiNote);

            values += ",\"effective\":"
              + (effective ? std::to_string(*effective) : std::string("null"));
          }
          values += "}";
        }
      }
      isOk = true;
      outResult = ",\"values\":[" + values + "]";
    } else if (cmd == "set") {
      if (request["note"] && request["value"]) {
        voicing.ApplySettingValueToMidiNote(
          request["note"].as<unsigned>(),
          *selector,
          request["value"].as<float>());
        isOk = true;
        hasChangedPipes = true;
      } else
        outResult = "set needs note and value";
    } else if (cmd == "set_all") {
      if (request["value"]) {
        voicing.ApplySettingValueToAllPipes(
          *selector, request["value"].as<float>());
        isOk = true;
        hasChangedPipes = true;
      } else
        outResult = "set_all needs value";
    } else if (cmd == "delta_all") {
      if (request["delta"]) {
        voicing.ApplySettingDeltaToAllPipes(
          *selector, request["delta"].as<float>());
        isOk = true;
        hasChangedPipes = true;
      } else
        outResult = "delta_all needs delta";
    } else if (cmd == "ramp" || cmd == "delta_ramp") {
      const bool isDelta = cmd == "delta_ramp";
      const char *const firstKey = isDelta ? "first_delta" : "first_value";
      const char *const lastKey = isDelta ? "last_delta" : "last_value";

      if (
        request["first_note"] && request["last_note"] && request[firstKey]
        && request[lastKey]
        && request["first_note"].as<unsigned>()
          <= request["last_note"].as<unsigned>()) {
        if (isDelta)
          voicing.ApplySettingDeltaRampToMidiNotes(
            request["first_note"].as<unsigned>(),
            request["last_note"].as<unsigned>(),
            *selector,
            request[firstKey].as<float>(),
            request[lastKey].as<float>());
        else
          voicing.ApplySettingRampToMidiNotes(
            request["first_note"].as<unsigned>(),
            request["last_note"].as<unsigned>(),
            *selector,
            request[firstKey].as<float>(),
            request[lastKey].as<float>());
        isOk = true;
        hasChangedPipes = true;
      } else
        outResult = cmd
          + " needs first_note <= last_note and the first and last values";
    } else
      outResult = "unknown command";
  }
  if (hasChangedPipes)
    r_target.OnPipesChanged();
  return isOk;
}

std::string GORemoteCommandHandler::HandleLine(
  const std::string &line, Session &ioSession) {
  std::string id = "null";
  std::string result;
  bool isOk = false;

  try {
    const YAML::Node request = YAML::Load(line);

    if (request.IsMap()) {
      if (request["id"])
        id = request["id"].IsScalar() && request["id"].Tag() == "!"
          ? quoteJson(request["id"].as<std::string>())
          : request["id"].as<std::string>();
      isOk = Execute(request, ioSession, result);
    } else
      result = "the request must be a JSON object";
  } catch (const YAML::Exception &e) {
    result = std::string("bad request: ") + e.what();
  }
  return "{\"id\":" + id + ",\"ok\":" + (isOk ? "true" : "false")
    + (isOk ? result : ",\"error\":" + quoteJson(result)) + "}";
}
