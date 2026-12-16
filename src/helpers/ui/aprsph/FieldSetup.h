#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
namespace AprsphField {
struct RF { const char* label; uint32_t khz; float bw; uint8_t sf, cr; };
// Explicit community presets; selecting one does not establish spectrum authorization.
static constexpr RF presets[] = {{"Aus Mid",915075,125.0f,9,5},{"Aus Narrow",916575,62.5f,7,8}};
static constexpr unsigned presetCount=sizeof(presets)/sizeof(presets[0]);
inline unsigned band(uint32_t khz){return khz>=863000&&khz<=870000?1:khz>=902000&&khz<=928000?2:0;}
inline bool sameBand(uint32_t from,uint32_t to){return band(from)!=0&&band(from)==band(to);}
inline bool validRF(uint32_t khz,float bw,uint8_t sf,uint8_t cr){return band(khz)!=0&&(bw==62.5f||bw==125.0f||bw==250.0f||bw==500.0f)&&sf>=7&&sf<=12&&cr>=5&&cr<=8;}
inline bool validName(const char* s,size_t cap){
  if(!s||cap<2)return false;
  bool nonspace=false;
  for(size_t i=0;i<cap;++i){unsigned char c=s[i];if(!c)return nonspace;if(c<32||c>126)return false;if(c!=' ')nonspace=true;}
  return false;
}
inline int powerMax(bool v4,int boardMax){return v4&&boardMax>10?10:boardMax;}
inline int powerPreset(bool v4,int boardMax,unsigned idx){
  const int valuesV4[]={0,5,10}; const int valuesNRF[]={10,16,22};
  if(idx>2)return -100;
  int val=v4?valuesV4[idx]:valuesNRF[idx], cap=powerMax(v4,boardMax);
  return val>cap?cap:val;
}
inline bool validPower(bool v4,int boardMax,int dbm){return dbm>=-9&&dbm<=powerMax(v4,boardMax);}
}
