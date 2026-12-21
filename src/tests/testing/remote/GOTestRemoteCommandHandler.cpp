/*
 * Copyright 2026 GrandOrgue contributors (see AUTHORS)
 * License GPL-2.0 or later
 * (https://www.gnu.org/licenses/old-licenses/gpl-2.0.html).
 */

#include "GOTestRemoteCommandHandler.h"

#include <memory>
#include <string>
#include <vector>

#include "config/GOAudioDeviceConfig.h"
#include "config/GOConfigFileReader.h"
#include "config/GOConfigReader.h"
#include "config/GOConfigReaderDB.h"
#include "model/pipe-config/GOPipeConfigNode.h"
#include "model/pipe-config/GOPipeConfigTreeNode.h"
#include "model/pipe-config/GOPipeUpdateCallback.h"
#include "remote/GORemoteCommandHandler.h"

#include "GOOrganController.h"
#include "GOTestScope.h"

namespace {

class SilentCallback : public GOPipeUpdateCallback {
public:
  void UpdateAmplitude() override {}
  void UpdateTuning() override {}
  void UpdateAudioGroup() override {}
  void UpdateReleaseTail() override {}
  void UpdateToneBalance() override {}
};

/* root -> Great -> Principal (notes 36, 37), Octave (notes 36, 37) */
class RemoteTestTree {
public:
  SilentCallback m_callback;
  std::unique_ptr<GOPipeConfigTreeNode> o_root;
  std::unique_ptr<GOPipeConfigTreeNode> o_windchest;
  std::unique_ptr<GOPipeConfigTreeNode> o_rank1;
  std::unique_ptr<GOPipeConfigTreeNode> o_rank2;
  std::vector<std::unique_ptr<GOPipeConfigNode>> mo_pipes;
  // mp_pipes[rank * 2 + noteI]
  std::vector<GOPipeConfigNode *> mp_pipes;

  RemoteTestTree(GOOrganController &controller) {
    GOConfigFileReader emptyFile;
    GOConfigReaderDB ini(controller.GetConfig().ODFCheck());

    ini.ReadData(emptyFile, CMBSetting, false);

    GOConfigReader cfg(
      ini,
      controller.GetConfig().ODFCheck(),
      controller.GetConfig().ODFHw1Check());

    o_root = std::make_unique<GOPipeConfigTreeNode>(
      nullptr, &controller, &m_callback);
    o_windchest = std::make_unique<GOPipeConfigTreeNode>(
      o_root.get(), &controller, &m_callback);
    o_rank1 = std::make_unique<GOPipeConfigTreeNode>(
      o_windchest.get(), &controller, &m_callback);
    o_rank2 = std::make_unique<GOPipeConfigTreeNode>(
      o_windchest.get(), &controller, &m_callback);
    o_root->Init(cfg, wxT("Root"), wxEmptyString);
    o_windchest->Init(cfg, wxT("Windchest"), wxEmptyString);
    o_rank1->Init(cfg, wxT("Rank1"), wxEmptyString);
    o_rank2->Init(cfg, wxT("Rank2"), wxEmptyString);
    o_root->SetName(wxT("Organ"));
    o_windchest->SetName(wxT("Great"));
    o_rank1->SetName(wxT("Principal 8'"));
    o_rank2->SetName(wxT("Tierce 1 3/5"));
    for (unsigned rankI = 0; rankI < 2; rankI++) {
      GOPipeConfigNode *pRank = rankI ? o_rank2.get() : o_rank1.get();

      for (unsigned noteI = 0; noteI < 2; noteI++) {
        auto oPipe = std::make_unique<GOPipeConfigNode>(
          pRank, controller, &m_callback, nullptr, 36 + noteI);

        oPipe->Init(
          cfg,
          wxString::Format(wxT("Pipe%u"), rankI * 2 + noteI),
          wxEmptyString);
        mp_pipes.push_back(oPipe.get());
        mo_pipes.push_back(std::move(oPipe));
      }
    }
  }
};

class TestTarget : public GORemoteCommandHandler::Target {
public:
  GOPipeConfigNode *p_root = nullptr;
  unsigned m_NSaves = 0;
  unsigned m_NChanges = 0;
  unsigned m_NApplies = 0;
  unsigned m_NConfigSaves = 0;
  bool m_IsLiveApplicable = true;
  std::vector<GOAudioDeviceConfig> m_devices{
    GOAudioDeviceConfig({wxT("Main"), wxT("Echo")})};

