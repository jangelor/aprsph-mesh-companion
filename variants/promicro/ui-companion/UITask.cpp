#include "UITask.h"
#include "../../../examples/companion_radio/MyMesh.h"
extern MyMesh the_mesh;
#include <helpers/TxtDataHelpers.h>
#include "target.h"

// FAKETEC_ALPHA4_UI: UI capability override; GPS core and other targets unchanged.
#ifndef FAKETEC_UI_NO_GPS
  #if defined(PROMICRO)
    #define FAKETEC_UI_NO_GPS 1
  #else
    #define FAKETEC_UI_NO_GPS 0
  #endif
#endif
#include <time.h>
#include <RTClib.h>
#ifdef ENABLE_WIFI_INTERFACE
  #include <WiFi.h>
#endif

#ifndef AUTO_OFF_MILLIS
  #define AUTO_OFF_MILLIS     15000   // 15 seconds
#endif
#define BOOT_SCREEN_MILLIS   3000   // 3 seconds

#ifdef PIN_STATUS_LED
#define LED_ON_MILLIS     20
#define LED_ON_MSG_MILLIS 200
#define LED_CYCLE_MILLIS  4000
#endif

#define LONG_PRESS_MILLIS   1200

// Used both for recent adverts and discovered nodes
#ifndef UI_RECENT_LIST_SIZE
  #define UI_RECENT_LIST_SIZE 4
#endif

#if UI_HAS_JOYSTICK || UI_HAS_ROTARY_INPUT
  #define PRESS_LABEL "press Enter"
#else
  #define PRESS_LABEL "long press"
#endif

// Copied from simple_repeater
#define CTL_TYPE_NODE_DISCOVER_REQ      0x80
#define CTL_TYPE_NODE_DISCOVER_RESP     0x90

#include <helpers/ui/companion-new/icons.h>

class SplashScreen : public UIScreen {
  UITask* _task;
  unsigned long dismiss_after;
  char _version_info[12];
  const char* _build_date;

public:
  SplashScreen(UITask* task, const char* ver, const char* build_date) : _task(task) {
    // strip off dash and commit hash by changing dash to null terminator
    // e.g: v1.2.3-abcdef -> v1.2.3
    const char *dash = strchr(ver, '-');

    int len = dash ? dash - ver : strlen(ver);
    if (len >= sizeof(_version_info)) len = sizeof(_version_info) - 1;
    memcpy(_version_info, ver, len);
    _version_info[len] = 0;

    _build_date = build_date;

    dismiss_after = millis() + BOOT_SCREEN_MILLIS;
  }

  int render(DisplayDriver& display) override {
    // meshcore logo
    display.setColor(UIColor::corp_blue);
    int logoWidth = 128;
    display.drawXbm((display.width() - logoWidth) / 2, 3, meshcore_logo, logoWidth, 13);

    // meshcore website
    const char* website = "https://meshcore.io";
    display.setColor(UIColor::primary_txt);
    display.setTextSize(1);
    uint16_t websiteWidth = display.getTextWidth(website);
    display.setCursor((display.width() - websiteWidth) / 2, 22);
    display.print(website);

    // version info
    display.setColor(UIColor::primary_txt);
    display.setTextSize(1);
    display.drawTextCentered(display.width()/2, 35, _version_info);

    display.setColor(UIColor::secondary_txt);
    display.setTextSize(1);
    display.drawTextCentered(display.width()/2, 48, _build_date);

    return 1000;
  }

  void poll() override {
    if (millis() >= dismiss_after) {
      _task->gotoHomeScreen();
    }
  }
};

#if ENV_INCLUDE_GPS == 1
// exact period with the largest unit that divides it: "30s", "5m", "2h"
static void formatGpsPeriod(char* buf, size_t size, uint32_t seconds) {
  if (seconds % 3600 == 0) {
    snprintf(buf, size, "%luh", (unsigned long)(seconds / 3600));
  } else if (seconds % 60 == 0) {
    snprintf(buf, size, "%lum", (unsigned long)(seconds / 60));
  } else {
    snprintf(buf, size, "%lus", (unsigned long)seconds);
  }
}

// age of the last fix, rounded down to a single unit: "45s", "12m", "3h"
static void formatFixAge(char* buf, size_t size, uint32_t seconds) {
  if (seconds < 60) {
    snprintf(buf, size, "%lus", (unsigned long)seconds);
  } else if (seconds < 3600) {
    snprintf(buf, size, "%lum", (unsigned long)(seconds / 60));
  } else {
    snprintf(buf, size, "%luh", (unsigned long)(seconds / 3600));
  }
}
#endif

struct RecentUIAdvert {
  char    name[32];
  uint32_t recv_timestamp;
};

class HomeScreen : public UIScreen {
  enum HomePage {
    FIRST,
    RECENT,
    RADIO,
#ifdef BLE_PIN_CODE
    BLUETOOTH,
#endif
    ADVERT,
#if ENV_INCLUDE_GPS == 1 && !FAKETEC_UI_NO_GPS
    GPS,
#endif
#if UI_SENSORS_PAGE == 1
    SENSORS,
#endif
#if UI_DISCOVER_SCREEN
    DISCOVERY,
#endif
    TAP_GUIDE,
#ifndef UI_NO_HIBERNATE
    SHUTDOWN,
#endif
    Count    // keep as last
  };

  UITask* _task;
  mesh::RTCClock* _rtc;
  SensorManager* _sensors;
  NodePrefs* _node_prefs;
  uint8_t _page;
  bool _shutdown_init;
  int recent_next_idx;
  RecentUIAdvert recent[UI_RECENT_LIST_SIZE];
  // FAKETEC_UI_V05_LINK_CHECK: passive advertisements and manual discovery.
  AdvertPath dashboard_recent[ADVERT_PATH_TABLE_SIZE];
  bool link_check_open = false;
  bool link_check_tx_ok = false;
  // FAKETEC_UI_V01_MENU: one-button contextual actions.
  bool recent_menu_open = false;
  uint8_t recent_menu_selection = 0;
  static constexpr uint8_t RELAY_ACTION = 4;
  static constexpr uint8_t QUICK_ACTION_COUNT = 8;
  static constexpr uint8_t OUTBOX_ACTION = 2;
  // FAKETEC_OUTBOX_ALPHA2_UI
  // FAKETEC_ALPHA3_UI
  Alpha3Signal meter;
  bool alpha4AdvertOpen=false, alpha4AdvertFromQuick=false, alpha4AdvertSent=false;
  uint8_t alpha4AdvertChoice=0;
  uint32_t alpha4AdvertLast=0;
  char meterName[16]={};
  uint8_t groupRow=0,groupAction=0;uint16_t groupShown=0,groupSelected=0;
  bool obOpen=false;
  uint8_t obRow=0, obMode=0, obOption=0, obHistory=0;
  uint16_t obSelected=0, obDisplayed=0;
#if UI_DISCOVER_SCREEN
  DiscoveredNode discovered[DISCOVERED_NODES_TABLE_SIZE]; // not circular, latest discovered nodes are not kept
  uint32_t disc_node_req_tag = 0;
  uint32_t disc_nodes_count = 0;
  uint32_t discovery_req_time = 0;
#endif

  // FAKETEC_UI_V051_ACK_VOLTAGE: actual ADC-derived battery volts, not %.
  void renderBatteryIndicator(DisplayDriver& display, uint16_t batteryMilliVolts) {
    char voltage[10];
    if (batteryMilliVolts == 0) {
      snprintf(voltage, sizeof(voltage), "--.--V");
    } else {
      snprintf(voltage, sizeof(voltage), "%.2fV", (float)batteryMilliVolts / 1000.0f);
    }
    display.setTextSize(1);
    display.setColor(UIColor::title_txt);
    const int x = display.width() - display.getTextWidth(voltage) - 2;
    display.setCursor(x, 2);
    display.print(voltage);
    const bool charging = board.isExternalPowered();
    if (charging) {
      display.drawXbm(x - 11, 2, charging_icon, 8, 8);
    }
#ifdef PIN_BUZZER
    if (_task->isBuzzerQuiet()) {
      display.setColor(UIColor::warning_txt);
      display.drawXbm(x - (charging ? 21 : 11), 2, muted_icon, 8, 8);
    }
#endif

#if UI_HAS_JOYSTICK
    // show lock icon left of the other icons when buttons are locked
    if (_task->isLocked()) {
      int lockX = x - (charging ? 21 : 11);
  #ifdef PIN_BUZZER
      if (_task->isBuzzerQuiet()) lockX -= 9;
  #endif
      display.setColor(UIColor::title_txt);
      display.drawXbm(lockX, 2, lock_icon, 8, 8);
    }
#endif
  }

  CayenneLPP sensors_lpp;
  int sensors_nb = 0;
  bool sensors_scroll = false;
  int sensors_scroll_offset = 0;
  int next_sensors_refresh = 0;

  void refresh_sensors() {
    if (millis() > next_sensors_refresh) {
      sensors_lpp.reset();
      sensors_nb = 0;
      sensors_lpp.addVoltage(TELEM_CHANNEL_SELF, (float)board.getBattMilliVolts() / 1000.0f);
      sensors.querySensors(0xFF, sensors_lpp);
      LPPReader reader (sensors_lpp.getBuffer(), sensors_lpp.getSize());
      uint8_t channel, type;
      while(reader.readHeader(channel, type)) {
        reader.skipData(type);
        sensors_nb ++;
      }
      sensors_scroll = sensors_nb > UI_RECENT_LIST_SIZE;
      if (display.isEink()) // preserve eink displays
        next_sensors_refresh = millis() + 60000; // refresh sensor values every 1 min
      else
        next_sensors_refresh = millis() + 5000; // refresh sensor values every 5 sec
    }
  }

public:
  HomeScreen(UITask* task, mesh::RTCClock* rtc, SensorManager* sensors, NodePrefs* node_prefs)
     : _task(task), _rtc(rtc), _sensors(sensors), _node_prefs(node_prefs), _page(0),
       _shutdown_init(false), sensors_lpp(200)
  {
    memset(recent, 0, sizeof(recent));
    recent_next_idx = 0;
  }

  void addToRecents(ContactInfo &contact) {
    auto p = &recent[recent_next_idx];
    recent_next_idx = (recent_next_idx + 1) % UI_RECENT_LIST_SIZE;

    StrHelper::strncpy(p->name, contact.name, sizeof(p->name));
    p->recv_timestamp = _rtc->getCurrentTime();
  }

#if UI_DISCOVER_SCREEN
  bool sendDiscoverRequest() {
    uint8_t cmd_bytes[6];
    cmd_bytes[0] = CTL_TYPE_NODE_DISCOVER_REQ | 1; // DISCOVER_REQ | prefix only
    cmd_bytes[1] = 0xFF;     // Repeaters
    _task->getMesh()->getRNG()->random((uint8_t *) &disc_node_req_tag, 4);  // generate random tag
    memcpy(&cmd_bytes[2], &disc_node_req_tag, 4);
    disc_nodes_count = 0;
    mesh::Packet* req = _task->getMesh()->createControlData(cmd_bytes, sizeof(cmd_bytes));
    if (req) {
      _task->getMesh()->sendZeroHop(req);
      discovery_req_time = millis();
      return true;
    }
    return false;
  }

  void handleDiscoverResponse(const mesh::Packet* packet) {
    if (disc_nodes_count < DISCOVERED_NODES_TABLE_SIZE && memcmp(&packet->payload[2], &disc_node_req_tag, 4) == 0) {
      auto d = &discovered[disc_nodes_count++];
      memcpy(d->pubkey_prefix, &packet->payload[6], 8);
      d->type = packet->payload[0] & 0xF;
      d->snr_out = ((int8_t)packet->payload[1]) / 4.0;
      d->snr_in = radio_driver.getLastSNR();
      if(d->type==ADV_TYPE_REPEATER && packet->getPathHashCount()==0){
        const int best=bestLinkIndex();
        if(best>=0){const auto& sample=discovered[best];meter.sample(sample.snr_in,sample.snr_out,true,millis());}
      }
      ContactInfo* c = the_mesh.lookupContactByPubKey(&packet->payload[6], 8);
      if (c != NULL) {
        strncpy(d->name, c->name, 32);
      } else {
        d->name[0] = 0;
      }
    }
  }
#endif

