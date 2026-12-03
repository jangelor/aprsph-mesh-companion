#pragma once
#include <stdint.h>
#include <string.h>
#include <stdio.h>
// Experimental RAM-only DM outbox. No storage, RF or protocol dependencies.
class OutboxV056 {
public:
  enum { CAP=6, TEXT=158, LIMIT=6, EXTRA=2, HISTORY=6 }; // retries in addition to ordinary app sends
  struct Item { bool used, flood, manual, heard; uint8_t retries, attempt, nacks; uint16_t id; uint32_t timestamp, born, due, appAck, heardAt, acks[4]; uint8_t key[32]; char text[TEXT+1]; };
  Item items[CAP] = {};
  struct Receipt { uint16_t id; uint8_t retries; uint8_t key[32]; uint32_t timestamp, ackEpoch, delayMs; };
  Receipt history[HISTORY] = {};
  uint8_t historyNext=0, historyCount=0;
  // Heartbeat is RAM-only and explicitly enabled, never flood.
  uint32_t heartbeatMs=0, heartbeatDue=0, heartbeatSent=0;
  void setHeartbeat(uint32_t seconds,uint32_t now) { heartbeatMs=seconds*1000u; heartbeatDue=now+heartbeatMs; }
  bool heartbeatReady(uint32_t now) const {return heartbeatMs && reached(now,heartbeatDue) && (!gated || reached(now,notBefore));}
  void heartbeatResult(bool sent,uint32_t now,uint32_t jitter) {if(sent) {heartbeatSent++;heartbeatDue=now+heartbeatMs+jitter; gate(now,15000u);}else heartbeatDue=now+30000u;}
  const Receipt* receipt(unsigned newest) const { return newest<historyCount?&history[(historyNext+HISTORY-1-newest)%HISTORY]:nullptr; }
  uint32_t waitMs(const Item& i,uint32_t now) const {if(i.attempt>=254||i.retries>=LIMIT+EXTRA||(i.retries>=LIMIT&&!i.manual))return 0;uint32_t d=reached(now,i.due)?0:i.due-now;uint32_t g=(!gated||reached(now,notBefore))?0:notBefore-now;return d>g?d:g;}
  const char* state(const Item& i,uint32_t now,bool busy) const {if(!enabled)return "OFF";if(paused)return "PAUSED";if(i.retries>=LIMIT+EXTRA || (i.retries>=LIMIT && !i.manual))return "LIMIT";if(i.attempt>=254)return "LIMIT";if(busy)return "RADIO BUSY";if(gated&&!reached(now,notBefore))return "COOLDOWN";return reached(now,i.due)?"READY":"WAIT";}

  bool paused=false, enabled=true;
  uint16_t nextId=1;
  uint32_t notBefore=0, full=0, expired=0, delivered=0;
  bool gated=false;
  static bool reached(uint32_t now,uint32_t then){return (int32_t)(now-then)>=0;}
  static bool eligible(const char* s){return s && strlen(s)>0 && strlen(s)<=TEXT;}
  static uint32_t wait(uint8_t n){static const uint32_t delays[]={60000,120000,300000,900000,1800000,3600000,7200000};return delays[n>6?6:n];}
  int count() const {int n=0;for(const auto &i:items)n+=i.used;return n;}
  Item* find(uint16_t id){for(auto &i:items)if(i.used && i.id==id)return &i;return nullptr;}
  Item* match(const uint8_t* key,uint32_t ts,const char* text){for(auto &i:items)if(i.used && i.timestamp==ts && !memcmp(i.key,key,32)&& !strcmp(i.text,text))return &i;return nullptr;}
  bool idTaken(const Item& item) const { for(const auto &x:items) if(&x!=&item && x.used && x.id==item.id) return true; return false; }
  void remember(Item& i,uint32_t a){if(!a)return;for(unsigned j=0;j<i.nacks;j++)if(i.acks[j]==a)return;if(i.nacks<4)i.acks[i.nacks++]=a;}
  void gate(uint32_t now,uint32_t delay){notBefore=now+delay;gated=true;}
  void sent(const uint8_t* key,uint32_t ts,uint8_t attempt,const char* text,uint32_t ack,uint32_t timeout,uint32_t now){
    gate(now,timeout+15000u);
    if(!enabled || !eligible(text)||!ack)return;
    Item* i=match(key,ts,text);
    if(!i){for(auto &x:items)if(!x.used){i=&x;break;}if(!i){full++;return;}*i=Item{};i->used=true;do { i->id=nextId++; if(!nextId)nextId=1; } while(!i->id || idTaken(*i));i->timestamp=ts;i->born=now;memcpy(i->key,key,32);strcpy(i->text,text);}
    if(attempt>i->attempt) i->attempt=attempt;
    i->appAck=ack;remember(*i,ack);i->due=now+timeout+wait(i->retries);
  }
  Item* ack(uint32_t a){if(!a)return nullptr;Item* hit=nullptr;for(auto &i:items)if(i.used)for(unsigned j=0;j<i.nacks;j++)if(i.acks[j]==a){if(hit && hit!=&i)return nullptr;hit=&i;}return hit;}
  void complete(Item& i,uint32_t now=0,uint32_t epoch=0){
    Receipt& r=history[historyNext];r.id=i.id;r.retries=i.retries;memcpy(r.key,i.key,32);r.timestamp=i.timestamp;r.ackEpoch=epoch;r.delayMs=now-i.born;
    historyNext=(historyNext+1)%HISTORY;if(historyCount<HISTORY)historyCount++;i.used=false;delivered++;
  }
  void activity(const uint8_t* key,uint32_t now){for(auto &i:items)if(i.used && !memcmp(key,i.key,32)){i.heard=true;i.heardAt=now;if(i.retries<LIMIT && !reached(now+5000u,i.due))i.due=now+5000u;}}
  void maintain(uint32_t now){for(auto &i:items)if(i.used && (uint32_t)(now-i.born)>=86400000u){i.used=false;expired++;}}
  Item* ready(uint32_t now){maintain(now);if(paused||!enabled||(gated&&!reached(now,notBefore)))return nullptr;for(auto &i:items)if(i.used && (i.retries<LIMIT || (i.manual && i.retries<LIMIT+EXTRA)) && i.attempt<254 && reached(now,i.due))return &i;return nullptr;}
  void retryResult(Item& i,bool success,uint32_t ack,uint32_t timeout,uint32_t now){if(success){++i.retries;++i.attempt;i.manual=false;remember(i,ack);i.flood=false;i.due=now+timeout+wait(i.retries);gate(now,timeout+30000u);}else{i.due=now+60000u;gate(now,30000u);}}
  bool request(uint16_t id,bool flood,uint32_t now){auto i=find(id);if(!i||i->retries>=LIMIT+EXTRA||i->attempt>=254)return false;i->manual=true;i->flood=flood;i->due=now;return true;}
};