  GOPipeConfigNode *GetRootPipeConfigNode() override { return p_root; }
  wxString GetOrganName() override { return wxT("Test organ"); }
  GORemoteCommandHandler::LoadStatus m_LoadStatus;
  bool m_IsSoundOpen = true;

  GORemoteCommandHandler::LoadStatus GetLoadStatus() override {
    return m_LoadStatus;
  }
  bool IsSoundOpen() override { return m_IsSoundOpen; }
  float GetExternalTuning() override { return 0; }
  std::vector<wxString> GetAudioGroups() override {
    return {wxT("Main"), wxT("Echo")};
  }
  bool SaveOrgan() override {
    m_NSaves++;
    return true;
  }
  void OnPipesChanged() override { m_NChanges++; }
  unsigned m_NRoutingPreparations = 0;
  void PrepareAudioGroupRouting(GOPipeConfigNode &, const wxString &) override {
    m_NRoutingPreparations++;
  }
  std::vector<GOAudioDeviceConfig> &GetAudioDeviceConfigs() override {
    return m_devices;
  }
  bool ApplyAudioOutputs() override {
    m_NApplies++;
    return m_IsLiveApplicable;
  }
  void SaveConfig() override { m_NConfigSaves++; }
  std::vector<GORemoteCommandHandler::EnclosureInfo> GetEnclosures() override {
    return {{wxT("Swell"), 30, 30, false}, {wxT("Choir"), 100, 30, true}};
  }
  unsigned GetSampleRate() override { return 48000; }
  unsigned GetSamplesPerBuffer() override { return 256; }
  std::vector<GORemoteCommandHandler::AudioDeviceInfo> ListAudioDevices()
    override {
    return {{wxT("ALSA: HAT 8 channels"), 8, true}};
  }

  std::vector<wxString> m_SetupGroups;
  unsigned m_SetupSampleRate = 0;
  unsigned m_SetupSamplesPerBuffer = 0;
  std::vector<GORemoteCommandHandler::AudioDeviceSetup> m_SetupDevices;

  bool ApplyAudioSetup(
    const std::vector<wxString> &audioGroups,
    unsigned sampleRate,
    unsigned samplesPerBuffer,
    const std::vector<GORemoteCommandHandler::AudioDeviceSetup> &devices,
    std::string &outError) override {
    m_SetupGroups = audioGroups;
    m_SetupSampleRate = sampleRate;
    m_SetupSamplesPerBuffer = samplesPerBuffer;
    m_SetupDevices = devices;
    return true;
  }
};

/** @return the gain of a group in a channel of the first device, in dB */
float find_gain(
  TestTarget &target, unsigned channelI, const wxString &group, bool isLeft) {
  float gainDb = GOSoundConversions::MUTE_GAIN_DB;

  for (const auto &groupOutput :
       target.m_devices[0].GetChannelOututs()[channelI])
    if (groupOutput.GetName() == group)
      gainDb = isLeft ? groupOutput.GetLeft() : groupOutput.GetRight();
  return gainDb;
}

bool contains(const std::string &text, const std::string &part) {
  return text.find(part) != std::string::npos;
}

} // namespace

GOTestRemoteCommandHandler::~GOTestRemoteCommandHandler() {}

void GOTestRemoteCommandHandler::run() {
  GO_RUN_TEST(TestTokenIsRequired())
  GO_RUN_TEST(TestNoOrgan())
  GO_RUN_TEST(TestLoadStatus())
  GO_RUN_TEST(TestTree())
  GO_RUN_TEST(TestSelectGetSet())
  GO_RUN_TEST(TestRampDeltaRevert())
  GO_RUN_TEST(TestRoute())
  GO_RUN_TEST(TestSaveAndErrors())
  GO_RUN_TEST(TestOutputMatrix())
  GO_RUN_TEST(TestAudioSetup())
}