  void alpha3Reset(){alpha4AdvertOpen=false;_page=HomePage::FIRST;recent_menu_open=false;obOpen=false;obMode=0;link_check_open=false;_shutdown_init=false;}
  void alpha3Passive(const ContactInfo& ct,uint8_t path_len){
    if(ct.type!=ADV_TYPE_REPEATER || (path_len&63u)!=0 || path_len==0xFF)return;
    if(meter.paired&&meter.fresh(millis()))return;
    meter.sample(radio_driver.getLastSNR(),0,false,millis());snprintf(meterName,sizeof(meterName),"%.15s",ct.name);
  }
  void alpha4DrawSignal(DisplayDriver& display){
    const int x=display.width()-34;
    display.setColor(UIColor::primary_txt);
    const bool fresh=meter.fresh(millis());
    for(int row=0;row<2;row++){
      const bool uplink=row==0;
      const int y=13+row*4;
      // 5x3 pixel arrows, independent of font support.
      display.fillRect(x+2,y-1,1,3);
      display.fillRect(x+1,y,3,1);
      display.fillRect(x,y+(uplink?1:-1),1,1);
      display.fillRect(x+4,y+(uplink?1:-1),1,1);
      const bool known=fresh&&(!uplink||meter.paired);
      const unsigned bars=known?Alpha3Signal::bars(uplink?meter.up:meter.down):0;
      for(unsigned n=0;n<4;n++){
        const int sx=x+7+6*n;
        display.fillRect(sx,y,n<bars?5:1,1);
      }
    }
  }
  void alpha4OpenAdvert(bool fromQuick){
    alpha4AdvertOpen=true;alpha4AdvertFromQuick=fromQuick;alpha4AdvertChoice=0;
    recent_menu_open=false;
  }
  void alpha4CloseAdvert(){
    alpha4AdvertOpen=false;
    if(alpha4AdvertFromQuick){recent_menu_open=true;recent_menu_selection=6;}
  }
  void startLinkCheck() {
    // The button's explicit HOLD action is the only place that starts a scan.
    // Always display results on the Home/Status screen, not the discovery page.
    _page = HomePage::FIRST;
    link_check_open = true;
    // No artificial cooldown: each deliberate HOLD requests a fresh scan.
#if UI_DISCOVER_SCREEN
    link_check_tx_ok = sendDiscoverRequest(); // exactly one zero-hop request
#else
    link_check_tx_ok = false;
#endif
  }

#if UI_DISCOVER_SCREEN
  int bestLinkIndex() const {
    int best = -1;
    float best_score = -1000.0f;
    // The reported outgoing and locally measured incoming SNR are both useful.
    // Rank by the weaker direction, not by a single strong receive value.
    for (uint32_t i = 0; i < disc_nodes_count; ++i) {
      const DiscoveredNode& d = discovered[i];
      if (d.type != ADV_TYPE_REPEATER) continue;
      float score = d.snr_in < d.snr_out ? d.snr_in : d.snr_out;
      if (score > best_score) { best_score = score; best = (int)i; }
    }
    return best;
  }

  unsigned respondingRepeaters() const {
    unsigned count = 0;
    for (uint32_t i = 0; i < disc_nodes_count; ++i)
      if (discovered[i].type == ADV_TYPE_REPEATER) ++count;
    return count;
  }
#endif

  void poll() override {
    if (_shutdown_init && !_task->isButtonPressed()) {  // must wait for USR button to be released
      _task->shutdown();
    }
  }

