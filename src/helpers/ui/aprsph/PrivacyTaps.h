#pragma once
#include <stdint.h>
namespace AprsphPrivacy {
class PinTaps {
  bool armed=false,raw=false,stable=false,accept=false;
  unsigned count=0;
  uint32_t changed=0,down=0,up=0;
public:
  enum { SUBMIT=20, MENU=21, INVALID=22 };
  void reset(){*this=PinTaps();}
  int poll(bool pressed,uint32_t now,bool screenOn){
    if(!armed){if(!pressed){armed=true;changed=now;}return 0;}
    if(pressed!=raw){raw=pressed;changed=now;if(raw&&!stable)accept=screenOn;}
    if(raw!=stable&&now-changed>=25U){
      stable=raw;
      if(stable){down=changed;if(!accept)count=0;}
      else if(accept){
        const uint32_t duration=changed-down;up=changed;
        if(duration>=800U){
          // Do not submit if a previous tap group hasn't settled.
          if(count){const unsigned n=count;count=0;return n<=10?(int)n:(int)INVALID;}
          return duration>=1800U?MENU:SUBMIT;
        }
        if(count<11)++count;
      }
    }
    if(!raw&&!stable&&count&&now-up>=500U){unsigned n=count;count=0;return n<=10?(int)n:(int)INVALID;}
    return 0;
  }
};
}
