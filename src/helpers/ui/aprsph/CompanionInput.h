#pragma once

#include <stdint.h>
#include <string.h>
#include <stdio.h>

// APRSPH companion single-button input logic, extracted without changing
// Alpha 9.4.9 behavior. No hardware or display dependencies.
// This header owns UI-local static state: include it in exactly one UI
// translation unit per firmware target (or the standalone host test).
// Platform-specific edge capture remains in the UI adapter.

// Alpha 4: defer a tap sequence until the gap expires; never emit tap 4/5
// prematurely during a six-tap rotation. Seven or more taps are ignored.
class Alpha4Taps {
  bool raw=false, stable=false, held=false;
  uint8_t count=0;
  uint32_t changed=0, downAt=0, upAt=0;
public:
  enum { HOLD=100 };
  int poll(bool pressed,uint32_t now) {
    if(pressed!=raw){raw=pressed;changed=now;}
    if(raw!=stable && now-changed>=25U){
      stable=raw;
      if(stable){downAt=now;held=false;}
      else if(!held){if(count<7)++count;upAt=now;}
    }
    if(stable && raw && !held && now-downAt>=800U){
      held=true;count=0;return HOLD;
    }
    if(!stable && !raw && count && now-upAt>=350U){int n=count;count=0;return n<=6?n:0;}
    return 0;
  }
};
static Alpha4Taps aprsphTaps;
// Alpha 9.4.4: CW WPM and Farnsworth spacing; preserve character-only erase.
static char aprsphMorseDecode(const char* code){
  static const char* const codes[]={".-","-...","-.-.","-..",".","..-.","--.","....","..",".---","-.-",".-..","--","-.","---",".--.","--.-",".-.","...","-","..-","...-",".--","-..-","-.--","--..","-----",".----","..---","...--","....-",".....","-....","--...","---..","----.",".-.-.-","--..--","..--..","-.-.--","-..-.",".----.","-....-","---...","-.--.","-.--.-",".-..-.","-.-.-.",".--.-.","-...-",".-.-.","..--.-","...-..-"};
  static const char chars[]="abcdefghijklmnopqrstuvwxyz0123456789.,?!/'-:()\";@=+_$";
  for(unsigned i=0;i<sizeof(codes)/sizeof(codes[0]);++i)if(!strcmp(code,codes[i]))return chars[i];
  return 0;
}
struct AprsphMorseTiming { unsigned dotLimit, gap, wordGap, debounce; const char* name; };
static const AprsphMorseTiming morseTiming[]={{350,1200,4500,20,"Slow"},{250,850,3500,15,"Normal"},{180,600,2800,10,"Fast"}};
static constexpr unsigned MORSE_TOOLS_MS=1500, MORSE_ERASE_MS=2500, MORSE_FIRST_REPEAT_MS=700, MORSE_REPEAT_MS=300;
// Classic profiles remain available. New default: 12 WPM characters, 8 WPM spacing.
static const unsigned morseWpms[]={5,8,10,12,15,18,20,25,30};
static constexpr unsigned MORSE_SPEED_COUNT=3+sizeof(morseWpms)/sizeof(morseWpms[0]);
static unsigned aprsphMorseSpeed=6; // 12 WPM default; saved higher speeds remain selectable.
static unsigned aprsphMorseFarnsworth=8; // 0 = standard spacing; clamped to character WPM.
static unsigned aprsphMorseWpm(){return aprsphMorseSpeed<3?0:morseWpms[aprsphMorseSpeed-3];}
static unsigned aprsphMorseEffective(){unsigned c=aprsphMorseWpm();return aprsphMorseFarnsworth&&aprsphMorseFarnsworth<c?aprsphMorseFarnsworth:c;}
static unsigned aprsphMorseGapUnit(unsigned c,unsigned e){
  // PARIS: 31 element units at character speed, 19 spacing units at effective speed.
  // Round to nearest millisecond, without floating point or intermediate truncation.
  if(!c)return 0;if(!e||e>c)e=c;
  return (60000U*c-37200U*e+19U*c*e/2U)/(19U*c*e);
}
static bool aprsphMorseRhythm=true; // Default for new preferences; explicit WPM remains available.
static AprsphMorseTiming aprsphMorseTimingBase(){
  if(aprsphMorseSpeed<3)return morseTiming[aprsphMorseSpeed];
  unsigned c=aprsphMorseWpm(),dit=(1200U+c/2U)/c,unit=aprsphMorseGapUnit(c,aprsphMorseEffective());
  // Thresholds halfway between ideal dits/dahs and element/letter gaps.
  // Word gap is nominal here; the separate setting can relax it.
  unsigned debounce=dit/6U;if(debounce<5)debounce=5;if(debounce>20)debounce=20;
  return {2U*dit,(dit+3U*unit)/2U,7U*unit,debounce,"CW"};
}
static AprsphMorseTiming aprsphMorseTiming(){
  auto t=aprsphMorseTimingBase();
  if(aprsphMorseRhythm)t.gap+=t.gap/4U;
  return t;
}
// Relative timing is only used for an unambiguous two-cluster character.
// No adaptive control commands; single symbols and uniform runs use WPM.
static bool aprsphRhythmCode(const uint16_t* lengths,unsigned n,unsigned nominal,char* out){
  if(!aprsphMorseRhythm||n<2||n>7)return false;
  uint16_t sorted[7];
  for(unsigned i=0;i<n;++i){unsigned j=i;while(j&&sorted[j-1]>lengths[i]){sorted[j]=sorted[j-1];--j;}sorted[j]=lengths[i];}
  unsigned split=0;
  for(unsigned i=1;i<n;++i){
    if(!sorted[i-1]||sorted[i]*100U<sorted[i-1]*200U)continue;
    // Each cluster must itself be reasonably uniform (<= 1.6:1).
    if(sorted[i-1]*100U>sorted[0]*160U||sorted[n-1]*100U>sorted[i]*160U)continue;
    if(split)return false; // ambiguous multiple splits
    split=i;
  }
  if(!split)return false;
  unsigned cut=(sorted[split-1]+sorted[split])/2U;
  // Stay anchored to the chosen WPM. Don't reinterpret wildly different holds.
  if(cut*100U<nominal*55U||cut*100U>nominal*160U||sorted[split-1]>=nominal*13U/10U||sorted[split]<nominal*6U/10U)return false;
  for(unsigned i=0;i<n;++i)out[i]=lengths[i]<cut?'.':'-';
  out[n]=0;
  return aprsphMorseDecode(out)!=0;
}
static void aprsphMorseSpeedLabel(char* b,unsigned n){
  if(aprsphMorseSpeed<3)snprintf(b,n,"%s",morseTiming[aprsphMorseSpeed].name);
  else if(aprsphMorseEffective()==aprsphMorseWpm())snprintf(b,n,"%u WPM",aprsphMorseWpm());
  else snprintf(b,n,"%u/%u WPM",aprsphMorseWpm(),aprsphMorseEffective());
}
static void aprsphMorseNextFarnsworth(){
  unsigned c=aprsphMorseWpm();if(!c)return;
  for(unsigned v:morseWpms)if(v>aprsphMorseFarnsworth&&v<c){aprsphMorseFarnsworth=v;return;}
  aprsphMorseFarnsworth=0;
}
static unsigned aprsphMorseCase=0; // Sentence, CAPS, lower.
static bool aprsphMorseAutoSpace=true;
static unsigned aprsphMorseWordChoice=0; // 0 = speed profile default.
static const unsigned morseWordGaps[]={0,1600,2000,2400,2800,3500,4500,5000,6000,8000,10000};
static constexpr unsigned MORSE_WORD_CHOICES=1+sizeof(morseWordGaps)/sizeof(morseWordGaps[0]);
// Menu position is separate from the stable action IDs used by the handler.
// Keep action IDs stable; separate frequent actions from configuration.
static constexpr unsigned morseControlOrder[]={0,3,16,17,5,6,7};
static constexpr unsigned morseSettingsOrder[]={15,8,12,10,11,9,13,18};
static constexpr unsigned morseEditOrder[]={1,2,14,4,18};
static constexpr unsigned MORSE_CTRL_COUNT=sizeof(morseControlOrder)/sizeof(morseControlOrder[0]);
static constexpr unsigned MORSE_SETTINGS_COUNT=sizeof(morseSettingsOrder)/sizeof(morseSettingsOrder[0]);
static constexpr unsigned MORSE_EDIT_COUNT=sizeof(morseEditOrder)/sizeof(morseEditOrder[0]);
static constexpr unsigned morseControlAction(unsigned pos){return morseControlOrder[pos];}
static constexpr unsigned morseSettingsAction(unsigned pos){return morseSettingsOrder[pos];}
static constexpr unsigned morseEditAction(unsigned pos){return morseEditOrder[pos];}
static bool aprsphMorseLive=true; // Live through 15 WPM; selectable letter-only feedback.
static unsigned aprsphMorseWordGap(){
  const auto t=aprsphMorseTiming();
  unsigned g=t.wordGap;
  if(aprsphMorseWordChoice==0){if(aprsphMorseWpm()&&g<3500)g=3500;}
  else if(aprsphMorseWordChoice<MORSE_WORD_CHOICES-1)g=morseWordGaps[aprsphMorseWordChoice];
  // Last option uses nominal CW timing. Never allow a word gap before a letter gap.
  return g>t.gap?g:t.gap+1;
}
// A pending gap is only committed on the next printable character, never on idle.
class AprsphMorseWordSpace {
  bool pending=false;
public:
  void clear(){pending=false;}
  bool ready()const{return pending;}
  void mark(const char* text,unsigned len,unsigned capacity){
    pending=aprsphMorseAutoSpace && len && len+1<capacity && text[len-1]!=' ' && text[len-1]!='(';
  }
  bool take(char next,unsigned len,unsigned capacity){
    bool insert=pending && len+1<capacity && !strchr(" .,?!:;)'",next);
    clear();return insert;
  }
};
static const char* const morseCaseNames[]={"Sentence","CAPS","lower"};
class AprsphMorseKey {
  bool strictPIN=false;
  bool armed=false,raw=false,stable=false,accept=false,wordArmed=false,erasing=false;
  uint32_t changed=0,down=0,up=0,lastErase=0;
  char code[13]={}, lastCode[13]={}, rhythmCode[13]={}; uint16_t lengths[12]={}; unsigned n=0; bool extra=false, overflow=false, toolsCue=false, firstRepeat=false;
  int lastValue=0; bool lastExtra=false;
  void clearCode(){n=0;code[0]=rhythmCode[0]=0;extra=overflow=false;}
  void updateRhythm(){
    rhythmCode[0]=0;
    if(strictPIN||extra||overflow||n<2||!strcmp(code,"..--")||!strcmp(code,"...-.-")||!strcmp(code,"...---...")||(n>=6&&strspn(code,".")==n))return;
    if(!aprsphRhythmCode(lengths,n,aprsphMorseTiming().dotLimit,rhythmCode))rhythmCode[0]=0;
  }
  const char* interpreted()const{return rhythmCode[0]?rhythmCode:code;}
  int startErase(uint32_t now){clearCode();lastCode[0]=0;lastValue=0;lastExtra=false;wordArmed=false;erasing=true;firstRepeat=true;lastErase=now;return ERASE;}
public:
  enum { CONTROL=256, INVALID=257, DOWN=258, ERASE=259, SYMBOL=260, WORD_GAP=261, RELEASE=262, TOOLS_CUE=263 };
  void reset(){bool strict=strictPIN;*this=AprsphMorseKey();strictPIN=strict;}
  void setStrictPIN(){strictPIN=true;reset();}
  const char* pending()const{return code;}
  bool more()const{return n>8||extra;}
  bool deleting()const{return erasing;}
  bool deferFrame()const{return n!=0 && (!aprsphMorseLive || aprsphMorseWpm()>15);}
  bool releaseForTools()const{return stable&&raw&&accept&&toolsCue&&!erasing;}
  const char* visibleCode()const{return n?interpreted():lastCode;}
  bool visibleMore()const{return n?more():lastExtra;}
  int visibleValue()const{return n?preview():lastValue;}
  bool showingLast()const{return !n&&lastCode[0];}
  int preview()const{
    if(!n)return 0;
    if(strictPIN){
      if(overflow||extra||n!=5)return INVALID;
      const char c=aprsphMorseDecode(code);return c>='0'&&c<='9'?c:INVALID;
    }
    if(!overflow&&!extra){
      if(!strcmp(code,"..--"))return ' ';
      if(!strcmp(code,"...-.-"))return CONTROL; // SK retains its tools mapping.
      const char ch=aprsphMorseDecode(interpreted());if(ch)return ch;
      // Recognize the nine-element SOS prosign as reserved, not a deletion or a send.
      if(!strcmp(code,"...---..."))return INVALID;
    }
    if(n>=6 && strspn(code,".")==n && !overflow)return ERASE;
    // Fuzzy error signal: unmatched sequences of 7+ elements erase once.
    // Valid punctuation and reserved SOS are evaluated above.
    if(n>=7)return ERASE;
    return INVALID;
  }
  int commit(){int result=preview();if(n){memcpy(lastCode,interpreted(),sizeof(lastCode));lastExtra=more();lastValue=result;}clearCode();wordArmed=result>32 && result<128;return result;}