  int render(DisplayDriver& display) override {
    display.setColor(UIColor::title_bkg);
    display.fillRect(0, 0, display.width(), 12);
    char tmp[80];
    // node name
    display.setTextSize(1);
    display.setColor(UIColor::title_txt);
    char filtered_name[sizeof(_node_prefs->node_name)];
    display.translateUTF8ToBlocks(filtered_name, _node_prefs->node_name, sizeof(filtered_name));
    // Reserve header space for voltage, charging and mute symbols.
    char alpha4Voltage[10];
    const uint16_t alpha4Mv=_task->getBattMilliVolts();
    if(alpha4Mv)snprintf(alpha4Voltage,sizeof(alpha4Voltage),"%.2fV",(float)alpha4Mv/1000.0f);
    else snprintf(alpha4Voltage,sizeof(alpha4Voltage),"--.--V");
    int alpha4NameWidth=display.width()-display.getTextWidth(alpha4Voltage)-4;
    if(board.isExternalPowered())alpha4NameWidth-=11;
#ifdef PIN_BUZZER
    if(_task->isBuzzerQuiet())alpha4NameWidth-=10;
#endif
    if(alpha4NameWidth>0)display.drawTextEllipsized(0,2,alpha4NameWidth,filtered_name);

    // battery voltage
    renderBatteryIndicator(display, _task->getBattMilliVolts());

    // curr page indicator
    if (UIColor::title_bkg == UIColor::window_bkg) {
      display.setColor(UIColor::title_txt);
    } else {
      display.setColor(UIColor::title_bkg);
    }
    const int tickStart=23;
    const int tickSpace=display.width()-34-tickStart-3;
    const int tickStep=tickSpace/HomePage::Count;
    display.setColor(UIColor::primary_txt);
    for(uint8_t i=0;i<HomePage::Count;i++){
      const int x=tickStart+i*tickStep;
      display.fillRect(x,14,i==_page?(tickStep>3?tickStep-2:2):1,1);
    }
    alpha4DrawSignal(display);

    if (the_mesh.isAdHocRelayEnabled()) {
      display.setColor(UIColor::warning_txt);
      display.drawTextLeftAlign(0, 12, "RLY");
    }

    // Navigation only. No radio packet is sent merely by opening this menu.
    if(alpha4AdvertOpen){
      display.setTextSize(1);display.setColor(UIColor::primary_txt);
      display.drawTextCentered(display.width()/2,19,"ADVERTISE");
      const char* opts[]={"Zero-hop (local)","Flood (mesh)","Back"};
      for(uint8_t i=0;i<3;i++){
        display.setCursor(2,30+11*i);display.print(i==alpha4AdvertChoice?"> ":"  ");display.print(opts[i]);
      }
      return 1000;
    }
    if (obOpen) {
      char line[40]; display.setTextSize(1); display.setColor(UIColor::primary_txt);
      snprintf(line,sizeof(line),"DM:%d GRP:%u",the_mesh.outboxCount(),the_mesh.groupOutboxCount());display.drawTextCentered(display.width()/2,19,line);
      if(obMode==5||obMode==6||obMode==7){
        display.setCursor(0,30);
        if(obMode==7){display.print("Cancel group retry?");display.setCursor(0,52);display.print("Hold yes / 2 Back");return 1000;}
        if(obMode==6){const char* actions[]={"Retry group","Cancel group","Back"};display.print(actions[groupAction]);display.setCursor(0,52);display.print("1:Next 2:Back Hold");return 1000;}
        groupShown=0;
        if(groupRow<3){auto i=the_mesh.getGroupOutboxSlot(groupRow);if(i){groupShown=i->id;snprintf(line,sizeof(line),"G%u CH%d R%u/3",(unsigned)i->id,i->channel,(unsigned)i->attempt);display.print(line);display.setCursor(0,41);display.print(the_mesh.groupOutboxState(*i));}else display.print("Empty group slot");}
        else if(groupRow==3)display.print(the_mesh.groupOutboxEnabled()?"Group retry ON":"Group retry OFF");
        else if(groupRow==4)display.print(the_mesh.groupOutboxAny()?"Confirm ANY":"Confirm RPT");else display.print("Back");
        display.setCursor(0,52);display.print("1:Next 2:Back Hold");return 1000;
      }
      const auto *it=the_mesh.getOutboxSlot(obRow);
      if(obMode==2){
        const auto *r=the_mesh.getOutboxReceipt(obHistory);
        if(r){snprintf(line,sizeof(line),"#%u ACK %.10s",(unsigned)r->id,the_mesh.outboxName(r->key));display.setCursor(0,30);display.print(line);snprintf(line,sizeof(line),"Delay:%lus R:%u",(unsigned long)(r->delayMs/1000),(unsigned)r->retries);display.setCursor(0,41);display.print(line);}else{display.setCursor(0,30);display.print("No recent ACKs");}
        display.setCursor(0,52);display.print("Click:Next Hold:Back");return 1000;
      }
      if(obMode==4){
        const OutboxV056::Item* x=nullptr;for(unsigned j=0;j<6;j++){auto z=the_mesh.getOutboxSlot(j);if(z&&z->id==obSelected){x=z;break;}}
        if(x){uint32_t utc=x->timestamp%86400u;snprintf(line,sizeof(line),"Sent %02u:%02u UTC",(unsigned)(utc/3600),(unsigned)((utc/60)%60));display.setCursor(0,30);display.print(line);snprintf(line,sizeof(line),"Age:%lum R:%u",(unsigned long)((the_mesh.outboxNow()-x->born)/60000),(unsigned)x->retries);display.setCursor(0,41);display.print(line);if(x->heard)snprintf(line,sizeof(line),"Heard:%lus ago",(unsigned long)((the_mesh.outboxNow()-x->heardAt)/1000));else strcpy(line,"No recent activity");display.setCursor(0,52);display.print(line);}else{display.setCursor(0,30);display.print("No longer pending");}return 1000;
      }
      if(obMode==1 || obMode==3){
        if(obMode==3){display.setCursor(0,30);display.print("Cancel this DM?");display.setCursor(0,41);display.print("Hold:Yes Click:No");return 1000;}
        const char* options[]={"Details","Retry now","Retry flood","Cancel DM","Back"};
        snprintf(line,sizeof(line),"#%u %s",(unsigned)obSelected,options[obOption]);display.setCursor(0,30);display.print(line);display.setCursor(0,52);display.print("1:Next 2:Back Hold");return 1000;
      }
      obDisplayed=it?it->id:0;
      if(obRow<6){
        if(it){snprintf(line,sizeof(line),"#%u %.9s R%u",(unsigned)it->id,the_mesh.outboxName(it->key),(unsigned)it->retries);display.setCursor(0,30);display.print(line);display.drawTextEllipsized(0,41,display.width(),it->text);snprintf(line,sizeof(line),"%s %lus",the_mesh.outboxState(*it),(unsigned long)((the_mesh.outboxWait(*it)+999)/1000));display.setCursor(0,52);display.print(line);}
        else {display.setCursor(0,30);display.print("Empty slot");display.setCursor(0,52);display.print("Click:Next");}
      }else{
        const char* action=obRow==6?"Retry all":obRow==7?(the_mesh.outboxPaused()?"Resume":"Pause"):obRow==8?"ACK history":obRow==9?"Group Outbox":"Back";display.setCursor(0,30);display.print(action);display.setCursor(0,52);display.print("1:Next 2:Back Hold");
      }return 1000;
    }
    if (recent_menu_open) {
      char inboxLabel[22], outboxLabel[22];
      snprintf(inboxLabel,sizeof(inboxLabel),"Inbox (%u)",(unsigned)_task->getMsgCount());
      snprintf(outboxLabel,sizeof(outboxLabel),"Outbox (%u)",(unsigned)the_mesh.outboxCount()+the_mesh.groupOutboxCount());
      const char* items[QUICK_ACTION_COUNT] = {"Quick Msgs",inboxLabel,outboxLabel,"Link Check",the_mesh.isAdHocRelayEnabled()?"Ad hoc relay ON":"Ad hoc relay OFF","Find repeaters","Advertise","Back"};
      display.setTextSize(1);
      display.setColor(UIColor::primary_txt);
      display.drawTextCentered(display.width() / 2, 19, "QUICK ACTIONS");
      uint8_t first = recent_menu_selection < 3 ? 0 : recent_menu_selection - 2;
      for (uint8_t i = 0; i < 3; ++i) {
        uint8_t entry = first + i;
        display.setCursor(4, 30 + 11 * i);
        display.print(entry == recent_menu_selection ? "> " : "  ");
        display.print(items[entry]);
      }
      return 1000;
    }

    if (link_check_open) {
      display.setColor(UIColor::primary_txt);
      display.setTextSize(1);
      display.setCursor(0, 20);
      display.print("LINK CHECK");
#if UI_DISCOVER_SCREEN
      const int best = bestLinkIndex();
      const unsigned responded = respondingRepeaters();
      if (!link_check_tx_ok) {
        display.setCursor(0, 31);
        display.print("Request not sent");
      } else if ((uint32_t)(millis() - discovery_req_time) < 7000UL) {
        display.setCursor(0, 31);
        snprintf(tmp, sizeof(tmp), "Checking... %u RPT", responded);
        display.print(tmp);
      } else if (best < 0) {
        display.setCursor(0, 31);
        display.print("No rpt replies");
        display.setCursor(0, 42);
        display.print("Check RF/settings");
      }
      if (best >= 0 && link_check_tx_ok &&
          (uint32_t)(millis() - discovery_req_time) >= 7000UL) {
        const DiscoveredNode& d = discovered[best];
        display.setCursor(0, 31);
        snprintf(tmp, sizeof(tmp), "%u RPT  %.12s", responded,
                 d.name[0] ? d.name : "Unnamed");
        display.print(tmp);
        display.setCursor(0, 42);
        snprintf(tmp, sizeof(tmp), "IN:%+.1f OUT:%+.1f", d.snr_in, d.snr_out);
        display.print(tmp);
      }
#else
      display.setCursor(0, 31);
      display.print("Discovery disabled");
#endif
      display.setCursor(0, 54);
      display.print("Tap:Back Hold:Scan");
      return 1000;
    }

    if (_page == HomePage::FIRST) {
      // Passive, zero-transmit monitoring. Only directly heard repeaters
      // advertised in the past 30 minutes contribute to this count.
      display.setColor(UIColor::primary_txt);
      display.setTextSize(1);
      the_mesh.getRecentlyHeard(dashboard_recent, ADVERT_PATH_TABLE_SIZE);
      const uint32_t now = _rtc->getCurrentTime();
      unsigned repeater_count = 0;
      const AdvertPath* latest = NULL;
      for (int i = 0; i < ADVERT_PATH_TABLE_SIZE; ++i) {
        const AdvertPath& a = dashboard_recent[i];
        if (!a.name[0] || !a.recv_timestamp || a.path_len != 0 ||
            now < a.recv_timestamp || now - a.recv_timestamp > 1800UL) continue;
        ContactInfo* contact = the_mesh.lookupContactByPubKey(
            a.pubkey_prefix, sizeof(a.pubkey_prefix));
        if (!contact || contact->type != ADV_TYPE_REPEATER) continue;
        ++repeater_count;
        if (!latest || a.recv_timestamp > latest->recv_timestamp) latest = &a;
      }
      snprintf(tmp, sizeof(tmp), "MSG:%u H:%u OB:%u", (unsigned)_task->getMsgCount(), repeater_count, (unsigned)the_mesh.outboxCount()+the_mesh.groupOutboxCount());
      display.setCursor(0, 20);
      display.print(tmp);
      display.setCursor(0, 31);
#if UI_DISCOVER_SCREEN
      // The built-in Find repeaters page and Link Check share a discovery
      // cache. REPLY shows the most recent manual discovery on either page.
      const bool checked = discovery_req_time != 0;
      const uint32_t check_age_ms = checked ? (uint32_t)(millis() - discovery_req_time) : 0;
      const bool fresh = checked && check_age_ms < 600000UL;
      const unsigned replies = checked ? respondingRepeaters() : 0;
      const int best_link = fresh ? bestLinkIndex() : -1;
      if (!checked) {
        display.print("RPT FOUND:--");
      } else if (!fresh) {
        snprintf(tmp, sizeof(tmp), "RPT FOUND:%u old", replies);
        display.print(tmp);
      } else {
        snprintf(tmp, sizeof(tmp), "RPT FOUND:%u %lum", replies,
                 (unsigned long)(check_age_ms / 60000UL));
        display.print(tmp);
      }
#else
      display.print("RPT FOUND:N/A");
#endif
      display.setCursor(0, 42);
#if UI_DISCOVER_SCREEN
      if (best_link >= 0) {
        const DiscoveredNode& d = discovered[best_link];
        snprintf(tmp, sizeof(tmp), "BEST: %.14s", d.name[0] ? d.name : "Unnamed");
        display.print(tmp);
      } else
#endif
      if (latest) {
        // Passive advertiser, NOT a confirmed responding repeater.
        snprintf(tmp, sizeof(tmp), "SEEN: %.14s", latest->name);
        display.print(tmp);
      } else {
        display.print("BEST: no recent link");
      }
      display.setCursor(0, 53);
      // Show a pairing PIN only when no custom PIN has been saved.
      if (!_task->hasConnection()) {
        const uint32_t pin = _task->getDisplayBLEPin();
        if (pin) {
          snprintf(tmp, sizeof(tmp), "PIN:%06lu BLE:OFF", (unsigned long)pin);
        } else {
          snprintf(tmp, sizeof(tmp), "%s", _node_prefs->ble_pin ? "BLE:OFF" : "BLE:WAIT");
        }
      } else {
#if UI_DISCOVER_SCREEN
        if (best_link >= 0) {
          const DiscoveredNode& d = discovered[best_link];
          snprintf(tmp, sizeof(tmp), "I:%+.1f O:%+.1fdB", d.snr_in, d.snr_out);
        } else
#endif
        {
          snprintf(tmp, sizeof(tmp), "BLE:ON");
        }
      }
      // FAKETEC_UI_V053_RELAY_ECHO: short, persistent home-screen TX status.
      // Preserve a visible pairing PIN when disconnected. Replaces transient SNR footer only;
      // Link Check still shows two-way SNR on its dedicated results screen.
      const uint8_t txstate = the_mesh.getChannelRelayStatus();
      if (txstate != MyMesh::CHANNEL_RELAY_NONE &&
          (uint32_t)(millis() - the_mesh.getChannelRelayStatusMs()) < 120000UL) {
        const char* txlabel = NULL;
        switch (txstate) {
          case MyMesh::CHANNEL_RELAY_QUEUED: txlabel = "Q"; break;
          case MyMesh::CHANNEL_RELAY_LISTENING: txlabel = "WAIT"; break;
          case MyMesh::CHANNEL_RELAY_SEEN: txlabel = "RELAY"; break;
          case MyMesh::CHANNEL_RELAY_UNCONFIRMED: txlabel = "NOECHO"; break;
          case MyMesh::CHANNEL_RELAY_TX_FAILED: txlabel = "FAIL"; break;
          case MyMesh::CHANNEL_RELAY_QUEUE_STALE: txlabel = "TX?"; break;
          default: break;
        }
        if (txlabel) {
          if (!_task->hasConnection() && _task->getDisplayBLEPin())
            snprintf(tmp, sizeof(tmp), "PIN:%06lu TX:%s",
                     (unsigned long)_task->getDisplayBLEPin(), txlabel);
          else
            snprintf(tmp, sizeof(tmp), "BLE:%s TX:%s",
                     _task->hasConnection() ? "ON" : "OFF", txlabel);
        }
      }
      display.print(tmp);
    } else if (_page == HomePage::RECENT) {
      display.setColor(UIColor::primary_txt);
      int y = 20;
      for (int i = 0, k = recent_next_idx; i < UI_RECENT_LIST_SIZE; i++, k = (k + 1) % UI_RECENT_LIST_SIZE) {
        auto a = &recent[k];
        if (a->name[0] == 0) continue;  // empty slot
        int secs = _rtc->getCurrentTime() - a->recv_timestamp;
        if (secs < 60) {
          sprintf(tmp, "%ds", secs);
        } else if (secs < 60*60) {
          sprintf(tmp, "%dm", secs / 60);
        } else {
          sprintf(tmp, "%dh", secs / (60*60));
        }

        int timestamp_width = display.getTextWidth(tmp);
        int max_name_width = display.width() - timestamp_width - 1;

        char filtered_recent_name[sizeof(a->name)];
        display.translateUTF8ToBlocks(filtered_recent_name, a->name, sizeof(filtered_recent_name));
        display.drawTextEllipsized(0, y, max_name_width, filtered_recent_name);
        display.setCursor(display.width() - timestamp_width - 1, y);
        display.print(tmp);
        y += 11;
      }
      if (y == 20) {
        display.drawTextCentered(display.width() / 2, 32, "No recent adverts");
      }
    } else if (_page == HomePage::RADIO) {
      display.setColor(UIColor::primary_txt);
      display.setTextSize(1);
      // freq / sf
      display.setCursor(0, 20);
      sprintf(tmp, "FQ: %06.3f   SF: %d", _node_prefs->freq, _node_prefs->sf);
      display.print(tmp);

      display.setCursor(0, 31);
      sprintf(tmp, "BW: %03.2f     CR: %d", _node_prefs->bw, _node_prefs->cr);
      display.print(tmp);

      // tx power,  noise floor
      display.setCursor(0, 42);
      sprintf(tmp, "TX: %ddBm", _node_prefs->tx_power_dbm);
      display.print(tmp);
      display.setCursor(0, 53);
      sprintf(tmp, "Noise floor: %d", radio_driver.getNoiseFloor());
      display.print(tmp);
#ifdef BLE_PIN_CODE
    } else if (_page == HomePage::BLUETOOTH) {
      display.setColor(UIColor::corp_blue);
      display.drawXbm((display.width() - 32) / 2, 18,
          _task->isBluetoothEnabled() ? bluetooth_on : bluetooth_off,
          32, 32);
      display.setColor(UIColor::secondary_txt);
      display.setTextSize(1);
      display.drawTextCentered(display.width() / 2, 64 - 11, "toggle: " PRESS_LABEL);
#endif
    } else if (_page == HomePage::ADVERT) {
      display.setColor(UIColor::corp_blue);
      display.drawXbm((display.width() - 32) / 2, 18, advert_icon, 32, 32);
      display.setColor(UIColor::secondary_txt);
      display.drawTextCentered(display.width() / 2, 64 - 11, "options: " PRESS_LABEL);
#if ENV_INCLUDE_GPS == 1 && !FAKETEC_UI_NO_GPS
    } else if (_page == HomePage::GPS) {
      LocationProvider* nmea = sensors.getLocationProvider();
      char buf[50];
      int y = 18;
      bool gps_state = _task->getGPSState();
      bool hw_gps_state = nmea != NULL && nmea->isHardwareEnabled();
      uint32_t period = nmea != NULL ? nmea->getGpsPeriod() : 0;
      char fix_buf[12] = "";
      bool hasFix = false;
      if (nmea != NULL) {
        uint32_t fix_age = nmea->getLastFixAge();
        if (fix_age == UINT32_MAX) {
          strcpy(fix_buf, "no fix");
        } else {
          formatFixAge(fix_buf, sizeof(fix_buf), fix_age);
          hasFix = true;
        }
      }
      if (nmea != NULL && nmea->hasHardwareEnableState() && gps_state != hw_gps_state) {
        strcpy(buf, gps_state ? "gps off(hw)" : "gps off(sw)");
      } else if (!gps_state) {
        strcpy(buf, "gps off");
      } else if (period == 0) {
        strcpy(buf, "gps on");
      } else {
        char per[12];
        formatGpsPeriod(per, sizeof(per), period);
        snprintf(buf, sizeof(buf), "%s (%s)", nmea != NULL && nmea->isActive() ? "active" : "sleep", per);
      }
      display.setColor(UIColor::primary_txt);
      display.drawTextLeftAlign(0, y, buf);
      if (nmea == NULL) {
        y = y + 12;
        display.setColor(UIColor::secondary_txt);
        display.drawTextLeftAlign(0, y, "Can't access GPS");
      } else {
        display.setColor(UIColor::primary_txt);
        display.drawTextRightAlign(display.width()-1, y, fix_buf);
        y = y + 12;
        display.setColor(UIColor::secondary_txt);
        display.drawTextLeftAlign(0, y, "sat");
        display.setColor(UIColor::primary_txt);
        sprintf(buf, "%d", nmea->satellitesCount());
        display.drawTextRightAlign(display.width()-1, y, buf);
        if (!hasFix) return 5000;
        y = y + 12;
        display.setColor(UIColor::secondary_txt);
        display.drawTextLeftAlign(0, y, "pos");
        display.setColor(UIColor::primary_txt);
        sprintf(buf, "%.4f %.4f",
          nmea->getLatitude()/1000000., nmea->getLongitude()/1000000.);
        display.drawTextRightAlign(display.width()-1, y, buf);
        y = y + 12;
        display.setColor(UIColor::secondary_txt);
        display.drawTextLeftAlign(0, y, "alt");
        display.setColor(UIColor::primary_txt);
        sprintf(buf, "%.2f", nmea->getAltitude()/1000.);
        display.drawTextRightAlign(display.width()-1, y, buf);
        y = y + 12;
      }
#endif
#if UI_SENSORS_PAGE == 1
    } else if (_page == HomePage::SENSORS) {
      int y = 18;
      refresh_sensors();
      if (sensors_nb == 0) {
        display.setColor(UIColor::primary_txt);
        display.drawTextCentered(display.width() / 2, 32, "No sensor readings");
        return 5000;
      }
      char buf[30];
      char name[30];
      LPPReader r(sensors_lpp.getBuffer(), sensors_lpp.getSize());

      for (int i = 0; i < sensors_scroll_offset; i++) {
        uint8_t channel, type;
        r.readHeader(channel, type);
        r.skipData(type);
      }

      for (int i = 0; i < (sensors_scroll?UI_RECENT_LIST_SIZE:sensors_nb); i++) {
        uint8_t channel, type;
        if (!r.readHeader(channel, type)) { // reached end, reset
          r.reset();
          r.readHeader(channel, type);
        }

        display.setCursor(0, y);
        float v;
        switch (type) {
          case LPP_GPS: // GPS
            float lat, lon, alt;
            r.readGPS(lat, lon, alt);
            strcpy(name, "gps"); sprintf(buf, "%.4f %.4f", lat, lon);
            break;
          case LPP_VOLTAGE:
            r.readVoltage(v);
            strcpy(name, "voltage"); sprintf(buf, "%6.2f", v);
            break;
          case LPP_CURRENT:
            r.readCurrent(v);
            strcpy(name, "current"); sprintf(buf, "%.3f", v);
            break;
          case LPP_TEMPERATURE:
            r.readTemperature(v);
            strcpy(name, "temperature"); sprintf(buf, "%.2f", v);
            break;
          case LPP_RELATIVE_HUMIDITY:
            r.readRelativeHumidity(v);
            strcpy(name, "humidity"); sprintf(buf, "%.2f", v);
            break;
          case LPP_BAROMETRIC_PRESSURE:
            r.readPressure(v);
            strcpy(name, "pressure"); sprintf(buf, "%.2f", v);
            break;
          case LPP_ALTITUDE:
            r.readAltitude(v);
            strcpy(name, "altitude"); sprintf(buf, "%.0f", v);
            break;
          case LPP_POWER:
            r.readPower(v);
            strcpy(name, "power"); sprintf(buf, "%6.2f", v);
            break;
          default:
            r.skipData(type);
            strcpy(name, "unk"); sprintf(buf, "");
        }
        display.setCursor(0, y);
        display.setColor(UIColor::secondary_txt);
        display.print(name);
        display.setColor(UIColor::primary_txt);
        display.setCursor(
          display.width()-display.getTextWidth(buf)-1, y
        );
        display.print(buf);
        y = y + 12;
      }
      if (sensors_scroll) sensors_scroll_offset = (sensors_scroll_offset+1)%sensors_nb;
      else sensors_scroll_offset = 0;
#endif
#if UI_DISCOVER_SCREEN
    } else if (_page == HomePage::DISCOVERY) {
      int count = disc_nodes_count;
      display.setColor(UIColor::primary_txt);
      int y = 20;
      for (int i = 0; i < count; i++, y += 11) {
        char name[32];
        auto a = &discovered[i];
        if ((a->name[0] == 0) || !_node_prefs->ui_nd_name) {
          mesh::Utils::toHex(name, a->pubkey_prefix, 4);
        } else {
          strncpy(name, a->name, 32);
        }
        char filtered_name[sizeof(name)];
        char snr_s[12];
        if (strlen(name) <= 8) { // display snr_o
          sprintf(snr_s, "%02.1f>%02.1f", a->snr_out, a->snr_in);
        } else {
          sprintf(snr_s, "%02.1f", a->snr_in);
        }
        int snr_width = display.getTextWidth(snr_s);
        int max_name_width = display.width() - snr_width - 1;
        display.translateUTF8ToBlocks(filtered_name, name, sizeof(filtered_name));
        display.drawTextEllipsized(0, y, max_name_width, filtered_name);
        display.setCursor(display.width() - snr_width - 1, y);
        display.print(snr_s);
      }
      if (millis() < discovery_req_time + 5000) {
        return 1000; // more frequent updates just after req
      } else if (count < DISCOVERED_NODES_TABLE_SIZE -1) { // show only 5 sec after last disc
        y = 10 + 11 * DISCOVERED_NODES_TABLE_SIZE;
        display.drawTextCentered(display.width() / 2, y, "discover: " PRESS_LABEL);
      }
#endif
    } else if (_page == HomePage::TAP_GUIDE) {
      display.setTextSize(1);display.setColor(UIColor::primary_txt);
      display.drawTextLeftAlign(0,19,"TAP GUIDE");
      display.drawTextLeftAlign(0,28,"1 Next  2 Back");
      display.drawTextLeftAlign(0,37,"3 Home  4 Link");
      display.drawTextLeftAlign(0,46,"5 Advert menu");
      display.drawTextLeftAlign(0,55,"Hold: Select");
#ifndef UI_NO_HIBERNATE
    } else if (_page == HomePage::SHUTDOWN) {
      display.setColor(UIColor::corp_blue);
      display.setTextSize(1);
      if (_shutdown_init) {
        display.setColor(UIColor::warning_txt);
        display.drawTextCentered(display.width() / 2, 34, "hibernating...");
      } else {
        display.setColor(UIColor::secondary_txt);
        display.drawXbm((display.width() - 32) / 2, 18, power_icon, 32, 32);
        display.drawTextCentered(display.width() / 2, 64 - 11, "hibernate:" PRESS_LABEL);
      }
#endif
    }
    return 5000;   // next render after 5000 ms
  }

