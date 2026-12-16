#pragma once

#include <Arduino.h>
#include <Mesh.h>

/*------------ Frame Protocol --------------*/
#define FIRMWARE_VER_CODE 14

#ifndef FIRMWARE_BUILD_DATE
#define FIRMWARE_BUILD_DATE "3 Dec 2026"
#endif

#ifndef FIRMWARE_VERSION
#ifdef APRSPH_T114_UI
#define FIRMWARE_VERSION "v1.19-APRSPH-a4b"
#else
#define FIRMWARE_VERSION "v1.19.0"
#endif
#endif

#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
#include <InternalFileSystem.h>
#elif defined(RP2040_PLATFORM)
#include <LittleFS.h>
#elif defined(ESP32)
#include <SPIFFS.h>
#endif

#include "DataStore.h"
#include "AdHocRelayTimeout.h"
#include <helpers/CompanionNodePrefs.h>

#include <RTClib.h>
#include <helpers/ArduinoHelpers.h>
#include <helpers/BaseSerialInterface.h>
#include <helpers/IdentityStore.h>
#include <helpers/SimpleMeshTables.h>
#include <helpers/StaticPoolPacketManager.h>
#include <target.h>

/* ---------------------------------- CONFIGURATION ------------------------------------- */

#ifndef LORA_FREQ
#define LORA_FREQ 915.0
#endif
#ifndef LORA_BW
#define LORA_BW 250
#endif
#ifndef LORA_SF
#define LORA_SF 10
#endif
#ifndef LORA_CR
#define LORA_CR 5
#endif
#ifndef LORA_TX_POWER
#define LORA_TX_POWER 20
#endif
#ifndef MAX_LORA_TX_POWER
#define MAX_LORA_TX_POWER LORA_TX_POWER
#endif

#ifndef MAX_CONTACTS
#define MAX_CONTACTS 100
#endif

#ifndef OFFLINE_QUEUE_SIZE
#define OFFLINE_QUEUE_SIZE 16
#endif

#ifndef BLE_NAME_PREFIX
#define BLE_NAME_PREFIX "MeshCore-"
#endif

#include <helpers/BaseChatMesh.h>
#include <helpers/TransportKeyStore.h>
#include <helpers/MeshEventListener.h>

/* -------------------------------------------------------------------------------------- */

#define REQ_TYPE_GET_STATUS             0x01 // same as _GET_STATS
#define REQ_TYPE_KEEP_ALIVE             0x02
#define REQ_TYPE_GET_TELEMETRY_DATA     0x03

struct AdvertPath {
  uint8_t pubkey_prefix[7];
  uint8_t path_len;
  char    name[32];
  uint32_t recv_timestamp;
  uint8_t path[MAX_PATH_SIZE];
};

#include "OutboxV056.h"
#include "Alpha3Logic.h"
class MyMesh : public BaseChatMesh, public DataStoreHost {
  OutboxV056 outbox_v056;
  Alpha3Groups<MAX_HASH_SIZE,5+MAX_TEXT_LEN> group_v056;
  void serviceGroupV056(uint32_t now);
  uint8_t groupPathEvidenceV056(const mesh::Packet* pkt);
  bool handleGroupOutboxV056(const char* arg,char* reply,uint32_t now);
  void serviceOutboxV056();
#ifdef APRSPH_T114_UI
  // Versioned, identity-bound snapshots. Restored entries start paused.
  struct DMJournal {
    uint32_t magic, generation;
    uint8_t owner[32];
    struct Row { uint32_t timestamp, appAck; uint16_t id; uint8_t retries, attempt, nacks; uint8_t key[32]; char text[OutboxV056::TEXT+1]; uint32_t acks[4]; } rows[OutboxV056::CAP];
    struct Receipt {uint32_t timestamp, epoch, delay; uint16_t id; uint8_t retries; uint8_t key[32];} receipts[OutboxV056::HISTORY];
    uint8_t count;
    uint32_t crc;
  } dm_saved{};
#ifdef APRSPH_PRIVACY_LAB
  bool _privacyLocked=false,_privacyFault=false,_privacyVerified=false;
  uint32_t _privacyRetryStart=0,_privacyRetryDuration=0;
#endif
  bool dm_journal_failed=false, dm_restored=false;
  uint32_t dm_write_after=0, dm_check_after=0;
  static uint32_t dmJournalCRC(const DMJournal& j);
  bool readDMJournal(unsigned slot, DMJournal& j);
  void restoreDMJournal();
  void checkpointDMJournal();
#endif
public:
  // FAKETEC_UI_V053_RELAY_ECHO: a received matching retransmission, not an ACK.
  enum ChannelRelayStatus : uint8_t {
    CHANNEL_RELAY_NONE = 0,
    CHANNEL_RELAY_QUEUED = 1,
    CHANNEL_RELAY_LISTENING = 2,
    CHANNEL_RELAY_SEEN = 3,
    CHANNEL_RELAY_UNCONFIRMED = 4,
    CHANNEL_RELAY_TX_FAILED = 5,
    CHANNEL_RELAY_QUEUE_STALE = 6
  };