void GOTestRemoteCommandHandler::TestTokenIsRequired() {
  TestTarget target;
  GORemoteCommandHandler handler(target, wxT("secret"));
  GORemoteCommandHandler::Session session = handler.CreateSession();

  this->GOAssert(!session.isAuthorized, "A token should be needed");
  this->GOAssert(
    contains(
      handler.HandleLine("{\"id\":1,\"cmd\":\"status\"}", session),
      "\"ok\":false"),
    "status should be refused before auth");
  this->GOAssert(
    contains(
      handler.HandleLine(
        "{\"id\":2,\"cmd\":\"auth\",\"token\":\"wrong\"}", session),
      "\"ok\":false"),
    "A wrong token should be refused");
  this->GOAssert(
    contains(
      handler.HandleLine(
        "{\"id\":3,\"cmd\":\"auth\",\"token\":\"secret\"}", session),
      "{\"id\":3,\"ok\":true"),
    "The right token should be accepted");
  this->GOAssert(
    contains(
      handler.HandleLine("{\"id\":4,\"cmd\":\"status\"}", session),
      "\"ok\":true"),
    "status should work after auth");
}

void GOTestRemoteCommandHandler::TestNoOrgan() {
  TestTarget target;
  GORemoteCommandHandler handler(target, wxEmptyString);
  GORemoteCommandHandler::Session session = handler.CreateSession();

  this->GOAssert(session.isAuthorized, "No token should be needed");
  this->GOAssert(
    contains(
      handler.HandleLine("{\"cmd\":\"status\"}", session), "\"organ\":null"),
    "status should report no organ");
  this->GOAssert(
    contains(
      handler.HandleLine("{\"cmd\":\"groups\"}", session),
      "\"groups\":[\"Main\",\"Echo\"]"),
    "groups should list the audio groups");
  this->GOAssert(
    contains(
      handler.HandleLine("{\"cmd\":\"tree\"}", session), "no organ is open"),
    "tree should need an organ");
}

void GOTestRemoteCommandHandler::TestLoadStatus() {
  using LoadState = GORemoteCommandHandler::LoadState;

  TestTarget target;
  GORemoteCommandHandler handler(target, wxEmptyString);
  GORemoteCommandHandler::Session session = handler.CreateSession();
  const std::string statusLine = "{\"cmd\":\"status\"}";

  GOAssert(
    contains(
      handler.HandleLine(statusLine, session),
      "\"load_state\":\"none\",\"load_percent\":0,\"load_error\":null,"
      "\"sound_open\":true"),
    "status should report that nothing is loaded");

  target.m_LoadStatus = {LoadState::LOADING, 42, wxEmptyString};
  target.m_IsSoundOpen = false;
  GOAssert(
    contains(
      handler.HandleLine(statusLine, session),
      "\"load_state\":\"loading\",\"load_percent\":42,\"load_error\":null,"
      "\"sound_open\":false"),
    "status should report the progress");
  GOAssert(
    contains(
      handler.HandleLine("{\"cmd\":\"save_config\"}", session),
      "the organ is loading")
      && target.m_NConfigSaves == 0,
    "other commands should be refused while loading");

  target.m_LoadStatus = {LoadState::FAILED, 42, wxT("no \"file\"")};
  GOAssert(
    contains(
      handler.HandleLine(statusLine, session),
      "\"load_state\":\"failed\",\"load_percent\":42,"
      "\"load_error\":\"no \\\"file\\\"\""),
    "status should report the reason of the failure");

  target.m_LoadStatus = {LoadState::LOADED, 99, wxEmptyString};
  GOAssert(
    contains(
      handler.HandleLine(statusLine, session), "\"load_state\":\"loaded\""),
    "status should report that the organ is loaded");
  GOAssert(
    contains(
      handler.HandleLine("{\"cmd\":\"save_config\"}", session), "\"ok\":true"),
    "other commands should work after loading");
}

void GOTestRemoteCommandHandler::TestTree() {
  RemoteTestTree tree(*this->controller);
  TestTarget target;
  GORemoteCommandHandler handler(target, wxEmptyString);
  GORemoteCommandHandler::Session session = handler.CreateSession();

  target.p_root = tree.o_root.get();

  const std::string response
    = handler.HandleLine("{\"cmd\":\"tree\"}", session);

  this->GOAssert(contains(response, "\"name\":\"Great\""), response);
  this->GOAssert(
    contains(response, "\"name\":\"Principal 8'\""), "Rank should be listed");
  this->GOAssert(
    contains(response, "\"notes\":[36,37]"), "Notes should be listed");
  this->GOAssert(
    !contains(response, "Pipe0"), "Pipes should not be listed as children");
}

