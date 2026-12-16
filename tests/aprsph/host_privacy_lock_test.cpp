#include "../../src/helpers/ui/aprsph/PrivacyLock.h"
#include <cassert>
using namespace AprsphPrivacy;
int main(){
  for(unsigned flags=0;flags<8;++flags)
    for(unsigned mode=0;mode<3;++mode)
      for(unsigned level=0;level<5;++level)
        assert(livePhoneProof(flags&1,flags&2,flags&4,mode,level)==(flags==7&&mode==1&&level>=3));
  for(unsigned i=0;i<32;++i)assert(completedBondProof(i&1,i&2,i&4,i&8,i&16)==(i==19));
  for(unsigned i=0;i<32;++i)assert(bondProof(i&1,i&2,i&4,i&8,i&16)==(i==19));
  assert(canBondUnlock(true,true,false,false,true));
  for(unsigned i=0;i<32;++i){bool c=i&1,l=i&2,f=i&4,m=i&8,b=i&16;assert(canBondUnlock(c,l,f,m,b)==(i==19));}
Config c{};assert(!enabled(c));c.version=1;assert(enabled(c)&&!valid(c));c.length=4;c.salt[0]=1;c.verifier[0]=1;assert(valid(c));c.version=2;assert(valid(c)&&screenOnly(c));c.version=1;assert(valid(c)&&!screenOnly(c));c.version=3;assert(valid(c)&&screenOnly(c)&&connectedHold(c));c.version=4;assert(!valid(c));c.version=1;c.length=9;assert(!valid(c));assert(validPIN("0000",4));assert(validPIN("12345678",8));assert(!validPIN("123",3));assert(!validPIN("123456789",9));assert(!validPIN("12a4",4));assert(delaySeconds(4)==0&&delaySeconds(5)==30&&delaySeconds(10)==300&&delaySeconds(15)==1800&&delaySeconds(20)==3600);assert(reached(10,0xfffffff0));assert(!reached(0xfffffff0,10));assert(autoSeconds(0)==60&&autoSeconds(4)==0);wipe(&c,sizeof(c));assert(!enabled(c));}
