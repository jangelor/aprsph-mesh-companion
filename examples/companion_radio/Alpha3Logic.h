#pragma once
#include <stdint.h>
#include <string.h>
// Host-testable logic. All timers use unsigned elapsed time.
struct Alpha3Taps {
  bool raw=false, stable=false, held=false, initialized=false;
  uint8_t taps=0; uint32_t changed=0, down=0, released=0;
  enum { HOLD=6, DEBOUNCE=30, WINDOW=300, LONG=1000 };
  int poll(bool pressed,uint32_t now) {
    if(!initialized){initialized=true;raw=pressed;changed=now;}
    if(raw!=pressed){raw=pressed;changed=now;}
    if(raw!=stable && now-changed>=DEBOUNCE){stable=raw;if(stable){down=now;held=false;}else if(!held){if(taps<6)++taps;released=now;}}
    if(stable&&!held&&now-down>=LONG){held=true;const bool mixed=taps!=0;taps=0;return mixed?0:HOLD;}
    if(!stable&&!raw&&taps&&now-released>=WINDOW){int n=taps;taps=0;return n<=5?n:0;}
    return 0;
  }
};
struct Alpha3Signal {
  bool valid=false, paired=false; float up=0, down=0; uint32_t at=0;
  void sample(float d,float u,bool both,uint32_t now){valid=true;paired=both;down=d;up=u;at=now;}
  bool fresh(uint32_t now)const{return valid && now-at<600000u;}
  static unsigned bars(float snr){return snr>=5?4:snr>=0?3:snr>=-7?2:1;}
};
// Strict matching: each hop must match exactly one known identity to qualify;
// known companion-only and ambiguous prefixes never count as repeaters.
struct Alpha3PathEvidence {
  enum { NONE=0, RELAY_ONLY=1, REPEATER=2, UNKNOWN=3 };
  bool repeater=false, companion=false, unknown=false;
  void hop(unsigned matches,bool isRepeater,bool isCompanion){if(matches!=1)unknown=true;else if(isRepeater)repeater=true;else if(isCompanion)companion=true;else unknown=true;}
  uint8_t result()const{return repeater?REPEATER:unknown?UNKNOWN:companion?RELAY_ONLY:NONE;}
};
// Bounded channel queue. 2 low bits of MeshCore group text type allow 4 distinct
// wire payloads while retaining original visible text and timestamp. No new protocol.
template<unsigned HASH,unsigned DATA> struct Alpha3Groups {
  enum {CAP=3, LIMIT=3, EXPIRY=900000, ECHO=60000};
  struct Item {bool used=false, queued=false, heard=false;uint8_t attempt=0, evidence=0, hashes=0, txmask=0;uint16_t id=0;int channel=-1;uint32_t born=0,due=0;uint8_t key[32]={}, data[DATA]={}, hash[4][HASH]={};unsigned len=0;};
  Item items[CAP]={};bool enabled=true, any=false;uint16_t nextId=1;uint32_t confirmed=0,expired=0,full=0;
  static bool reached(uint32_t now,uint32_t then){return (int32_t)(now-then)>=0;}
  unsigned count()const{unsigned n=0;for(auto& i:items)n+=i.used;return n;}
  Item* find(uint16_t id){for(auto& i:items)if(i.used&&i.id==id)return &i;return nullptr;}
  Item* add(int channel,const uint8_t* key,const uint8_t* data,unsigned len,const uint8_t* hash,uint32_t now){if(!enabled||channel<0||len>DATA||len<5)return nullptr;for(auto& i:items)if(i.used&&i.channel==channel&&!memcmp(i.key,key,32)&&i.len==len&&!memcmp(i.data,data,len))return nullptr;for(auto& i:items)if(!i.used){i=Item{};do{i.id=nextId++;if(!nextId)nextId=1;}while(!i.id||find(i.id));i.used=true;i.channel=channel;memcpy(i.key,key,32);memcpy(i.data,data,len);i.len=len;i.born=now;allocated(i,hash,now);return &i;}full++;return nullptr;}
  void allocated(Item& i,const uint8_t* h,uint32_t now){if(i.hashes>=4)return;memcpy(i.hash[i.hashes++],h,HASH);i.queued=true;i.due=now+180000u;}
  void tx(const uint8_t* h,bool ok,uint32_t now){for(auto& i:items)if(i.used&&i.hashes&&i.queued&&!memcmp(i.hash[i.hashes-1],h,HASH)){i.queued=false;if(ok)i.txmask|=1u<<(i.hashes-1);i.due=now+(ok?ECHO+30000u*(i.attempt+1):30000u);}}
  bool echo(const uint8_t* h,uint8_t evidence){bool matched=false;for(auto& i:items)if(i.used)for(unsigned j=0;j<i.hashes;j++)if((i.txmask&(1u<<j))&&!memcmp(i.hash[j],h,HASH)){i.heard=true;i.evidence=evidence;if(evidence==Alpha3PathEvidence::REPEATER||(any&&evidence!=Alpha3PathEvidence::NONE)){i.used=false;confirmed++;matched=true;}break;}return matched;}
  void maintain(uint32_t now){for(auto& i:items)if(i.used){if(now-i.born>=EXPIRY){i.used=false;expired++;}else if(i.queued&&reached(now,i.due)){i.queued=false;i.due=now+30000u;}}}
  Item* ready(uint32_t now){maintain(now);if(!enabled)return nullptr;for(auto& i:items)if(i.used&&!i.queued&&i.attempt<LIMIT&&reached(now,i.due))return &i;return nullptr;}
  bool request(Item& i,uint32_t now){if(i.queued||i.attempt>=LIMIT)return false;i.due=now;return true;}
  const char* state(const Item& i,uint32_t now)const{if(!enabled)return "OFF";if(i.queued)return "QUEUED";if(i.attempt>=LIMIT)return "LIMIT";if(i.evidence==Alpha3PathEvidence::RELAY_ONLY)return "RELAY ONLY";if(i.evidence==Alpha3PathEvidence::UNKNOWN)return "UNKNOWN HOP";return reached(now,i.due)?"READY":"WAIT";}
};