  // Wake presses are consumed. Time edges before debounce to avoid shifting thresholds.
  int poll(bool pressed,uint32_t now,bool screenOn){
    if(!armed){if(!pressed){armed=true;raw=stable=false;changed=now;}return 0;}
    const auto timing=aprsphMorseTiming();
    if(pressed!=raw){raw=pressed;changed=now;
      if(raw&&!stable&&n&&now-up>=timing.gap)return commit();}
    if(wordArmed&&!stable&&!n&&(uint32_t)((raw?changed:now)-up)>=aprsphMorseWordGap()){
      wordArmed=false;if(aprsphMorseAutoSpace)return WORD_GAP;
    }
    if(raw!=stable && now-changed>=timing.debounce){stable=raw;
      if(stable){wordArmed=false;down=changed;accept=screenOn;erasing=false;toolsCue=false;return DOWN;}
      if(!accept)return RELEASE;
      const unsigned duration=changed-down;up=changed;
      if(erasing){erasing=false;return RELEASE;}
      if(duration>=MORSE_ERASE_MS){int ev=startErase(now);erasing=false;return ev;}
      if(duration>=MORSE_TOOLS_MS)return CONTROL;
      const char symbol=duration<timing.dotLimit?'.':'-';
      if(n>=sizeof(code)-1){rhythmCode[0]=0;extra=true;if(symbol!='.'||strspn(code,".")!=n)overflow=true;return SYMBOL;}
      lengths[n]=duration;code[n++]=symbol;code[n]=0;updateRhythm();
      return SYMBOL;
    }
    // Never catch up missed repeats in a burst. No repeat on raw release or wake-only press.
    if(stable&&raw&&accept){
      if(!erasing&&now-down>=MORSE_ERASE_MS)return startErase(now);
      if(erasing&&now-lastErase>=(firstRepeat?MORSE_FIRST_REPEAT_MS:MORSE_REPEAT_MS)){firstRepeat=false;lastErase=now;return ERASE;}
      if(!erasing&&!toolsCue&&now-down>=MORSE_TOOLS_MS){toolsCue=true;return TOOLS_CUE;}
    }
    if(!raw&&!stable&&n&&now-up>=timing.gap)return commit();
    return 0;
  }
};
// Replay captured physical edges against the existing decoder's timebase.
class AprsphMorseReplay {
  bool level=false; uint32_t at=0;
public:
  void reset(bool pressed,uint32_t now){level=pressed;at=now;}
  bool pressed()const{return level;}
  template<class F> bool advance(uint32_t now,F& f){
    if((int32_t)(now-at)<0)return true; // stale/duplicate timestamp
    at=now;return f(level,now);
  }
  template<class F> bool edge(bool pressed,uint32_t now,F& f){
    if((int32_t)(now-at)<0)return true;
    if(pressed==level)return advance(now,f);
    if(!advance(now!=at?now-1:now,f))return false;
    level=pressed;at=now;return f(level,now);
  }
};
// Only six byte-sized settings in the existing named preferences; no message journal.
template<class P> static void aprsphLoadMorsePrefs(const P& p){
  aprsphMorseSpeed=p.ap_m_speed<MORSE_SPEED_COUNT?p.ap_m_speed:6;
  aprsphMorseFarnsworth=8;
  if(!p.ap_m_farn)aprsphMorseFarnsworth=0;
  else for(unsigned v:morseWpms)if(v==p.ap_m_farn)aprsphMorseFarnsworth=v;
  aprsphMorseCase=p.ap_m_case<3?p.ap_m_case:0;
  aprsphMorseAutoSpace=p.ap_m_space<=1?p.ap_m_space!=0:true;
  aprsphMorseWordChoice=p.ap_m_gap<MORSE_WORD_CHOICES?p.ap_m_gap:0;
  aprsphMorseLive=p.ap_m_live<=1?p.ap_m_live!=0:true;
  aprsphMorseRhythm=p.ap_m_rhythm!=0;
}
template<class P> static void aprsphStoreMorsePrefs(P& p){
  p.ap_m_speed=aprsphMorseSpeed;p.ap_m_farn=aprsphMorseFarnsworth;
  p.ap_m_case=aprsphMorseCase;p.ap_m_space=aprsphMorseAutoSpace;
  p.ap_m_gap=aprsphMorseWordChoice;p.ap_m_live=aprsphMorseLive;p.ap_m_rhythm=aprsphMorseRhythm;
}
