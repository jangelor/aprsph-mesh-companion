#include "../../src/helpers/ui/aprsph/FieldSetup.h"
#include <cassert>
#include <cstdio>
int main(){
  using namespace AprsphField;
  assert(validName("DV2XXR T114",32));
  assert(!validName("",32));assert(!validName("   ",32));assert(!validName("abc\n",32));
  assert(!validName("abc\xC3\xA9",32));
  char max[32];memset(max,'A',31);max[31]=0;assert(validName(max,32));
  max[31]='A';assert(!validName(max,32));assert(!validName(nullptr,32));
  assert(presetCount==2);
  assert(presets[0].khz==915075&&presets[0].bw==125&&presets[0].sf==9&&presets[0].cr==5);
  assert(presets[1].khz==916575&&presets[1].bw==62.5f&&presets[1].sf==7&&presets[1].cr==8);
  for(unsigned i=0;i<3;++i){assert(validPower(false,22,powerPreset(false,22,i)));assert(validPower(true,22,powerPreset(true,22,i)));}
  assert(powerPreset(false,22,0)==10&&powerPreset(false,22,1)==16&&powerPreset(false,22,2)==22);
  assert(powerPreset(true,22,0)==0&&powerPreset(true,22,1)==5&&powerPreset(true,22,2)==10);
  assert(powerPreset(false,14,2)==14&&powerPreset(true,5,2)==5);
  assert(validPower(true,22,-9)&&!validPower(true,22,-10)&&!validPower(true,22,11));
  assert(!validPower(false,22,23)&&!validPower(false,22,powerPreset(false,22,3)));
  puts("Field Setup policy tests passed");
}