void GOTestRemoteCommandHandler::TestSelectGetSet() {
  RemoteTestTree tree(*this->controller);
  TestTarget target;
  GORemoteCommandHandler handler(target, wxEmptyString);
  GORemoteCommandHandler::Session session = handler.CreateSession();

  target.p_root = tree.o_root.get();
  this->GOAssert(
    contains(
      handler.HandleLine(
        "{\"cmd\":\"set\",\"setting\":\"gain\",\"note\":36,\"value\":1}",
        session),
      "no pipes are selected"),
    "set should need a selection");

  const std::string selected = handler.HandleLine(
    "{\"id\":\"a\",\"cmd\":\"select\",\"nodes\":[[\"Great\",\"Tierce 1 "
    "3/5\"],[0,0]]}",
    session);

  this->GOAssert(
    contains(selected, "{\"id\":\"a\",\"ok\":true,\"notes\":[36,37]}"),
    selected);
  this->GOAssert(
    contains(
      handler.HandleLine(
        "{\"cmd\":\"set\",\"setting\":\"gain\",\"note\":36,\"value\":2.5}",
        session),
      "\"ok\":true"),
    "set should succeed");
  this->GOAssert(
    tree.mp_pipes[0]->GetPipeConfig().GetGain() == 2.5f
      && tree.mp_pipes[2]->GetPipeConfig().GetGain() == 2.5f,
    "set should change the pipes of both ranks at once");
  this->GOAssert(target.m_NChanges == 1, "set should refresh the windows");

  const std::string values = handler.HandleLine(
    "{\"cmd\":\"get\",\"setting\":\"gain\",\"notes\":[36]}", session);

  this->GOAssert(
    contains(values, "\"values\":[{\"note\":36,\"value\":2.5}]"), values);
}

void GOTestRemoteCommandHandler::TestRampDeltaRevert() {
  RemoteTestTree tree(*this->controller);
  TestTarget target;
  GORemoteCommandHandler handler(target, wxEmptyString);
  GORemoteCommandHandler::Session session = handler.CreateSession();

  target.p_root = tree.o_root.get();

  const float originalTuning
    = tree.mp_pipes[0]->GetPipeConfig().GetManualTuning();

  handler.HandleLine(
    "{\"cmd\":\"select\",\"nodes\":[[\"Great\",\"Principal 8'\"]]}", session);
  handler.HandleLine(
    "{\"cmd\":\"ramp\",\"setting\":\"manual_tuning\",\"first_note\":36,"
    "\"last_note\":37,\"first_value\":-2,\"last_value\":2}",
    session);
  this->GOAssert(
    tree.mp_pipes[0]->GetPipeConfig().GetManualTuning() == -2.0f
      && tree.mp_pipes[1]->GetPipeConfig().GetManualTuning() == 2.0f,
    "ramp should set the ends of the range");
  handler.HandleLine(
    "{\"cmd\":\"delta_all\",\"setting\":\"manual_tuning\",\"delta\":1}",
    session);
  this->GOAssert(
    tree.mp_pipes[0]->GetPipeConfig().GetManualTuning() == -1.0f
      && tree.mp_pipes[1]->GetPipeConfig().GetManualTuning() == 3.0f,
    "delta_all should add to every pipe");
  this->GOAssert(
    tree.mp_pipes[2]->GetPipeConfig().GetManualTuning() == originalTuning,
    "an unselected rank should not change");
  handler.HandleLine("{\"cmd\":\"revert\"}", session);
  this->GOAssert(
    tree.mp_pipes[0]->GetPipeConfig().GetManualTuning() == originalTuning
      && tree.mp_pipes[1]->GetPipeConfig().GetManualTuning() == originalTuning,
    "revert should restore the selection time values");
}

