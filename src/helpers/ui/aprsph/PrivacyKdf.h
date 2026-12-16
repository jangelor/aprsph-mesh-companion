#pragma once
#include "PrivacyLock.h"
#include <SHA256.h>
namespace AprsphPrivacy {
// PBKDF2-HMAC-SHA256, one 32-byte block, lab iteration count. Not a vault.
static constexpr unsigned KDF_ROUNDS=4096;
inline void derive(const char* pin,unsigned len,const uint8_t salt[16],uint8_t out[32]){
  SHA256 hash;uint8_t first[20],u[32],next[32];memcpy(first,salt,16);first[16]=first[17]=first[18]=0;first[19]=1;
  hash.resetHMAC(pin,len);hash.update(first,sizeof(first));hash.finalizeHMAC(pin,len,u,32);memcpy(out,u,32);
  for(unsigned i=1;i<KDF_ROUNDS;++i){hash.resetHMAC(pin,len);hash.update(u,32);hash.finalizeHMAC(pin,len,next,32);for(unsigned j=0;j<32;++j)out[j]^=next[j];memcpy(u,next,32);}
  hash.clear();wipe(first,sizeof(first));wipe(u,sizeof(u));wipe(next,sizeof(next));
}
}
