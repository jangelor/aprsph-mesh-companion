#include "../../src/helpers/ui/aprsph/PrivacyTaps.h"
#include <cassert>
#include <initializer_list>
using AprsphPrivacy::PinTaps;
static void tick(PinTaps& t,bool p,unsigned now,bool on=true){assert(t.poll(p,now,on)==0);}
int main(){
  for(unsigned n=1;n<=11;++n){PinTaps t;tick(t,false,0);unsigned a=100;
    for(unsigned i=0;i<n;++i){tick(t,true,a);tick(t,true,a+30);tick(t,false,a+75);tick(t,false,a+105);a+=150;}
    assert(t.poll(false,a+500,true)==(n<=10?(int)n:(int)PinTaps::INVALID));}
  for(unsigned d: {900u,1900u}){PinTaps t;tick(t,false,0);tick(t,true,100);tick(t,true,130);tick(t,false,100+d);assert(t.poll(false,130+d,true)==(d==900?PinTaps::SUBMIT:PinTaps::MENU));}
  PinTaps t;tick(t,true,0);tick(t,true,1000);tick(t,false,1100);tick(t,false,1700);
  tick(t,true,1800,false);tick(t,true,1830,true);tick(t,false,1900);tick(t,false,1930);tick(t,false,2500);
}