  bool handleInput(char c) override {
    if (link_check_open) {
      // On-device workflow for coverage hunting: HOLD immediately rechecks.
      // A short/double click returns to the dashboard without transmitting.
      if (c == KEY_ENTER) {
        startLinkCheck();
      } else if (c == KEY_NEXT || c == KEY_RIGHT ||
                 c == KEY_PREV || c == KEY_LEFT) {
        link_check_open = false;
        _page = HomePage::FIRST;
      }
      return true;
    }
    if(alpha4AdvertOpen){
      if(c==KEY_PREV||c==KEY_LEFT){alpha4CloseAdvert();return true;}
      if(c==KEY_NEXT||c==KEY_RIGHT){alpha4AdvertChoice=(alpha4AdvertChoice+1)%3;return true;}
      if(c==KEY_ENTER){
        if(alpha4AdvertChoice==2){alpha4CloseAdvert();return true;}
        const uint32_t now=millis();
        if(alpha4AdvertSent&&now-alpha4AdvertLast<30000u){_task->showAlert("Advert cooldown",1200);return true;}
        const bool flood=alpha4AdvertChoice==1;
        const bool ok=the_mesh.advert(flood);
        if(ok){alpha4AdvertSent=true;alpha4AdvertLast=now;alpha4CloseAdvert();}
        _task->showAlert(ok?(flood?"Flood advert queued":"Local advert queued"):"Advert failed",1500);
        return true;
      }
      return true;
    }
    if (obOpen) {
      const bool next=c==KEY_NEXT||c==KEY_RIGHT, prev=c==KEY_PREV||c==KEY_LEFT;
      if(obMode==5||obMode==6||obMode==7){
        if(prev){if(obMode==7)obMode=6;else if(obMode==6)obMode=5;else obMode=0;return true;}
        if(obMode==7){if(c==KEY_ENTER){the_mesh.groupOutboxCancel(groupSelected);obMode=5;}else if(next)obMode=6;return true;}
        if(obMode==6){if(next)groupAction=(groupAction+1)%3;else if(c==KEY_ENTER){if(groupAction==0){bool ok=the_mesh.groupOutboxRequest(groupSelected);obMode=5;_task->showAlert(ok?"Group retry queued":"Limit or queued",1200);}else if(groupAction==1)obMode=7;else obMode=5;}return true;}
        if(next){groupShown=0;groupRow=(groupRow+1)%6;return true;}
        if(c==KEY_ENTER){if(groupRow<3){auto i=the_mesh.getGroupOutboxSlot(groupRow);if(i&&i->id==groupShown){groupSelected=i->id;groupAction=0;obMode=6;}}else if(groupRow==3)the_mesh.setGroupOutboxEnabled(!the_mesh.groupOutboxEnabled());else if(groupRow==4)the_mesh.setGroupOutboxAny(!the_mesh.groupOutboxAny());else obMode=0;}return true;
      }
      if(prev){if(obMode==3||obMode==4)obMode=1;else if(obMode)obMode=0;else{obOpen=false;recent_menu_open=true;recent_menu_selection=OUTBOX_ACTION;}return true;}
      if(obMode==4){if(c==KEY_ENTER||next||prev)obMode=1;return true;}
      if(obMode==3){if(c==KEY_ENTER){bool ok=the_mesh.outboxCancel(obSelected);obMode=0;_task->showAlert(ok?"DM cancelled":"DM no longer pending",1200);}else if(next||prev)obMode=1;return true;}
      if(obMode==2){unsigned count=the_mesh.outboxHistoryCount();if(c==KEY_ENTER)obMode=0;else if(count&&(next||prev))obHistory=(obHistory+(next?1:count-1))%count;return true;}
      if(obMode==1){if(next||prev)obOption=(obOption+(next?1:4))%5;else if(c==KEY_ENTER){if(obOption==4)obMode=0;else if(obOption==3)obMode=3;else if(obOption==0)obMode=4;else{bool ok=the_mesh.outboxRequest(obSelected,obOption==2);obMode=0;_task->showAlert(ok?"Retry scheduled":"Limit or no DM",1500);}}return true;}
      if(next||prev){obDisplayed=0;for(int n=0;n<11;n++){obRow=(obRow+1)%11;if(obRow>=6||the_mesh.getOutboxSlot(obRow))break;}return true;}
      if(c==KEY_ENTER){if(obRow<6){auto it=the_mesh.getOutboxSlot(obRow);if(it&&it->id==obDisplayed){obSelected=it->id;obOption=0;obMode=1;}}else if(obRow==6){unsigned n=the_mesh.outboxRetryAll();_task->showAlert(n?"Retries scheduled":"No eligible DMs",1500);}else if(obRow==7){the_mesh.outboxPause(!the_mesh.outboxPaused());_task->showAlert(the_mesh.outboxPaused()?"Outbox paused":"Outbox resumed",1200);}else if(obRow==8){obMode=2;obHistory=0;}else if(obRow==9){obMode=5;groupRow=0;groupShown=0;}else{obOpen=false;recent_menu_open=true;recent_menu_selection=OUTBOX_ACTION;}}return true;
    }
    if (recent_menu_open) {
      if(c==KEY_PREV||c==KEY_LEFT){recent_menu_open=false;_page=HomePage::FIRST;return true;}
      if (c == KEY_NEXT || c == KEY_RIGHT) {
        recent_menu_selection = (recent_menu_selection + 1) % QUICK_ACTION_COUNT;
        return true;
      }
      if (c == KEY_PREV || c == KEY_LEFT) {
        // Some rapid taps register as a double-click. A safe Next cannot exit.
        // Use the explicit Back row with a hold to exit Quick Actions.
        recent_menu_selection = (recent_menu_selection + 1) % QUICK_ACTION_COUNT;
        return true;
      }
      if (c == KEY_ENTER) {
        recent_menu_open = (recent_menu_selection == RELAY_ACTION);
        if (recent_menu_selection == 3) {
          startLinkCheck(); // on-device results appear in Home/Status overlay
        } else if (recent_menu_selection == 1) {
          _task->openInbox();
        } else if (recent_menu_selection == 0) {
          _task->openQuickMsgs();
        } else if (recent_menu_selection == 5) {
#if UI_DISCOVER_SCREEN
          _page = HomePage::DISCOVERY;
          _task->showAlert("Hold to scan", 1200);
#else
          _task->showAlert("Scan unavailable", 1200);
#endif
        } else if (recent_menu_selection == 6) {
          alpha4OpenAdvert(true);
        } else if (recent_menu_selection == OUTBOX_ACTION) {
          obOpen=true;obMode=0;obRow=0;obDisplayed=0;while(obRow<6&&!the_mesh.getOutboxSlot(obRow))++obRow;
        } else if (recent_menu_selection == RELAY_ACTION) {
          const bool enabled = !the_mesh.isAdHocRelayEnabled();
          if (the_mesh.setAdHocRelayEnabled(enabled)) {
            _task->showAlert(enabled ? "Ad hoc relay ON" : "Ad hoc relay OFF", 1200);
          } else {
            _task->showAlert("Relay save failed", 1200);
          }
        }
        return true;
      }
      return true;
    }
    // FAKETEC_UI_V041_STATUS_MENU: expose Quick Actions from Radio Status too.
    if (c == KEY_ENTER && (_page == HomePage::RECENT ||
                           _page == HomePage::FIRST ||
                           _page == HomePage::RADIO)) {
      recent_menu_open = true;
      recent_menu_selection = 0;
      return true;
    }
    if (c == KEY_LEFT || c == KEY_PREV) {
      _page = (_page + HomePage::Count - 1) % HomePage::Count;
      return true;
    }
    if (c == KEY_NEXT || c == KEY_RIGHT) {
      _page = (_page + 1) % HomePage::Count;
      if (_page == HomePage::RECENT) {
        _task->showAlert("Recent adverts", 800);
      }
#if UI_DISCOVER_SCREEN
      if (_page == HomePage::DISCOVERY) {
        _task->showAlert("Repeater disc", 800);
      }
#endif
      return true;
    }
#ifdef BLE_PIN_CODE
    if (c == KEY_ENTER && _page == HomePage::BLUETOOTH) {
      if (_task->isBluetoothEnabled()) {  // toggle Bluetooth on/off
        _task->disableBluetooth();
      } else {
        _task->enableBluetooth();
      }
      return true;
    }
#endif
    if (c == KEY_ENTER && _page == HomePage::ADVERT) {
      alpha4OpenAdvert(false);
      return true;
    }
#if ENV_INCLUDE_GPS == 1 && !FAKETEC_UI_NO_GPS
    if (c == KEY_ENTER && _page == HomePage::GPS) {
      if (_node_prefs->ui_gps_action == 1) _task->triggerGPS(); else _task->toggleGPS();
      return true;
    }
#endif
#if UI_SENSORS_PAGE == 1
    if (c == KEY_ENTER && _page == HomePage::SENSORS) {
      if(!FAKETEC_UI_NO_GPS)_task->toggleGPS();
      next_sensors_refresh=0;
      return true;
    }
#endif
#if UI_DISCOVER_SCREEN
    if (c == KEY_ENTER && _page == HomePage::DISCOVERY) {
      if (millis() > discovery_req_time + 5000) { // rate limiter
        sendDiscoverRequest();
      }
      return true;
    }
    if (c == KEY_SELECT && _page == HomePage::DISCOVERY) {
      _node_prefs->ui_nd_name = !_node_prefs->ui_nd_name;
      return true;
    }
#endif
#ifndef UI_NO_HIBERNATE
    if (c == KEY_ENTER && _page == HomePage::SHUTDOWN) {
      _shutdown_init = true;  // need to wait for button to be released
      return true;
    }
#endif
    return false;
  }
};