  MyMesh(mesh::Radio &radio, mesh::RNG &rng, mesh::RTCClock &rtc, SimpleMeshTables &tables, DataStore& store);

  void begin();
  void startInterface(BaseSerialInterface &serial);
  void setListener(MeshEventListener* listener) { _listener = listener; }

  const char *getNodeName();
  NodePrefs *getNodePrefs();
#ifdef APRSPH_T114_UI
#ifdef APRSPH_PRIVACY_LAB
  bool privacyEnabled() const {return AprsphPrivacy::enabled(_prefs.privacy);}
  bool privacyLocked() const {return _privacyLocked;}
  bool privacyScreenOnly() const {return AprsphPrivacy::screenOnly(_prefs.privacy)&&!_privacyFault;}
  bool privacyInterfacesBlocked() const {return _privacyLocked&&!privacyScreenOnly();}
  bool privacyToggleMode();
  bool privacyManualLock();
  bool privacyTryBondUnlock();
  bool privacyPhonePresent() const;
  const char* privacyBondStatus() const;
  // Compatibility recovery: Connected protects the local UI, while ordinary
  // encrypted MeshCore app traffic is permitted just as in Screen mode.
  // Full Privacy and storage faults still block the external interfaces.
  bool privacyCommandsBlocked() const {return privacyInterfacesBlocked();}
  bool privacyConnectedHold() const {return AprsphPrivacy::connectedHold(_prefs.privacy)&&!_privacyFault;}
  bool privacyFault() const {return _privacyFault;}
  unsigned privacyAutoSeconds() const {return AprsphPrivacy::autoSeconds(_prefs.privacy.autoIndex);}
  unsigned privacyWait() const;
  void privacyLock();
  void privacyUnlock();
  void privacyCancelAuthorization(){_privacyVerified=false;}
  bool privacyVerify(const char* pin,unsigned len);
  bool privacySetPIN(const char* pin,unsigned len);
  bool privacyDisable();
  bool privacyCycleAuto();
#endif
  bool fieldSetName(const char* name);
  const char* fieldSetRadio(unsigned preset); // error or reboot
  const char* fieldSetRadioCustom(uint32_t khz,float bw,uint8_t sf,uint8_t cr);
  const char* fieldSetLocation(int32_t lat,int32_t lon);
  const char* fieldSetLocationShare(bool share);
  const char* fieldSetPower(int dbm); // error or nullptr on success
  const char* fieldRadioBlocker();
#endif
  uint32_t getBLEPin();
  void setBLEPin(uint32_t active_pin);

