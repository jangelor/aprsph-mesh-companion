#include "../../src/helpers/ui/aprsph/PrivacyRecord.h"
#include <cassert>
using namespace AprsphPrivacy;
int main(){
  Record a{};a.config.version=3;a.config.length=6;a.config.salt[0]=1;a.config.verifier[0]=1;
  a.blePin=123456;a.input=1;a.generation=1;a.checksum=recordChecksum(a);
  assert(recordValid(a));
  Record b=a;b.generation=2;b.config.failures=1;b.checksum=recordChecksum(b);
  assert(recordValid(b)&&!sameCredentials(a,b)&&selectRecord(true,a,true,b)==1);
  b.config.verifier[1]^=1;assert(!recordValid(b)&&selectRecord(true,a,false,b)==0);
  assert(selectRecord(false,a,false,b)==-1);
  b=a;b.generation=0;assert(newer(b.generation,0xffffffffUL));
  b.config=Config{};b.manual=0;b.generation=2;b.checksum=recordChecksum(b);
  assert(recordValid(b)&&!enabled(b.config)&&selectRecord(true,a,true,b)==1);
  b=a;b.generation=2;b.checksum=recordChecksum(b);assert(sameCredentials(a,b));
  assert(canBondUnlock(true,true,false,false,true));
  assert(!canBondUnlock(true,true,false,false,false));
  assert(!canBondUnlock(true,true,false,true,true));
}