#ifndef UI_MSG_PREVIEW_SIZE
  #define UI_MSG_PREVIEW_SIZE 78
#endif

class MsgPreviewScreen : public UIScreen {
  UITask* _task;
  mesh::RTCClock* _rtc;

  struct MsgEntry {
    uint32_t timestamp;
    char origin[62];
    char msg[UI_MSG_PREVIEW_SIZE];
  };
  #define MAX_UNREAD_MSGS   32
  int num_unread;
  int head = MAX_UNREAD_MSGS - 1; // index of latest unread message
  MsgEntry unread[MAX_UNREAD_MSGS];

public:
  MsgPreviewScreen(UITask* task, mesh::RTCClock* rtc) : _task(task), _rtc(rtc) { num_unread = 0; }

  void addPreview(uint8_t path_count, const char* from_name, const char* msg) {
    head = (head + 1) % MAX_UNREAD_MSGS;
    if (num_unread < MAX_UNREAD_MSGS) num_unread++;

    auto p = &unread[head];
    p->timestamp = _rtc->getCurrentTime();
    if (path_count == 0xFF) {
      snprintf(p->origin, sizeof(p->origin), "(D) %s:", from_name);
    } else {
      snprintf(p->origin, sizeof(p->origin), "(%d) %s:", (uint32_t) path_count, from_name);
    }
    StrHelper::strncpy(p->msg, msg, sizeof(p->msg));
  }

  int render(DisplayDriver& display) override {
    char tmp[16];
    display.setCursor(0, 0);
    display.setTextSize(1);
    display.setColor(UIColor::corp_blue);
    sprintf(tmp, "Unread: %d", num_unread);
    display.print(tmp);

    auto p = &unread[head];

    int secs = _rtc->getCurrentTime() - p->timestamp;
    if (secs < 60) {
      sprintf(tmp, "%ds", secs);
    } else if (secs < 60*60) {
      sprintf(tmp, "%dm", secs / 60);
    } else {
      sprintf(tmp, "%dh", secs / (60*60));
    }
    display.setCursor(60, 0);  // message age, between count and voltage
    display.print(tmp);
    char preview_voltage[10];
    const uint16_t preview_mv = _task->getBattMilliVolts();
    if (preview_mv) snprintf(preview_voltage, sizeof(preview_voltage), "%.2fV", (float)preview_mv / 1000.0f);
    else snprintf(preview_voltage, sizeof(preview_voltage), "--.--V");
    display.setCursor(display.width() - display.getTextWidth(preview_voltage) - 1, 0);
    display.print(preview_voltage);

    display.drawRect(0, 11, display.width(), 1);  // horiz line

    display.setCursor(0, 14);
    display.setColor(UIColor::secondary_txt);
    char filtered_origin[sizeof(p->origin)];
    display.translateUTF8ToBlocks(filtered_origin, p->origin, sizeof(filtered_origin));
    display.print(filtered_origin);

    display.setCursor(0, 25);
    display.setColor(UIColor::primary_txt);
    char filtered_msg[sizeof(p->msg)];
    display.translateUTF8ToBlocks(filtered_msg, p->msg, sizeof(filtered_msg));
    display.printWordWrap(filtered_msg, display.width());

    return display.isEink() ? 10000 : 1000; // 10 s for eink
  }

  bool handleInput(char c) override {
    if (c == KEY_NEXT || c == KEY_RIGHT) {
      head = (head + MAX_UNREAD_MSGS - 1) % MAX_UNREAD_MSGS;
      num_unread--;
      if (num_unread == 0) {
        _task->gotoHomeScreen();
      }
      return true;
    }
    if (c == KEY_ENTER) {
      num_unread = 0;  // clear unread queue
      _task->gotoHomeScreen();
      return true;
    }
    return false;
  }
};

// FAKETEC_UI_V02_MESSAGING: lightweight, volatile inbox and deliberate message sending.
// No keys or messages written to flash. Stock BLE protocol remains unchanged.
class QuickMessagesScreen : public UIScreen {
  enum Mode { INBOX, CHANNELS, PRESETS, CONFIRM };
  enum { HISTORY = 12, PRESET_COUNT = 15 };
  struct Entry {
    char from[32];
    char text[96];
    uint8_t pubkey[PUB_KEY_SIZE];
    uint8_t channel_secret[16];
    int8_t channel_idx;
    bool is_channel;
  };

  UITask* task;
  Entry items[HISTORY];
  uint8_t count = 0;
  uint8_t head = HISTORY - 1;
  uint8_t age = 0;                // 0 = newest message
  uint8_t preset = 0;
  int channel_idx = -1;
  uint8_t selected_channel_secret[16] = {0};
  bool reply_mode = false;
  Mode mode = INBOX;
  // FAKETEC_UI_V04_SAFE_BUTTONS: no double-click-to-exit in messaging.
  bool append_marker = false;
  bool channel_back_selected = false;
  // FAKETEC_UI_V051_UX: SEND selected first, tag one click away.
  uint8_t confirm_choice = 0;  // 0=SEND, 1=tag toggle, 2=CANCEL
  // Up to 4 recently sent on-device DMs can await ACK independently.
  // These are ACK tokens, not message contents or keys, and remain in RAM.
  uint32_t pending_dm_ack[4] = {0, 0, 0, 0};
  uint32_t pending_dm_at_ms[4] = {0, 0, 0, 0};
  uint8_t next_ack_slot = 0;
  // FAKETEC_UI_V052_ROOMS_NAV: remember whether an ACK is for a room post.
  uint8_t pending_ack_is_room[4] = {0, 0, 0, 0};
  int target_pos = 0;              // explicit list: channels, rooms, Back
  bool sending_to_room = false;
  uint8_t selected_room_pubkey[PUB_KEY_SIZE] = {0};

  void renderVoltage(DisplayDriver& display) const {
    char voltage[10];
    const uint16_t mv = task->getBattMilliVolts();
    if (mv) snprintf(voltage, sizeof(voltage), "%.2fV", (float)mv / 1000.0f);
    else snprintf(voltage, sizeof(voltage), "--.--V");
    display.setTextSize(1);
    display.setColor(UIColor::primary_txt);
    display.setCursor(display.width() - display.getTextWidth(voltage) - 1, 0);
    display.print(voltage);
  }

  // FAKETEC_UI_V03_PRESETS: generated from faketec_presets_v03.json.
  // Re-run the v0.3 patch after editing the JSON, then rebuild/reflash.
  static const char* presetText(uint8_t i) {
    static const char* const presets[PRESET_COUNT] = {
      "OK/Tnx/Acknowledged",
      "Yes",
      "No",
      "Need assistance",
      "I'm safe",
      "Mobile/OTW, might have poor rptr coverage.",
      "Arrived at destination.",
      "Hello/Checking in.",
      "Where are you?",
      "CQ CQ, can anyone copy my message?",
      "Stand by/wait.",
      "Battery low.",
      "Txting from companion radio. Will reply in app later.",
      "Returning home.",
      "Please reply to confirm you've read this."
    };
    return presets[i % PRESET_COUNT];
  }

  static constexpr bool kAppendPresetMarker = true;
  static const char* presetMarker() { return " [Quick Msg]"; }
  Entry* selected() {
    if (count == 0 || age >= count) return NULL;  // extra list item is BACK
    return &items[(head + HISTORY - age) % HISTORY];
  }

  int nextChannel(int after) const {
    // Only configured channels are eligible. User must choose one explicitly.
    for (int n = 1; n <= MAX_GROUP_CHANNELS; ++n) {
      int index = (after + n) % MAX_GROUP_CHANNELS;
      ChannelDetails ch;
      if (the_mesh.getChannel(index, ch) && ch.name[0]) return index;
    }
    return -1;
  }

  // Known room contacts are selectable. The companion does not know
  // whether a phone-app login is currently valid; the room will ACK a post
  // only if it has accepted the submission.
  int channelCount() const {
    int count = 0;
    for (int i = 0; i < MAX_GROUP_CHANNELS; ++i) {
      ChannelDetails ch;
      if (the_mesh.getChannel(i, ch) && ch.name[0]) ++count;
    }
    return count;
  }

  bool channelAt(int ordinal, int& index, ChannelDetails& out) const {
    for (int i = 0; i < MAX_GROUP_CHANNELS; ++i) {
      ChannelDetails ch;
      if (the_mesh.getChannel(i, ch) && ch.name[0]) {
        if (ordinal-- == 0) {
          index = i;
          out = ch;
          return true;
        }
      }
    }
    return false;
  }

  int roomCount() const {
    int count = 0;
    ContactInfo contact;
    for (int i = 0; i < the_mesh.getTotalContactSlots(); ++i) {
      if (the_mesh.getContactByIdx(i, contact) &&
          contact.type == ADV_TYPE_ROOM && contact.name[0]) ++count;
    }
    return count;
  }