  void loop();
  int sendMessage(const ContactInfo& recipient, uint32_t timestamp, uint8_t attempt, const char* text, uint32_t& expected_ack, uint32_t& est_timeout);
  int outboxCount() const { return outbox_v056.count(); }
  unsigned groupOutboxCount() const {return group_v056.count();}
  bool groupOutboxEnabled() const {return group_v056.enabled;}
  bool groupOutboxAny() const {return group_v056.any;}
  void setGroupOutboxEnabled(bool on){group_v056.enabled=on;}
  void setGroupOutboxAny(bool any){group_v056.any=any;}
  using GroupItemV056=Alpha3Groups<MAX_HASH_SIZE,5+MAX_TEXT_LEN>::Item;
  const GroupItemV056* getGroupOutboxSlot(unsigned n) const {return n<3&&group_v056.items[n].used?&group_v056.items[n]:nullptr;}
  bool groupOutboxRequest(uint16_t id){auto i=group_v056.find(id);return i&&group_v056.request(*i,_ms->getMillis());}
  bool groupOutboxCancel(uint16_t id){auto i=group_v056.find(id);if(!i)return false;i->used=false;return true;}
  const char* groupOutboxState(const GroupItemV056& i) const {return group_v056.state(i,_ms->getMillis());}
  unsigned groupOutboxConfirmed() const {return group_v056.confirmed;}
  bool sendGroupMessage(uint32_t ts,mesh::GroupChannel& ch,const char* sender,const char* text,int len){return sendGroupMessageWatched(ts,ch,sender,text,len);}
  bool outboxPaused() const { return outbox_v056.paused; }
  bool outboxEnabled() const { return outbox_v056.enabled; }
  void outboxPause(bool p) { outbox_v056.paused=p; }
#ifdef APRSPH_T114_UI
  bool outboxRecovered() const {return dm_restored;}
  bool outboxStorageFailed() const {return dm_journal_failed;}
  bool resumeRecoveredOutbox();
  // Fixed-size, local UI history slots; never exposed as new RF commands.
  bool readUIHistory(unsigned slot,void* data,size_t len);
  bool writeUIHistory(unsigned slot,const void* data,size_t len);
  void discardRecoveredOutbox(){for(auto& i:outbox_v056.items)i.used=false;dm_restored=false;outbox_v056.paused=true;checkpointDMJournal();}
#endif
  const OutboxV056::Item* getOutboxSlot(unsigned slot) const { return slot<OutboxV056::CAP && outbox_v056.items[slot].used ? &outbox_v056.items[slot] : nullptr; }
  const OutboxV056::Receipt* getOutboxReceipt(unsigned i) const {return outbox_v056.receipt(i);}
  unsigned outboxHistoryCount() const {return outbox_v056.historyCount;}
  uint32_t outboxNow() const {return _ms->getMillis();}
  uint32_t outboxWait(const OutboxV056::Item& i) const {return outbox_v056.waitMs(i,_ms->getMillis());}
  const char* outboxState(const OutboxV056::Item& i) const {return outbox_v056.state(i,_ms->getMillis(),_mgr->getOutboundTotal()>0);}
  const char* outboxName(const uint8_t* key) {auto c=lookupContactByPubKey(key,PUB_KEY_SIZE);return c?c->name:"Unknown";}
  bool outboxRequest(uint16_t id,bool flood) {return outbox_v056.request(id,flood,_ms->getMillis());}
  unsigned outboxRetryAll() {unsigned n=0;for(auto &i:outbox_v056.items)if(i.used&&outboxRequest(i.id,false))++n;return n;}
  bool outboxCancel(uint16_t id) {auto i=outbox_v056.find(id);if(!i)return false;i->used=false;return true;}
  void handleCmdFrame(size_t len);
  bool advert(bool flood = false);

  int  getRecentlyHeard(AdvertPath dest[], int max_num);
  // Identical group payload format to BaseChatMesh::sendGroupMessage, with
  // an exact packet hash saved *before* the packet is sent. Not used by apps.
  bool sendGroupMessageWatched(uint32_t timestamp, mesh::GroupChannel& channel,
                               const char* sender, const char* text, int text_len);
  uint8_t getChannelRelayStatus() const { return channel_relay_state; }
  uint32_t getChannelRelayStatusMs() const { return channel_relay_status_ms; }
  bool isAdHocRelayEnabled() const { return _ad_hoc_relay_enabled; }
  bool setAdHocRelayEnabled(bool enabled, uint32_t timeout_minutes = 0);
  bool setAdHocRelayRemember(bool enabled);

  bool isAdHocRelayRemembered() const {
    return _prefs.adhoc_relay_remember == 1;
  }