void GOTestRemoteCommandHandler::TestRoute() {
  RemoteTestTree tree(*this->controller);
  TestTarget target;
  GORemoteCommandHandler handler(target, wxEmptyString);
  GORemoteCommandHandler::Session session = handler.CreateSession();

  target.p_root = tree.o_root.get();
  this->GOAssert(
    contains(
      handler.HandleLine(
        "{\"cmd\":\"route\",\"node\":[\"Great\",\"Principal 8'\"],"
        "\"group\":\"Echo\"}",
        session),
      "\"ok\":true"),
    "route should succeed");
  this->GOAssert(
    tree.o_rank1->GetPipeConfig().GetAudioGroup() == wxT("Echo"),
    "route should set the audio group of the rank");
  this->GOAssert(target.m_NChanges == 1, "route should refresh the windows");
  this->GOAssert(
    target.m_NRoutingPreparations == 1,
    "route should prepare the sound routing first");
  this->GOAssert(
    contains(
      handler.HandleLine(
        "{\"cmd\":\"route\",\"node\":[\"Great\"],\"group\":\"Nowhere\"}",
        session),
      "\"ok\":false"),
    "an unknown group should be refused");
  this->GOAssert(
    contains(
      handler.HandleLine(
        "{\"cmd\":\"route\",\"node\":[\"Great\",\"Principal 8'\"],"
        "\"group\":\"\"}",
        session),
      "\"ok\":true"),
    "an empty group should be accepted");
  this->GOAssert(
    tree.o_rank1->GetPipeConfig().GetAudioGroup().IsEmpty(),
    "an empty group should make the rank inherit");
  this->GOAssert(
    contains(
      handler.HandleLine(
        "{\"cmd\":\"release_tail\",\"node\":[\"Great\",\"Principal 8'\"],"
        "\"ms\":800}",
        session),
      "\"effective_release_tail\":800")
      && tree.o_rank1->GetPipeConfig().GetReleaseTail() == 800,
    "release_tail should set the release tail of the rank");
  this->GOAssert(
    contains(
      handler.HandleLine(
        "{\"cmd\":\"release_tail\",\"node\":[\"Great\"],\"ms\":5000}", session),
      "\"ok\":false"),
    "a release tail over 3000 ms should be refused");
}

void GOTestRemoteCommandHandler::TestSaveAndErrors() {
  RemoteTestTree tree(*this->controller);
  TestTarget target;
  GORemoteCommandHandler handler(target, wxEmptyString);
  GORemoteCommandHandler::Session session = handler.CreateSession();

  target.p_root = tree.o_root.get();
  this->GOAssert(
    contains(handler.HandleLine("{\"cmd\":\"save\"}", session), "\"ok\":true")
      && target.m_NSaves == 1,
    "save should save the organ");
  this->GOAssert(
    contains(handler.HandleLine("{not json", session), "\"ok\":false"),
    "bad JSON should be an error");
  this->GOAssert(
    contains(handler.HandleLine("{\"cmd\":\"fly\"}", session), "unknown"),
    "an unknown command should be an error");
  this->GOAssert(
    contains(
      handler.HandleLine(
        "{\"cmd\":\"select\",\"nodes\":[[\"Swell\"]]}", session),
      "\"ok\":false"),
    "an unknown node should be refused");
}

void GOTestRemoteCommandHandler::TestOutputMatrix() {
  TestTarget target;
  GORemoteCommandHandler handler(target, wxEmptyString);
  GORemoteCommandHandler::Session session = handler.CreateSession();

  target.m_devices[0].SetLogicalName(wxT("HAT"));

  const std::string outputs
    = handler.HandleLine("{\"cmd\":\"outputs\"}", session);

  this->GOAssert(
    contains(outputs, "\"name\":\"HAT\"")
      && contains(outputs, "[{\"group\":\"Main\",\"left\":0,\"right\":null}"),
    "outputs should list the matrix without an organ, muted as null: "
      + outputs);
  this->GOAssert(
    contains(
      handler.HandleLine(
        "{\"cmd\":\"channel_gain\",\"device\":0,\"channel\":1,"
        "\"group\":\"Echo\",\"left\":-6.5,\"right\":null}",
        session),
      "\"live\":true")
      && target.m_NApplies == 1,
    "channel_gain should apply the matrix live");
  this->GOAssert(
    find_gain(target, 1, wxT("Echo"), true) == -6.5f
      && find_gain(target, 1, wxT("Echo"), false)
        == GOSoundConversions::MUTE_GAIN_DB,
    "channel_gain should set left and mute right");
  handler.HandleLine(
    "{\"cmd\":\"channel_gain\",\"device\":0,\"channel\":0,"
    "\"group\":\"Main\",\"left\":-500}",
    session);
  this->GOAssert(
    find_gain(target, 0, wxT("Main"), true) == GOSoundConversions::MUTE_GAIN_DB
      && find_gain(target, 0, wxT("Main"), false)
        == GOSoundConversions::MUTE_GAIN_DB,
    "a gain below the minimum should mute; the other side should stay");
  target.m_IsLiveApplicable = false;
  this->GOAssert(
    contains(
      handler.HandleLine(
        "{\"cmd\":\"channel_gain\",\"device\":0,\"channel\":0,"
        "\"group\":\"Main\",\"right\":3}",
        session),
      "\"live\":false"),
    "channel_gain should report when a restart is needed");
  this->GOAssert(
    contains(
      handler.HandleLine(
        "{\"cmd\":\"channel_gain\",\"device\":0,\"channel\":2,"
        "\"group\":\"Main\",\"left\":0}",
        session),
      "channel must be")
      && contains(
        handler.HandleLine(
          "{\"cmd\":\"channel_gain\",\"device\":1,\"channel\":0,"
          "\"group\":\"Main\",\"left\":0}",
          session),
        "device must be")
      && contains(
        handler.HandleLine(
          "{\"cmd\":\"channel_gain\",\"device\":0,\"channel\":0,"
          "\"group\":\"Pedal\",\"left\":0}",
          session),
        "group must be"),
    "a wrong device, channel or group should be refused");
  this->GOAssert(
    contains(
      handler.HandleLine("{\"cmd\":\"save_config\"}", session), "\"ok\":true")
      && target.m_NConfigSaves == 1,
    "save_config should write the settings");
}