  bool roomAt(int ordinal, ContactInfo& out) const {
    ContactInfo contact;
    for (int i = 0; i < the_mesh.getTotalContactSlots(); ++i) {
      if (the_mesh.getContactByIdx(i, contact) &&
          contact.type == ADV_TYPE_ROOM && contact.name[0]) {
        if (ordinal-- == 0) {
          out = contact;
          return true;
        }
      }
    }
    return false;
  }

  int targetCount() const { return channelCount() + roomCount(); }

  bool replyAvailable() {
    Entry* e = selected();
    if (!e) return false;
    if (e->is_channel) {
      ChannelDetails current;
      return e->channel_idx >= 0 &&
             the_mesh.getChannel(e->channel_idx, current) && current.name[0] &&
             memcmp(e->channel_secret, current.channel.secret, 16) == 0;
    }
    return the_mesh.lookupContactByPubKey(e->pubkey, PUB_KEY_SIZE) != NULL;
  }

  void sendSelected() {
    // FAKETEC_UI_V03_SEND_MARKER: optional preset label is applied only at TX.
    const char* message = presetText(preset);
    char tagged_message[128];
    if (append_marker) {
      int written = snprintf(tagged_message, sizeof(tagged_message),
                             "%s%s", message, presetMarker());
      if (written < 0 || written >= (int)sizeof(tagged_message)) {
        task->showAlert("Preset too long", 1800);
        return;
      }
      message = tagged_message;
    }
    uint32_t timestamp = the_mesh.getRTCClock()->getCurrentTimeUnique();
    bool queued = false;
    uint32_t direct_expected_ack = 0;
    bool direct_is_room = false;
    bool watching_channel = false;
    if (reply_mode) {
      Entry* e = selected();
      if (e && replyAvailable()) {
        if (e->is_channel) {
          ChannelDetails ch;
          if (the_mesh.getChannel(e->channel_idx, ch)) {
            queued = the_mesh.sendGroupMessageWatched(timestamp, ch.channel,
                    the_mesh.getNodeName(), message, strlen(message));
            watching_channel = queued;
          }
        } else {
          ContactInfo* recipient = the_mesh.lookupContactByPubKey(e->pubkey, PUB_KEY_SIZE);
          if (recipient) {
            uint32_t expected_ack = 0, timeout = 0;
            queued = the_mesh.sendMessage(*recipient, timestamp, 0, message,
                                            expected_ack, timeout) != MSG_SEND_FAILED;
            if (queued) {
              direct_expected_ack = expected_ack;
              direct_is_room = (recipient->type == ADV_TYPE_ROOM);
            }
          }
        }
      }
    } else if (sending_to_room) {
      ContactInfo* room = the_mesh.lookupContactByPubKey(selected_room_pubkey, PUB_KEY_SIZE);
      if (room && room->type == ADV_TYPE_ROOM &&
          memcmp(room->id.pub_key, selected_room_pubkey, PUB_KEY_SIZE) == 0) {
        uint32_t expected_ack = 0, timeout = 0;
        queued = the_mesh.sendMessage(*room, timestamp, 0, message,
                                       expected_ack, timeout) != MSG_SEND_FAILED;
        if (queued) {
          direct_expected_ack = expected_ack;
          direct_is_room = true;
        }
      }
    } else if (channel_idx >= 0) {
      ChannelDetails ch;
      if (the_mesh.getChannel(channel_idx, ch) && ch.name[0] &&
          memcmp(selected_channel_secret, ch.channel.secret, 16) == 0) {
        queued = the_mesh.sendGroupMessageWatched(timestamp, ch.channel,
                    the_mesh.getNodeName(), message, strlen(message));
            watching_channel = queued;
      }
    }
    if (queued && direct_expected_ack != 0) {
      pending_dm_ack[next_ack_slot] = direct_expected_ack;
      pending_dm_at_ms[next_ack_slot] = millis();
      pending_ack_is_room[next_ack_slot] = direct_is_room ? 1 : 0;
      next_ack_slot = (next_ack_slot + 1) % 4;
    }
    task->showAlert(!queued ? "Send failed" :
                    watching_channel ? "Channel: queued" :
                    direct_expected_ack ? (direct_is_room ? "Room: await ACK" :
                                           "DM: awaiting ACK") :
                    "Queued (not delivered)", 1800);
    // End confirmation workflow even on failure: repeat requires deliberate re-selection.
    task->gotoHomeScreen();
    mode = INBOX;
  }

public:
  explicit QuickMessagesScreen(UITask* owner) : task(owner) {
    append_marker = kAppendPresetMarker;  // JSON controls startup default
  }

  void noteAck(uint32_t ack_crc) {
    if (!ack_crc) return;
    for (int i = 0; i < 4; ++i) {
      if (pending_dm_ack[i] == ack_crc &&
          (uint32_t)(millis() - pending_dm_at_ms[i]) <= 300000UL) {
        pending_dm_ack[i] = 0; // prevents duplicate ACK popups
        task->showAlert(pending_ack_is_room[i] ? "Room post ACK" :
                        "DM ACK received", 2200);
        return;
      }
    }
  }

  void addDirect(const ContactInfo& from, const char* text) {
    head = (head + 1) % HISTORY;
    if (count < HISTORY) ++count;
    Entry& e = items[head];
    StrHelper::strncpy(e.from, from.name, sizeof(e.from));
    StrHelper::strncpy(e.text, text, sizeof(e.text));
    memcpy(e.pubkey, from.id.pub_key, PUB_KEY_SIZE);
    memset(e.channel_secret, 0, sizeof(e.channel_secret));
    e.channel_idx = -1;
    e.is_channel = false;
  }

  void addChannel(const ChannelDetails& from, const char* text) {
    head = (head + 1) % HISTORY;
    if (count < HISTORY) ++count;
    Entry& e = items[head];
    StrHelper::strncpy(e.from, from.name, sizeof(e.from));
    StrHelper::strncpy(e.text, text, sizeof(e.text));
    memcpy(e.channel_secret, from.channel.secret, sizeof(e.channel_secret));
    memset(e.pubkey, 0, sizeof(e.pubkey));
    e.channel_idx = the_mesh.findChannelIdx(from.channel);
    e.is_channel = true;
  }

  void openInbox() {
    mode = INBOX;
    age = 0;
    reply_mode = true;
    confirm_choice = 0;
  }

  void openQuickMsgs() {
    // Display the channel picker before allowing selection of any text.
    mode = CHANNELS;
    reply_mode = false;
    channel_idx = -1;
    target_pos = 0;
    sending_to_room = false;
    memset(selected_room_pubkey, 0, sizeof(selected_room_pubkey));
    preset = 0;
    confirm_choice = 0;
  }

  int render(DisplayDriver& display) override {
    display.setTextSize(1);
    display.setColor(UIColor::primary_txt);
    if (mode == INBOX) {
      display.setCursor(0, 1);
      display.print("INBOX");
      if (count == 0 || age == count) {
        display.drawTextCentered(display.width()/2, 25,
                                 count == 0 ? "No messages yet" : "< BACK >");
        display.drawTextCentered(display.width()/2, 50, "Hold: Back");
        renderVoltage(display);
        return 1000;
      }
      Entry* e = selected();
      char label[22];
      snprintf(label, sizeof(label), "%u/%u %s", (unsigned)(age+1),
               (unsigned)count, e->is_channel ? "CH" : "DM");
      display.setCursor(36, 1); // leave right corner for voltage
      display.print(label);
      display.setCursor(0, 13);
      display.print(e->from);
      // Keep text within the three lines above the fixed bottom hint.
      // Long messages remain in the RAM entry but need phone app for full reading.
      char snippet[55];
      StrHelper::strncpy(snippet, e->text, sizeof(snippet));
      if (strlen(e->text) >= sizeof(snippet)) {
        snippet[50] = '.';
        snippet[51] = '.';
        snippet[52] = '.';
        snippet[53] = 0;
      }
      display.setCursor(0, 25);
      display.printWordWrap(snippet, display.width());
      display.setCursor(0, 55);
      display.print("Hold: Reply");
    } else if (mode == CHANNELS) {
      display.setCursor(0, 0);
      display.print("DESTINATION");
      const int channels = channelCount();
      const int targets = channels + roomCount();
      if (target_pos >= targets) {
        display.drawTextCentered(display.width()/2, 26,
                                 targets == 0 ? "No channels/rooms" : "< BACK >");
        display.setCursor(0, 53);
        display.print("Hold: Back");
      } else if (target_pos < channels) {
        int actual_idx = -1;
        ChannelDetails ch;
        if (channelAt(target_pos, actual_idx, ch)) {
          display.setCursor(0, 17);
          display.print("CHANNEL:");
          display.setCursor(0, 29);
          display.drawTextEllipsized(0, 29, display.width(), ch.name);
        }
        display.setCursor(0, 53);
        display.print("1:Next 2:Back Hold");
      } else {
        ContactInfo room;
        if (roomAt(target_pos - channels, room)) {
          display.setCursor(0, 17);
          display.print("ROOM (login in app):");
          display.drawTextEllipsized(0, 29, display.width(), room.name);
        }
        display.setCursor(0, 53);
        display.print("1:Next 2:Back Hold");
      }
    } else if (mode == PRESETS) {
      display.setCursor(0, 0);
      display.print(reply_mode ? "QUICK REPLY" : "QUICK MSGS");
      char label[20];
      snprintf(label, sizeof(label), "%u/%u", (unsigned)(preset+1),
               (unsigned)(PRESET_COUNT + 1));
      display.setCursor(66, 0); // fits beside QUICK REPLY + voltage
      display.print(label);
      display.setCursor(0, 17);
      if (preset == PRESET_COUNT) {
        display.drawTextCentered(display.width()/2, 27, "< BACK >");
        display.setCursor(0, 54);
        display.print("1:> 2:< Hold:Back");
      } else {
        display.printWordWrap(presetText(preset), display.width());
        display.setCursor(0, 54);
        display.print("1:Next 2:Back Hold");
      }
    } else {  // CONFIRM
      // One-button confirmation menu; only holding SEND actually transmits.
      // Destination is shown for safety before the user selects SEND.
      char destination[19];
      snprintf(destination, sizeof(destination), "%.18s", "Unknown");
      if (reply_mode) {
        Entry* e = selected();
        if (e) snprintf(destination, sizeof(destination), "%.18s", e->from);
      } else if (sending_to_room) {
        ContactInfo* room = the_mesh.lookupContactByPubKey(selected_room_pubkey, PUB_KEY_SIZE);
        if (room && room->type == ADV_TYPE_ROOM)
          snprintf(destination, sizeof(destination), "R:%.16s", room->name);
      } else if (channel_idx >= 0) {
        ChannelDetails ch;
        if (the_mesh.getChannel(channel_idx, ch))
          snprintf(destination, sizeof(destination), "C:%.16s", ch.name);
      }
      display.setCursor(0, 0);
      display.print("TO:");
      display.setCursor(0, 10);
      display.print(destination);
      char preview[21];
      snprintf(preview, sizeof(preview), "%.17s", presetText(preset));
      if (strlen(presetText(preset)) > 17) strcat(preview, "...");
      display.setCursor(0, 20);
      display.print(preview);
      display.setCursor(0, 30);
      display.print(confirm_choice == 0 ? "> SEND" : "  SEND");
      display.setCursor(0, 41);
      display.print(confirm_choice == 1 ? "> " : "  ");
      display.print(append_marker ? "[Quick Msg] ON" : "[Quick Msg] OFF");
      display.setCursor(0, 52);
      display.print(confirm_choice == 2 ? "> CANCEL" : "  CANCEL");
    }
    renderVoltage(display); // every Quick Msg screen
    return 1000;
  }