  void enterCLIRescue() override;
  bool savePrefsChecked() {
    _prefs.node_lat = sensors.node_lat;
    _prefs.node_lon = sensors.node_lon;
    if (!_store->savePrefs(_prefs)) return false;
    _prefs.clearDirty();
    return true;
  }
  void savePrefs() override { savePrefsChecked(); }

protected:
  float getAirtimeBudgetFactor() const override;
  int getInterferenceThreshold() const override;
  bool getCADEnabled() const override;
  int getAGCResetInterval() const override {
    return ((int)_prefs.agc_reset_interval) * 4000;   // milliseconds
  }
  int calcRxDelay(float score, uint32_t air_time) const override;
  uint32_t getRetransmitDelay(const mesh::Packet *packet) override;
  uint32_t getDirectRetransmitDelay(const mesh::Packet *packet) override;
  uint8_t getExtraAckTransmitCount() const override;
  bool filterRecvFloodPacket(mesh::Packet* packet) override;
  bool allowPacketForward(const mesh::Packet* packet) override;

  void sendFloodScoped(const TransportKey& scope, mesh::Packet* pkt, uint32_t delay_millis);
  void sendFloodScoped(const ContactInfo& recipient, mesh::Packet* pkt, uint32_t delay_millis=0) override;
  void sendFloodScoped(const mesh::GroupChannel& channel, mesh::Packet* pkt, uint32_t delay_millis=0) override;

  void logRxRaw(float snr, float rssi, const uint8_t raw[], int len) override;
  void logRx(mesh::Packet* packet, int len, float score) override;
  void logTx(mesh::Packet* packet, int len) override;
  void logTxFail(mesh::Packet* packet, int len) override;
  bool isAutoAddEnabled() const override;
  bool shouldAutoAddContactType(uint8_t type) const override;
  bool shouldOverwriteWhenFull() const override;
  uint8_t getAutoAddMaxHops() const override;
  void onContactsFull() override;
  void onContactOverwrite(const uint8_t* pub_key) override;
  bool onContactPathRecv(ContactInfo& from, uint8_t* in_path, uint8_t in_path_len, uint8_t* out_path, uint8_t out_path_len, uint8_t extra_type, uint8_t* extra, uint8_t extra_len) override;
  void onDiscoveredContact(ContactInfo &contact, bool is_new, uint8_t path_len, const uint8_t* path) override;
  void onContactPathUpdated(const ContactInfo &contact) override;
  ContactInfo* processAck(const uint8_t *data) override;
  void queueMessage(const ContactInfo &from, uint8_t txt_type, mesh::Packet *pkt, uint32_t sender_timestamp,
                    const uint8_t *extra, int extra_len, const char *text);

  void onMessageRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                     const char *text) override;
  void onCommandDataRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                         const char *text) override;
  void onCLICommandRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                         const char *text, char* reply) override;
  void onSignedMessageRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                           const uint8_t *sender_prefix, const char *text) override;
  void onChannelMessageRecv(const mesh::GroupChannel &channel, mesh::Packet *pkt, uint32_t timestamp,
                            const char *text) override;
  void onChannelDataRecv(const mesh::GroupChannel &channel, mesh::Packet *pkt, uint16_t data_type,
                         const uint8_t *data, size_t data_len) override;

  uint8_t onContactRequest(const ContactInfo &contact, uint32_t sender_timestamp, const uint8_t *data,
                           uint8_t len, uint8_t *reply) override;
  void onContactResponse(const ContactInfo &contact, const uint8_t *data, uint8_t len) override;
  void onControlDataRecv(mesh::Packet *packet) override;
  void onRawDataRecv(mesh::Packet *packet) override;
  void onTraceRecv(mesh::Packet *packet, uint32_t tag, uint32_t auth_code, uint8_t flags,
                   const uint8_t *path_snrs, const uint8_t *path_hashes, uint8_t path_len) override;

  uint32_t calcFloodTimeoutMillisFor(uint32_t pkt_airtime_millis) const override;
  uint32_t calcDirectTimeoutMillisFor(uint32_t pkt_airtime_millis, uint8_t path_len) const override;
  void onSendTimeout() override;

  // DataStoreHost methods
  bool onContactLoaded(const ContactInfo& contact) override { return addContact(contact); }
  bool getContactForSave(uint32_t idx, ContactInfo& contact) override { return getContactByIdx(idx, contact); }
  bool onChannelLoaded(uint8_t channel_idx, const ChannelDetails& ch) override { return setChannel(channel_idx, ch); }
  bool getChannelForSave(uint8_t channel_idx, ChannelDetails& ch) override { return getChannel(channel_idx, ch); }

  void clearPendingReqs() {
    pending_login = pending_status = pending_telemetry = pending_discovery = pending_req = 0;
  }

