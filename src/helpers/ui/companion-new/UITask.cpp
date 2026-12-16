#include "UITask.h"
#include <helpers/TxtDataHelpers.h>
#include "target.h"
#ifdef APRSPH_T114_UI
#include "MyMesh.h"
#include <stddef.h>
#include "Alpha3Logic.h"
#if defined(APRSPH_OLED_UI)
// SSD1306 accepts only black, white and inverse, not TFT palette indices.
static constexpr ColorVal UI_GOOD=1, UI_BAD=1, UI_ACCENT=1;
#else
#include "ST7789Display.h"
static constexpr ColorVal UI_GOOD=3, UI_BAD=5, UI_ACCENT=2;
#endif
#include "../aprsph/CompanionInput.h"
#include "../aprsph/FieldSetup.h"
#ifdef APRSPH_PRIVACY_LAB
#include "../aprsph/PrivacyTaps.h"
#endif
#if defined(NRF52_PLATFORM)
// The nRF52 user switch is active-low. ISR only records level and RTC1 counter.
// The framework sets GPIOTE priority 3; do not call any FreeRTOS APIs here.
// Capture is attached only in Morse mode. The bounded queue never allocates.
struct AprsphMorseEdge { uint32_t at; bool pressed; };
static volatile AprsphMorseEdge morseEdges[64];
static AprsphMorseEdge morseBatch[64];
static volatile unsigned morseEdgeCount=0;
static volatile bool morseEdgeOverflow=false;
static bool morseCaptureOn=false, morseIrqAttached=false;
static uint32_t morseRtcLast=0;
static uint64_t morseRtcElapsed=0;
static uint32_t morseRtcMs(uint64_t ticks){return (uint32_t)((ticks*1000ULL)/1024ULL);}
static uint32_t morseRtcDelta(uint32_t a,uint32_t b){return (a-b)&0x00ffffffUL;}
static AprsphMorseReplay morseReplay;
static void aprsphMorseEdgeISR(){
  const unsigned n=morseEdgeCount;
  if(n>=64){morseEdgeOverflow=true;return;}
  morseEdges[n].at=NRF_RTC1->COUNTER;
  morseEdges[n].pressed=digitalRead(PIN_USER_BTN)==LOW;
  morseEdgeCount=n+1;
}
static void aprsphMorseCaptureStop(){
  if(!morseCaptureOn)return;
  if(morseIrqAttached)detachInterrupt(PIN_USER_BTN);
  morseIrqAttached=false;morseCaptureOn=false;
}
static void aprsphMorseCaptureStart(){
  if(morseCaptureOn)return;
  morseEdgeCount=0;morseEdgeOverflow=false;
  // Attach before sampling so a transition during startup is not lost.
  // The pinned MeshCore fork returns zero if no GPIOTE channel is free.
  morseIrqAttached=attachInterrupt(PIN_USER_BTN,aprsphMorseEdgeISR,CHANGE)!=0;
  morseCaptureOn=true;
  const uint32_t mask=__get_PRIMASK();__disable_irq();
  morseRtcLast=NRF_RTC1->COUNTER;morseRtcElapsed=0;
  const bool pressed=digitalRead(PIN_USER_BTN)==LOW;
  morseEdgeCount=0;morseEdgeOverflow=false;
  __set_PRIMASK(mask);
  morseReplay.reset(pressed,0);
}
static unsigned aprsphMorseCaptureBatch(uint32_t& now,bool& pressed,bool& overflow){
  const uint32_t mask=__get_PRIMASK();__disable_irq();
  const unsigned n=morseEdgeCount;overflow=morseEdgeOverflow;
  for(unsigned i=0;i<n;++i){morseBatch[i].at=morseEdges[i].at;morseBatch[i].pressed=morseEdges[i].pressed;}
  morseEdgeCount=0;morseEdgeOverflow=false;
  const uint32_t snapshot=NRF_RTC1->COUNTER;pressed=digitalRead(PIN_USER_BTN)==LOW;
  __set_PRIMASK(mask);
  // Extend the 24-bit RTC counter across wrap. Only read it; never reconfigure it.
  for(unsigned i=0;i<n;++i)morseBatch[i].at=morseRtcMs(morseRtcElapsed+morseRtcDelta(morseBatch[i].at,morseRtcLast));
  morseRtcElapsed+=morseRtcDelta(snapshot,morseRtcLast);morseRtcLast=snapshot;
  now=morseRtcMs(morseRtcElapsed);return n;
}
#elif defined(ESP32_PLATFORM) && defined(APRSPH_OLED_UI)
// Initial ESP32 port: bounded polling, no unvalidated ISR or timer ownership.
// Preserve decoder timing in milliseconds; OLED refreshes can limit fast CW.
struct AprsphMorseEdge { uint32_t at; bool pressed; };
static AprsphMorseEdge morseBatch[1];
static AprsphMorseReplay morseReplay;
static bool morseCaptureOn=false;
static void aprsphMorseCaptureStop(){morseCaptureOn=false;}
static void aprsphMorseCaptureStart(){
  if(morseCaptureOn)return;
  morseCaptureOn=true;
  morseReplay.reset(digitalRead(PIN_USER_BTN)==LOW,millis());
}
static unsigned aprsphMorseCaptureBatch(uint32_t& now,bool& pressed,bool& overflow){
  now=millis();pressed=digitalRead(PIN_USER_BTN)==LOW;overflow=false;return 0;
}
#else
#error Unsupported APRSPH Morse input platform
#endif
extern MyMesh the_mesh;
#endif
#include <time.h>
#include <RTClib.h>
#ifdef APRSPH_T114_UI
// Display-only timezone, in quarter-hour units. Never modifies the mesh RTC.
static int aprsphTzQuarter(float hours) {
  if (!(hours >= -12.0f && hours <= 14.0f)) return 0;
  float q=hours*4.0f;
  return (int)(q+(q<0?-0.5f:0.5f));
}
static void aprsphTzLabel(int q,char* b,size_t n) {
  unsigned m=(unsigned)(q<0?-q:q)*15U;
  snprintf(b,n,"UTC%c%02u:%02u",q<0?'-':'+',m/60U,m%60U);
}
static int aprsphTzMove(int q,int delta) {
  q+=delta; return q<-48?56:q>56?-48:q;
}
#endif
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

#include "icons.h"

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
    if(display.width()>=logoWidth) display.drawXbm((display.width() - logoWidth) / 2, 3, meshcore_logo, logoWidth, 13);
    else display.drawTextCentered(display.width()/2,3,"MeshCore");

    // meshcore website
    const char* website = "https://meshcore.io";
    display.setColor(UIColor::primary_txt);
    display.setTextSize(1);
    uint16_t websiteWidth = display.getTextWidth(website);
    if(websiteWidth<=display.width()) {display.setCursor((display.width() - websiteWidth) / 2, 22);display.print(website);}
    else display.drawTextCentered(display.width()/2,22,"meshcore.io");

    // version info
    display.setColor(UIColor::primary_txt);
    display.setTextSize(1);
    display.drawTextCentered(display.width()/2, 35, _version_info);

    display.setColor(UIColor::secondary_txt);
    display.setTextSize(1);
#ifndef APRSPH_OLED_UI
    display.drawTextCentered(display.width()/2, 48, _build_date);
#endif
#ifdef APRSPH_T114_UI
#if defined(APRSPH_OLED_UI)
    display.drawTextCentered(display.width()/2,48,"APRSPH 060 OLED A2");
#else
    if(display.height()>64)display.drawTextCentered(display.width()/2,78,"APRSPH UI 9.2");
#endif
#endif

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

struct UIRecentAdvertPath {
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
#if ENV_INCLUDE_GPS == 1
    GPS,
#endif
#if UI_SENSORS_PAGE == 1
    SENSORS,
#endif
#if UI_DISCOVER_SCREEN
    DISCOVERY,
#endif
#ifdef APRSPH_T114_UI
    TAP_GUIDE,
    MORSE_GUIDE,
#endif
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
#ifdef APRSPH_T114_UI
  AdvertPath dashboard_recent[ADVERT_PATH_TABLE_SIZE];
  Alpha3Signal passive;
  char passiveName[32]={};
  enum Overlay { NONE, LINK, ADVERT_MENU } overlay=NONE;
  unsigned advertChoice=0;
  bool scanSent=false, advertEver=false;
  uint32_t lastAdvert=0;
#if UI_DISCOVER_SCREEN
  uint32_t linkReplyMs[DISCOVERED_NODES_TABLE_SIZE]={};
  float linkHistory[12]={}; uint8_t linkHistoryKey[8]={};
  unsigned linkHistoryN=0; uint32_t linkHistoryTag=0;
#endif
#endif
  bool _shutdown_init;
  int recent_next_idx;
  UIRecentAdvertPath recent[UI_RECENT_LIST_SIZE];
#if UI_DISCOVER_SCREEN
  DiscoveredNode discovered[DISCOVERED_NODES_TABLE_SIZE]; // not circular, latest discovered nodes are not kept
  uint32_t disc_node_req_tag = 0;
  uint32_t disc_nodes_count = 0;
  uint32_t discovery_req_time = 0;
#endif

