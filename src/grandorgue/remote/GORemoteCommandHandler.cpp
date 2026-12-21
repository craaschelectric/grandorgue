/*
 * Copyright 2026 GrandOrgue contributors (see AUTHORS)
 * License GPL-2.0 or later
 * (https://www.gnu.org/licenses/old-licenses/gpl-2.0.html).
 */

#include "GORemoteCommandHandler.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include <yaml-cpp/yaml.h>

#include "config/GOAudioDeviceConfig.h"
#include "model/pipe-config/GOPipeConfigNode.h"
#include "sound/dsp-kernels/GOSoundConversions.h"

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

/** @return the name of the load state in the protocol */
std::string load_state_name(GORemoteCommandHandler::LoadState state) {
  using LoadState = GORemoteCommandHandler::LoadState;

  return state == LoadState::LOADING ? "loading"
    : state == LoadState::LOADED     ? "loaded"
    : state == LoadState::FAILED     ? "failed"
                                     : "none";
}

/** @return the gain in dB, or null if the output is muted */
std::string format_gain(float gainDb) {
  return GOAudioDeviceConfig::isEnabled(gainDb) ? format_number(gainDb)
                                                : std::string("null");
}

/**
 * Reads an output gain of the protocol: a number in dB, null or a number
 * below GOSoundConversions::MIN_GAIN_DB mutes the output
 */