  bool handleInput(char c) override {
    if (c == KEY_LEFT) c = KEY_PREV;
    if (c == KEY_PREV) {
      // A double-click moves PREVIOUS; never exits or transmits.
      if (mode == INBOX) age = (age + count) % (count + 1);
      else if (mode == CHANNELS) {
        const int choices = targetCount() + 1; // includes explicit BACK row
        target_pos = (target_pos + choices - 1) % choices;
      } else if (mode == PRESETS) {
        preset = (preset + PRESET_COUNT) % (PRESET_COUNT + 1);
      } else if (mode == CONFIRM) {
        confirm_choice = (confirm_choice + 2) % 3;
      }
      return true;
    }
    if (c == KEY_NEXT || c == KEY_RIGHT) {
      if (mode == INBOX) {
        age = (age + 1) % (count + 1);  // final item is BACK
      } else if (mode == CHANNELS) {
        target_pos = (target_pos + 1) % (targetCount() + 1);
      } else if (mode == PRESETS) {
        preset = (preset + 1) % (PRESET_COUNT + 1);  // last is BACK
      } else if (mode == CONFIRM) {
        confirm_choice = (confirm_choice + 1) % 3;
      }
      return true;
    }
    if (c == KEY_ENTER) {
      if (mode == INBOX) {
        if (count == 0 || age == count) {
          task->gotoHomeScreen();
        } else if (!replyAvailable()) {
          task->showAlert("Recipient unavailable", 1500);
        } else {
          reply_mode = true;
          preset = 0;
          mode = PRESETS;
        }
      } else if (mode == CHANNELS) {
        const int channels = channelCount();
        const int targets = channels + roomCount();
        if (target_pos >= targets) {
          task->gotoHomeScreen();
        } else if (target_pos < channels) {
          ChannelDetails ch;
          int actual_idx = -1;
          if (!channelAt(target_pos, actual_idx, ch)) return true;
          channel_idx = actual_idx;
          memcpy(selected_channel_secret, ch.channel.secret, 16);
          sending_to_room = false;
          reply_mode = false;
          preset = 0;
          mode = PRESETS;
        } else {
          ContactInfo room;
          if (!roomAt(target_pos - channels, room)) return true;
          memcpy(selected_room_pubkey, room.id.pub_key, PUB_KEY_SIZE);
          channel_idx = -1;
          sending_to_room = true;
          reply_mode = false;
          preset = 0;
          mode = PRESETS;
        }
      } else if (mode == PRESETS) {
        if (preset == PRESET_COUNT) mode = reply_mode ? INBOX : CHANNELS;
        else {
          confirm_choice = 0;
          mode = CONFIRM;
        }
      } else if (mode == CONFIRM) {
        if (confirm_choice == 0) sendSelected();
        else if (confirm_choice == 1) append_marker = !append_marker;
        else mode = PRESETS;  // deliberate CANCEL; no transmit
      }
      return true;
    }
    return false;
  }
};

void UITask::openInbox() {
  ((QuickMessagesScreen*) quick_messages)->openInbox();
  setCurrScreen(quick_messages);
}

void UITask::openQuickMsgs() {
  ((QuickMessagesScreen*) quick_messages)->openQuickMsgs();
  setCurrScreen(quick_messages);
}

void UITask::begin(DisplayDriver* display, SensorManager* sensors, NodePrefs* node_prefs, MultiSerialInterface* serial,
                   BaseChatMesh* mesh, uint32_t ble_pin, const char* ver, const char* build_date)
{
  _display = display;
  _sensors = sensors;
  _interfaceManager = serial;
  the_mesh = mesh;
  _ble_pin = ble_pin;

#if defined(PIN_USER_BTN)
  user_btn.begin();
#endif
#if defined(PIN_USER_BTN_ANA)
  analog_btn.begin();
#endif
#if defined(BACKLIGHT_BTN)
  backlight_btn.begin();
#endif

  _node_prefs = node_prefs;
  _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;
  _backlight_off = millis() + _node_prefs->ui_backlight_delay * 1000;

  if (_display != NULL) {
    _display->turnOn(_node_prefs->ui_max_partial);
  }

#ifdef PIN_BUZZER
  buzzer.begin();
  buzzer.quiet(_node_prefs->buzzer_quiet);
  buzzer.startup();
#endif

#ifdef PIN_VIBRATION
  vibration.begin();
#endif

  ui_started_at = millis();
  _alert_expiry = 0;

  splash = new SplashScreen(this, ver, build_date);
  home = new HomeScreen(this, &rtc_clock, sensors, node_prefs);
  msg_preview = new MsgPreviewScreen(this, &rtc_clock);
  quick_messages = new QuickMessagesScreen(this);
  setCurrScreen(splash);
}

void UITask::showAlert(const char* text, int duration_millis) {
  strcpy(_alert, text);
  _alert_expiry = millis() + duration_millis;
}

void UITask::notify(UIEventType t) {
#if defined(PIN_BUZZER)
switch(t){
  case UIEventType::contactMessage:
    // gemini's pick
    buzzer.play("MsgRcv3:d=4,o=6,b=200:32e,32g,32b,16c7");
    break;
  case UIEventType::channelMessage:
    buzzer.play("kerplop:d=16,o=6,b=120:32g#,32c#");
    break;
  case UIEventType::ack:
    buzzer.play("ack:d=32,o=8,b=120:c");
    break;
  case UIEventType::roomMessage:
  case UIEventType::newContactMessage:
  case UIEventType::none:
  default:
    break;
}
#endif

#ifdef PIN_VIBRATION
  // Trigger vibration for all UI events except none
  if (t != UIEventType::none) {
    vibration.trigger();
  }
#endif
}

void UITask::onMessageRecv(mesh::Packet *pkt, const ContactInfo &from, uint8_t txt_type, uint32_t sender_timestamp, const char* text) {
  // we only want to show text messages on display, not cli data
  if (!(txt_type == TXT_TYPE_PLAIN || txt_type == TXT_TYPE_SIGNED_PLAIN)) return;

  uint8_t path_len = pkt->isRouteFlood() ? pkt->getPathHashCount() : 0xFF;
  ((MsgPreviewScreen *) msg_preview)->addPreview(path_len, from.name, text);
  ((QuickMessagesScreen *) quick_messages)->addDirect(from, text);
  setCurrScreen(msg_preview);

  if (_display != NULL) {
    if (!_display->isOn() && !hasConnection()) {
      _display->turnOn(_node_prefs->ui_max_partial);
    }
    if (_display->isOn()) {
      _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;  // extend the auto-off timer
      _next_refresh = 100;  // trigger refresh
      if (_node_prefs->ui_backlight_on_msgs) {
        _backlight_off = millis() + _node_prefs->ui_backlight_delay * 1000;
      }
    }
  }

  if (!hasConnection()) {
    notify(UIEventType::contactMessage);
  }
}

void UITask::onChannelMessageRecv(mesh::Packet *pkt, ChannelDetails& channel_details, const char* text) {
  uint8_t path_len = pkt->isRouteFlood() ? pkt->getPathHashCount() : 0xFF;
  ((MsgPreviewScreen *) msg_preview)->addPreview(path_len, channel_details.name, text);
  ((QuickMessagesScreen *) quick_messages)->addChannel(channel_details, text);
  setCurrScreen(msg_preview);

  if (_display != NULL) {
    if (!_display->isOn() && !hasConnection()) {
      _display->turnOn(_node_prefs->ui_max_partial);
    }
    if (_display->isOn()) {
    _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;  // extend the auto-off timer
    _next_refresh = 100;  // trigger refresh
    }
  }

  if (!hasConnection()) {
    notify(UIEventType::channelMessage);
  }
}

void UITask::onACKRecv(uint32_t ack_crc) {
  // MyMesh invokes this listener for received ACKs even without a phone.
  if (quick_messages) ((QuickMessagesScreen*)quick_messages)->noteAck(ack_crc);
}

void UITask::onChannelRelayStatus(uint8_t state) {
  // Reception of our forwarded packet proves an on-air retransmission,
  // not receipt by any subscriber. Timeouts are deliberately unconfirmed.
  if (state == MyMesh::CHANNEL_RELAY_LISTENING)
    showAlert("CH sent; listening", 1500);
  else if (state == MyMesh::CHANNEL_RELAY_SEEN)
    showAlert("RELAY SEEN", 3500);
  else if (state == MyMesh::CHANNEL_RELAY_UNCONFIRMED)
    showAlert("No echo: unconfirmed", 2400);
  else if (state == MyMesh::CHANNEL_RELAY_TX_FAILED)
    showAlert("Channel TX failed", 2400);
  else if (state == MyMesh::CHANNEL_RELAY_QUEUE_STALE)
    showAlert("Channel TX unknown", 2400);
}

void UITask::onOutboxDelayedAck() { showAlert("Delayed DM ACK",2500); }

void UITask::onQueueSizeChanged(int msgcount) {
  _msgcount = msgcount;
  if (msgcount == 0) {
    gotoHomeScreen();
  }
}

void UITask::onDiscoveredContact(ContactInfo &contact, bool is_new, uint8_t path_len, const uint8_t* path) {
  if(curr&&home)((HomeScreen*)home)->alpha3Passive(contact,path_len);
  if (!hasConnection()) {
    notify(UIEventType::newContactMessage);
  }

  ((HomeScreen *) home)->addToRecents(contact);
}

void UITask::onControlDataRecv(const mesh::Packet* packet) {
#if UI_DISCOVER_SCREEN
  if (packet->payload_len >= 14 && (packet->payload[0] & 0xF0) == CTL_TYPE_NODE_DISCOVER_RESP) {
    ((HomeScreen *) home)->handleDiscoverResponse(packet);
  }
#endif
}

void UITask::userLedHandler() {
#ifdef PIN_STATUS_LED
  int cur_time = millis();
  if (cur_time > next_led_change) {
    if (led_state == 0) {
      led_state = 1;
      if (_msgcount > 0) {
        last_led_increment = LED_ON_MSG_MILLIS;
      } else {
        last_led_increment = LED_ON_MILLIS;
      }
      next_led_change = cur_time + last_led_increment;
    } else {
      led_state = 0;
      next_led_change = cur_time + LED_CYCLE_MILLIS - last_led_increment;
    }
    digitalWrite(PIN_STATUS_LED, led_state == LED_STATE_ON);
  }
#endif
}

void UITask::alpha3Gesture(int taps){
  if(!home || !checkDisplayOn(KEY_NEXT))return; // first burst when asleep wakes only
  auto h=(HomeScreen*)home;h->alpha3Reset();setCurrScreen(home);_alert_expiry=0;
  if(taps==4){static bool checked=false;static uint32_t last=0;uint32_t now=millis();if(checked&&now-last<10000u){showAlert("Scan cooldown",1200);return;}checked=true;last=now;h->startLinkCheck();}
  else if(taps==5){h->alpha4OpenAdvert(false);}
  _next_refresh=0;
}

void UITask::setCurrScreen(UIScreen* c) {
  curr = c;
  _next_refresh = 100;
}

/*
  hardware-agnostic pre-shutdown activity should be done here
*/
void UITask::shutdown(bool restart){

  #ifdef PIN_BUZZER
  /* note: we have a choice here -
     we can do a blocking buzzer.loop() with non-deterministic consequences
     or we can set a flag and delay the shutdown for a couple of seconds
     while a non-blocking buzzer.loop() plays out in UITask::loop()
  */
  buzzer.shutdown();
  uint32_t buzzer_timer = millis(); // fail-safe shutdown
  while (buzzer.isPlaying() && (millis() - 2500) < buzzer_timer)
    buzzer.loop();

  #endif // PIN_BUZZER

  if (restart) {
    _board->reboot();
  } else {
    if (_display->isEink()) {
      _display->turnOff(true);
    }
    // Power off board including radio, display, GPS and components
    _board->powerOff();
  }
}

bool UITask::isButtonPressed() const {
#ifdef PIN_USER_BTN
  return user_btn.isPressed();
#else
  return false;
#endif
}