void GOTestRemoteCommandHandler::TestAudioSetup() {
  TestTarget target;
  GORemoteCommandHandler handler(target, wxEmptyString);
  GORemoteCommandHandler::Session session = handler.CreateSession();

  this->GOAssert(
    contains(
      handler.HandleLine("{\"cmd\":\"audio_devices\"}", session),
      "{\"name\":\"ALSA: HAT 8 channels\",\"channels\":8,\"default\":true}"),
    "audio_devices should list the devices");
  this->GOAssert(
    contains(
      handler.HandleLine("{\"cmd\":\"outputs\"}", session),
      "\"sample_rate\":48000,\"samples_per_buffer\":256"),
    "outputs should give the sample rate and the buffer size");
  this->GOAssert(
    contains(
      handler.HandleLine("{\"cmd\":\"enclosures\"}", session),
      "{\"name\":\"Choir\",\"value\":100,\"effective\":30,\"following\":true}"),
    "enclosures should give the own and the effective positions");

  const std::string response = handler.HandleLine(
    "{\"cmd\":\"audio_setup\",\"groups\":[\"Great\",\"Pedal\"],"
    "\"samples_per_buffer\":128,\"devices\":[{\"name\":\"ALSA: HAT 8 "
    "channels\",\"latency_ms\":20,\"channels\":[[{\"group\":\"Great\","
    "\"left\":0}],[{\"group\":\"Great\",\"right\":-3},{\"group\":"
    "\"Pedal\",\"left\":0,\"right\":0}]]}]}",
    session);

  this->GOAssert(
    contains(response, "\"ok\":true")
      && contains(response, "\"sound_open\":true"),
    "audio_setup should succeed: " + response);
  this->GOAssert(
    target.m_SetupGroups.size() == 2 && target.m_SetupGroups[1] == wxT("Pedal")
      && target.m_SetupSampleRate == 48000
      && target.m_SetupSamplesPerBuffer == 128,
    "audio_setup should hand over the groups and keep the sample rate");

  const auto &devices = target.m_SetupDevices;

  this->GOAssert(
    devices.size() == 1 && devices[0].latencyMs == 20
      && devices[0].channels.size() == 2 && devices[0].channels[1].size() == 2
      && devices[0].channels[1][0].GetRight() == -3.0f
      && devices[0].channels[1][0].GetLeft() == GOSoundConversions::MUTE_GAIN_DB
      && devices[0].channels[1][1].GetName() == wxT("Pedal"),
    "audio_setup should hand over the channel matrix");
  this->GOAssert(
    contains(
      handler.HandleLine(
        "{\"cmd\":\"audio_setup\",\"groups\":[\"A\",\"A\"],\"devices\":"
        "[{\"name\":\"x\",\"channels\":[[]]}]}",
        session),
      "unique")
      && contains(
        handler.HandleLine(
          "{\"cmd\":\"audio_setup\",\"groups\":[\"A\"],\"devices\":"
          "[{\"name\":\"x\",\"channels\":[[{\"group\":\"B\",\"left\":0}]]}]}",
          session),
        "not in groups")
      && contains(
        handler.HandleLine(
          "{\"cmd\":\"audio_setup\",\"groups\":[\"A\"],\"devices\":[]}",
          session),
        "devices must be"),
    "audio_setup should refuse duplicate groups, unknown groups and no "
    "devices");
}