public:
#if ENV_INCLUDE_GPS == 1
  void applyGpsPrefs() {
    if (_prefs.gps_interval > 0 &&
        sensors.getSettingByKey("gps_interval") != nullptr) {
      char interval[11];
      snprintf(interval, sizeof(interval), "%lu", (unsigned long)_prefs.gps_interval);
      sensors.setSettingValue("gps_interval", interval);
    }
    _prefs.getGpsPrefs()->apply(sensors);
  }
#endif

  // To check if there is pending work
  bool hasPendingWork() const;

private:
  void writeOKFrame();
  void writeErrFrame(uint8_t err_code);
  void writeDisabledFrame();
  void writeContactRespFrame(uint8_t code, const ContactInfo &contact);
  void updateContactFromFrame(ContactInfo &contact, uint32_t& last_mod, const uint8_t *frame, int len);
  void addToOfflineQueue(const uint8_t frame[], int len);
  int getFromOfflineQueue(uint8_t frame[]);
  int getBlobByKey(const uint8_t key[], int key_len, uint8_t dest_buf[]) override { 
    return _store->getBlobByKey(key, key_len, dest_buf);
  }
  bool putBlobByKey(const uint8_t key[], int key_len, const uint8_t src_buf[], int len) override {
    return _store->putBlobByKey(key, key_len, src_buf, len);
  }

  void checkCLIRescueCmd();
  bool handleCommand(const char* text, uint32_t sender_timestamp, char* reply);
  void checkSerialInterface();
  bool isValidClientRepeatFreq(uint32_t f) const;

  // helpers, short-cuts
  void saveChannels() { _store->saveChannels(this); }
  void saveContacts();

  DataStore* _store;
  NodePrefs _prefs;
  uint32_t pending_login;
  uint32_t pending_status;
  uint32_t pending_telemetry, pending_discovery;   // pending _TELEMETRY_REQ
  uint32_t pending_req;   // pending _BINARY_REQ
  BaseSerialInterface *_serial;
  MeshEventListener* _listener;
  bool _ad_hoc_relay_enabled = false;
  AdHocRelayTimeout _ad_hoc_relay_timeout;

  // RAM-only monitor of the last Quick Msg channel send. Group-message
  // payload hash remains invariant as repeaters append path hashes.
  uint8_t channel_relay_hash[MAX_HASH_SIZE] = {0};
  uint8_t channel_relay_state = CHANNEL_RELAY_NONE;
  uint32_t channel_relay_started_ms = 0;
  uint32_t channel_relay_status_ms = 0;
  void updateChannelRelayStatus(uint8_t state);

  ContactsIterator _iter;
  uint32_t _iter_filter_since;
  uint32_t _most_recent_lastmod;
  uint32_t _active_ble_pin;
  bool _iter_started;
  bool _cli_rescue;
  bool send_unscoped;   // force un-scoped flood (instead of using send_scope)
  char cli_command[80];
  char reply_buf[166];
  uint8_t app_target_ver;
  uint8_t *sign_data;
  uint32_t sign_data_len;
  unsigned long dirty_contacts_expiry;

  TransportKey send_scope;

  uint8_t cmd_frame[MAX_FRAME_SIZE + 1];
  uint8_t out_frame[MAX_FRAME_SIZE + 1];
  CayenneLPP telemetry;

  struct Frame {
    uint8_t len;
    uint8_t buf[MAX_FRAME_SIZE];

    bool isChannelMsg() const;
  };
  int offline_queue_len;
  Frame offline_queue[OFFLINE_QUEUE_SIZE];

  struct AckTableEntry {
    unsigned long msg_sent;
    uint32_t ack;
    ContactInfo* contact;
  };
  #define EXPECTED_ACK_TABLE_SIZE 8
  AckTableEntry expected_ack_table[EXPECTED_ACK_TABLE_SIZE]; // circular table
  int next_ack_idx;

  #define ADVERT_PATH_TABLE_SIZE   16
  AdvertPath advert_paths[ADVERT_PATH_TABLE_SIZE]; // circular table
};

extern MyMesh the_mesh;