float gain_or_mute(const YAML::Node &value) {
  const float gainDb
    = value.IsNull() ? GOSoundConversions::MUTE_GAIN_DB : value.as<float>();

  return GOAudioDeviceConfig::isEnabled(gainDb)
    ? std::min(gainDb, GOSoundConversions::MAX_GAIN_DB)
    : GOSoundConversions::MUTE_GAIN_DB;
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
  ioJson += ",\"release_tail\":"
    + std::to_string(node.GetPipeConfig().GetReleaseTail());
  ioJson += ",\"effective_release_tail\":"
    + std::to_string(node.GetEffectiveReleaseTail());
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
    const LoadStatus loadStatus = r_target.GetLoadStatus();

    isOk = true;
    outResult = ",\"organ\":"
      + (hasOrgan ? quoteJson(to_utf8(r_target.GetOrganName()))
                  : std::string("null"))
      + ",\"selected_notes\":" + format_notes(voicing.GetVoicedMidiNotes())
      + ",\"tuning_offset\":" + std::to_string(r_target.GetExternalTuning())
      + ",\"load_state\":" + quoteJson(load_state_name(loadStatus.state))
      + ",\"load_percent\":" + std::to_string(loadStatus.percent)
      + ",\"load_error\":"
      + (loadStatus.error.IsEmpty() ? std::string("null")
                                    : quoteJson(to_utf8(loadStatus.error)))
      + ",\"sound_open\":" + (r_target.IsSoundOpen() ? "true" : "false");
  } else if (r_target.GetLoadStatus().state == LoadState::LOADING)
    outResult = "the organ is loading";
  else if (cmd == "groups") {
    std::string groups;

    for (const wxString &group : r_target.GetAudioGroups()) {
      groups += groups.empty() ? "" : ",";
      groups += quoteJson(to_utf8(group));
    }
    isOk = true;
    outResult = ",\"groups\":[" + groups + "]";
  } else if (cmd == "outputs") {
    std::string devices;
    unsigned deviceI = 0;

    for (const GOAudioDeviceConfig &device : r_target.GetAudioDeviceConfigs()) {
      const auto &channelOutputs = device.GetChannelOututs();
      std::string channels;

      for (unsigned channelI = 0; channelI < device.GetChannels(); channelI++) {
        std::string routes;

        if (channelI < channelOutputs.size())
          for (const auto &groupOutput : channelOutputs[channelI]) {
            routes += routes.empty() ? "" : ",";
            routes += "{\"group\":" + quoteJson(to_utf8(groupOutput.GetName()))
              + ",\"left\":" + format_gain(groupOutput.GetLeft())
              + ",\"right\":" + format_gain(groupOutput.GetRight()) + "}";
          }
        channels += channels.empty() ? "" : ",";
        channels += "[" + routes + "]";
      }
      devices += devices.empty() ? "" : ",";
      devices += "{\"device\":" + std::to_string(deviceI)
        + ",\"name\":" + quoteJson(to_utf8(device.GetLogicalName()))
        + ",\"latency_ms\":" + std::to_string(device.GetDesiredLatency())
        + ",\"channels\":[" + channels + "]}";
      deviceI++;
    }
    isOk = true;
    outResult = ",\"sample_rate\":" + std::to_string(r_target.GetSampleRate())
      + ",\"samples_per_buffer\":"
      + std::to_string(r_target.GetSamplesPerBuffer()) + ",\"devices\":["
      + devices + "]";
  } else if (cmd == "channel_gain") {
    std::vector<GOAudioDeviceConfig> &devices
      = r_target.GetAudioDeviceConfigs();
    const int deviceI = request["device"] ? request["device"].as<int>() : -1;
    const int channelI = request["channel"] ? request["channel"].as<int>() : -1;
    const wxString group = request["group"]
      ? wxString::FromUTF8(request["group"].as<std::string>())
      : wxString();
    bool isKnownGroup = false;

    for (const wxString &existing : r_target.GetAudioGroups())
      isKnownGroup = isKnownGroup || existing == group;
    if (deviceI < 0 || deviceI >= (int)devices.size())
      outResult = "device must be the index of an audio output device";
    else if (channelI < 0 || channelI >= (int)devices[deviceI].GetChannels())
      outResult = "channel must be a channel index of the device";
    else if (!isKnownGroup)
      outResult = "group must be an audio group name";
    else if (!request["left"] && !request["right"])
      outResult = "left or right gain in dB is required";
    else {
      GOAudioDeviceConfig &device = devices[deviceI];

      if (request["left"])
        device.SetOutputVolume(
          channelI, group, true, gain_or_mute(request["left"]));
      if (request["right"])
        device.SetOutputVolume(
          channelI, group, false, gain_or_mute(request["right"]));
      isOk = true;
      outResult = std::string(",\"live\":")
        + (r_target.ApplyAudioOutputs() ? "true" : "false");
    }
  } else if (cmd == "save_config") {
    r_target.SaveConfig();
    isOk = true;
  } else if (cmd == "enclosures") {
    std::string enclosures;

    for (const auto &enclosure : r_target.GetEnclosures()) {
      enclosures += enclosures.empty() ? "" : ",";
      enclosures += "{\"name\":" + quoteJson(to_utf8(enclosure.name))
        + ",\"value\":" + std::to_string(enclosure.ownValue)
        + ",\"effective\":" + std::to_string(enclosure.effectiveValue)
        + ",\"following\":" + (enclosure.isFollowing ? "true" : "false") + "}";
    }
    isOk = true;
    outResult = ",\"enclosures\":[" + enclosures + "]";
  } else if (cmd == "audio_devices") {
    std::string devices;

    for (const auto &device : r_target.ListAudioDevices()) {
      devices += devices.empty() ? "" : ",";
      devices += "{\"name\":" + quoteJson(to_utf8(device.name))
        + ",\"channels\":" + std::to_string(device.nChannels)
        + ",\"default\":" + (device.isDefault ? "true" : "false") + "}";
    }
    isOk = true;
    outResult = ",\"devices\":[" + devices + "]";
  } else if (cmd == "audio_setup") {
    const YAML::Node groupsNode = request["groups"];
    const YAML::Node devicesNode = request["devices"];
    const unsigned sampleRate = request["sample_rate"]
      ? request["sample_rate"].as<unsigned>()
      : r_target.GetSampleRate();
    const unsigned samplesPerBuffer = request["samples_per_buffer"]
      ? request["samples_per_buffer"].as<unsigned>()
      : r_target.GetSamplesPerBuffer();
    std::vector<wxString> audioGroups;
    std::vector<AudioDeviceSetup> devices;
    std::string error;

    if (!groupsNode || !groupsNode.IsSequence() || groupsNode.size() == 0)
      error = "groups must be a list of audio group names";
    for (unsigned nGroups = error.empty() ? groupsNode.size() : 0, groupI = 0;
         groupI < nGroups;
         groupI++) {
      const wxString group
        = wxString::FromUTF8(groupsNode[groupI].as<std::string>());

      if (
        group.IsEmpty()
        || std::find(audioGroups.begin(), audioGroups.end(), group)
          != audioGroups.end())
        error = "audio group names must be unique and not empty";
      audioGroups.push_back(group);
    }
    if (error.empty() && (sampleRate < 1000 || sampleRate > 192000))
      error = "sample_rate must be from 1000 to 192000";
    if (error.empty() && (samplesPerBuffer < 1 || samplesPerBuffer > 1024))
      error = "samples_per_buffer must be from 1 to 1024";
    if (
      error.empty()
      && (!devicesNode || !devicesNode.IsSequence() || devicesNode.size() == 0))
      error = "devices must be a list of output devices";
    for (unsigned nDevices = error.empty() ? devicesNode.size() : 0,
                  deviceI = 0;
         deviceI < nDevices;
         deviceI++) {
      const YAML::Node deviceNode = devicesNode[deviceI];
      const YAML::Node channelsNode = deviceNode["channels"];
      AudioDeviceSetup device;

      device.name = deviceNode["name"]
        ? wxString::FromUTF8(deviceNode["name"].as<std::string>())
        : wxString();
      device.latencyMs = deviceNode["latency_ms"]
        ? deviceNode["latency_ms"].as<unsigned>()
        : 50;
      if (
        device.name.IsEmpty() || !channelsNode || !channelsNode.IsSequence()
        || channelsNode.size() == 0 || channelsNode.size() > 255)
        error = "every device needs a name and a list of 1 to 255 channels";
      for (unsigned nChannels = error.empty() ? channelsNode.size() : 0,
                    channelI = 0;
           channelI < nChannels;
           channelI++) {
        const YAML::Node routesNode = channelsNode[channelI];
        std::vector<GOAudioDeviceConfig::GroupOutput> routes;

        for (unsigned nRoutes = routesNode.IsSequence() ? routesNode.size() : 0,
                      routeI = 0;
             routeI < nRoutes;
             routeI++) {
          const YAML::Node routeNode = routesNode[routeI];
          const wxString group = routeNode["group"]
            ? wxString::FromUTF8(routeNode["group"].as<std::string>())
            : wxString();
          const bool isKnownGroup
            = std::find(audioGroups.begin(), audioGroups.end(), group)
            != audioGroups.end();

          if (isKnownGroup)
            routes.emplace_back(
              group,
              routeNode["left"] ? gain_or_mute(routeNode["left"])
                                : GOSoundConversions::MUTE_GAIN_DB,
              routeNode["right"] ? gain_or_mute(routeNode["right"])
                                 : GOSoundConversions::MUTE_GAIN_DB);
          else
            error = "a channel routes an audio group that is not in groups";
        }
        device.channels.push_back(routes);
      }
      devices.push_back(device);
    }
    if (error.empty()) {
      const bool isSoundOpen = r_target.ApplyAudioSetup(
        audioGroups, sampleRate, samplesPerBuffer, devices, error);

      isOk = error.empty();
      hasChangedPipes = isOk;
      outResult = isOk
        ? std::string(",\"sound_open\":") + (isSoundOpen ? "true" : "false")
        : error;
    } else
      outResult = error;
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
  } else if (cmd == "release_tail") {
    GOPipeConfigNode *pNode
      = request["node"] ? FindNode(request["node"]) : nullptr;
    const int releaseTailMs = request["ms"] ? request["ms"].as<int>() : -1;

    if (!pNode)
      outResult = "node must be an existing node path";
    else if (releaseTailMs < 0 || releaseTailMs > 3000)
      outResult = "ms must be from 0 (no limit of its own) to 3000";
    else {
      pNode->GetPipeConfig().SetReleaseTail((uint16_t)releaseTailMs);
      isOk = true;
      hasChangedPipes = true;
      outResult = ",\"effective_release_tail\":"
        + std::to_string(pNode->GetEffectiveReleaseTail());
    }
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
      const GOPipeConfigNode *pParent = pNode->GetParent();

      r_target.PrepareAudioGroupRouting(
        *pNode,
        group.IsEmpty() && pParent ? pParent->GetEffectiveAudioGroup() : group);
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