void UITask::loop() {
  char c = 0;
#if UI_HAS_JOYSTICK
  int ev = user_btn.check();
  if (_locked) ev = handleLocked(ev, KEY_ENTER);
  if (ev == BUTTON_EVENT_CLICK) {
    c = checkDisplayOn(KEY_ENTER);
  } else if (ev == BUTTON_EVENT_LONG_PRESS) {
    c = handleLongPress(KEY_ENTER);  // REVISIT: could be mapped to different key code
  }
  ev = joystick_left.check();
  if (_locked) ev = handleLocked(ev, KEY_LEFT);
  if (ev == BUTTON_EVENT_CLICK) {
    c = checkDisplayOn(KEY_LEFT);
  } else if (ev == BUTTON_EVENT_LONG_PRESS) {
    c = handleLongPress(KEY_LEFT);
  }
  ev = joystick_right.check();
  if (_locked) ev = handleLocked(ev, KEY_RIGHT);
  if (ev == BUTTON_EVENT_CLICK) {
    c = checkDisplayOn(KEY_RIGHT);
  } else if (ev == BUTTON_EVENT_LONG_PRESS) {
    c = handleLongPress(KEY_RIGHT);
  }
  ev = back_btn.check();
  if (_locked && ev != BUTTON_EVENT_NONE
      && ev != BUTTON_EVENT_TRIPLE_CLICK) {   // buzzer toggle still works while locked
    checkDisplayOn(0);
    if (ev == BUTTON_EVENT_DOUBLE_CLICK) {   // unlock needs a joystick press within 3 sec
      _unlock_until = millis() + 3000;
      showAlert("Now press joystick", 3000);
    } else {
      showAlert("Locked: Menu x2", 1200);
    }
  } else if (ev == BUTTON_EVENT_DOUBLE_CLICK) {
    lockButtons(true);
  } else if (ev == BUTTON_EVENT_TRIPLE_CLICK) {
    c = handleTripleClick(KEY_SELECT);
  }
#elif defined(PIN_USER_BTN)
  #ifdef UI_HAS_NAV_INPUT
  int ev = user_btn.check();
  if (ev == BUTTON_EVENT_CLICK) {
    c = checkDisplayOn(KEY_ENTER);
  } else if (ev == BUTTON_EVENT_LONG_PRESS) {
    display.turnOff(true);
  } else if (ev == BUTTON_EVENT_DOUBLE_CLICK) {
    c = handleDoubleClick(KEY_SELECT);
  } else if (ev == BUTTON_EVENT_TRIPLE_CLICK) {
    c = handleTripleClick(KEY_SELECT);
  }
  #else
  const int gesture=alpha3Taps.poll(user_btn.isPressed(),millis());
  if(gesture==1)c=checkDisplayOn(KEY_NEXT);
  else if(gesture==2)c=checkDisplayOn(KEY_PREV);
  else if(gesture==Alpha3Taps::HOLD){if(millis()-ui_started_at<8000u||checkDisplayOn(KEY_ENTER))c=handleLongPress(KEY_ENTER);}
  else if(gesture>=3&&gesture<=5)alpha3Gesture(gesture);
  #endif  
#endif
#if defined(UI_HAS_ROTARY_INPUT)
  RotaryInputEvent rotaryEv = rotary_input.poll();
  if (c == 0 && _display != NULL) {
    if (rotaryEv == RotaryInputEvent::Next) {
      c = checkDisplayOn(KEY_NEXT);
    } else if (rotaryEv == RotaryInputEvent::Prev) {
      c = checkDisplayOn(KEY_PREV);
    }
  }
#endif
#if defined(PIN_USER_BTN_ANA)
  if (abs(millis() - _analogue_pin_read_millis) > 10) {
    int ev = analog_btn.check();
    if (ev == BUTTON_EVENT_CLICK) {
      c = checkDisplayOn(KEY_NEXT);
    } else if (ev == BUTTON_EVENT_LONG_PRESS) {
      c = handleLongPress(KEY_ENTER);
    } else if (ev == BUTTON_EVENT_DOUBLE_CLICK) {
      c = handleDoubleClick(KEY_PREV);
    } else if (ev == BUTTON_EVENT_TRIPLE_CLICK) {
      c = handleTripleClick(KEY_SELECT);
    }
    _analogue_pin_read_millis = millis();
  }
#endif
#if defined(DISP_BACKLIGHT) || defined(EXP_PIN_BACKLIGHT)
#if defined(BACKLIGHT_BTN)
  if (millis() > next_backlight_btn_check) {
    if (backlight_btn.isPressed()) {
      if (!_display->isOn()) {
        _display->turnOn(_node_prefs->ui_max_partial);
        _next_refresh = 0;
      }
      _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;   // extend auto-off timer
      _backlight_off = millis() + _node_prefs->ui_backlight_delay * 1000; // extend auto_off for backlight
    }
    next_backlight_btn_check = millis() + 100;
  }
  int bev = backlight_btn.check();
  if (bev == BUTTON_EVENT_DOUBLE_CLICK) {
    _display->forceFullRefresh();
  } else if (bev == BUTTON_EVENT_TRIPLE_CLICK) {
    _display->turnOff(true);
    _backlight_off = 0;
  }
#endif

  bool backlight_state;
  if (_node_prefs->ui_backlight_delay == -1) {
    backlight_state = true;
  } else if (_node_prefs->ui_backlight_delay < -1) {
    backlight_state = false;
  } else if (_node_prefs->ui_backlight_delay == 0) {
    backlight_state = false;
    #ifdef BACKLIGHT_BTN
      backlight_state = backlight_btn.isPressed();
    #endif
  } else {
    backlight_state = (millis() < _backlight_off);
  }

#if defined(DISP_BACKLIGHT)
  digitalWrite(DISP_BACKLIGHT, backlight_state);
#elif defined(EXP_PIN_BACKLIGHT)
  expander.digitalWrite(EXP_PIN_BACKLIGHT, backlight_state);
#endif
#endif

  if (c != 0 && curr) {
    curr->handleInput(c);
    _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;   // extend auto-off timer
    _next_refresh = 100;  // trigger refresh
  }

  userLedHandler();

#ifdef PIN_BUZZER
  if (buzzer.isQuiet() != (bool)_node_prefs->buzzer_quiet) buzzer.quiet(_node_prefs->buzzer_quiet);
  if (buzzer.isPlaying())  buzzer.loop();
#endif

  if (curr) curr->poll();

  if (_display != NULL && _display->isOn()) {
    if (millis() >= _next_refresh && curr) {
      _display->startFrame();
      int delay_millis = curr->render(*_display);
      if (millis() < _alert_expiry) {  // render alert popup
        _display->setTextSize(1);
        int y = _display->height() / 3;
        int p = _display->height() / 32;
        _display->setColor(UIColor::popup_bkg);
        _display->fillRect(p, y, _display->width() - p*2, y);
        _display->setColor(UIColor::popup_txt);  // draw box border
        _display->drawRect(p, y, _display->width() - p*2, y);
        _display->drawTextCentered(_display->width() / 2, y + p*3, _alert);
        _next_refresh = _alert_expiry;   // will need refresh when alert is dismissed
      } else {
        _next_refresh = millis() + delay_millis;
      }
      _display->endFrame();
    }
    if (_node_prefs->ui_auto_off_delay > 0) {
#ifdef KEEP_DISPLAY_ON_USB
      // Opt-in: refresh the auto-off deadline while externally powered, so the
      // timer counts from the moment external power is removed. Off by default
      // because OLED panels burn in quickly; only enable for LCD targets or
      // where the display is replaceable.
      if (board.isExternalPowered()) {
        _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;
      }
#endif
      if (millis() > _auto_off) {
        if (_node_prefs->ui_auto_off_blank &&
              !(_node_prefs->ui_auto_off_keep_msgs 
                          && curr == msg_preview)) { 
            // don't blank if messages are waiting
            _display->turnOff(true);
        } else {
          _display->turnOff();
        }
      }
    }
  }

#ifdef PIN_VIBRATION
  vibration.loop();
#endif

#ifdef AUTO_SHUTDOWN_MILLIVOLTS
  if (millis() > next_batt_chck) {
    uint16_t milliVolts = getBattMilliVolts();
    if (milliVolts > 0 && milliVolts < AUTO_SHUTDOWN_MILLIVOLTS) {
      if(!board.isExternalPowered()) {
        if (_display != NULL) {
          _display->startFrame();
          _display->setTextSize(2);
          _display->setColor(UIColor::warning_txt);
          _display->drawTextCentered(_display->width() / 2, 20, "Low Battery.");
          _display->drawTextCentered(_display->width() / 2, 40, "Shutting Down!");
          _display->endFrame();
          if (_display->isEink() == false) { delay(3000); }
        }
        shutdown();
      }
    }
    next_batt_chck = millis() + 8000;
  }
#endif
}

char UITask::checkDisplayOn(char c) {
  if (_display != NULL) {
    if (!_display->isOn()) {
      _display->turnOn(_node_prefs->ui_max_partial);   // turn display on and consume event
      c = 0;
    }
    _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;   // extend auto-off timer
    if (_node_prefs->ui_backlight_on_keys) {
      _backlight_off = millis() + _node_prefs->ui_backlight_delay * 1000;
    }
    _next_refresh = 0;  // trigger refresh
  }
  return c;
}

char UITask::handleLongPress(char c) {
  if (millis() - ui_started_at < 8000) {   // long press in first 8 seconds since startup -> CLI/rescue
    the_mesh->enterCLIRescue();
    c = 0;   // consume event
  }
  return c;
}

char UITask::handleDoubleClick(char c) {
  MESH_DEBUG_PRINTLN("UITask: double-click triggered");
  checkDisplayOn(c);
  return c;
}

char UITask::handleTripleClick(char c) {
  MESH_DEBUG_PRINTLN("UITask: triple click triggered");
  checkDisplayOn(c);
  toggleBuzzer();
  c = 0;
  return c;
}

#if UI_HAS_JOYSTICK
// buttons locked: ignore the joystick, except a press just after Menu double-click (unlock)
int UITask::handleLocked(int ev, char key) {
  if (ev == BUTTON_EVENT_NONE) return ev;
  if (ev == BUTTON_EVENT_LONG_PRESS && millis() - ui_started_at < 8000) return ev;  // keep CLI/rescue

  if (_display != NULL && _display->isOn()) {   // if screen is off, leave it off
    if (key == KEY_ENTER && ev == BUTTON_EVENT_CLICK && millis() < _unlock_until) {
      lockButtons(false);
    } else {
      checkDisplayOn(0);
      showAlert("Locked: Menu x2", 1200);
    }
  }
  return BUTTON_EVENT_NONE;
}

void UITask::lockButtons(bool lock) {
  _locked = lock;
  _unlock_until = 0;
  checkDisplayOn(0);
  showAlert(lock ? "Keys locked" : "Unlocked", 800);
}
#endif

bool UITask::getGPSState() {
  if (_sensors != NULL) {
    int num = _sensors->getNumSettings();
    for (int i = 0; i < num; i++) {
      if (strcmp(_sensors->getSettingName(i), "gps") == 0) {
        return !strcmp(_sensors->getSettingValue(i), "1");
      }
    }
  }
  return false;
}

void UITask::toggleGPS() {
    if (_sensors != NULL) {
    // toggle GPS on/off
    int num = _sensors->getNumSettings();
    for (int i = 0; i < num; i++) {
      if (strcmp(_sensors->getSettingName(i), "gps") == 0) {
        if (strcmp(_sensors->getSettingValue(i), "1") == 0) {
          _node_prefs->getGpsPrefs()->setGpsEnabled(*_sensors, false);
          notify(UIEventType::ack);
        } else {
          _node_prefs->getGpsPrefs()->setGpsEnabled(*_sensors, true);
          notify(UIEventType::ack);
        }
        the_mesh->savePrefs();
        showAlert(_node_prefs->getGpsPrefs()->isGpsEnabled() ? "GPS: Enabled" : "GPS: Disabled", 800);
        _next_refresh = 0;
        break;
      }
    }
  }
}

void UITask::triggerGPS() {
  LocationProvider* location = _sensors != NULL ? _sensors->getLocationProvider() : NULL;
  if (location != NULL && !(location->hasHardwareEnableState() && !location->isHardwareEnabled())
      && location->startOnce()) {
    notify(UIEventType::ack);
  }
  _next_refresh = 0;
}

void UITask::toggleBuzzer() {
    // Toggle buzzer quiet mode
  #ifdef PIN_BUZZER
    if (buzzer.isQuiet()) {
      buzzer.quiet(false);
      notify(UIEventType::ack);
    } else {
      buzzer.quiet(true);
    }
    _node_prefs->buzzer_quiet = buzzer.isQuiet();
    the_mesh->savePrefs();
    showAlert(buzzer.isQuiet() ? "Buzzer: OFF" : "Buzzer: ON", 800);
    _next_refresh = 0;  // trigger refresh
  #endif
}