  void renderBatteryIndicator(DisplayDriver& display, uint16_t batteryMilliVolts) {
    // Convert millivolts to percentage
#ifndef BATT_MIN_MILLIVOLTS
  #define BATT_MIN_MILLIVOLTS 3000
#endif
#ifndef BATT_MAX_MILLIVOLTS
  #define BATT_MAX_MILLIVOLTS 4200
#endif
    const int minMilliVolts = BATT_MIN_MILLIVOLTS;
    const int maxMilliVolts = BATT_MAX_MILLIVOLTS;
    int batteryPercentage = ((batteryMilliVolts - minMilliVolts) * 100) / (maxMilliVolts - minMilliVolts);
    if (batteryPercentage < 0) batteryPercentage = 0; // Clamp to 0%
    if (batteryPercentage > 100) batteryPercentage = 100; // Clamp to 100%

    // battery icon
    int iconWidth = 24;
    int iconHeight = 10;
    int iconX = display.width() - iconWidth - 5; // Position the icon near the top-right corner
    int iconY = 0;
    display.setColor(UIColor::title_txt);

    // battery outline
    display.drawRect(iconX, iconY, iconWidth, iconHeight);

    // battery "cap"
    display.fillRect(iconX + iconWidth, iconY + (iconHeight / 4), 3, iconHeight / 2);

    // fill the battery based on the percentage
    int fillWidth = (batteryPercentage * (iconWidth - 4)) / 100;
    display.fillRect(iconX + 2, iconY + 2, fillWidth, iconHeight - 4);

    // while charging, show a bolt (or a plug once full) just left of the battery,
    // keeping the fill bar itself clean and uninterrupted
    bool charging = board.isExternalPowered();
    if (charging) {
      // There's no charge-complete signal on most boards, so "full" is a high
      // voltage band rather than an exact 100% (a real pack rarely reads 4.2V).
      const int BATT_FULL_PCT = 95;
      const uint8_t* symbol = (batteryPercentage >= BATT_FULL_PCT) ? plug_icon : charging_icon;
      display.setColor(UIColor::title_txt);
      display.drawXbm(iconX - 9, iconY + 1, symbol, 8, 8);
    }

    // show muted icon if buzzer is muted (shifted further left when the charging
    // icon already occupies the slot immediately left of the battery)
#ifdef PIN_BUZZER
    if (_task->isBuzzerQuiet()) {
      display.setColor(UIColor::warning_txt);
      display.drawXbm(iconX - (charging ? 18 : 9), iconY + 1, muted_icon, 8, 8);
    }
#endif

#if UI_HAS_JOYSTICK
    // show lock icon left of the other icons when buttons are locked
    if (_task->isLocked()) {
      int x = iconX - (charging ? 18 : 9);
  #ifdef PIN_BUZZER
      if (_task->isBuzzerQuiet()) x -= 9;
  #endif
      display.setColor(UIColor::title_txt);
      display.drawXbm(x, iconY + 1, lock_icon, 8, 8);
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
#ifdef APRSPH_T114_UI
    if (packet->payload_len < 14 || !discovery_req_time || millis()-discovery_req_time>600000UL || packet->getPathHashCount()!=0) return;
    for (unsigned i=0;i<disc_nodes_count;++i)
      if (!memcmp(discovered[i].pubkey_prefix,&packet->payload[6],8)) return;
#endif
    if (disc_nodes_count < DISCOVERED_NODES_TABLE_SIZE && memcmp(&packet->payload[2], &disc_node_req_tag, 4) == 0) {
      auto d = &discovered[disc_nodes_count++];
      memcpy(d->pubkey_prefix, &packet->payload[6], 8);
      d->type = packet->payload[0] & 0xF;
      d->snr_out = ((int8_t)packet->payload[1]) / 4.0;
      d->snr_in = radio_driver.getLastSNR();
#ifdef APRSPH_T114_UI
      linkReplyMs[disc_nodes_count-1]=millis();
#endif
      ContactInfo* c = _task->getMesh()->lookupContactByPubKey(&packet->payload[6], 8);
      if (c != NULL) {
        StrHelper::strncpy(d->name, c->name, sizeof(d->name));
      } else {
        d->name[0] = 0;
      }
    }
  }
#endif

#ifdef APRSPH_T114_UI
  void resetDashboard(){_page=HomePage::FIRST;overlay=NONE;_shutdown_init=false;}
  void notePassive(const ContactInfo& ct,uint8_t path_len){
    if(ct.type!=ADV_TYPE_REPEATER || path_len==0xFF || (path_len&63u)!=0) return;
    passive.sample(radio_driver.getLastSNR(),0,false,millis());
    StrHelper::strncpy(passiveName,ct.name,sizeof(passiveName));
  }
  void openLink(){
#if UI_DISCOVER_SCREEN
    if(overlay==LINK)recordLink(bestLink());
#endif
    resetDashboard();overlay=LINK;
#if UI_DISCOVER_SCREEN
    scanSent=sendDiscoverRequest();
    if(!scanSent) _task->showAlert("Scan queue failed",1200);
#endif
  }
  void openAdvert(){resetDashboard();overlay=ADVERT_MENU;advertChoice=0;}
  bool hasOverlay()const{return overlay!=NONE;}
  bool usesDashboard()const{return _page==HomePage::FIRST || overlay!=NONE;}
#if UI_DISCOVER_SCREEN
  int bestLink()const{
    if(!discovery_req_time || millis()-discovery_req_time>=600000UL) return -1;
    int best=-1;float score=-1000;
    for(unsigned i=0;i<disc_nodes_count;++i){const auto& d=discovered[i];if(d.type!=ADV_TYPE_REPEATER)continue;
      float v=d.snr_in<d.snr_out?d.snr_in:d.snr_out;if(v>score){score=v;best=i;}}
    return best;
  }
  unsigned replies()const{unsigned n=0;for(unsigned i=0;i<disc_nodes_count;++i)if(discovered[i].type==ADV_TYPE_REPEATER)++n;return n;}
  void recordLink(int best){
    if(best<0)return;const auto& r=discovered[best];
    if(!linkHistoryN||memcmp(linkHistoryKey,r.pubkey_prefix,8)){linkHistoryN=0;memcpy(linkHistoryKey,r.pubkey_prefix,8);}
    if(!linkHistoryN||linkHistoryTag!=disc_node_req_tag){
      if(linkHistoryN==12){memmove(linkHistory,linkHistory+1,11*sizeof(float));--linkHistoryN;}
      ++linkHistoryN;linkHistoryTag=disc_node_req_tag;
    }
    linkHistory[linkHistoryN-1]=r.snr_in;
  }
  void drawLinkHistory(DisplayDriver& d,int x,int y,int w,int h){
    if(!linkHistoryN||w<12)return;int step=w/12;int zero=y+h*15/40; // scale +15 to -25 dB
    d.setColor(UIColor::secondary_txt);d.fillRect(x,zero,w,1);
    for(unsigned i=0;i<linkHistoryN;++i){float v=linkHistory[i];if(v<-25)v=-25;if(v>15)v=15;
      int end=y+(int)((15-v)*(h-1)/40.0f);int top=end<zero?end:zero;int height=(end<zero?zero-end:end-zero)+1;
      d.setColor(v<-10?UI_BAD:v<0?UIColor::warning_txt:UI_GOOD);d.fillRect(x+i*step,top,step>2?step-1:1,height);}
  }
#endif
  // Same directional semantics as FakeTec: uplink comes only from a
  // direct discovery response; a passive advert is downlink only.
  void drawSignal(DisplayDriver& d,int x,int y,bool uplink,bool known,float snr){
    d.setColor(known?(snr< -10?UI_BAD:snr<0?UIColor::warning_txt:UI_GOOD):UIColor::secondary_txt);
    d.fillRect(x+2,y-1,1,3);d.fillRect(x+1,y,3,1);
    d.fillRect(x,y+(uplink?1:-1),1,1);d.fillRect(x+4,y+(uplink?1:-1),1,1);
    unsigned bars=known?Alpha3Signal::bars(snr):0;
    for(unsigned n=0;n<4;++n){d.fillRect(x+7+6*n,y,n<bars?5:1,1);}
  }
  bool formatClock(char* t,size_t tn,char* date,size_t dn){
    uint32_t raw=_rtc->getCurrentTime();
    if(raw<1735689600UL){snprintf(t,tn,"--:--");snprintf(date,dn,"Sync time in app");return false;}
    DateTime dt((uint32_t)((int64_t)raw+(int64_t)aprsphTzQuarter(_node_prefs->tz_offset)*900));
    unsigned h=dt.hour();
    if(_node_prefs->aprsph_clock_12h)snprintf(t,tn,"%u:%02u%s",h%12?h%12:12,(unsigned)dt.minute(),h<12?"A":"P");
    else snprintf(t,tn,"%02u:%02u",h,(unsigned)dt.minute());
    snprintf(date,dn,"%02u/%02u/%04u",(unsigned)dt.day(),(unsigned)dt.month(),(unsigned)dt.year());return true;
  }
  int renderDashboard(DisplayDriver& d){
    char b[100]; d.setTextSize(1);
    const bool portrait=d.height()>64;
    uint16_t mv=_task->getBattMilliVolts(); char volts[16];
    if(mv)snprintf(volts,sizeof(volts),"%.2fV",mv/1000.0f);else strcpy(volts,"--.--V");
    const bool clock=_node_prefs->ui_show_clock && overlay==NONE;
    char tm[10],date[24];if(clock)formatClock(tm,sizeof(tm),date,sizeof(date));
    d.setColor(UIColor::title_bkg);d.fillRect(0,0,d.width(),portrait?28:11);
    d.setColor(UIColor::title_txt);
    int nameWidth=portrait?d.width()-2:d.width()-d.getTextWidth(volts)-5-(clock?d.getTextWidth(tm)+4:0);
    if(nameWidth>12)d.drawTextEllipsized(1,0,nameWidth,_node_prefs->node_name);
    d.setColor(!mv?UIColor::secondary_txt:mv<3500?UI_BAD:UI_GOOD);d.drawTextRightAlign(d.width()-1,portrait?14:0,volts);
    if(overlay==ADVERT_MENU){
      d.setColor(UI_ACCENT);d.drawTextCentered(d.width()/2,portrait?35:12,"Advertise");
      const char* labels[]={"Local / zero hop","Flood advert","Back"};
      for(unsigned i=0;i<3;++i){int y=portrait?53+i*18:23+i*10;d.setColor(i==advertChoice?UI_ACCENT:UIColor::primary_txt);if(i==advertChoice)d.drawRect(0,y,d.width(),portrait?16:10);d.drawTextCentered(d.width()/2,y,labels[i]);}
      d.setColor(UIColor::secondary_txt);d.drawTextCentered(d.width()/2,portrait?145:55,"Hold:OK  3:Back");return 500;
    }
    unsigned heard=0; const AdvertPath* latest=nullptr;
    the_mesh.getRecentlyHeard(dashboard_recent,ADVERT_PATH_TABLE_SIZE);
    const uint32_t now=_rtc->getCurrentTime();
    for(const auto& a:dashboard_recent){if(!a.name[0]||!a.recv_timestamp||a.path_len!=0||now<a.recv_timestamp||now-a.recv_timestamp>1800UL)continue;
      auto ct=the_mesh.lookupContactByPubKey(a.pubkey_prefix,sizeof(a.pubkey_prefix));if(!ct||ct->type!=ADV_TYPE_REPEATER)continue;
      ++heard;if(!latest||a.recv_timestamp>latest->recv_timestamp)latest=&a;}
    int best=-1;
#if UI_DISCOVER_SCREEN
    best=bestLink();
    if(overlay==LINK)recordLink(best);
#endif
    if(clock){
      if(portrait){d.setColor(UI_ACCENT);d.setTextSize(2);d.drawTextCentered(d.width()/2,30,tm);d.setTextSize(1);d.setColor(UIColor::secondary_txt);d.drawTextCentered(d.width()/2,49,date);}
      else {d.setColor(UIColor::title_txt);d.drawTextRightAlign(d.width()-d.getTextWidth(volts)-5,0,tm);}
    }
    const int top=portrait?(clock?64:32):13;
    d.setColor(UIColor::primary_txt);
    if(overlay==LINK){
#if UI_DISCOVER_SCREEN
      snprintf(b,sizeof(b),"Link check: %u RPT",replies());
#else
      snprintf(b,sizeof(b),"Discovery disabled");
#endif
    }else snprintf(b,sizeof(b),"MSG:%u H:%u OB:%u",(unsigned)_task->getMsgCount(),heard,(unsigned)the_mesh.outboxCount()+the_mesh.groupOutboxCount());
    d.drawTextEllipsized(1,top,d.width()-2,b);
    bool pair=false,rx=passive.fresh(millis()); float up=0,down=rx?passive.down:0;
#if UI_DISCOVER_SCREEN
    if(best>=0){const auto& r=discovered[best];pair=rx=true;up=r.snr_out;down=r.snr_in;d.setColor(UI_GOOD);snprintf(b,sizeof(b),"BEST: %s",r.name[0]?r.name:"Unnamed");}
    else
#endif
    {d.setColor(UIColor::secondary_txt);snprintf(b,sizeof(b),"SEEN: %s",rx&&passiveName[0]?passiveName:latest?latest->name:"none");}
    d.drawTextEllipsized(1,top+(portrait?14:11),d.width()-2,b);
    d.setColor(UIColor::primary_txt);
    const int sigY=top+(portrait?28:22);
    if(portrait){
      if(pair)snprintf(b,sizeof(b),"UP %+.1f",up);else snprintf(b,sizeof(b),"UP --");
      d.drawTextEllipsized(1,sigY,d.width()-37,b);drawSignal(d,d.width()-33,sigY+5,true,pair,up);
      d.setColor(UIColor::primary_txt);if(rx)snprintf(b,sizeof(b),"DN %+.1f",down);else snprintf(b,sizeof(b),"DN --");
      d.drawTextEllipsized(1,sigY+13,d.width()-37,b);drawSignal(d,d.width()-33,sigY+18,false,rx,down);
    }else{
      if(pair)snprintf(b,sizeof(b),"I:%+.1f O:%+.1f",down,up);else if(rx)snprintf(b,sizeof(b),"RX:%+.1f dB",down);else snprintf(b,sizeof(b),"Noise:%d dBm",radio_driver.getNoiseFloor());
      d.drawTextEllipsized(1,sigY,d.width()-36,b);drawSignal(d,d.width()-33,sigY+2,true,pair,up);drawSignal(d,d.width()-33,sigY+8,false,rx,down);
    }
    int statusY=portrait?sigY+27:46;
    if(overlay==LINK){d.setColor(UIColor::secondary_txt);
#if UI_DISCOVER_SCREEN
      if(best>=0){snprintf(b,sizeof(b),"RX age:%lus",(unsigned long)((millis()-linkReplyMs[best])/1000UL));d.drawTextEllipsized(1,statusY,portrait?d.width()-2:d.width()-42,b);
        if(portrait){d.drawTextEllipsized(1,statusY+12,d.width()-2,"RX SNR history");drawLinkHistory(d,2,statusY+24,d.width()-4,19);}
        else drawLinkHistory(d,d.width()-40,statusY,36,8);
      }else d.drawTextEllipsized(1,statusY,d.width()-2,scanSent?(millis()-discovery_req_time<5000U?"Waiting for RPT":"No RPT reply yet"):"Scan not queued");
#else
      d.drawTextEllipsized(1,statusY,d.width()-2,"Discovery disabled");
#endif
    }
    else{
      const uint8_t tx=the_mesh.getChannelRelayStatus();const char* labels[]={"","Q","WAIT","RELAY","NOECHO","FAIL","TX?"};
      bool txFresh=tx>0&&tx<7&&millis()-the_mesh.getChannelRelayStatusMs()<120000UL;
      if(!_task->hasConnection()&&_task->getDisplayBLEPin())snprintf(b,sizeof(b),"PIN:%06lu %s",(unsigned long)_task->getDisplayBLEPin(),txFresh?labels[tx]:"");
      else snprintf(b,sizeof(b),"BLE:%s %s",_task->hasConnection()?"ON":"OFF",txFresh?labels[tx]:(the_mesh.isAdHocRelayEnabled()?"Relay ON":"Relay OFF"));
      d.setColor(txFresh&&(tx==4||tx==5||tx==6)?UI_BAD:txFresh&&tx==3?UI_GOOD:UIColor::secondary_txt);d.drawTextEllipsized(1,statusY,d.width()-2,b);
    }
    d.setColor(UI_ACCENT);
    if(portrait){
      if(!clock && overlay!=LINK){
#if UI_DISCOVER_SCREEN
        if(discovery_req_time)snprintf(b,sizeof(b),"Found: %u%s",replies(),millis()-discovery_req_time>=600000UL?" old":"");else snprintf(b,sizeof(b),"Found: --");
        d.drawTextEllipsized(1,117,d.width()-2,b);
#endif
        d.drawTextCentered(d.width()/2,131,overlay==LINK?"Hold: Rescan":"Tap guide: next pages");
      }
      d.drawTextCentered(d.width()/2,145,overlay==LINK?"H:Scan 4:Home":"Hold: Quick");
    }else d.drawTextCentered(d.width()/2,55,overlay==LINK?"H:Scan 4:Home":"Hold:Quick");
    return 1000;
  }
#endif
  void poll() override {
    if (_shutdown_init && !_task->isButtonPressed()) {  // must wait for USR button to be released
      _task->shutdown();
    }
  }

  int render(DisplayDriver& display) override {
#ifdef APRSPH_T114_UI
    if(_page==HomePage::FIRST || overlay!=NONE) return renderDashboard(display);
#endif
    display.setColor(UIColor::title_bkg);
    display.fillRect(0, 0, display.width(), 12);
    char tmp[80];
    // node name
    display.setTextSize(1);
    display.setColor(UIColor::title_txt);
    char filtered_name[sizeof(_node_prefs->node_name)];
    display.translateUTF8ToBlocks(filtered_name, _node_prefs->node_name, sizeof(filtered_name));
    display.setCursor(0, 2);
    display.print(filtered_name);

    // battery voltage
#ifdef APRSPH_T114_UI
    if(display.height()>64){
      display.setColor(UIColor::title_bkg);display.fillRect(0,0,display.width(),15);
      display.setColor(UIColor::title_txt);display.drawTextEllipsized(1,0,display.width()-36,filtered_name);
    }
#endif
    renderBatteryIndicator(display, _task->getBattMilliVolts());

    // curr page indicator
    if (UIColor::title_bkg == UIColor::window_bkg) {
      display.setColor(UIColor::title_txt);
    } else {
      display.setColor(UIColor::title_bkg);
    }
    int y = 14;
    const int preferredStep=display.height()>64?7:10;
    const int fitStep=(display.width()-6)/(HomePage::Count-1);
    const int dotStep=fitStep<preferredStep?fitStep:preferredStep;
    int x = display.width()/2 - dotStep*(HomePage::Count-1)/2;
    for (uint8_t i = 0; i < HomePage::Count; i++, x += dotStep) {
      if (i == _page) {
        display.fillRect(x-1, y-1, 4, 4);
      } else {
        display.fillRect(x, y, 2, 2);
      }
    }

    if (_page == HomePage::FIRST) {
      static constexpr uint32_t MIN_VALID_RTC_EPOCH = 1735689600UL; // 2025-01-01 00:00:00 UTC
      uint32_t raw_now = _rtc->getCurrentTime();
      bool rtc_valid = (raw_now >= MIN_VALID_RTC_EPOCH);
      const bool compact_screen = (display.height() < 120);

      char time_str[8] = "--:--";
      char date_str[12] = "";
      if (_node_prefs->ui_show_clock) {
        if (rtc_valid) {
          uint32_t local_now = (uint32_t)((int64_t)raw_now + (int64_t)(_node_prefs->tz_offset * 3600.0f));
          DateTime dt (local_now);
          snprintf(time_str, sizeof(time_str), "%02d:%02d", dt.hour(), dt.minute());
          if (compact_screen) {
            snprintf(date_str, sizeof(date_str), "%02d/%02d/%02d", dt.day(), dt.month(), dt.year() % 100);
          } else {
            snprintf(date_str, sizeof(date_str), "%02d/%02d/%d", dt.day(), dt.month(), dt.year());
          }
        } else {
          strcpy(date_str, compact_screen ? "--/--/--" : "--/--/----");
        }
      }

      if (_node_prefs->ui_show_clock && compact_screen) {
        display.setColor(UIColor::primary_txt);
        display.setTextSize(1);
        snprintf(tmp, sizeof(tmp), "MSG:%d", _task->getMsgCount());
        display.drawTextLeftAlign(0, 19, tmp);
        display.setColor(UIColor::secondary_txt);
        display.drawTextRightAlign(display.width() - 1, 19, date_str);

        display.setColor(UIColor::primary_txt);
        #ifdef ENABLE_WIFI_INTERFACE
        display.setTextSize(1);
        display.drawTextCentered(display.width() / 2, 29, time_str);
        IPAddress ip = WiFi.localIP();
        snprintf(tmp, sizeof(tmp), "IP: %d.%d.%d.%d", ip[0], ip[1], ip[2], ip[3]);
        display.drawTextCentered(display.width() / 2, 40, tmp);
        #else
        display.setTextSize(2);
        display.drawTextCentered(display.width() / 2, 30, time_str);
        #endif

        if (_task->hasConnection()) {
          display.setColor(UIColor::warning_txt);
          display.setTextSize(1);
          display.drawTextCentered(display.width() / 2, 51, "< Connected >");
        } else if (_task->getDisplayBLEPin() != 0) { // BT pin
          display.setColor(UIColor::warning_txt);
          display.setTextSize(1);
          snprintf(tmp, sizeof(tmp), "Pin:%lu", (unsigned long)_task->getDisplayBLEPin());
          display.drawTextCentered(display.width() / 2, 51, tmp);
        }
      } else {
        display.setColor(UIColor::primary_txt);
        #ifdef ENABLE_WIFI_INTERFACE
        // smaller unread message ui for wifi variants
        display.setTextSize(1);
        sprintf(tmp, "Unread Msg: %d", _task->getMsgCount());
        display.drawTextCentered(display.width() / 2, 22, tmp);
        #else
        // larger unread message ui for non wifi variants
        display.setTextSize(2);
        sprintf(tmp, "MSG: %d", _task->getMsgCount());
        display.drawTextCentered(display.width() / 2, 22, tmp);
        #endif
        if (_node_prefs->ui_show_clock) {
          display.setTextSize(3);
          display.drawTextCentered(display.width() / 2, 60, time_str);
          display.setTextSize(1);
          display.drawTextCentered(display.width() / 2, 80, date_str);
        }
        #ifdef ENABLE_WIFI_INTERFACE
          IPAddress ip = WiFi.localIP();
          snprintf(tmp, sizeof(tmp), "IP: %d.%d.%d.%d", ip[0], ip[1], ip[2], ip[3]);
          display.setTextSize(1);
          display.drawTextCentered(display.width() / 2, 32, tmp);
        #endif
        if (_task->hasConnection()) {
          display.setColor(UIColor::warning_txt);
          display.setTextSize(1);
          if (_node_prefs->ui_show_clock)
            display.drawTextCentered(display.width() / 2, 110, "< Connected >");
          else
            display.drawTextCentered(display.width() / 2, 43, "< Connected >");
        } else if (_task->getDisplayBLEPin() != 0) { // BT pin
          display.setColor(UIColor::warning_txt);
          sprintf(tmp, "Pin:%lu", (unsigned long)_task->getDisplayBLEPin());
          if (_node_prefs->ui_show_clock) {
            display.setTextSize(1);
            display.drawTextCentered(display.width() / 2, 110, tmp);
          } else {
            display.setTextSize(2);
            display.drawTextCentered(display.width() / 2, 43, tmp);
          }
        }
      }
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

#ifdef APRSPH_T114_UI
        if(display.height()>64){
          display.drawTextEllipsized(1,y,display.width()-2,a->name);
          display.setColor(UIColor::secondary_txt);display.drawTextRightAlign(display.width()-1,y+12,tmp);display.setColor(UIColor::primary_txt);
          y+=28;if(y>126)break;continue;
        }
#endif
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
#ifdef APRSPH_T114_UI
      if(display.height()>64){
        display.setColor(UI_ACCENT);display.drawTextCentered(display.width()/2,22,"Radio settings");
        display.setColor(UIColor::primary_txt);
        snprintf(tmp,sizeof(tmp),"Freq %.3f MHz",_node_prefs->freq);display.drawTextEllipsized(1,39,display.width()-2,tmp);
        snprintf(tmp,sizeof(tmp),"SF %u / CR %u",_node_prefs->sf,_node_prefs->cr);display.drawTextEllipsized(1,55,display.width()-2,tmp);
        snprintf(tmp,sizeof(tmp),"BW %.2f kHz",_node_prefs->bw);display.drawTextEllipsized(1,71,display.width()-2,tmp);
        snprintf(tmp,sizeof(tmp),"TX %d dBm",_node_prefs->tx_power_dbm);display.drawTextEllipsized(1,87,display.width()-2,tmp);
        snprintf(tmp,sizeof(tmp),"Noise %d dBm",radio_driver.getNoiseFloor());display.drawTextEllipsized(1,103,display.width()-2,tmp);
        display.drawTextCentered(display.width()/2,145,"Hold: Quick");return 5000;
      }
#endif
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
      display.drawXbm((display.width() - 32) / 2, display.height()>64?48:18,
          _task->isBluetoothEnabled() ? bluetooth_on : bluetooth_off,
          32, 32);
      display.setColor(UIColor::secondary_txt);
      display.setTextSize(1);
      display.drawTextCentered(display.width() / 2, display.height() - 11, "toggle: " PRESS_LABEL);
#endif
    } else if (_page == HomePage::ADVERT) {
      display.setColor(UIColor::corp_blue);
      display.drawXbm((display.width() - 32) / 2, display.height()>64?48:18, advert_icon, 32, 32);
      display.setColor(UIColor::secondary_txt);
      display.drawTextCentered(display.width() / 2, display.height() - 11, "advert: " PRESS_LABEL);
#if ENV_INCLUDE_GPS == 1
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
        if(display.height()>64){
          y+=12;snprintf(buf,sizeof(buf),"Lat %.4f",nmea->getLatitude()/1000000.);display.drawTextEllipsized(0,y,display.width(),buf);
          y+=12;snprintf(buf,sizeof(buf),"Lon %.4f",nmea->getLongitude()/1000000.);display.drawTextEllipsized(0,y,display.width(),buf);
        }
        else display.drawTextRightAlign(display.width()-1, y, buf);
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
#ifdef APRSPH_T114_UI
        if(display.height()>64){
          display.setColor(UIColor::secondary_txt);display.drawTextEllipsized(0,y,display.width(),name);
          display.setColor(UIColor::primary_txt);display.drawTextEllipsized(0,y+12,display.width(),buf);y+=28;if(y>128)break;continue;
        }
#endif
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
        char snr_s[32];
        if (strlen(name) <= 8) { // display snr_o
          sprintf(snr_s, "%02.1f>%02.1f", a->snr_out, a->snr_in);
        } else {
          sprintf(snr_s, "%02.1f", a->snr_in);
        }
#ifdef APRSPH_T114_UI
        if(display.height()>64){
          int py=20+i*29;if(py>130)break;
          display.drawTextEllipsized(1,py,display.width()-2,name);
          snprintf(snr_s,sizeof(snr_s),"I:%+.1f O:%+.1f",a->snr_in,a->snr_out);
          display.setColor(UIColor::secondary_txt);display.drawTextEllipsized(1,py+12,display.width()-2,snr_s);display.setColor(UIColor::primary_txt);continue;
        }
#endif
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
        y = display.height()>64?145:10 + 11 * DISCOVERED_NODES_TABLE_SIZE;
        display.drawTextCentered(display.width() / 2, y, "discover: " PRESS_LABEL);
      }
#endif
#ifdef APRSPH_T114_UI
    } else if (_page == HomePage::TAP_GUIDE) {
      display.setColor(UIColor::primary_txt);
      display.drawTextLeftAlign(0,20,"1 Next  2 Prev");
      display.drawTextLeftAlign(0,31,"3 Back  4 Home");
      const auto p=the_mesh.getNodePrefs();const char* names[]={"Link","Adv","View","Fav","Inbox","Quick","Off"};char taps[48];
      snprintf(taps,sizeof(taps),"5 %s  H:Select",names[p->aprsph_tap4<7?p->aprsph_tap4:6]);display.drawTextEllipsized(0,42,display.width(),taps);
      snprintf(taps,sizeof(taps),"6 %s  H:OK",names[p->aprsph_tap6<7?p->aprsph_tap6:6]);display.drawTextEllipsized(0,53,display.width(),taps);
      if(display.height()>64)display.drawTextEllipsized(0,72,display.width(),"Next: Morse guide");
    } else if (_page == HomePage::MORSE_GUIDE) {
      display.setColor(UIColor::primary_txt);
      display.drawTextEllipsized(0,20,display.width(),"Morse: Write menu");
      display.drawTextEllipsized(0,31,display.width(),"Tap .  Hold -");
      display.drawTextEllipsized(0,42,display.width(),"Pause: letter");
      display.drawTextEllipsized(0,53,display.width(),"1.5s hold: Tools");
      if(display.height()>64){display.drawTextEllipsized(0,70,display.width(),"..-- Space");display.drawTextEllipsized(0,83,display.width(),"6+ dots: Delete");display.drawTextEllipsized(0,96,display.width(),"...-.- Tools");display.drawTextEllipsized(0,109,display.width(),"2.5s: hold delete");}
#endif
#ifndef UI_NO_HIBERNATE
    } else if (_page == HomePage::SHUTDOWN) {
      display.setColor(UIColor::corp_blue);
      display.setTextSize(1);
      if (_shutdown_init) {
        display.setColor(UIColor::warning_txt);
        display.drawTextCentered(display.width() / 2, 34, "hibernating...");
      } else {
        display.setColor(UIColor::secondary_txt);
        display.drawXbm((display.width() - 32) / 2, display.height()>64?48:18, power_icon, 32, 32);
        display.drawTextCentered(display.width() / 2, display.height() - 11, "hibernate:" PRESS_LABEL);
      }
#endif
    }
    return 5000;   // next render after 5000 ms
  }

