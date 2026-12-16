#pragma once
#include "PrivacyLock.h"
namespace AprsphPrivacy {
// Local storage integrity check only, not an authentication or encryption tag.
// Two alternating records avoid destroying the last verified record on a failed write.
struct Record {
  uint32_t magic=0x41505331UL, generation=0;
  Config config{};
  uint32_t blePin=0;
  uint8_t input=0, manual=0, reserved[2]={};
  uint32_t checksum=0;
};
static_assert(sizeof(Record)==72 && offsetof(Record,checksum)==68,"credential record layout");
inline uint32_t recordChecksum(const Record& r){
  const uint8_t* p=reinterpret_cast<const uint8_t*>(&r);
  uint32_t h=2166136261UL;
  for(size_t i=0;i<offsetof(Record,checksum);++i){h^=p[i];h*=16777619UL;}
  return h;
}
inline bool recordValid(const Record& r){
  return r.magic==0x41505331UL && r.checksum==recordChecksum(r) &&
    (valid(r.config)||!enabled(r.config)) && r.blePin<=999999 && r.input<=2 && r.manual<=1;
}
inline bool newer(uint32_t a,uint32_t b){return a!=b && uint32_t(a-b)<0x80000000UL;}
inline bool sameCredentials(const Record& a,const Record& b){
  return memcmp(&a.config,&b.config,sizeof(Config))==0 && a.blePin==b.blePin && a.input==b.input && a.manual==b.manual;
}
inline int selectRecord(bool aValid,const Record& a,bool bValid,const Record& b){
  return aValid?(bValid&&newer(b.generation,a.generation)?1:0):(bValid?1:-1);
}
}
