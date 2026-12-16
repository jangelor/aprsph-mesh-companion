#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
namespace AprsphPrivacy {
// Versioned single 52-byte preference value (104 hex characters).
struct Config {
  uint8_t version=0, length=0, failures=0, autoIndex=0;
  uint8_t salt[16]={}, verifier[32]={};
};
static_assert(sizeof(Config)==52,"privacy config layout");
inline void wipe(void* p,size_t n){volatile uint8_t* b=(volatile uint8_t*)p;while(n--)*b++=0;}
inline bool nonzero(const uint8_t* p,size_t n){uint8_t x=0;while(n--)x|=*p++;return x!=0;}
inline bool enabled(const Config& c){return c.version||c.length||c.failures||nonzero(c.salt,16)||nonzero(c.verifier,32);}
// Version 1 retains the original full privacy policy. Version 2 means screen only.
// The verifier, salt, retry count and serialized 52-byte layout are unchanged.
inline bool screenOnly(const Config& c){return c.version==2||c.version==3;}
inline bool connectedHold(const Config& c){return c.version==3;}
// A live MITM-secured connection with an existing bond, not fresh pairing.
inline bool bondProof(bool live,bool bonded,bool fresh,bool rejected,bool mitm){
  return live&&bonded&&!fresh&&!rejected&&mitm;
}
// A saved or successfully completed bond plus live authenticated encryption.
// Pairing in progress, mere radio connection, and unauthenticated encryption do not qualify.
inline bool completedBondProof(bool live,bool stored,bool pairing,bool rejected,bool mitm){
  return live&&stored&&!pairing&&!rejected&&mitm;
}
// Connected policy accepts a live MITM-authenticated phone session (including
// successful new pairing); raw radio presence or unauthenticated encryption is insufficient.
inline bool livePhoneProof(bool ready,bool live,bool queryOk,unsigned mode,unsigned level){
  return ready&&live&&queryOk&&mode==1&&level>=3;
}
inline bool canBondUnlock(bool connectedMode,bool locked,bool fault,bool manual,bool securedBond){
  return connectedMode&&locked&&!fault&&!manual&&securedBond;
}
inline bool valid(const Config& c){return (c.version>=1&&c.version<=3)&&c.length>=4&&c.length<=8&&c.autoIndex<6&&nonzero(c.salt,16)&&nonzero(c.verifier,32);}
inline bool validPIN(const char* p,unsigned n){if(!p||n<4||n>8)return false;for(unsigned i=0;i<n;++i)if(p[i]<'0'||p[i]>'9')return false;return true;}
inline bool equal(const uint8_t* a,const uint8_t* b,size_t n){uint8_t v=0;while(n--)v|=*a++^*b++;return v==0;}
inline unsigned delaySeconds(unsigned n){return n>=20?3600:n>=15?1800:n>=10?300:n>=5?30:0;}
inline unsigned autoSeconds(unsigned i){const unsigned s[]={60,120,300,900,0,30};return i<6?s[i]:60;}
inline bool reached(uint32_t now,uint32_t deadline){return (int32_t)(now-deadline)>=0;}
}