  bool handleInput(char c) override {
#ifdef APRSPH_T114_UI
    if (overlay==ADVERT_MENU) {
      if(c==KEY_SELECT||c==KEY_CANCEL){resetDashboard();return true;}
      if(c==KEY_NEXT||c==KEY_RIGHT){advertChoice=(advertChoice+1)%3;return true;}
      if(c==KEY_PREV||c==KEY_LEFT){advertChoice=(advertChoice+2)%3;return true;}
      if(c==KEY_ENTER){if(advertChoice==2){resetDashboard();return true;}
        uint32_t now=millis();if(advertEver&&now-lastAdvert<30000UL){_task->showAlert("Advert cooldown",1200);return true;}
        bool ok=the_mesh.advert(advertChoice==1);if(ok){advertEver=true;lastAdvert=now;resetDashboard();}
        _task->showAlert(ok?"Advert queued":"Advert failed",1200);return true;}
      return true;
    }
    if(overlay==LINK){if(c==KEY_ENTER)openLink();else resetDashboard();return true;}
    if(c==KEY_SELECT||c==KEY_CANCEL){resetDashboard();return true;}
    if (c == KEY_ENTER && (_page == HomePage::FIRST || _page == HomePage::RECENT || _page==HomePage::RADIO)) {
      _task->openAprsphQuick(); return true;
    }
    if(c==KEY_ENTER&&_page==HomePage::ADVERT){openAdvert();return true;}
#endif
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
      _task->notify(UIEventType::ack);

      mesh::Packet* pkt;
      if (_node_prefs->advert_loc_policy == ADVERT_LOC_NONE) {
        pkt = _task->getMesh()->createSelfAdvert(_node_prefs->node_name);
      } else {
        pkt = _task->getMesh()->createSelfAdvert(_node_prefs->node_name, sensors.node_lat, sensors.node_lon);
      }
      if (pkt) {
        _task->getMesh()->sendZeroHop(pkt);
        _task->showAlert("Advert sent!", 1000);
      } else {
        _task->showAlert("Advert failed..", 1000);
      }
      return true;
    }
#if ENV_INCLUDE_GPS == 1
    if (c == KEY_ENTER && _page == HomePage::GPS) {
      if (_node_prefs->ui_gps_action == 1) _task->triggerGPS(); else _task->toggleGPS();
      return true;
    }
#endif
#if UI_SENSORS_PAGE == 1
    if (c == KEY_ENTER && _page == HomePage::SENSORS) {
      _task->toggleGPS();
      next_sensors_refresh=0;
      return true;
    }
#endif
#if UI_DISCOVER_SCREEN
    if (c == KEY_ENTER && _page == HomePage::DISCOVERY) {
      if (!sendDiscoverRequest()) _task->showAlert("Scan queue failed",1200);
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

#ifdef APRSPH_T114_UI
// Alpha 2: short scrollable menus on the logical 128x64 TFT canvas.
static void aprsphListRow(DisplayDriver& d, int y, const char* label, bool active) {
  d.setColor(active?UI_ACCENT:UIColor::primary_txt);
  if (active) d.drawRect(0,y,d.width(),d.height()>64?15:11);
  d.drawTextEllipsized(3,y+1,d.width()-6,label);
  d.setColor(UIColor::primary_txt);
}
static void aprsphListFooter(DisplayDriver& d) {
  d.setColor(UIColor::secondary_txt);d.drawTextCentered(d.width()/2,d.height()-10,d.height()>64?"1/2 Move H:OK":"1:Next 2:Prev Hold:OK");
}
class QuickMessagesScreen : public UIScreen {
  enum Mode { INBOX, TARGET_KIND, CHANNELS, PRESETS, EDIT_GROUP, EDIT_CHAR, REVIEW, CONFIRM, EXIT_DRAFT, SUGGEST, EDIT_SLOT, MORSE, MORSE_CTRL, MORSE_SETTINGS, MORSE_EDIT, HOME_DRAFT, MORSE_HELP, FAVORITE_MENU, SAVE_TEXT };
  enum { HISTORY = 12, PRESET_COUNT = 18 };
  struct Entry {
    char from[32];
    char text[96];
    uint8_t pubkey[PUB_KEY_SIZE];
    uint8_t channel_secret[PUB_KEY_SIZE];
    int8_t channel_idx;
    uint8_t is_channel;
  };

  UITask* task;
  Entry items[HISTORY] = {};
  struct InboxJournal {uint32_t magic,generation;uint8_t count,head;Entry entries[HISTORY];uint32_t crc;};
  uint32_t inbox_generation=0;
  bool inbox_storage_error=false, inbox_dirty=false;
  uint32_t inbox_due=0;
  static uint32_t inboxCRC(const InboxJournal& j){const uint8_t* p=(const uint8_t*)&j;uint32_t c=0xffffffffu;for(size_t i=0;i<offsetof(InboxJournal,crc);++i){c^=p[i];for(int b=0;b<8;++b)c=(c>>1)^((c&1)?0xedb88320u:0);}return ~c;}
  bool validInbox(unsigned slot,InboxJournal& j){if(!the_mesh.readUIHistory(slot,&j,sizeof(j))||j.magic!=0x39484249u||!j.generation||j.count>HISTORY||j.head>=HISTORY||j.crc!=inboxCRC(j))return false;
    for(unsigned i=0;i<j.count;++i){const auto& e=j.entries[(j.head+HISTORY-i)%HISTORY];if(e.is_channel>1||!memchr(e.from,0,sizeof(e.from))||!memchr(e.text,0,sizeof(e.text)))return false;}return true;}
  void loadInbox(){} // Alpha 8.1: no snapshot reads
  void saveInbox(){inbox_dirty=false;} // no snapshot writes
  void markInboxDirty(){}

  uint8_t count = 0;
  uint8_t head = HISTORY - 1;
  uint8_t age = 0;                // 0 = newest message
  uint8_t preset = 0;
  int channel_idx = -1;
  uint8_t selected_channel_secret[PUB_KEY_SIZE] = {0};
  bool reply_mode = false;
  Mode mode = INBOX;
  bool append_marker = false;
  uint8_t confirm_choice = 0;  // 0=SEND, 1=tag toggle, 2=CANCEL
  // Up to 4 recently sent on-device DMs can await ACK independently.
  // These are ACK tokens, not message contents or keys, and remain in RAM.
  uint32_t pending_dm_ack[4] = {0, 0, 0, 0};
  uint32_t pending_dm_at_ms[4] = {0, 0, 0, 0};
  uint8_t next_ack_slot = 0;
  // FAKETEC_UI_V052_ROOMS_NAV: remember whether an ACK is for a room post.
  uint8_t pending_ack_is_room[4] = {0, 0, 0, 0};
  int target_pos = 0;              // destination list, plus Back
  bool sending_to_room = false; // selected known contact (room or chat)
  uint8_t target_kind = 0; // channel, contact, room, back
  uint8_t selected_contact_type = ADV_TYPE_ROOM;
  bool target_ready=false;
  bool adding_favorite=false;
  int favorite_slot=-1; unsigned favorite_action=0; bool favorite_menu_ready=false;
  uint8_t shown_target_key[PUB_KEY_SIZE]={};
  int shown_target_idx=-1;
  Entry reply_target{};
  bool custom = false;
  int edit_slot=-1;
  unsigned suggest_pos=0;
  unsigned slot_pos=0;
  NodePrefs& prefs() const {return *the_mesh.getNodePrefs();}
  void saveMorsePrefs(){
    auto& p=prefs();
    const uint8_t old[]={p.ap_m_speed,p.ap_m_farn,p.ap_m_case,p.ap_m_space,p.ap_m_gap,p.ap_m_live,p.ap_m_rhythm};
    aprsphStoreMorsePrefs(p);
    if(!the_mesh.savePrefsChecked()){
      p.ap_m_speed=old[0];p.ap_m_farn=old[1];p.ap_m_case=old[2];p.ap_m_space=old[3];p.ap_m_gap=old[4];p.ap_m_live=old[5];p.ap_m_rhythm=old[6];
      aprsphLoadMorsePrefs(p);task->showAlert("Settings save failed",1800);
    }
  }
  bool favoriteAt(int slot, uint8_t& kind, int& idx, ChannelDetails& ch, ContactInfo& ct) const {
    if(slot<0||slot>=4)return false;
    kind=prefs().aprsph_fav_kind[slot]; const uint8_t* key=prefs().aprsph_fav_key[slot];
    if(kind==3){for(int i=0;i<MAX_GROUP_CHANNELS;++i)if(the_mesh.getChannel(i,ch)&&ch.name[0]&&!memcmp(key,ch.channel.secret,PUB_KEY_SIZE)){idx=i;return true;}return false;}
    if(kind!=1&&kind!=2)return false;
    auto c=the_mesh.lookupContactByPubKey(key,PUB_KEY_SIZE);if(!c||c->type!=(kind==1?ADV_TYPE_CHAT:ADV_TYPE_ROOM))return false;ct=*c;return true;
  }
  bool currentFavorite(uint8_t& kind,uint8_t* key) const {
    if(reply_mode){
      if(reply_target.is_channel){ChannelDetails ch;if(reply_target.channel_idx<0||!the_mesh.getChannel(reply_target.channel_idx,ch)||!ch.name[0]||memcmp(reply_target.channel_secret,ch.channel.secret,PUB_KEY_SIZE))return false;kind=3;memcpy(key,ch.channel.secret,PUB_KEY_SIZE);return true;}
      auto c=the_mesh.lookupContactByPubKey(reply_target.pubkey,PUB_KEY_SIZE);if(!c|| (c->type!=ADV_TYPE_CHAT&&c->type!=ADV_TYPE_ROOM))return false;kind=c->type==ADV_TYPE_ROOM?2:1;memcpy(key,c->id.pub_key,PUB_KEY_SIZE);return true;
    }
    if(sending_to_room){auto c=the_mesh.lookupContactByPubKey(selected_room_pubkey,PUB_KEY_SIZE);if(!c||c->type!=selected_contact_type)return false;kind=c->type==ADV_TYPE_ROOM?2:1;memcpy(key,c->id.pub_key,PUB_KEY_SIZE);return true;}
    ChannelDetails ch;if(channel_idx<0||!the_mesh.getChannel(channel_idx,ch)||memcmp(selected_channel_secret,ch.channel.secret,PUB_KEY_SIZE))return false;kind=3;memcpy(key,ch.channel.secret,PUB_KEY_SIZE);return true;
  }
  int favoriteIndex() const {uint8_t k,key[PUB_KEY_SIZE];if(!currentFavorite(k,key))return -1;for(int i=0;i<4;++i)if(prefs().aprsph_fav_kind[i]==k&&!memcmp(prefs().aprsph_fav_key[i],key,PUB_KEY_SIZE))return i;return -1;}
  bool writeFavorite(int i,uint8_t k,const uint8_t* key){
    if(i<0||i>=4)return false;
    uint8_t oldKind=prefs().aprsph_fav_kind[i],oldKey[PUB_KEY_SIZE];memcpy(oldKey,prefs().aprsph_fav_key[i],PUB_KEY_SIZE);
    prefs().aprsph_fav_kind[i]=k;if(k)memcpy(prefs().aprsph_fav_key[i],key,PUB_KEY_SIZE);else memset(prefs().aprsph_fav_key[i],0,PUB_KEY_SIZE);
    if(!the_mesh.savePrefsChecked()){prefs().aprsph_fav_kind[i]=oldKind;memcpy(prefs().aprsph_fav_key[i],oldKey,PUB_KEY_SIZE);task->showAlert("Favorite save failed",1800);return false;}
    task->showAlert(k?(oldKind?"Favorite changed":"Favorite added"):"Favorite removed",1200);return true;
  }
  bool toggleFavorite(bool addOnly=false){
    uint8_t k,key[PUB_KEY_SIZE];if(!currentFavorite(k,key)){task->showAlert("Select destination",1500);return false;}
    int i=favoriteIndex();if(i>=0){if(addOnly){task->showAlert("Already a favorite",1200);return true;}return writeFavorite(i,0,nullptr);}
    for(i=0;i<4&&prefs().aprsph_fav_kind[i];++i){}if(i==4){task->showAlert("Favorites full",1500);return false;}return writeFavorite(i,k,key);
  }
  const char* suggestion(unsigned ordinal) const {
    static const char* const words[]={"ako","ako na","and","arrived","assistance","bahay","battery","confirm","copy","dito","good morning","good evening","hello","help","home","ingat","kita","later","mobile","nandito","nandito na ako","need","need assistance","okay","on my way","otw","otw na","papunta","pauwi","pauwi na ako","please","please confirm","received","repeater","roger","safe","salamat","salamat po","stand by","thank you","wait","where are you","yes"};
    unsigned begin=draft_len;while(begin&&draft[begin-1]!=' ')--begin;unsigned n=draft_len-begin;if(!n)return nullptr;
    for(auto w:words){if(strlen(w)<=n||begin+strlen(w)+1>DRAFT_MAX)continue;unsigned j=0;for(;j<n;++j){char c=draft[begin+j];if(c>='A'&&c<='Z')c+=32;if(c!=w[j])break;}if(j==n&&ordinal--==0)return w;}return nullptr;
  }
  unsigned suggestionCount() const {unsigned n=0;while(suggestion(n))++n;return n;}
  void applySuggestion(){const char* w=suggestion(suggest_pos);if(!w)return;unsigned begin=draft_len;while(begin&&draft[begin-1]!=' ')--begin;unsigned n=draft_len-begin;for(const char* c=w+n;*c;++c)appendChar(*c);appendChar(' ');}

  enum { DRAFT_MAX = 60, MORSE_ROW = PRESET_COUNT+1, FAV_ROW = PRESET_COUNT+2, EDIT_ROW = PRESET_COUNT+3, BACK_ROW = PRESET_COUNT+4 };
  char draft[DRAFT_MAX+1] = {};
  uint8_t draft_len=0, key_group=0, key_char=0, review_page=0;
  bool upper_next = true;
  uint8_t exit_choice=0;
  bool exit_ready=false;
  Mode exit_return=EDIT_GROUP;
  Mode home_return=EDIT_GROUP;
  Mode review_return=EDIT_GROUP;
  AprsphMorseKey morse;
  AprsphMorseWordSpace morseSpace;
  unsigned morse_choice=0,home_choice=0,morse_help_page=0,morse_help_pages=6;
  bool morse_ready=false,home_ready=false;
  bool inMorseMenu()const{return mode==MORSE_CTRL||mode==MORSE_SETTINGS||mode==MORSE_EDIT;}
  unsigned morseMenuCount()const{return mode==MORSE_SETTINGS?MORSE_SETTINGS_COUNT:mode==MORSE_EDIT?MORSE_EDIT_COUNT:MORSE_CTRL_COUNT;}
  unsigned morseMenuAction(unsigned pos)const{return mode==MORSE_SETTINGS?morseSettingsAction(pos):mode==MORSE_EDIT?morseEditAction(pos):morseControlAction(pos);}
  void morseRoot(unsigned pos){mode=MORSE_CTRL;morse_choice=pos;morse_ready=false;}
  void enterMorse(){morse.reset();morseSpace.clear();mode=MORSE;}
  void acceptMorse(int ev){
    if(ev==AprsphMorseKey::WORD_GAP){morseSpace.mark(draft,draft_len,DRAFT_MAX);return;}
    if(ev==AprsphMorseKey::INVALID){task->showAlert("Unknown Morse",1000);return;}
    if(ev==AprsphMorseKey::ERASE){morseSpace.clear();deleteChar();return;}
    if(ev<=0||ev>=128)return;
    if(ev==' '){morseSpace.clear();if(draft_len&&draft[draft_len-1]!=' ')appendChar(' ');return;}
    if(morseSpace.take((char)ev,draft_len,DRAFT_MAX))appendChar(' ');
    unsigned before=draft_len;appendChar((char)ev);
    if(draft_len>before&&ev>='a'&&ev<='z'&&aprsphMorseCase)draft[before]=(char)(aprsphMorseCase==1?ev-'a'+'A':ev);
  }
  bool saveTextPreset(int slot){
    if(slot<0||slot>=3)return false;
    char old[DRAFT_MAX+1];memcpy(old,prefs().aprsph_presets[slot],sizeof(old));
    if(hasDraft())strncpy(prefs().aprsph_presets[slot],draft,DRAFT_MAX+1);else memset(prefs().aprsph_presets[slot],0,DRAFT_MAX+1);
    if(!the_mesh.savePrefsChecked()){memcpy(prefs().aprsph_presets[slot],old,sizeof(old));task->showAlert("Preset save failed",1800);return false;}
    task->showAlert("Preset saved",1200);return true;
  }
  void finishEditor(){
    if(edit_slot>=0){if(saveTextPreset(edit_slot)){edit_slot=-1;resetDraft();mode=PRESETS;}}
    else if(hasDraft()){review_return=inMorseMenu()?MORSE_CTRL:EDIT_GROUP;review_page=0;review_more=false;review_ready=false;mode=REVIEW;}
    else leaveEditor();
  }
  bool hasDraft() const { return draft_len && strspn(draft," ")<draft_len; }
  void leaveEditor() {
    if(!hasDraft()){resetDraft(); edit_slot=-1;mode=PRESETS; return;}
    exit_return=mode; exit_choice=0; exit_ready=false; mode=EXIT_DRAFT;
  }
  static const char* groupChars(unsigned n) {
    static const char* const groups[] = {"abc","def","ghi","jkl","mno","pqrs","tuv","wxyz","0123456789.,?!'-/:"};
    return groups[n<9?n:0];
  }
  static unsigned presetValue(unsigned row){return row==1?MORSE_ROW:row==2?FAV_ROW:row>=3&&row<=FAV_ROW?row-2:row;}
  const char* messageText() const { unsigned value=presetValue(preset);return custom ? draft : presetText(value ? value-1 : 0); }
  void resetDraft() { review_return=EDIT_GROUP; morse.reset(); morseSpace.clear(); draft[0]=0; draft_len=0; key_group=0; key_char=0; upper_next=true; custom=false; }
  void appendChar(char ch) {
    if(draft_len>=DRAFT_MAX) { task->showAlert("Message full",1000); return; }
    if (ch>='a' && ch<='z' && upper_next) ch-=('a'-'A');
    draft[draft_len++]=ch; draft[draft_len]=0;
    if (ch=='.'||ch=='!'||ch=='?') upper_next=true;
    else if(ch!=' ') upper_next=false;
  }
  void deleteChar() {
    if(draft_len) draft[--draft_len]=0;
    upper_next=draft_len==0;
    for(int i=draft_len-1;i>=0;--i) { if(draft[i]==' ') continue; upper_next=draft[i]=='.'||draft[i]=='!'||draft[i]=='?'; break; }
  }
  const char* presetLabel(unsigned i) const {
    if(i==0) return hasDraft()?"Resume draft":"Write message";
    if(i==MORSE_ROW)return "Write in Morse";
    if(i==BACK_ROW) return "Back";
    if(i==FAV_ROW)return favoriteIndex()>=0?"Remove favorite":"Add favorite";
    if(i==EDIT_ROW)return "Edit custom presets";
    if(i>=16&&i<=18&&!presetText(i-1)[0])return "(Empty custom preset)";
    return presetText(i-1);
  }
  void back() {
    switch(mode) {
      case INBOX: task->openAprsphQuick(); break;
      case TARGET_KIND: if(adding_favorite){openFavorites();}else task->openAprsphQuick(); break;
      case CHANNELS: if(target_kind==3){task->openAprsphQuick();}else mode=TARGET_KIND; break;
      case FAVORITE_MENU: target_kind=3;target_pos=favorite_slot;target_ready=false;mode=CHANNELS;break;
      case PRESETS: edit_slot=-1;resetDraft();target_ready=false;mode=reply_mode?INBOX:CHANNELS;break;
      case EDIT_GROUP: leaveEditor();break;
      case SUGGEST: mode=EDIT_GROUP;break;
      case MORSE: case MORSE_CTRL: enterMorse();break;
      case MORSE_SETTINGS: morseRoot(2);break;
      case MORSE_EDIT: morseRoot(3);break;
      case MORSE_HELP:morseRoot(4);break;
      case HOME_DRAFT:mode=home_return;home_ready=false;break;
      case EDIT_SLOT: mode=PRESETS;break;
      case SAVE_TEXT: mode=MORSE_EDIT;morse_choice=2;morse_ready=false;break;
      case EDIT_CHAR: if(!hasDraft()) leaveEditor();else mode=EDIT_GROUP;break;
      case EXIT_DRAFT: mode=exit_return;exit_ready=false;break;
      case REVIEW: case CONFIRM: if(!custom)mode=PRESETS;else if(review_return==MORSE_CTRL)morseRoot(1);else mode=EDIT_GROUP;break;
    }
  }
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
  const char* presetText(uint8_t i) const {
    if(i>=15 && i<18)return prefs().aprsph_presets[i-15];
    static const char* const presets[15] = {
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
    return presets[i % 15];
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
          contact.type == (target_kind==1?ADV_TYPE_CHAT:ADV_TYPE_ROOM) && contact.name[0]) ++count;
    }
    return count;
  }

  bool roomAt(int ordinal, ContactInfo& out) const {
    ContactInfo contact;
    for (int i = 0; i < the_mesh.getTotalContactSlots(); ++i) {
      if (the_mesh.getContactByIdx(i, contact) &&
          contact.type == (target_kind==1?ADV_TYPE_CHAT:ADV_TYPE_ROOM) && contact.name[0]) {
        if (ordinal-- == 0) {
          out = contact;
          return true;
        }
      }
    }
    return false;
  }

  int targetCount() const { return target_kind==3?4:target_kind==0 ? channelCount() : roomCount(); }
  int targetKindRows() const {return adding_favorite?4:5;}

  bool replyAvailable() {
    Entry* e = &reply_target;
    if (e->is_channel) {
      ChannelDetails current;
      return e->channel_idx >= 0 &&
             the_mesh.getChannel(e->channel_idx, current) && current.name[0] &&
             memcmp(e->channel_secret, current.channel.secret, PUB_KEY_SIZE) == 0;
    }
    auto c=the_mesh.lookupContactByPubKey(e->pubkey,PUB_KEY_SIZE);
    return c && (c->type==ADV_TYPE_CHAT || c->type==ADV_TYPE_ROOM);
  }

  void sendSelected() {
    // FAKETEC_UI_V03_SEND_MARKER: optional preset label is applied only at TX.
    const char* message = messageText();
    if (!message[0]) return;
    // Do not silently truncate custom or preset text on channel sends.
    char tagged_message[128];
    if (append_marker && !custom) {
      int written = snprintf(tagged_message, sizeof(tagged_message),
                             "%s%s", message, presetMarker());
      if (written < 0 || written >= (int)sizeof(tagged_message)) {
        task->showAlert("Preset too long", 1800);
        return;
      }
      message = tagged_message;
    }
    const bool is_group = reply_mode ? reply_target.is_channel : !sending_to_room;
    if ((is_group && strlen(the_mesh.getNodeName())+2+strlen(message)>MAX_TEXT_LEN) || strlen(message)>MAX_TEXT_LEN-2) {
      task->showAlert("Message too long",1500); return;
    }
    uint32_t timestamp = the_mesh.getRTCClock()->getCurrentTimeUnique();
    bool queued = false;
    uint32_t direct_expected_ack = 0;
    bool direct_is_room = false;
    bool watching_channel = false;
    if (reply_mode) {
      Entry* e = &reply_target;
      if (replyAvailable()) {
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
      if (room && room->type == selected_contact_type &&
          memcmp(room->id.pub_key, selected_room_pubkey, PUB_KEY_SIZE) == 0) {
        uint32_t expected_ack = 0, timeout = 0;
        queued = the_mesh.sendMessage(*room, timestamp, 0, message,
                                       expected_ack, timeout) != MSG_SEND_FAILED;
        if (queued) {
          direct_expected_ack = expected_ack;
          direct_is_room = (room->type == ADV_TYPE_ROOM);
        }
      }
    } else if (channel_idx >= 0) {
      ChannelDetails ch;
      if (the_mesh.getChannel(channel_idx, ch) && ch.name[0] &&
          memcmp(selected_channel_secret, ch.channel.secret, PUB_KEY_SIZE) == 0) {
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
    if (queued) { resetDraft(); task->openAprsphQuick(); mode=INBOX; }
    else { confirm_choice=2; } // keep draft on failure; no automatic retry here
  }

public:
  explicit QuickMessagesScreen(UITask* owner) : task(owner) {
    append_marker = kAppendPresetMarker;  // JSON controls startup default
    loadInbox();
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
    if(mode==INBOX && count && age<=count) ++age;
    head = (head + 1) % HISTORY;
    if (count < HISTORY) ++count;
    if(age>count) age=count;
    Entry& e = items[head];
    memset(&e,0,sizeof(e));
    StrHelper::strncpy(e.from, from.name, sizeof(e.from));
    StrHelper::strncpy(e.text, text, sizeof(e.text));
    memcpy(e.pubkey, from.id.pub_key, PUB_KEY_SIZE);
    memset(e.channel_secret, 0, sizeof(e.channel_secret));
    e.channel_idx = -1;
    e.is_channel = false;
    markInboxDirty();
  }

  void addChannel(const ChannelDetails& from, const char* text) {
    if(mode==INBOX && count && age<=count) ++age;
    head = (head + 1) % HISTORY;
    if (count < HISTORY) ++count;
    if(age>count) age=count;
    Entry& e = items[head];
    memset(&e,0,sizeof(e));
    StrHelper::strncpy(e.from, from.name, sizeof(e.from));
    StrHelper::strncpy(e.text, text, sizeof(e.text));
    memcpy(e.channel_secret, from.channel.secret, sizeof(e.channel_secret));
    memset(e.pubkey, 0, sizeof(e.pubkey));
    e.channel_idx = the_mesh.findChannelIdx(from.channel);
    e.is_channel = true;
    markInboxDirty();
  }

  void pollInboxStorage(){if(inbox_dirty&&(int32_t)(millis()-inbox_due)>=0)saveInbox();}
  void openInbox() {
    edit_slot=-1;resetDraft();
    mode = INBOX;
    age = 0;
    reply_mode = true;
    confirm_choice = 0;
  }

  void openQuickMsgs() {
    // Display the channel picker before allowing selection of any text.
    resetDraft(); edit_slot=-1;
    mode = TARGET_KIND;
    adding_favorite=false;favorite_slot=-1;favorite_menu_ready=false;
    target_kind = 0;
    reply_mode = false;
    channel_idx = -1;
    target_pos = 0;
    sending_to_room = false;
    memset(selected_room_pubkey, 0, sizeof(selected_room_pubkey));
    preset = 0;
    confirm_choice = 0;
  }

  void openFavorites(){openQuickMsgs();target_kind=3;mode=CHANNELS;}
  bool composing() const { return mode != INBOX; }
  bool isMorse()const{return mode==MORSE;}
  void recoverMorseInput(){morse.reset();morseSpace.clear();}
  bool deferMorseFrame()const{return mode==MORSE&&morse.deferFrame();}
  int pollMorse(bool pressed,uint32_t now,bool screenOn){
    int ev=morse.poll(pressed,now,screenOn);
    if(ev==AprsphMorseKey::CONTROL){acceptMorse(morse.commit());morseSpace.clear();morse_choice=0;morse_ready=false;mode=MORSE_CTRL;}
    else if(ev!=AprsphMorseKey::DOWN)acceptMorse(ev);
    return ev;
  }
  bool requestHome(){
    if(hasDraft()){if(mode!=HOME_DRAFT){home_return=mode;home_choice=0;home_ready=false;mode=HOME_DRAFT;}return false;}
    resetDraft();edit_slot=-1;return true;
  }
  void orientationChanged(){if(mode==REVIEW){review_page=0;review_ready=false;review_more=false;}if(mode==CONFIRM)confirm_ready=false;if(mode==EXIT_DRAFT)exit_ready=false;if(inMorseMenu())morse_ready=false;if(mode==HOME_DRAFT)home_ready=false;if(mode==FAVORITE_MENU)favorite_menu_ready=false;target_ready=false;}
  void destinationLabel(char* out,size_t n) {
    snprintf(out,n,"Unknown");
    if(reply_mode) snprintf(out,n,"%s",reply_target.from);
    else if(sending_to_room) {
      auto c=the_mesh.lookupContactByPubKey(selected_room_pubkey,PUB_KEY_SIZE);
      if(c && c->type==selected_contact_type) snprintf(out,n,"%s",c->name);
    } else { ChannelDetails ch; if(channel_idx>=0 && the_mesh.getChannel(channel_idx,ch) && memcmp(selected_channel_secret,ch.channel.secret,PUB_KEY_SIZE)==0) snprintf(out,n,"#%s",ch.name); }
  }
  int render(DisplayDriver& d) override {
    d.setTextSize(1); d.setColor(UIColor::primary_txt);
    char b[100];const bool portrait=d.height()>64;const int stepY=portrait?16:11;const int listRows=portrait?8:4;
    if(mode==INBOX) {
      d.drawTextEllipsized(0,0,d.width(),"Inbox / reply (RAM)");
      Entry* e=selected();
      if(!e) { d.drawTextCentered(d.width()/2,26,count?"Back":"No messages yet"); }
      else { snprintf(b,sizeof(b),"%u/%u %s",age+1,count,e->from); d.drawTextEllipsized(0,12,d.width(),b); char snippet[100]; StrHelper::strncpy(snippet,e->text,portrait?sizeof(snippet):55); d.setCursor(0,25);d.printWordWrap(snippet,d.width()); }
      d.drawTextCentered(d.width()/2,d.height()-10,e?"Hold:Reply  3:Back":"Hold:Back");
    } else if(mode==TARGET_KIND) {
      static const char* const labels[]={"Channels","People / DM","Rooms","Favorites","Back"};
      d.drawTextCentered(d.width()/2,0,adding_favorite?"Add favorite":"Send to");
      int first=target_kind>=listRows?target_kind-listRows+1:0;for(int i=first;i<targetKindRows()&&i<first+listRows;++i) aprsphListRow(d,(portrait?16:10)+(i-first)*stepY,adding_favorite&&i==3?"Back":labels[i],i==target_kind);
      aprsphListFooter(d);
    } else if(mode==CHANNELS || mode==PRESETS) {
      if(mode==CHANNELS) target_ready=false;
      int total=mode==CHANNELS?targetCount()+1:BACK_ROW+1;
      int pos=mode==CHANNELS?target_pos:preset;
      if(pos>=total) pos=total-1;
      d.drawTextCentered(d.width()/2,0,mode==CHANNELS?(target_kind==3?"Favorites":adding_favorite?"Add favorite":"Select destination"):"Choose message");
      int first=pos<listRows-1?0:pos-listRows+2; if(first+listRows>total) first=total>listRows?total-listRows:0;
      for(int i=first;i<total && i<first+listRows;++i) {
        const char* label="Back"; ChannelDetails ch; ContactInfo ct; int idx;
        if(mode==PRESETS) label=presetLabel(presetValue(i));
        else if(i<total-1) {
          if(target_kind==3){uint8_t k; if(favoriteAt(i,k,idx,ch,ct)){label=k==3?ch.name:ct.name;if(i==pos){shown_target_idx=k==3?idx:-1;memcpy(shown_target_key,k==3?ch.channel.secret:ct.id.pub_key,PUB_KEY_SIZE);target_ready=true;}}else label=prefs().aprsph_fav_kind[i]?"Unavailable favorite":"+ Add favorite";}
          else if(target_kind==0 && channelAt(i,idx,ch)) {label=ch.name;if(i==pos){shown_target_idx=idx;memcpy(shown_target_key,ch.channel.secret,PUB_KEY_SIZE);target_ready=true;}}
          else if(target_kind!=0 && roomAt(i,ct)) {label=ct.name;if(i==pos){memcpy(shown_target_key,ct.id.pub_key,PUB_KEY_SIZE);target_ready=true;}}
          else label="Unavailable";
        }
        aprsphListRow(d,(portrait?16:10)+(i-first)*stepY,label,i==pos);
      }
      aprsphListFooter(d);
    } else if(mode==FAVORITE_MENU){
      ChannelDetails ch; ContactInfo ct; int idx=-1;uint8_t k=0;
      const bool available=favoriteAt(favorite_slot,k,idx,ch,ct);
      d.drawTextEllipsized(1,0,d.width()-2,available?(k==3?ch.name:ct.name):"Unavailable favorite");
      const char* labels[]={available?"Message":"Message unavailable","Change favorite","Remove favorite","Back"};
      for(int i=0;i<4;++i)aprsphListRow(d,(portrait?16:10)+i*stepY,labels[i],i==(int)favorite_action);
      aprsphListFooter(d);favorite_menu_ready=true;
    } else if(mode==SAVE_TEXT){
      d.drawTextCentered(d.width()/2,0,"Save text as preset");
      for(unsigned i=0;i<4;++i){char label[32];if(i==3)snprintf(label,sizeof(label),"Back");else snprintf(label,sizeof(label),"%s slot %u",prefs().aprsph_presets[i][0]?"Replace":"Save to",i+1);aprsphListRow(d,(portrait?16:10)+i*stepY,label,i==slot_pos);}
      aprsphListFooter(d);
    } else if(mode==EDIT_SLOT || mode==SUGGEST) {
      d.drawTextCentered(d.width()/2,0,mode==EDIT_SLOT?"Custom presets":"Suggestions");
      unsigned n=mode==EDIT_SLOT?4:suggestionCount()+1;unsigned pos=mode==EDIT_SLOT?slot_pos:suggest_pos;
      if(pos>=n)pos=n-1;unsigned first=pos<(unsigned)listRows?0:pos-listRows+1;
      for(unsigned i=first;i<n&&i<first+(unsigned)listRows;++i){const char* label=i==n-1?"Back":mode==EDIT_SLOT?(prefs().aprsph_presets[i][0]?prefs().aprsph_presets[i]:"(Empty slot)"):suggestion(i);aprsphListRow(d,(portrait?16:10)+(i-first)*stepY,label,i==pos);}
      aprsphListFooter(d);
    } else if(mode==MORSE){
      snprintf(b,sizeof(b),"Morse %s %u/%u",aprsphMorseRhythm?"R":"W",draft_len,DRAFT_MAX);d.drawTextCentered(d.width()/2,0,b);
      char live[DRAFT_MAX+4];snprintf(live,sizeof(live),"%s%s",draft,morseSpace.ready()?" _":"_");
      const char* tail=live;while(*tail&&d.getTextWidth(tail)>d.width()-8)++tail;
      d.drawTextEllipsized(1,portrait?18:11,d.width()-2,tail);
      // Large, filled shapes: always fit eight symbols in either orientation.
      const char* seq=morse.visibleCode();int n=(int)strlen(seq);if(n>8)n=8;
      int cell=(d.width()-8)/8;if(cell>15)cell=15;
      int dot=cell/2;if(dot<2)dot=2;
      int bar=cell-2;int y=portrait?44:24;
      int start=(d.width()-n*cell)/2;
      d.setColor(UI_ACCENT);
      for(int i=0;i<n;++i){int w=seq[i]=='.'?dot:bar;int h=dot;d.fillRect(start+i*cell+(cell-w)/2,y,w,h);}
      if(morse.visibleMore())d.drawTextRightAlign(d.width(),y+dot+1,"+");
      const int next=morse.visibleValue();
      if(morse.deleting())snprintf(b,sizeof(b),"Deleting...");
      else if(morse.releaseForTools())snprintf(b,sizeof(b),"Release: settings");
      else if(morseSpace.ready()&&morse.showingLast())snprintf(b,sizeof(b),"Space ready");
      else if(!next){if(morseSpace.ready())snprintf(b,sizeof(b),"Space ready");else aprsphMorseSpeedLabel(b,sizeof(b));}
      else if(next==AprsphMorseKey::ERASE)snprintf(b,sizeof(b),"Delete");
      else if(next==AprsphMorseKey::CONTROL)snprintf(b,sizeof(b),"Tools");
      else if(next==' ')snprintf(b,sizeof(b),"Space");
      else if(next==AprsphMorseKey::INVALID)snprintf(b,sizeof(b),"...");
      else snprintf(b,sizeof(b),morse.showingLast()?"Last: %c":"Letter: %c",next>='a'&&next<='z'?next-'a'+'A':next);
      d.drawTextCentered(d.width()/2,portrait?67:39,b);
      d.setColor(UIColor::secondary_txt);
      if(portrait){d.drawTextEllipsized(1,85,d.width()-2,"Tap .  Hold -");d.drawTextEllipsized(1,102,d.width()-2,"1.5s: settings");d.drawTextEllipsized(1,119,d.width()-2,"..-- Space");d.drawTextEllipsized(1,136,d.width()-2,"2.5s hold: delete");}
      else d.drawTextCentered(d.width()/2,54,morse.releaseForTools()?"Hold longer: delete":"1.5s tools / 2.5s del");
    } else if(mode==MORSE_HELP){
      static const char* const lines[]={"A .-   B -...","C -.-.  D -..","E .   F ..-.","G --.  H ....","I ..   J .---","K -.-  L .-..","M --   N -.","O ---  P .--.","Q --.-  R .-.","S ...   T -","U ..-   V ...-","W .--   X -..-","Y -.--  Z --..","0 -----  1 .----","2 ..---  3 ...--","4 ....-  5 .....","6 -....  7 --...","8 ---..  9 ----.","..-- : Space","Auto gap: space","WPM / Farnsworth","Live: up to 15 WPM","Rhythm: flexible dits/dahs","Rhythm: longer letter gap","_ after gap: pending","6+ dots : Delete","7+ unknown: Delete","...-.- : Tools (SK)","1.5s: release for tools","Hold 2.5s : Delete","700ms then repeat","SOS reserved","$ ...-..-",". .-.-.-",", --..--","? ..--..","! -.-.--","/ -..-.","' .----.","- -....-",": ---...","( -.--.",") -.--.-","\" .-..-.","; -.-.-.","@ .--.-.","= -...-","+ .-.-.","_ ..--.-"};
      const unsigned per=portrait?8:4,total=sizeof(lines)/sizeof(lines[0]),pages=(total+per-1)/per;
      morse_help_pages=pages;if(morse_help_page>=pages)morse_help_page=pages-1;
      snprintf(b,sizeof(b),"Morse %u/%u",morse_help_page+1,pages);d.drawTextCentered(d.width()/2,0,b);
      for(unsigned i=0;i<per&&i+morse_help_page*per<total;++i)d.drawTextEllipsized(1,(portrait?16:10)+i*stepY,d.width()-2,lines[i+morse_help_page*per]);
      d.drawTextCentered(d.width()/2,d.height()-10,"1/2 Page H:Back");
    } else if(inMorseMenu()||mode==HOME_DRAFT){
      d.drawTextCentered(d.width()/2,0,mode==MORSE_CTRL?"Morse 949":mode==MORSE_SETTINGS?"Morse settings":mode==MORSE_EDIT?"Editing tools":"Leave draft?");
      char speedLabel[32],caseLabel[32],autoLabel[32],gapLabel[32],farnLabel[32],speedValue[24];aprsphMorseSpeedLabel(speedValue,sizeof(speedValue));snprintf(speedLabel,sizeof(speedLabel),"Speed: %s",speedValue);
      if(!aprsphMorseWpm())snprintf(farnLabel,sizeof(farnLabel),"Farnsworth: CW only");
      else if(aprsphMorseEffective()==aprsphMorseWpm())snprintf(farnLabel,sizeof(farnLabel),"Farnsworth: off");
      else snprintf(farnLabel,sizeof(farnLabel),"Farnsworth: %u WPM",aprsphMorseEffective());snprintf(caseLabel,sizeof(caseLabel),"Case: %s",morseCaseNames[aprsphMorseCase]);
      snprintf(autoLabel,sizeof(autoLabel),"Auto space: %s",aprsphMorseAutoSpace?"ON":"OFF");
      unsigned gap=aprsphMorseWordGap();
      snprintf(gapLabel,sizeof(gapLabel),"Gap: %u.%02us%s",gap/1000,(gap%1000)/10,aprsphMorseWordChoice==0?" relaxed":aprsphMorseWordChoice==MORSE_WORD_CHOICES-1?" CW":"");
      const char* const ctrl[]={"Continue Morse","Space","Delete","Review / Done","Keypad","Guide","Exit editor","Home",speedLabel,caseLabel,autoLabel,gapLabel,farnLabel,aprsphMorseLive?"Feedback: live":"Feedback: letter","Save text as preset",aprsphMorseRhythm?"Decode: Rhythm":"Decode: WPM","Settings","Editing tools","Back"};
      static_assert(sizeof(ctrl)/sizeof(ctrl[0])==19,"Morse action count mismatch");
      static const char* const homeLabels[]={"Keep editing","Discard & Home"};
      unsigned n=inMorseMenu()?morseMenuCount():2,pos=inMorseMenu()?morse_choice:home_choice;
      unsigned first=pos<(unsigned)listRows?0:pos-listRows+1;
      for(unsigned i=first;i<n&&i<first+(unsigned)listRows;++i)aprsphListRow(d,(portrait?16:10)+(i-first)*stepY,inMorseMenu()?ctrl[morseMenuAction(i)]:homeLabels[i],i==pos);
      aprsphListFooter(d);if(inMorseMenu())morse_ready=true;else home_ready=true;
    } else if(mode==EDIT_GROUP || mode==EDIT_CHAR) {
      snprintf(b,sizeof(b),"Write %u/%u",draft_len,DRAFT_MAX); d.drawTextCentered(d.width()/2,0,b);
      if(portrait){
        // Four-line live draft, retaining the newest lines if the text wraps further.
        char lines[5][DRAFT_MAX+2]={};unsigned line=0,used=0;
        char text[DRAFT_MAX+2];snprintf(text,sizeof(text),"%s_",draft);
        for(const char* c=text;*c;++c){
          lines[line][used]=*c;lines[line][used+1]=0;
          if(d.getTextWidth(lines[line])>d.width()-2 && used){
            lines[line][used]=0;
            if(line==4){memmove(lines,lines+1,4*sizeof(lines[0]));memset(lines[4],0,sizeof(lines[4]));}else ++line;
            used=0;lines[line][0]=*c;lines[line][1]=0;
          }
          ++used;
        }
        unsigned first=line>=4?line-3:0;
        for(unsigned i=first;i<=line;++i)d.drawTextEllipsized(1,12+(i-first)*11,d.width()-2,lines[i]);
      }else{
        const char* tail=draft; while(*tail && d.getTextWidth(tail)>d.width()-8) ++tail;
        d.drawTextEllipsized(0,10,d.width()-4,tail);d.setCursor(d.getTextWidth(tail),10);d.print("_");
      }
      if(mode==EDIT_GROUP) {
        static const char* const keys[]={"ABC","DEF","GHI","JKL","MNO","PQRS","TUV","WXYZ","123!?","Space","Del","Done","Exit","Predict","Morse"};
        for(unsigned i=0;i<15;++i) {
          int cols=portrait?3:4;int x=(i%cols)*d.width()/cols, y=(portrait?63:19)+(i/cols)*(portrait?17:9), w=d.width()/cols;
          d.setColor(i==key_group?UI_ACCENT:UIColor::primary_txt);if(i==key_group) d.drawRect(x,y,w,portrait?15:9);
          d.drawTextCentered(x+w/2,y,keys[i]);
        }
      } else {
        const char* chars=groupChars(key_group); int n=strlen(chars)+1+(key_group==8?1:0);
        int first=(key_char/8)*8;
        for(int i=first;i<n && i<first+8;++i) {
          int cols=portrait?3:4;int x=((i-first)%cols)*d.width()/cols,y=(portrait?65:23)+((i-first)/cols)*(portrait?22:13),w=d.width()/cols;
          d.setColor(i==key_char?UI_ACCENT:UIColor::primary_txt);if(i==key_char) d.drawRect(x,y,w,portrait?18:12);
          char ch=i<(int)strlen(chars)?chars[i]:0; if(upper_next && ch>='a'&&ch<='z') ch-=32;
          char label[2]={ch,0}; d.drawTextCentered(x+w/2,y+1,i==n-1?"Back":i==(int)strlen(chars)?"Aa":label);
        }
      }
      d.setColor(UIColor::secondary_txt);d.drawTextCentered(d.width()/2,d.height()-9,"H:OK 3:Back");
    } else if(mode==EXIT_DRAFT){
      d.drawTextCentered(d.width()/2,0,"Leave draft?");
      const char* labels[]={"Keep editing",edit_slot>=0?"Continue preset":"Save draft / back","Discard draft"};
      for(int i=0;i<3;++i)aprsphListRow(d,(portrait?18:12)+i*(portrait?18:13),labels[i],i==exit_choice);
      aprsphListFooter(d);exit_ready=true;
    } else if(mode==REVIEW) {
      destinationLabel(b,sizeof(b)); d.drawTextEllipsized(0,0,d.width(),b);
      const char* text=messageText(); size_t len=strlen(text), off=0; unsigned page=0;
      // Width-aware review in chunks of three lines. A final hold opens confirmation only.
      while(off<len) {
        size_t begin=off;
        for(int line=0;line<(portrait?8:3) && off<len;++line) {
          size_t n=0; char part[64]={};
          while(off+n<len && n<sizeof(part)-1) { part[n]=text[off+n];part[n+1]=0;if(d.getTextWidth(part)>d.width()-3){part[n]=0;break;}++n; }
          if(!n) {part[0]=text[off];part[1]=0;n=1;}
          if(page==review_page) d.drawTextEllipsized(0,(portrait?16:13)+line*(portrait?16:12),d.width(),part);
          off+=n;
        }
        if(page==review_page) { review_more=off<len; review_ready=true; break; }
        if(off==begin) break; ++page;
      }
      d.drawTextCentered(d.width()/2,d.height()-10,review_more?"Hold:More  3:Back":"Hold:OK 3:Back");
    } else {
      destinationLabel(b,sizeof(b)); d.drawTextEllipsized(0,0,d.width(),b);
      const char* labels[]={"Send",custom?"Review text":(append_marker?"Quick tag: ON":"Quick tag: OFF"),"Edit / cancel"};
      for(int i=0;i<3;++i) aprsphListRow(d,(portrait?18:12)+i*(portrait?18:13),labels[i],i==confirm_choice);
      aprsphListFooter(d); confirm_ready=true;
    }
    return mode==MORSE?200:1000;
  }
  bool handleInput(char c) override {
    if(c==KEY_SELECT||c==KEY_CANCEL){back();return true;}
    int step=(c==KEY_PREV||c==KEY_LEFT)?-1:(c==KEY_NEXT||c==KEY_RIGHT)?1:0;
    if(step) {
      if(mode==INBOX) age=(age+count+1+step)%(count+1);
      else if(mode==TARGET_KIND) {int n=targetKindRows();target_kind=(target_kind+n+step)%n;}
      else if(mode==CHANNELS) {int n=targetCount()+1;target_pos=(target_pos+n+step)%n;target_ready=false;}
      else if(mode==FAVORITE_MENU){favorite_action=(favorite_action+4+step)%4;favorite_menu_ready=false;}
      else if(mode==PRESETS) preset=(preset+BACK_ROW+1+step)%(BACK_ROW+1);
      else if(mode==EDIT_GROUP) key_group=(key_group+15+step)%15;
      else if(inMorseMenu()){unsigned n=morseMenuCount();morse_choice=(morse_choice+n+step)%n;morse_ready=false;}
      else if(mode==MORSE_HELP){if(step<0&&morse_help_page)--morse_help_page;else if(step>0&&morse_help_page+1<morse_help_pages)++morse_help_page;}
      else if(mode==HOME_DRAFT){home_choice=(home_choice+2+step)%2;home_ready=false;}
      else if(mode==EDIT_SLOT||mode==SAVE_TEXT)slot_pos=(slot_pos+4+step)%4;
      else if(mode==SUGGEST){int n=suggestionCount()+1;suggest_pos=((int)suggest_pos+n+step)%n;}
      else if(mode==EXIT_DRAFT){exit_choice=(exit_choice+3+step)%3;exit_ready=false;}
      else if(mode==EDIT_CHAR) {int n=strlen(groupChars(key_group))+1+(key_group==8?1:0);key_char=(key_char+n+step)%n;}
      else if(mode==REVIEW) { if(step<0 && review_page) {--review_page;review_ready=false;} else if(step>0 && review_more && review_ready) {++review_page;review_ready=false;} }
      else if(mode==CONFIRM) {confirm_choice=(confirm_choice+3+step)%3;confirm_ready=false;}
      return true;
    }
    if(c!=KEY_ENTER) return false;
    switch(mode) {
      case INBOX: {
        Entry* e=selected(); if(!e){back();break;} reply_target=*e;
        if(!replyAvailable()){task->showAlert("Recipient unavailable",1500);break;}
        resetDraft(); reply_mode=true;preset=0;mode=PRESETS;break;
      }
      case TARGET_KIND: if(target_kind==targetKindRows()-1) back();else {target_pos=0;target_ready=false;mode=CHANNELS;}break;
      case CHANNELS: {
        if(target_pos>=targetCount()){back();break;}
        if(target_kind==3){int slot=target_pos;if(!prefs().aprsph_fav_kind[slot]){openQuickMsgs();adding_favorite=true;favorite_slot=slot;}else{favorite_slot=slot;favorite_action=0;favorite_menu_ready=false;mode=FAVORITE_MENU;}break;}
        if(!target_ready){if(target_kind==3)task->showAlert("Favorite unavailable",1500);break;}
        if(target_kind==0){ChannelDetails ch;int idx=-1;if(!channelAt(target_pos,idx,ch)||idx!=shown_target_idx||memcmp(shown_target_key,ch.channel.secret,PUB_KEY_SIZE)!=0){target_ready=false;task->showAlert("List changed",1000);break;}channel_idx=idx;memcpy(selected_channel_secret,ch.channel.secret,PUB_KEY_SIZE);sending_to_room=false;}
        else {ContactInfo ct;if(!roomAt(target_pos,ct)||memcmp(shown_target_key,ct.id.pub_key,PUB_KEY_SIZE)!=0){target_ready=false;task->showAlert("List changed",1000);break;}memcpy(selected_room_pubkey,ct.id.pub_key,PUB_KEY_SIZE);selected_contact_type=ct.type;channel_idx=-1;sending_to_room=true;}
        reply_mode=false;resetDraft();preset=0;if(adding_favorite){uint8_t k,key[PUB_KEY_SIZE];int existing=favoriteIndex();if(!currentFavorite(k,key)){task->showAlert("Select destination",1500);}else if(existing>=0&&existing!=favorite_slot){task->showAlert("Already a favorite",1500);}else if(writeFavorite(favorite_slot,k,key)){int slot=favorite_slot;openFavorites();target_pos=slot;}else{target_ready=false;mode=CHANNELS;}}else mode=PRESETS;break;
      }
      case FAVORITE_MENU: {
        if(!favorite_menu_ready)break;favorite_menu_ready=false;
        int slot=favorite_slot;
        if(slot<0||slot>=4){openFavorites();break;}
        if(favorite_action==3){back();break;}
        if(favorite_action==2){if(writeFavorite(slot,0,nullptr)){openFavorites();target_pos=slot;}break;}
        if(favorite_action==1){openQuickMsgs();adding_favorite=true;favorite_slot=slot;break;}
        ChannelDetails ch;ContactInfo ct;int idx=-1;uint8_t k=0;
        if(!favoriteAt(slot,k,idx,ch,ct)){task->showAlert("Favorite unavailable",1500);break;}
        if(k==3){channel_idx=idx;memcpy(selected_channel_secret,ch.channel.secret,PUB_KEY_SIZE);sending_to_room=false;}
        else{memcpy(selected_room_pubkey,ct.id.pub_key,PUB_KEY_SIZE);selected_contact_type=ct.type;channel_idx=-1;sending_to_room=true;}
        reply_mode=false;resetDraft();preset=0;mode=PRESETS;break;
      }
      case PRESETS: {
        unsigned value=presetValue(preset);
        if(value==BACK_ROW){back();break;}
        if(value==MORSE_ROW){custom=true;enterMorse();break;}
        if(value==FAV_ROW){toggleFavorite();break;}
        if(value==EDIT_ROW){if(hasDraft()){task->showAlert("Finish draft first",1500);break;}slot_pos=0;mode=EDIT_SLOT;break;}
        if(value>=16&&value<=18&&!presetText(value-1)[0]){if(hasDraft()){task->showAlert("Finish draft first",1500);break;}slot_pos=value-16;mode=EDIT_SLOT;break;}
        if(value==0){custom=true;review_return=EDIT_GROUP;mode=EDIT_GROUP;break;}
        custom=false;review_page=0;review_more=false;review_ready=false;mode=REVIEW;break;}
      case SAVE_TEXT:
        if(slot_pos==3){back();break;}
        if(saveTextPreset(slot_pos)){mode=MORSE_EDIT;morse_choice=2;morse_ready=false;}break;
      case EDIT_SLOT:
        if(slot_pos==3){mode=PRESETS;break;}
        resetDraft();edit_slot=slot_pos;strncpy(draft,prefs().aprsph_presets[slot_pos],DRAFT_MAX);draft[DRAFT_MAX]=0;draft_len=strlen(draft);upper_next=!draft_len;custom=true;mode=EDIT_GROUP;break;
      case SUGGEST: applySuggestion();mode=EDIT_GROUP;break;
      case MORSE:break;
      case MORSE_HELP:morseRoot(4);break;
      case MORSE_CTRL: case MORSE_SETTINGS: case MORSE_EDIT: {
        if(!morse_ready)break;morse_ready=false;
        const unsigned action=morseMenuAction(morse_choice);
        if(action==0)enterMorse();
        else if(action==1){acceptMorse(' ');enterMorse();}
        else if(action==2){deleteChar();enterMorse();}
        else if(action==3)finishEditor();
        else if(action==4){review_return=EDIT_GROUP;mode=EDIT_GROUP;}
        else if(action==5){morse_help_page=0;mode=MORSE_HELP;}
        else if(action==6)leaveEditor();
        else if(action==7){if(requestHome())task->gotoHomeScreen();}
        else if(action==8)aprsphMorseSpeed=(aprsphMorseSpeed+1)%MORSE_SPEED_COUNT;
        else if(action==9)aprsphMorseCase=(aprsphMorseCase+1)%3;
        else if(action==10){aprsphMorseAutoSpace=!aprsphMorseAutoSpace;morseSpace.clear();}
        else if(action==11)aprsphMorseWordChoice=(aprsphMorseWordChoice+1)%MORSE_WORD_CHOICES;
        else if(action==12)aprsphMorseNextFarnsworth();
        else if(action==13)aprsphMorseLive=!aprsphMorseLive;
        else if(action==14){if(!hasDraft())task->showAlert("No text to save",1200);else{slot_pos=0;mode=SAVE_TEXT;}}
        else if(action==15)aprsphMorseRhythm=!aprsphMorseRhythm;
        else if(action==16){mode=MORSE_SETTINGS;morse_choice=0;}
        else if(action==17){mode=MORSE_EDIT;morse_choice=0;}
        else if(action==18)back();
        if((action>=8&&action<=13)||action==15)saveMorsePrefs();
        break; }
      case HOME_DRAFT:
        if(!home_ready)break;home_ready=false;
        if(home_choice==0)mode=home_return;
        else{morse.reset();resetDraft();edit_slot=-1;mode=INBOX;task->gotoHomeScreen();}
        break;
      case EDIT_GROUP:
        if(key_group<9){key_char=0;mode=EDIT_CHAR;}
        else if(key_group==9)appendChar(' ');
        else if(key_group==10)deleteChar();
        else if(key_group==12)leaveEditor();
        else if(key_group==13){suggest_pos=0;mode=SUGGEST;}
        else if(key_group==14)enterMorse();
        else if(edit_slot>=0){finishEditor();}
        else if(hasDraft()){review_return=inMorseMenu()?MORSE_CTRL:EDIT_GROUP;review_page=0;review_more=false;review_ready=false;mode=REVIEW;}
        else leaveEditor();
        break;
      case EDIT_CHAR: {const char* chars=groupChars(key_group); if(key_char<strlen(chars))appendChar(chars[key_char]);else if(key_group==8 && key_char==strlen(chars))upper_next=!upper_next;mode=EDIT_GROUP;break;}
      case EXIT_DRAFT:
        if(!exit_ready)break;
        exit_ready=false;
        if(exit_choice==0)mode=exit_return;
        else if(exit_choice==1){if(edit_slot>=0){mode=EDIT_GROUP;}else{mode=PRESETS;preset=0;}}
        else {edit_slot=-1;resetDraft();mode=PRESETS;preset=0;}
        break;
      case REVIEW: if(!review_ready)break; if(review_more){++review_page;review_ready=false;}else {confirm_choice=0;confirm_ready=false;mode=CONFIRM;}break;
      case CONFIRM:
        if(!confirm_ready) break;
        confirm_ready=false;
        if(confirm_choice==0) sendSelected();
        else if(confirm_choice==1){if(custom){review_page=0;review_more=false;review_ready=false;mode=REVIEW;}else append_marker=!append_marker;}
        else back();break;
    }
    return true;
  }
  bool review_more=false, review_ready=false, confirm_ready=false;

};


class AprsphQuickScreen : public UIScreen {
  UITask* task;
  enum Menu { ROOT, OUTBOX, DM, GROUP, ACK, SETTINGS, TIME_DATE, TZ_EDIT, SHORTCUTS, DISCARD_DM, FIELD, NAME_EDIT, NAME_CHAR, NAME_SAVE, RF_PRESET, POWER, POWER_EDIT, RADIO_SAVE, NAME_MORSE, RF_CUSTOM, RF_FREQ, PROFILE_LIST, PROFILE_ACTION, PROFILE_SAVE, LOCATION, LAT_EDIT, LON_EDIT, LOCATION_SAVE, SHARE_SAVE } menu=ROOT;
  int tzDraft=0;
  char nameDraft[32]={};
  unsigned nameGroup=0;
  bool nameUpper=false, savePower=false, reviewReady=false;
  int powerDraft=0;
  AprsphField::RF customRF={"Custom",915075,125.0f,9,5};
  bool customRadio=false;
  uint32_t freqStep=1000;
  uint32_t freqLow=902000,freqHigh=928000;
  AprsphMorseKey fieldMorse;
  AprsphMorseWordSpace fieldSpace;
  const AprsphField::RF& selectedRF() const {return customRadio?customRF:AprsphField::presets[rfDraft];}
  void loadCustomRF(){profileApply=false;auto p=the_mesh.getNodePrefs();customRF.khz=(uint32_t)(p->freq*1000.0f+0.5f);customRF.bw=p->bw;customRF.sf=p->sf;customRF.cr=p->cr;customRadio=true;freqStep=1000;
    if(customRF.khz>=863000&&customRF.khz<=870000){freqLow=863000;freqHigh=870000;}else{freqLow=902000;freqHigh=928000;}}
  void fieldAccept(int ev){unsigned len=strlen(nameDraft);
    if(ev==AprsphMorseKey::WORD_GAP){fieldSpace.mark(nameDraft,len,31);return;}
    if(ev==AprsphMorseKey::ERASE){fieldSpace.clear();if(len)nameDraft[len-1]=0;return;}
    if(ev==AprsphMorseKey::INVALID){task->showAlert("Unknown Morse",1000);return;}
    if(ev<32||ev>126)return;
    if(ev==' '){fieldSpace.clear();if(len&&nameDraft[len-1]==' ')return;}
    else if(fieldSpace.take((char)ev,len,31)&&len<30){nameDraft[len++]=' ';nameDraft[len]=0;}
    if(len>=31){task->showAlert("Name full",1000);return;}
    char ch=(char)ev;if(nameUpper&&ch>='a'&&ch<='z')ch-=32;
    nameDraft[len]=ch;nameDraft[len+1]=0;
  }
  unsigned profileSlot=0;
  bool profileRename=false, profileApply=false;
  int32_t latDraft=0,lonDraft=0,coordStep=1000000;
  bool shareDraft=false;
  bool profileValid(unsigned i)const{const auto& p=the_mesh.getNodePrefs()->ap_field_profiles[i];return AprsphField::validRF(p.khz,p.bw,p.sf,p.cr);}
  bool saveProfile(){auto& p=the_mesh.getNodePrefs()->ap_field_profiles[profileSlot];auto old=p;
    if(!AprsphField::validRF(customRF.khz,customRF.bw,customRF.sf,customRF.cr))return false;
    p.khz=customRF.khz;p.bw=customRF.bw;p.sf=customRF.sf;p.cr=customRF.cr;
    if(!the_mesh.savePrefsChecked()){p=old;return false;}return true;}
  bool renameProfile(){auto& p=the_mesh.getNodePrefs()->ap_field_profiles[profileSlot];auto old=p;
    if(!AprsphField::validName(nameDraft,sizeof(nameDraft)))return false;
    memcpy(p.name,nameDraft,strlen(nameDraft)+1);
    if(!the_mesh.savePrefsChecked()){p=old;return false;}return true;}
  void loadLocation(){auto p=the_mesh.getNodePrefs();latDraft=(int32_t)(p->node_lat*1000000.0+(p->node_lat<0?-0.5:0.5));lonDraft=(int32_t)(p->node_lon*1000000.0+(p->node_lon<0?-0.5:0.5));coordStep=1000000;}
  unsigned rfDraft=0;
#if defined(HELTEC_LORA_V4)
  static constexpr bool fieldV4=true;
#else
  static constexpr bool fieldV4=false;
#endif
  static const char* nameChars(unsigned n){
    static const char* const groups[]={"abc","def","ghi","jkl","mno","pqrs","tuv","wxyz","0123456789-_/.'"};
    return groups[n<9?n:0];
  }
  void fieldBack(Menu m){menu=m;row=0;reviewReady=false;}
  unsigned row=0;
  unsigned items() const {
    switch(menu){case ROOT:
#ifdef APRSPH_PRIVACY_LAB
      return 8;
#else
      return 7;
#endif
case FIELD:return 6;case PROFILE_LIST:return 4;case PROFILE_ACTION:return 4;case PROFILE_SAVE:case LOCATION_SAVE:case SHARE_SAVE:return 2;case LOCATION:return 5;case LAT_EDIT:case LON_EDIT:return 5;case NAME_EDIT:return 16;case NAME_MORSE:return 1;case RF_CUSTOM:return 6;case RF_FREQ:return 6;
      case NAME_CHAR:return strlen(nameChars(nameGroup))+1;
      case NAME_SAVE:case RADIO_SAVE:return 2;
      case RF_PRESET:return AprsphField::presetCount+2;
      case POWER:return 5;case POWER_EDIT:return 1;
      case OUTBOX:return 8;case DISCARD_DM:return 2;case SETTINGS:
#ifdef APRSPH_OLED_UI
      return 8;
#else
      return 9;
#endif
      case SHORTCUTS:return 3;case TIME_DATE:return 6;case TZ_EDIT:return 1;
      case DM:return the_mesh.outboxCount()+1;case GROUP:return the_mesh.groupOutboxCount()+1;case ACK:return the_mesh.outboxHistoryCount()+1;}
    return 1;
  }
  void back(){
    if(menu==FIELD){fieldBack(ROOT);return;}
    if(menu==NAME_EDIT){fieldBack(profileRename?PROFILE_ACTION:FIELD);profileRename=false;return;}
    if(menu==RF_PRESET||menu==POWER||menu==PROFILE_LIST||menu==LOCATION){fieldBack(FIELD);return;}
    if(menu==PROFILE_ACTION){fieldBack(PROFILE_LIST);return;}
    if(menu==PROFILE_SAVE){fieldBack(PROFILE_ACTION);return;}
    if(menu==LAT_EDIT||menu==LON_EDIT||menu==LOCATION_SAVE||menu==SHARE_SAVE){fieldBack(LOCATION);return;}
    if(menu==NAME_CHAR||menu==NAME_SAVE||menu==NAME_MORSE){fieldMorse.reset();fieldSpace.clear();fieldBack(NAME_EDIT);return;}
    if(menu==RF_CUSTOM){fieldBack(RF_PRESET);return;}
    if(menu==RF_FREQ){fieldBack(RF_CUSTOM);return;}
    if(menu==POWER_EDIT){fieldBack(POWER);return;}
    if(menu==RADIO_SAVE){fieldBack(savePower?POWER:(profileApply?PROFILE_ACTION:(customRadio?RF_CUSTOM:RF_PRESET)));return;}
    if(menu==ROOT)task->gotoHomeScreen();else{menu=menu==TZ_EDIT?TIME_DATE:(menu==TIME_DATE||menu==SHORTCUTS)?SETTINGS:(menu==DM||menu==GROUP||menu==ACK||menu==DISCARD_DM)?OUTBOX:ROOT;row=0;}}
  void label(unsigned i,char* b,size_t n) const {
    if(i==items()-1){snprintf(b,n,"Back");return;}
#ifdef APRSPH_OLED_UI
    if(menu==SETTINGS && i>=5)++i;
#endif
    if(menu==ROOT){switch(i){case 0:snprintf(b,n,"New message");break;case 1:snprintf(b,n,"Inbox / reply");break;case 2:snprintf(b,n,"Outbox (%u)",(unsigned)the_mesh.outboxCount()+the_mesh.groupOutboxCount());break;case 3:snprintf(b,n,"Tools / settings");break;case 4:snprintf(b,n,"Favorites");break;case 5:snprintf(b,n,"Field Setup");break;
#ifdef APRSPH_PRIVACY_LAB
      case 6:snprintf(b,n,"Security");break;
#endif
      } }
    else if(menu==FIELD){auto p=the_mesh.getNodePrefs();if(i==0)snprintf(b,n,"Name: %s",p->node_name);else if(i==1)snprintf(b,n,"RF %.3f MHz",p->freq);else if(i==2)snprintf(b,n,"TX: %d dBm%s",p->tx_power_dbm,fieldV4?" chip":"");else if(i==3)snprintf(b,n,"Saved RF profiles");else if(i==4)snprintf(b,n,"Location");}
    else if(menu==PROFILE_LIST){const auto& p=the_mesh.getNodePrefs()->ap_field_profiles[i];if(p.name[0])snprintf(b,n,"%.20s%s",p.name,profileValid(i)?"":" (empty)");else snprintf(b,n,"Profile %u%s",i+1,profileValid(i)?"":" (empty)");}
    else if(menu==PROFILE_ACTION){const char* l[]={"Review / apply","Save current RF","Rename profile"};snprintf(b,n,"%s",l[i]);}
    else if(menu==PROFILE_SAVE)snprintf(b,n,"Overwrite / save");
    else if(menu==LOCATION){if(i==0)snprintf(b,n,"Lat %.6f",latDraft/1000000.0);else if(i==1)snprintf(b,n,"Lon %.6f",lonDraft/1000000.0);else if(i==2)snprintf(b,n,"Review / save");else if(i==3)snprintf(b,n,"Advert loc: %s",the_mesh.getNodePrefs()->advert_loc_policy==ADVERT_LOC_SHARE?"ON":"OFF");}
    else if(menu==LAT_EDIT||menu==LON_EDIT){if(i==0)snprintf(b,n,"+%.6f",coordStep/1000000.0);else if(i==1)snprintf(b,n,"-%.6f",coordStep/1000000.0);else if(i==2)snprintf(b,n,"Step %.6f",coordStep/1000000.0);else if(i==3)snprintf(b,n,"Done");}
    else if(menu==LOCATION_SAVE)snprintf(b,n,"Save (share OFF)");
    else if(menu==SHARE_SAVE)snprintf(b,n,"Confirm %s",shareDraft?"share":"hide");
    else if(menu==NAME_EDIT){if(i==0)snprintf(b,n,"Morse input");else if(i<=9)snprintf(b,n,"%s",nameChars(i-1));else {const char* labels[]={"Space","Delete last","Clear all","Toggle case","Review / save"};snprintf(b,n,"%s",labels[i-10]);}}
    else if(menu==NAME_CHAR){char ch=nameChars(nameGroup)[i];if(nameUpper&&ch>='a'&&ch<='z')ch-=32;snprintf(b,n,"%c",ch);}
    else if(menu==NAME_SAVE){snprintf(b,n,"Save name");}
    else if(menu==RF_PRESET){snprintf(b,n,"%s",i<AprsphField::presetCount?AprsphField::presets[i].label:"Custom RF");}
    else if(menu==RF_CUSTOM){switch(i){case 0:snprintf(b,n,"Freq %lu.%03lu",(unsigned long)(customRF.khz/1000),(unsigned long)(customRF.khz%1000));break;case 1:snprintf(b,n,"BW %g kHz",customRF.bw);break;case 2:snprintf(b,n,"SF %u",(unsigned)customRF.sf);break;case 3:snprintf(b,n,"CR %u",(unsigned)customRF.cr);break;case 4:snprintf(b,n,"Review / apply");break;}}
    else if(menu==RF_FREQ){switch(i){case 0:snprintf(b,n,"+%lu kHz",(unsigned long)freqStep);break;case 1:snprintf(b,n,"-%lu kHz",(unsigned long)freqStep);break;case 2:snprintf(b,n,"Step %lu kHz",(unsigned long)freqStep);break;case 3:snprintf(b,n,"Use current RF");break;case 4:snprintf(b,n,"Done");break;}}
    else if(menu==POWER){if(i<3){const char* l[]={"Low","Mid","High"};snprintf(b,n,"%s %d dBm",l[i],AprsphField::powerPreset(fieldV4,MAX_LORA_TX_POWER,i));}else snprintf(b,n,"Custom power");}
    else if(menu==RADIO_SAVE){snprintf(b,n,"Apply + reboot");}
    else if(menu==OUTBOX){switch(i){case 0:snprintf(b,n,"DM queue (%u)",(unsigned)the_mesh.outboxCount());break;case 1:snprintf(b,n,"Group queue (%u)",the_mesh.groupOutboxCount());break;case 2:snprintf(b,n,"ACK history");break;case 3:snprintf(b,n,the_mesh.outboxRecovered()?"Resume saved DMs":the_mesh.outboxPaused()?"Resume Outbox":"Pause Outbox");break;case 4:snprintf(b,n,"Retry all DMs");break;case 5:snprintf(b,n,"DM storage: RAM");break;case 6:snprintf(b,n,"Discard all DMs");break;}}
    else if(menu==SETTINGS){switch(i){case 0:snprintf(b,n,"Relay: %s",the_mesh.isAdHocRelayEnabled()?"ON":"OFF");break;case 1:snprintf(b,n,"Group retry: %s",the_mesh.groupOutboxEnabled()?"ON":"OFF");break;case 2:snprintf(b,n,"Confirm: %s",the_mesh.groupOutboxAny()?"ANY":"RPT");break;case 3:snprintf(b,n,"Link check");break;case 4:snprintf(b,n,"Advertise");break;case 5:snprintf(b,n,"View: %s",task->aprsphPortrait()?"Portrait":"Landscape");break;case 6:snprintf(b,n,"Time & Date");break;case 7:snprintf(b,n,"Tap shortcuts");break;}}
    else if(menu==TIME_DATE){switch(i){case 0:snprintf(b,n,"Clock: %s",task->aprsphClock()?"ON":"OFF");break;case 1:snprintf(b,n,"Format: %s",task->aprsphClock12h()?"12h":"24h");break;case 2:snprintf(b,n,"Philippines +8");break;case 3:snprintf(b,n,"UTC +0");break;case 4:{char tz[16];aprsphTzLabel(aprsphTzQuarter(task->aprsphTimezone()),tz,sizeof(tz));snprintf(b,n,"Set %s",tz);break;}}}
    else if(menu==DISCARD_DM){snprintf(b,n,"Confirm discard");}
    else if(menu==SHORTCUTS){auto p=the_mesh.getNodePrefs();unsigned a=i==0?p->aprsph_tap4:p->aprsph_tap6;const char* names[]={"Link","Advert","Rotate","Favorites","Inbox","Quick","Off"};snprintf(b,n,"%u: %s",i+5,names[
#ifdef APRSPH_OLED_UI
      a==2?3:
#endif
      a<7?a:6]);}
    else if(menu==DM){unsigned k=0;for(unsigned j=0;j<OutboxV056::CAP;++j){auto p=the_mesh.getOutboxSlot(j);if(p && k++==i){snprintf(b,n,"#%u %.10s %s",(unsigned)p->id,the_mesh.outboxName(p->key),the_mesh.outboxState(*p));return;}}snprintf(b,n,"Queue changed");}
    else if(menu==GROUP){unsigned k=0;for(unsigned j=0;j<3;++j){auto p=the_mesh.getGroupOutboxSlot(j);if(p&&k++==i){snprintf(b,n,"G%u %s",(unsigned)p->id,the_mesh.groupOutboxState(*p));return;}}snprintf(b,n,"Queue changed");}
    else if(menu==ACK){auto p=the_mesh.getOutboxReceipt(i);if(p)snprintf(b,n,"%.10s %lus",the_mesh.outboxName(p->key),(unsigned long)(p->delayMs/1000));else snprintf(b,n,"No ACK");}
  }
public:
  explicit AprsphQuickScreen(UITask* t):task(t){}
  bool isMorse()const{return menu==NAME_MORSE;}
  void recoverMorseInput(){fieldMorse.reset();fieldSpace.clear();}
  bool deferMorseFrame()const{return isMorse()&&fieldMorse.deferFrame();}
  int pollMorse(bool pressed,uint32_t now,bool screenOn){
    int ev=fieldMorse.poll(pressed,now,screenOn);
    if(ev==AprsphMorseKey::CONTROL){fieldAccept(fieldMorse.commit());fieldSpace.clear();fieldMorse.reset();fieldBack(NAME_EDIT);row=0;}
    else if(ev!=AprsphMorseKey::DOWN)fieldAccept(ev);
    return ev;
  }
  void open(){menu=ROOT;row=0;}
  int render(DisplayDriver& d) override {
    d.setTextSize(1);d.setColor(UIColor::primary_txt);
    static const char* const titles[]={"Quick Actions","Outbox","DM queue","Group queue","ACK history","Tools / settings","Time & Date","Timezone","Taps 5 / 6","Discard DMs?","Field Setup","Edit name","Choose char","Review name","RF preset","TX power","Custom TX","Confirm RF/TX","Morse name","Custom RF","Frequency","Saved profiles","Profile actions","Save profile?","Location","Latitude","Longitude","Save location?","Advert location?"};
    d.drawTextCentered(d.width()/2,0,titles[menu]);
    if(menu==TZ_EDIT){char z[16];aprsphTzLabel(tzDraft,z,sizeof(z));d.setColor(UI_ACCENT);d.drawTextCentered(d.width()/2,20,z);d.setColor(UIColor::secondary_txt);d.drawTextCentered(d.width()/2,34,"1:+15m 2:-15m");d.drawTextCentered(d.width()/2,45,"Hold:Save 3:Back");return 500;}
    if(menu==NAME_MORSE){char b[48];unsigned len=strlen(nameDraft);snprintf(b,sizeof(b),"%s %u/31",nameUpper?"ABC":"abc",len);d.drawTextCentered(d.width()/2,12,b);d.drawTextEllipsized(1,23,d.width()-2,nameDraft+(len>18?len-18:0));snprintf(b,sizeof(b),"CW %s",fieldMorse.visibleCode());d.drawTextEllipsized(1,35,d.width()-2,b);d.drawTextCentered(d.width()/2,47,fieldMorse.releaseForTools()?"Release for menu":fieldMorse.deleting()?"Erasing":"Hold 1.5s: menu");return 150;}
    if(menu==RF_FREQ){char b[48];snprintf(b,sizeof(b),"%lu.%03lu MHz",(unsigned long)(customRF.khz/1000),(unsigned long)(customRF.khz%1000));d.drawTextCentered(d.width()/2,11,b);unsigned n=items();if(row>=n)row=n-1;unsigned first=row>=3?row-2:0;for(unsigned i=first;i<n&&i<first+3;++i){label(i,b,sizeof(b));aprsphListRow(d,22+(i-first)*11,b,i==row);}aprsphListFooter(d);return 500;}
    if(menu==LAT_EDIT||menu==LON_EDIT){char b[48];snprintf(b,sizeof(b),"%.6f",(menu==LAT_EDIT?latDraft:lonDraft)/1000000.0);d.drawTextCentered(d.width()/2,11,b);unsigned n=items();if(row>=n)row=n-1;unsigned first=row>=3?row-2:0;for(unsigned i=first;i<n&&i<first+3;++i){label(i,b,sizeof(b));aprsphListRow(d,22+(i-first)*11,b,i==row);}aprsphListFooter(d);return 500;}
    if(menu==PROFILE_SAVE||menu==LOCATION_SAVE||menu==SHARE_SAVE){char b[48];if(menu==PROFILE_SAVE){snprintf(b,sizeof(b),"Slot %u: %.3f MHz",profileSlot+1,customRF.khz/1000.0);d.drawTextCentered(d.width()/2,10,b);snprintf(b,sizeof(b),"%gk SF%u CR%u",customRF.bw,(unsigned)customRF.sf,(unsigned)customRF.cr);d.drawTextCentered(d.width()/2,21,b);}else if(menu==LOCATION_SAVE){snprintf(b,sizeof(b),"Lat %.6f",latDraft/1000000.0);d.drawTextCentered(d.width()/2,10,b);snprintf(b,sizeof(b),"Lon %.6f",lonDraft/1000000.0);d.drawTextCentered(d.width()/2,21,b);d.drawTextCentered(d.width()/2,31,"GPS must be OFF");}else d.drawTextCentered(d.width()/2,20,shareDraft?"Advertise coordinates":"Hide in adverts");label(row,b,sizeof(b));aprsphListRow(d,42,b,true);aprsphListFooter(d);reviewReady=true;return 500;}
    if(menu==POWER_EDIT){char b[48];snprintf(b,sizeof(b),"%d dBm%s",powerDraft,fieldV4?" (chip)":"");d.drawTextCentered(d.width()/2,18,b);d.drawTextCentered(d.width()/2,33,"1:+1 2:-1");d.drawTextCentered(d.width()/2,45,"Hold:Review 3:Back");return 500;}
    if(menu==RADIO_SAVE){char b[48];if(savePower){snprintf(b,sizeof(b),"TX %d dBm%s",powerDraft,fieldV4?" chip":"");}else {const auto &r=selectedRF();snprintf(b,sizeof(b),"%lu.%03lu MHz",(unsigned long)(r.khz/1000),(unsigned long)(r.khz%1000));}d.drawTextCentered(d.width()/2,10,b);
      if(savePower)snprintf(b,sizeof(b),"Check local limits");else {const auto &r=selectedRF();snprintf(b,sizeof(b),"%gk SF%u CR%u",r.bw,(unsigned)r.sf,(unsigned)r.cr);}d.drawTextCentered(d.width()/2,20,b);d.drawTextCentered(d.width()/2,30,savePower?"Keep inbox / Outbox":"RAM inbox lost");
      aprsphListRow(d,41,row==0?(savePower?"Apply power":"Apply + reboot"):"Back / cancel",true);aprsphListFooter(d);reviewReady=true;return 500;}
    if(menu==NAME_SAVE){unsigned off=0;int y=10;while(nameDraft[off]&&y<=40){char b[32]={};unsigned k=0;while(nameDraft[off+k]&&k<31){b[k]=nameDraft[off+k];b[k+1]=0;if(d.getTextWidth(b)>d.width()-3){b[k]=0;break;}++k;}if(!k)break;d.drawTextEllipsized(0,y,d.width(),b);off+=k;y+=10;}aprsphListRow(d,43,row==0?"Save name":"Back / cancel",true);aprsphListFooter(d);reviewReady=true;return 500;}
    unsigned n=items();if(row>=n)row=n-1;
    if(menu==NAME_EDIT||menu==NAME_CHAR){char b[40];unsigned len=strlen(nameDraft);snprintf(b,sizeof(b),"%s %u/31 %s",nameUpper?"ABC":"abc",len,nameDraft+(len>12?len-12:0));d.drawTextEllipsized(0,10,d.width(),b);unsigned visible=d.height()>64?7:3;unsigned first=row>=visible?row-visible+1:0;for(unsigned i=first;i<n&&i<first+visible;++i){label(i,b,sizeof(b));aprsphListRow(d,21+(i-first)*(d.height()>64?16:11),b,i==row);}aprsphListFooter(d);return 500;}
    const unsigned visible=d.height()>64?8:4;unsigned first=row<visible-1?0:row-visible+2;if(first+visible>n)first=n>visible?n-visible:0;
    for(unsigned i=first;i<n&&i<first+visible;++i){char b[80]={};label(i,b,sizeof(b));aprsphListRow(d,(d.height()>64?16:10)+(i-first)*(d.height()>64?16:11),b,i==row);}
    aprsphListFooter(d);return 1000;
  }
  bool handleInput(char c) override {
    if(c==KEY_SELECT||c==KEY_CANCEL){back();return true;}
    if(menu==POWER_EDIT){if(c==KEY_NEXT||c==KEY_RIGHT){if(powerDraft<AprsphField::powerMax(fieldV4,MAX_LORA_TX_POWER))++powerDraft;}else if(c==KEY_PREV||c==KEY_LEFT){if(powerDraft>-9)--powerDraft;}else if(c==KEY_ENTER){savePower=true;fieldBack(RADIO_SAVE);row=1;}return true;}
    if(menu==TZ_EDIT){if(c==KEY_NEXT||c==KEY_RIGHT)tzDraft=aprsphTzMove(tzDraft,1);else if(c==KEY_PREV||c==KEY_LEFT)tzDraft=aprsphTzMove(tzDraft,-1);else if(c==KEY_ENTER){task->setAprsphTimezone(tzDraft);back();}return true;}
    unsigned n=items();if(row>=n)row=n-1;
    if(c==KEY_NEXT||c==KEY_RIGHT){row=(row+1)%n;reviewReady=false;return true;}
    if(c==KEY_PREV||c==KEY_LEFT){row=(row+n-1)%n;reviewReady=false;return true;}
    if(c!=KEY_ENTER)return false;
    if(row==n-1){back();return true;}
    if(menu==ROOT){if(row==0)task->openQuickMsgs();else if(row==1)task->openInbox();else if(row==4)task->openFavorites();else if(row==5)fieldBack(FIELD);
#ifdef APRSPH_PRIVACY_LAB
      else if(row==6)task->openPrivacy();
#endif
      else {menu=row==2?OUTBOX:SETTINGS;row=0;}}
    else if(menu==FIELD){if(row==0){profileRename=false;strncpy(nameDraft,the_mesh.getNodePrefs()->node_name,sizeof(nameDraft)-1);nameDraft[31]=0;nameUpper=false;fieldBack(NAME_EDIT);}else if(row==1)fieldBack(RF_PRESET);else if(row==2)fieldBack(POWER);else if(row==3)fieldBack(PROFILE_LIST);else if(row==4){loadLocation();fieldBack(LOCATION);}}
    else if(menu==PROFILE_LIST){profileSlot=row;fieldBack(PROFILE_ACTION);}
    else if(menu==PROFILE_ACTION){if(row==0){if(!profileValid(profileSlot)){task->showAlert("Empty profile",1500);return true;}const auto& p=the_mesh.getNodePrefs()->ap_field_profiles[profileSlot];loadCustomRF();customRF.khz=p.khz;customRF.bw=p.bw;customRF.sf=p.sf;customRF.cr=p.cr;profileApply=true;savePower=false;fieldBack(RADIO_SAVE);row=1;}else if(row==1){loadCustomRF();fieldBack(PROFILE_SAVE);row=1;}else if(row==2){auto& p=the_mesh.getNodePrefs()->ap_field_profiles[profileSlot];if(p.name[0]){strncpy(nameDraft,p.name,31);nameDraft[31]=0;}else snprintf(nameDraft,sizeof(nameDraft),"Profile %u",profileSlot+1);profileRename=true;nameUpper=false;fieldBack(NAME_EDIT);}}
    else if(menu==PROFILE_SAVE){if(!reviewReady)return true;reviewReady=false;if(saveProfile()){fieldBack(PROFILE_ACTION);task->showAlert("Profile saved",1500);}else task->showAlert("Profile save failed",1800);}
    else if(menu==LOCATION){if(row<2){coordStep=1000000;fieldBack(row==0?LAT_EDIT:LON_EDIT);}else if(row==2){fieldBack(LOCATION_SAVE);row=1;}else if(row==3){shareDraft=the_mesh.getNodePrefs()->advert_loc_policy!=ADVERT_LOC_SHARE;fieldBack(SHARE_SAVE);row=1;}}
    else if(menu==LAT_EDIT||menu==LON_EDIT){if(row<2){int32_t& v=menu==LAT_EDIT?latDraft:lonDraft;int32_t max=menu==LAT_EDIT?90000000:180000000;int32_t x=v+(row==0?coordStep:-coordStep);if(x>=-max&&x<=max)v=x;else task->showAlert("Outside range",1200);}else if(row==2)coordStep=coordStep>1?coordStep/10:1000000;else if(row==3)fieldBack(LOCATION);}
    else if(menu==LOCATION_SAVE){if(!reviewReady)return true;reviewReady=false;const char* why=the_mesh.fieldSetLocation(latDraft,lonDraft);if(why){task->showAlert(why,2000);row=1;}else{fieldBack(LOCATION);task->showAlert("Location saved",1500);}}
    else if(menu==SHARE_SAVE){if(!reviewReady)return true;reviewReady=false;const char* why=the_mesh.fieldSetLocationShare(shareDraft);if(why){task->showAlert(why,2000);row=1;}else{fieldBack(LOCATION);task->showAlert("Advert setting saved",1500);}}
    else if(menu==NAME_EDIT){unsigned len=strlen(nameDraft);if(row==0){fieldMorse.reset();fieldSpace.clear();fieldBack(NAME_MORSE);}else if(row<=9){nameGroup=row-1;fieldBack(NAME_CHAR);}else if(row==10){if(len<31){nameDraft[len]=' ';nameDraft[len+1]=0;}}else if(row==11){if(len)nameDraft[len-1]=0;}else if(row==12){nameDraft[0]=0;}else if(row==13){nameUpper=!nameUpper;}else if(row==14){if(!AprsphField::validName(nameDraft,sizeof(nameDraft))){task->showAlert("Invalid name",1500);}else{fieldBack(NAME_SAVE);row=1;}}}
    else if(menu==NAME_CHAR){unsigned len=strlen(nameDraft);if(len<31){char ch=nameChars(nameGroup)[row];if(nameUpper&&ch>='a'&&ch<='z')ch-=32;nameDraft[len]=ch;nameDraft[len+1]=0;}else task->showAlert("Name full",1000);fieldBack(NAME_EDIT);row=nameGroup+1;}
    else if(menu==NAME_SAVE){if(!reviewReady)return true;reviewReady=false;if(profileRename?renameProfile():the_mesh.fieldSetName(nameDraft)){fieldBack(profileRename?PROFILE_ACTION:FIELD);profileRename=false;task->showAlert("Name saved",1500);}else task->showAlert("Name save failed",1800);}
    else if(menu==RF_PRESET){if(row==AprsphField::presetCount){loadCustomRF();fieldBack(RF_CUSTOM);}else{rfDraft=row;customRadio=false;profileApply=false;savePower=false;fieldBack(RADIO_SAVE);row=1;}}
    else if(menu==RF_CUSTOM){if(row==0)fieldBack(RF_FREQ);else if(row==1){const float vals[]={62.5f,125.0f,250.0f,500.0f};unsigned i=0;while(i<4&&vals[i]!=customRF.bw)++i;customRF.bw=vals[(i+1)%4];}else if(row==2)customRF.sf=customRF.sf>=7&&customRF.sf<12?customRF.sf+1:7;else if(row==3)customRF.cr=customRF.cr>=5&&customRF.cr<8?customRF.cr+1:5;else if(row==4){savePower=false;fieldBack(RADIO_SAVE);row=1;}}
    else if(menu==RF_FREQ){if(row==0||row==1){int32_t v=(int32_t)customRF.khz+(row==0?(int32_t)freqStep:-(int32_t)freqStep);if(v>=(int32_t)freqLow&&v<=(int32_t)freqHigh)customRF.khz=(uint32_t)v;else task->showAlert("Outside band",1500);}else if(row==2)freqStep=freqStep==1000?100:freqStep==100?10:freqStep==10?1:1000;else if(row==3)customRF.khz=(uint32_t)(the_mesh.getNodePrefs()->freq*1000.0f+0.5f);else if(row==4)fieldBack(RF_CUSTOM);}
    else if(menu==POWER){if(row<3){powerDraft=AprsphField::powerPreset(fieldV4,MAX_LORA_TX_POWER,row);savePower=true;fieldBack(RADIO_SAVE);row=1;}else{powerDraft=the_mesh.getNodePrefs()->tx_power_dbm;if(powerDraft>AprsphField::powerMax(fieldV4,MAX_LORA_TX_POWER))powerDraft=AprsphField::powerMax(fieldV4,MAX_LORA_TX_POWER);fieldBack(POWER_EDIT);}}
    else if(menu==RADIO_SAVE){if(!reviewReady)return true;reviewReady=false;const char* why=savePower?the_mesh.fieldSetPower(powerDraft):the_mesh.fieldSetRadioCustom(selectedRF().khz,selectedRF().bw,selectedRF().sf,selectedRF().cr);if(why){task->showAlert(why,2200);row=1;}else{fieldBack(FIELD);task->showAlert("Power saved",1500);}}
    else if(menu==OUTBOX){if(row<3){menu=row==0?DM:row==1?GROUP:ACK;row=0;}else if(row==3){if(the_mesh.outboxRecovered()){if(!the_mesh.resumeRecoveredOutbox())task->showAlert("Sync clock first",2000);}else the_mesh.outboxPause(!the_mesh.outboxPaused());}else if(row==6){menu=DISCARD_DM;row=1;}else if(row==4){if(the_mesh.outboxRecovered()){task->showAlert("Resume saved DMs first",1800);return true;}unsigned n=the_mesh.outboxRetryAll();char b[40];snprintf(b,sizeof(b),"%u retries scheduled",n);task->showAlert(b,1500);}}
    else if(menu==SETTINGS){
#ifdef APRSPH_OLED_UI
      const unsigned selected=row>=5?row+1:row;
#else
      const unsigned selected=row;
#endif
      if(selected==0){if(!the_mesh.setAdHocRelayEnabled(!the_mesh.isAdHocRelayEnabled()))task->showAlert("Relay change failed",1500);}else if(selected==1)the_mesh.setGroupOutboxEnabled(!the_mesh.groupOutboxEnabled());else if(selected==2)the_mesh.setGroupOutboxAny(!the_mesh.groupOutboxAny());else if(selected==3)task->openAprsphLink();else if(selected==4)task->openAprsphAdvert();else if(selected==5)task->toggleAprsphPortrait();else if(selected==6){menu=TIME_DATE;row=0;}else if(selected==7){menu=SHORTCUTS;row=0;}}
    else if(menu==DISCARD_DM){the_mesh.discardRecoveredOutbox();back();}
    else if(menu==SHORTCUTS){auto p=the_mesh.getNodePrefs();uint8_t* v=row==0?&p->aprsph_tap4:&p->aprsph_tap6;*v=(*v<7?*v+1:0)%7;
#ifdef APRSPH_OLED_UI
      if(*v==2)*v=3;
#endif
      the_mesh.savePrefs();}
    else if(menu==TIME_DATE){if(row==0)task->toggleAprsphClock();else if(row==1)task->toggleAprsphClock12h();else if(row==2)task->setAprsphTimezone(32);else if(row==3)task->setAprsphTimezone(0);else if(row==4){tzDraft=aprsphTzQuarter(task->aprsphTimezone());menu=TZ_EDIT;row=0;}}
    return true;
  }
};

#ifdef APRSPH_PRIVACY_LAB
// A separate screen, with no access to ordinary shortcuts or message rendering.
class AprsphPrivacyScreen : public UIScreen {
  UITask* task;
  enum Mode {MENU,NEW_PIN,CONFIRM_PIN,UNLOCK,AUTH_CHANGE,AUTH_OFF,AUTH_MODE} mode=MENU;
  unsigned row=0, len=0, firstLen=0;
  char pin[9]={},first[9]={};
  bool cw=false, multi=false, rendered=false;
  AprsphPrivacy::PinTaps pinTaps;
  static const char* inputLabel(unsigned m){return m==1?"Multi-tap":m==2?"Morse":"Standard";}
  void setInput(unsigned m){cw=m==2;multi=m==1;pinTaps.reset();decoder.setStrictPIN();row=0;rendered=false;}
  void preferredInput(){setInput(the_mesh.getNodePrefs()->ap_pin_input);}
  void cyclePreferred(){auto& v=the_mesh.getNodePrefs()->ap_pin_input;uint8_t old=v;v=v<2?v+1:0;
    if(!the_mesh.savePrefsChecked()){v=old;info("Save failed");}else info(inputLabel(v));}
  AprsphMorseKey decoder;
  const char* notice=nullptr; uint32_t noticeAt=0;
  void info(const char* s){notice=s;noticeAt=millis();}
  void erase(){if(len)pin[--len]=0;}
  void clearEntry(){AprsphPrivacy::wipe(pin,sizeof(pin));len=0;setInput(0);}
  void clearAll(){clearEntry();AprsphPrivacy::wipe(first,sizeof(first));firstLen=0;notice=nullptr;}
  void beginEntry(Mode m){clearEntry();mode=m;notice=nullptr;preferredInput();}
  void append(char c){if(len<8){pin[len++]=c;pin[len]=0;}else info("PIN full");}
  void submit(){
    if(!rendered||!AprsphPrivacy::validPIN(pin,len)){info("Enter 4-8 digits");return;}
    if(mode==NEW_PIN){memcpy(first,pin,len);firstLen=len;beginEntry(CONFIRM_PIN);return;}
    if(mode==CONFIRM_PIN){
      if(firstLen!=len||!AprsphPrivacy::equal((uint8_t*)first,(uint8_t*)pin,len)){clearAll();mode=NEW_PIN;info("PINs differ; retry");return;}
      bool ok=the_mesh.privacySetPIN(pin,len);clearAll();mode=MENU;
      if(the_mesh.privacyLocked()){task->lockPrivacy();return;}
      info(ok?"PIN saved":"Save failed");return;
    }
    if(the_mesh.privacyWait()||the_mesh.privacyFault()){clearEntry();info("Try later");return;}
    const Mode prior=mode;const bool ok=the_mesh.privacyVerify(pin,len);clearAll();
    if(!ok){task->lockPrivacy();mode=UNLOCK;info("Incorrect PIN");return;}
    if(prior==UNLOCK){task->unlockPrivacy();return;}
    if(prior==AUTH_CHANGE){beginEntry(NEW_PIN);return;}
    if(prior==AUTH_MODE){bool ok=the_mesh.privacyToggleMode();mode=MENU;
      if(the_mesh.privacyLocked()){task->lockPrivacy();return;}
      info(ok?(the_mesh.privacyConnectedHold()?"Connected session":the_mesh.privacyScreenOnly()?"Screen lock set":"Privacy lock set"):"Save failed");return;}
    if(prior==AUTH_OFF){bool off=the_mesh.privacyDisable();mode=MENU;if(the_mesh.privacyLocked()){task->lockPrivacy();return;}info(off?"Protection off":"Save failed");}
  }
public:
  explicit AprsphPrivacyScreen(UITask* t):task(t){decoder.setStrictPIN();}
  void openMenu(){the_mesh.privacyCancelAuthorization();clearAll();mode=MENU;}
  void openUnlock(){clearAll();mode=UNLOCK;preferredInput();}
  void discard(){the_mesh.privacyCancelAuthorization();clearAll();mode=MENU;}
  bool isMorse()const{return cw&&mode!=MENU;}
  bool isMulti()const{return multi&&mode!=MENU;}
  int pollMulti(bool pressed,uint32_t now,bool screenOn){
    if(the_mesh.privacyWait()||the_mesh.privacyFault()){pinTaps.reset();return 0;}
    int ev=pinTaps.poll(pressed,now,screenOn);
    if(ev>=1&&ev<=10)append(ev==10?'0':char('0'+ev));
    else if(ev==AprsphPrivacy::PinTaps::SUBMIT)submit();
    else if(ev==AprsphPrivacy::PinTaps::MENU){setInput(0);row=10;}
    else if(ev==AprsphPrivacy::PinTaps::INVALID)info("Max 10 taps");
    return ev;
  }
  bool quickGesture(int g){
    if(mode==MENU||cw||multi||the_mesh.privacyWait()||the_mesh.privacyFault())return false;
    if(g==3){submit();return true;}
    if(g==4){erase();return true;}
    if(g==5){setInput(1);return true;}
    return false;
  }
  bool deferMorseFrame()const{return isMorse()&&decoder.deferFrame();}
  void recoverMorseInput(){decoder.setStrictPIN();info("Retry digit");}
  int pollMorse(bool pressed,uint32_t now,bool screenOn){
    if(the_mesh.privacyWait()||the_mesh.privacyFault()){decoder.setStrictPIN();return 0;}
    int ev=decoder.poll(pressed,now,screenOn);
    if(ev==AprsphMorseKey::CONTROL){int v=decoder.commit();if(v>='0'&&v<='9')append((char)v);else if(v==AprsphMorseKey::INVALID)info("Retry digit");setInput(0);row=10;}
    else if(ev==AprsphMorseKey::ERASE)erase();
    else if(ev==AprsphMorseKey::INVALID)info("Retry digit");
    else if(ev>='0'&&ev<='9')append((char)ev);
    return ev;
  }
  int render(DisplayDriver& d)override{
    d.setTextSize(1);d.setColor(UIColor::primary_txt);
    if(mode==MENU){
      const bool en=the_mesh.privacyEnabled();char a[32];unsigned sec=the_mesh.privacyAutoSeconds();
      if(sec)snprintf(a,sizeof(a),"Auto-lock: %us",sec);else snprintf(a,sizeof(a),"Auto-lock: manual");
      char input[32];snprintf(input,sizeof(input),"Input: %s",inputLabel(the_mesh.getNodePrefs()->ap_pin_input));
      const char* choices[]={en?"Lock now":"Enable / set PIN",en?"Change PIN":"Protection OFF",a,
        !en||the_mesh.privacyConnectedHold()?"Mode: Connected":the_mesh.privacyScreenOnly()?"Mode: Screen only":"Mode: Full privacy",en?"Disable protection":"No PIN enrolled",input,"Back"};
      d.drawTextCentered(d.width()/2,0,"Security");unsigned firstRow=row>=3?row-2:0;
      for(unsigned i=firstRow;i<7&&i<firstRow+3;++i)aprsphListRow(d,12+(i-firstRow)*12,choices[i],i==row);
      if(notice&&millis()-noticeAt<2000)d.drawTextEllipsized(0,d.height()-12,d.width(),notice);else aprsphListFooter(d);
      rendered=true;return 250;
    }
    const char* title=mode==UNLOCK?(the_mesh.privacyScreenOnly()?"SCREEN LOCKED":"PRIVACY LOCKED"):mode==NEW_PIN?"New PIN (4-8)":mode==CONFIRM_PIN?"Repeat PIN":"Current PIN";
    d.drawTextCentered(d.width()/2,0,(mode==UNLOCK&&the_mesh.privacyConnectedHold())?the_mesh.privacyBondStatus():title);
    if(the_mesh.privacyFault()&&the_mesh.privacyLocked()){d.drawTextCentered(d.width()/2,20,"Storage error");d.drawTextCentered(d.width()/2,35,"Recovery required");return 500;}
    unsigned wait=the_mesh.privacyWait();if(wait){char b[32];snprintf(b,sizeof(b),"Retry in %us",wait);d.drawTextCentered(d.width()/2,22,b);return 250;}
    char mask[10];memset(mask,'*',len);mask[len]=0;char b[40];snprintf(b,sizeof(b),"%s (%u)",mask,len);d.drawTextCentered(d.width()/2,13,b);
    if(cw){d.drawTextCentered(d.width()/2,27,"CW digits only");d.drawTextCentered(d.width()/2,40,"Hold 1.5s: menu");}
    else if(multi){d.drawTextCentered(d.width()/2,24,"1-9 taps; 10=0");d.drawTextCentered(d.width()/2,36,"Pause between digits");d.drawTextCentered(d.width()/2,48,"Hold:OK 2s:Menu");}
    else{const char* labels[]={"Submit","Delete","Morse input","Clear","Back","Multi-tap"};if(row<10)snprintf(b,sizeof(b),"<  %u  >",row);else snprintf(b,sizeof(b),"< %s >",labels[row-10]);d.drawTextCentered(d.width()/2,28,b);d.drawTextCentered(d.width()/2,42,"1/2 Move Hold:OK");d.drawTextCentered(d.width()/2,52,"3:OK 4:Del 5:Tap");}
    if(notice&&millis()-noticeAt<2000)d.drawTextEllipsized(0,d.height()-10,d.width(),notice);
    rendered=true;return 250;
  }
  bool handleInput(char c)override{
    if(the_mesh.privacyFault()&&the_mesh.privacyLocked())return true;
    if(the_mesh.privacyWait())return true;
    if(mode==MENU){
      if(c==KEY_SELECT||c==KEY_CANCEL){discard();task->openAprsphQuick();return true;}
      if(c==KEY_NEXT)row=(row+1)%7;else if(c==KEY_PREV)row=(row+6)%7;
      else if(c==KEY_ENTER&&rendered){
        if(row==0){if(the_mesh.privacyEnabled()){the_mesh.privacyManualLock();task->lockPrivacy();}else beginEntry(NEW_PIN);}
        else if(row==1&&the_mesh.privacyEnabled())beginEntry(AUTH_CHANGE);
        else if(row==2&&the_mesh.privacyEnabled()){if(!the_mesh.privacyCycleAuto()){if(the_mesh.privacyLocked())task->lockPrivacy();else info("Save failed");}}
        else if(row==3&&the_mesh.privacyEnabled()){
          bool ok=the_mesh.privacyToggleMode();
          if(the_mesh.privacyLocked()){task->lockPrivacy();return true;}
          info(ok?(the_mesh.privacyConnectedHold()?"Connected mode":the_mesh.privacyScreenOnly()?"Screen only":"Full privacy"):"Save failed");
        }
        else if(row==4&&the_mesh.privacyEnabled())beginEntry(AUTH_OFF);
        else if(row==5)cyclePreferred();
        else if(row==6){discard();task->openAprsphQuick();}
      }return true;
    }
    if(c==KEY_SELECT||c==KEY_CANCEL){if(mode==UNLOCK){clearEntry();}else openMenu();return true;}
    if(c==KEY_NEXT)row=(row+1)%16;else if(c==KEY_PREV)row=(row+15)%16;
    else if(c==KEY_ENTER&&rendered){
      if(row<10)append('0'+row);else if(row==10)submit();else if(row==11)erase();else if(row==12){setInput(2);notice=nullptr;}
      else if(row==13)clearEntry();else if(row==14){if(mode==UNLOCK)clearEntry();else openMenu();}else if(row==15){setInput(1);notice=nullptr;}
    }return true;
  }
};
void UITask::openPrivacy(){
  if(::the_mesh.privacyLocked()){lockPrivacy();return;}
  static_cast<AprsphPrivacyScreen*>(privacy_screen)->openMenu();privacy_activity=millis();setCurrScreen(privacy_screen);_alert_expiry=0;
}
void UITask::lockPrivacy(){
  ::the_mesh.privacyLock();if(!::the_mesh.privacyLocked()||!privacy_screen)return;
  aprsphMorseCaptureStop();aprsphTaps=Alpha4Taps();
  static_cast<AprsphPrivacyScreen*>(privacy_screen)->openUnlock();
  _alert_expiry=0;memset(_alert,0,sizeof(_alert));curr=privacy_screen;_next_refresh=0;
  // Blank sensitive pixels immediately, including when the screen was asleep.
  if(_display){if(!_display->isOn())_display->turnOn(_node_prefs->ui_max_partial);_display->startFrame();privacy_screen->render(*_display);_display->endFrame();}
  _auto_off=millis()+_node_prefs->ui_auto_off_delay*1000;
}
void UITask::unlockPrivacy(){
  ::the_mesh.privacyUnlock();if(::the_mesh.privacyLocked())return;
  static_cast<AprsphPrivacyScreen*>(privacy_screen)->discard();privacy_activity=millis();_alert_expiry=0;
  aprsphTaps=Alpha4Taps();gotoHomeScreen();_next_refresh=0;
}
#endif
void UITask::toggleAprsphPortrait(){
#ifdef APRSPH_OLED_UI
  return;
#else
  aprsph_portrait=!aprsph_portrait;
  _node_prefs->aprsph_portrait=aprsph_portrait?1:0;
  the_mesh->savePrefs();
  _alert_expiry=0;
  if(curr==quick_messages)static_cast<QuickMessagesScreen*>(quick_messages)->orientationChanged();
  _next_refresh=0;
#endif
}
void UITask::toggleAprsphClock(){_node_prefs->ui_show_clock=!_node_prefs->ui_show_clock;the_mesh->savePrefs();_next_refresh=0;}
void UITask::setAprsphTimezone(int quarters){if(quarters<-48||quarters>56)return;float h=quarters/4.0f;if(_node_prefs->tz_offset!=h){_node_prefs->tz_offset=h;the_mesh->savePrefs();}_next_refresh=0;}
void UITask::toggleAprsphClock12h(){_node_prefs->aprsph_clock_12h=!_node_prefs->aprsph_clock_12h;the_mesh->savePrefs();_next_refresh=0;}
void UITask::openAprsphLink(){setCurrScreen(home);static_cast<HomeScreen*>(home)->openLink();}
void UITask::openAprsphAdvert(){setCurrScreen(home);static_cast<HomeScreen*>(home)->openAdvert();}
void UITask::openAprsphQuick() {
  static_cast<AprsphQuickScreen*>(aprsph_quick)->open(); setCurrScreen(aprsph_quick);
}
void UITask::openInbox() {
  static_cast<QuickMessagesScreen*>(quick_messages)->openInbox(); setCurrScreen(quick_messages);
}
void UITask::openFavorites(){static_cast<QuickMessagesScreen*>(quick_messages)->openFavorites();setCurrScreen(quick_messages);}
void UITask::openQuickMsgs() {
  static_cast<QuickMessagesScreen*>(quick_messages)->openQuickMsgs(); setCurrScreen(quick_messages);
}
void UITask::onACKRecv(uint32_t token) {
  if(quick_messages) static_cast<QuickMessagesScreen*>(quick_messages)->noteAck(token);
}
void UITask::onOutboxDelayedAck() { showAlert("Delayed DM ACK",2500); }
void UITask::onChannelRelayStatus(uint8_t state) {
  if(state==MyMesh::CHANNEL_RELAY_SEEN) showAlert("Relay seen (not ACK)",2000);
  else if(state==MyMesh::CHANNEL_RELAY_UNCONFIRMED) showAlert("No relay echo",2000);
  else if(state==MyMesh::CHANNEL_RELAY_TX_FAILED) showAlert("Channel TX failed",2000);
  else if(state==MyMesh::CHANNEL_RELAY_QUEUE_STALE) showAlert("Channel TX unknown",2000);
}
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
    display.setCursor(display.width() - display.getTextWidth(tmp) - 2, 0);
    display.print(tmp);

    display.drawRect(0, 11, display.width(), 1);  // horiz line

    display.setCursor(0, 14);
    display.setColor(UIColor::secondary_txt);
    char filtered_origin[sizeof(p->origin)];
    display.translateUTF8ToBlocks(filtered_origin, p->origin, sizeof(filtered_origin));
    display.drawTextEllipsized(0,14,display.width(),filtered_origin);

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
#ifdef APRSPH_T114_UI
#ifdef APRSPH_OLED_UI
  aprsph_portrait = false;
#else
  aprsph_portrait = _node_prefs->aprsph_portrait == 1;
#endif
  aprsphLoadMorsePrefs(*_node_prefs);
#endif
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
#ifdef APRSPH_T114_UI
  aprsph_quick = new AprsphQuickScreen(this);
  quick_messages = new QuickMessagesScreen(this);
#ifdef APRSPH_PRIVACY_LAB
  privacy_screen = new AprsphPrivacyScreen(this);
  privacy_activity=millis();
#endif
#endif
  msg_preview = new MsgPreviewScreen(this, &rtc_clock);
  setCurrScreen(splash);
#ifdef APRSPH_PRIVACY_LAB
  if(::the_mesh.privacyLocked())lockPrivacy();
#endif
}

void UITask::showAlert(const char* text, int duration_millis) {
#ifdef APRSPH_PRIVACY_LAB
  if(::the_mesh.privacyLocked()||curr==privacy_screen)return;
#endif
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

  uint8_t path_count = pkt->isRouteFlood() ? pkt->getPathHashCount() : 0xFF;
#ifdef APRSPH_T114_UI
  if (quick_messages) static_cast<QuickMessagesScreen*>(quick_messages)->addDirect(from,text);
#ifdef APRSPH_PRIVACY_LAB
  if(::the_mesh.privacyLocked()||curr==privacy_screen)return;
#endif
#endif
  ((MsgPreviewScreen *) msg_preview)->addPreview(path_count, from.name, text);
#ifdef APRSPH_T114_UI
  if(curr != quick_messages && curr != aprsph_quick) setCurrScreen(msg_preview);
#else
  setCurrScreen(msg_preview);
#endif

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
  uint8_t path_count = pkt->isRouteFlood() ? pkt->getPathHashCount() : 0xFF;
#ifdef APRSPH_T114_UI
  if (quick_messages) static_cast<QuickMessagesScreen*>(quick_messages)->addChannel(channel_details,text);
#ifdef APRSPH_PRIVACY_LAB
  if(::the_mesh.privacyLocked()||curr==privacy_screen)return;
#endif
#endif
  ((MsgPreviewScreen *) msg_preview)->addPreview(path_count, channel_details.name, text);
#ifdef APRSPH_T114_UI
  if(curr != quick_messages && curr != aprsph_quick) setCurrScreen(msg_preview);
#else
  setCurrScreen(msg_preview);
#endif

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

void UITask::onQueueSizeChanged(int msgcount) {
  _msgcount = msgcount;
#ifdef APRSPH_PRIVACY_LAB
  if(::the_mesh.privacyLocked()||curr==privacy_screen)return;
#endif
  if (msgcount == 0) {
#ifdef APRSPH_T114_UI
    if(curr==quick_messages || curr==aprsph_quick) return;
#endif
    gotoHomeScreen();
  }
}

void UITask::onDiscoveredContact(ContactInfo &contact, bool is_new, uint8_t path_len, const uint8_t* path) {
#ifdef APRSPH_T114_UI
  if(home)static_cast<HomeScreen*>(home)->notePassive(contact,path_len);
#endif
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

void UITask::setCurrScreen(UIScreen* c) {
#ifdef APRSPH_PRIVACY_LAB
  if(::the_mesh.privacyLocked()&&privacy_screen)c=privacy_screen;
#endif
#ifdef APRSPH_T114_UI
  if(c==home && home)static_cast<HomeScreen*>(home)->resetDashboard();
#endif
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
#ifdef APRSPH_PRIVACY_LAB
  if(::the_mesh.privacyLocked()&&curr!=privacy_screen)lockPrivacy();
  if(::the_mesh.privacyTryBondUnlock()){
    unlockPrivacy();
    // Wake an asleep screen so a successful phone unlock is visible.
    checkDisplayOn(0);_next_refresh=0;
  }
  if(!::the_mesh.privacyLocked()&&::the_mesh.privacyEnabled()){
    // Use the same live bonded authentication proof for auto-unlock and timer hold.
    if(isButtonPressed()||::the_mesh.privacyPhonePresent())privacy_activity=millis();
    unsigned sec=::the_mesh.privacyAutoSeconds();
    if(sec&&millis()-privacy_activity>=sec*1000UL)lockPrivacy();
  }
#endif
#ifdef APRSPH_T114_UI
  if(quick_messages)static_cast<QuickMessagesScreen*>(quick_messages)->pollInboxStorage();
#endif
  char c = 0;
  bool morseDeferFrame=false;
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
#elif defined(PIN_USER_BTN) && defined(APRSPH_T114_UI)
  auto* qm=static_cast<QuickMessagesScreen*>(quick_messages);
  auto* fq=static_cast<AprsphQuickScreen*>(aprsph_quick);
  const bool fieldCW=curr==aprsph_quick&&fq&&fq->isMorse();
#ifdef APRSPH_PRIVACY_LAB
  auto* ps=static_cast<AprsphPrivacyScreen*>(privacy_screen);
  const bool privacyCW=curr==privacy_screen&&ps&&ps->isMorse();
  auto cwActive=[&](){return privacyCW?(curr==privacy_screen&&ps->isMorse()):fieldCW?(curr==aprsph_quick&&fq->isMorse()):(curr==quick_messages&&qm&&qm->isMorse());};
#else
  auto cwActive=[&](){return fieldCW?fq->isMorse():(qm&&qm->isMorse());};
#endif
  if(cwActive()){
    aprsphTaps=Alpha4Taps();
    aprsphMorseCaptureStart();
    uint32_t now;bool pressed,overflow;
    unsigned count=aprsphMorseCaptureBatch(now,pressed,overflow);
    bool forceFrame=false;
    // Drain all due decoder events at each captured timestamp, not at render time.
    auto feed=[&](bool level,uint32_t when)->bool{
      for(unsigned i=0;i<5&&cwActive();++i){
        const int ev=(
#ifdef APRSPH_PRIVACY_LAB
          privacyCW?ps->pollMorse(level,when,_display&&_display->isOn()):
#endif
          fieldCW?fq->pollMorse(level,when,_display&&_display->isOn()):qm->pollMorse(level,when,_display&&_display->isOn()));
        if(ev==AprsphMorseKey::DOWN){checkDisplayOn(0);_alert_expiry=0;}
        if(ev||level)_auto_off=millis()+_node_prefs->ui_auto_off_delay*1000;
        if(ev)_next_refresh=0;
        if(ev==AprsphMorseKey::ERASE||ev==AprsphMorseKey::TOOLS_CUE)forceFrame=true;
        if(!ev)break;
      }
      return cwActive();
    };
    if(overflow){
      // Never decode a partial stream after overflow. Keep already typed text.
#ifdef APRSPH_PRIVACY_LAB
      if(privacyCW)ps->recoverMorseInput();else
#endif
      if(fieldCW)fq->recoverMorseInput();else qm->recoverMorseInput();morseReplay.reset(pressed,now);
      showAlert("Input overrun; retry letter",1800);forceFrame=true;_next_refresh=0;
      feed(pressed,now);
    }else{
      // Arm an idle decoder before the first edge (including a short first dit).
      for(unsigned i=0;i<count&&cwActive();++i){
        if(!morseReplay.edge(morseBatch[i].pressed,morseBatch[i].at,feed))break;
      }
      // Poll physical level too: catches a missing IRQ transition, and advances timers.
      if(cwActive())morseReplay.edge(pressed,now,feed);
    }
    morseDeferFrame=cwActive()&&_display&&_display->isOn()&&!forceFrame&&(pressed||(
#ifdef APRSPH_PRIVACY_LAB
      privacyCW?ps->deferMorseFrame():
#endif
      fieldCW?fq->deferMorseFrame():qm->deferMorseFrame()));
    if(!cwActive())aprsphMorseCaptureStop();
  }else{
    aprsphMorseCaptureStop();
#ifdef APRSPH_PRIVACY_LAB
  if(curr==privacy_screen&&ps&&ps->isMulti()){
    aprsphTaps=Alpha4Taps();
    const bool pressed=user_btn.isPressed();
    const bool wasOn=_display&&_display->isOn();
    const int ev=ps->pollMulti(pressed,millis(),wasOn);
    if(ev||(pressed&&!wasOn)){checkDisplayOn(0);_next_refresh=0;}
    else if(pressed)_auto_off=millis()+_node_prefs->ui_auto_off_delay*1000UL;
  }else{
#endif
  const int gesture=aprsphTaps.poll(user_btn.isPressed(),millis());
#ifdef APRSPH_PRIVACY_LAB
  if(curr==privacy_screen){
    if(gesture==1)c=checkDisplayOn(KEY_NEXT);else if(gesture==2)c=checkDisplayOn(KEY_PREV);
    else if(gesture==Alpha4Taps::HOLD)c=checkDisplayOn(KEY_ENTER);
    else if(gesture>=3&&checkDisplayOn(KEY_ENTER)){if(!ps->quickGesture(gesture))c=KEY_CANCEL;else _next_refresh=0;}
  }else
#endif
  if(gesture==1)c=checkDisplayOn(KEY_NEXT);
  else if(gesture==2)c=checkDisplayOn(KEY_PREV);
  else if(gesture==Alpha4Taps::HOLD){if(millis()-ui_started_at<8000UL)c=handleLongPress(KEY_ENTER);else c=checkDisplayOn(KEY_ENTER);}
  else if(gesture>=3&&gesture<=6 && checkDisplayOn(KEY_SELECT)){
    if(gesture==3){if(curr==quick_messages||curr==aprsph_quick)c=KEY_SELECT;else{static_cast<HomeScreen*>(home)->resetDashboard();gotoHomeScreen();_alert_expiry=0;}}
    else if(gesture==4){static_cast<HomeScreen*>(home)->resetDashboard();_alert_expiry=0;if(curr!=quick_messages||qm->requestHome())gotoHomeScreen();}
    else {unsigned action=gesture==5?_node_prefs->aprsph_tap4:_node_prefs->aprsph_tap6;
#ifdef APRSPH_OLED_UI
      if(action==2)action=3; // previously saved Rotate becomes Favorites on OLED
#endif
      if(action==2)toggleAprsphPortrait();
      else if(curr!=quick_messages&&curr!=aprsph_quick){_alert_expiry=0;if(action==0)openAprsphLink();else if(action==1)openAprsphAdvert();else if(action==3)openFavorites();else if(action==4)openInbox();else if(action==5)openAprsphQuick();}}

  }
#ifdef APRSPH_PRIVACY_LAB
  }
#endif
  }
#elif defined(PIN_USER_BTN)
  int ev = user_btn.check();
  #ifdef UI_HAS_NAV_INPUT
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
  if (ev == BUTTON_EVENT_CLICK) {
    c = checkDisplayOn(KEY_NEXT);
  } else if (ev == BUTTON_EVENT_LONG_PRESS) {
    c = handleLongPress(KEY_ENTER);
  } else if (ev == BUTTON_EVENT_DOUBLE_CLICK) {
    c = handleDoubleClick(KEY_PREV);
  } else if (ev == BUTTON_EVENT_TRIPLE_CLICK) {
    c = handleTripleClick(KEY_SELECT);
  }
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
#ifdef APRSPH_T114_UI
    if ((curr==quick_messages || curr==aprsph_quick) && millis()<_alert_expiry) _alert_expiry=0;
    else
#endif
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
    if (millis() >= _next_refresh && curr && !morseDeferFrame) {
#if defined(APRSPH_T114_UI) && !defined(APRSPH_OLED_UI)
      static_cast<ST7789Display*>(_display)->setPortrait(aprsph_portrait);
#endif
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
        if(_display->height()>64){_display->setCursor(p+3,y+p*2);_display->printWordWrap(_alert,_display->width()-2*p-6);}
        else _display->drawTextCentered(_display->width() / 2, y + p*3, _alert);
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
#ifdef APRSPH_T114_UI
        // Preserve the active draft and menu while the TFT sleeps. Wake event is consumed.
#endif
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
#ifdef APRSPH_PRIVACY_LAB
  if(::the_mesh.privacyLocked()||curr==privacy_screen)return checkDisplayOn(c);
#endif
  if (millis() - ui_started_at < 8000) {   // long press in first 8 seconds since startup -> CLI/rescue
    the_mesh->enterCLIRescue();
    c = 0;   // consume event
  }
#ifdef APRSPH_T114_UI
  else { c = checkDisplayOn(c); }
#endif
  return c;
}

char UITask::handleDoubleClick(char c) {
  MESH_DEBUG_PRINTLN("UITask: double-click triggered");
#ifdef APRSPH_T114_UI
  return checkDisplayOn(c);
#else
  checkDisplayOn(c);
  return c;
#endif
}

char UITask::handleTripleClick(char c) {
  MESH_DEBUG_PRINTLN("UITask: triple click triggered");
#ifdef APRSPH_T114_UI
  if(curr==quick_messages || curr==aprsph_quick) return checkDisplayOn(KEY_SELECT);
#endif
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
