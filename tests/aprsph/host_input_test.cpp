#include <cstdint>
#include <cstring>
#include <cassert>
#include <iostream>
#include <string>
#include <cstdio>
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
  bool armed=false,raw=false,stable=false,accept=false,wordArmed=false,erasing=false;
  uint32_t changed=0,down=0,up=0,lastErase=0;
  char code[13]={}, lastCode[13]={}, rhythmCode[13]={}; uint16_t lengths[12]={}; unsigned n=0; bool extra=false, overflow=false, toolsCue=false, firstRepeat=false;
  int lastValue=0; bool lastExtra=false;
  void clearCode(){n=0;code[0]=rhythmCode[0]=0;extra=overflow=false;}
  void updateRhythm(){
    rhythmCode[0]=0;
    if(extra||overflow||n<2||!strcmp(code,"..--")||!strcmp(code,"...-.-")||!strcmp(code,"...---...")||(n>=6&&strspn(code,".")==n))return;
    if(!aprsphRhythmCode(lengths,n,aprsphMorseTiming().dotLimit,rhythmCode))rhythmCode[0]=0;
  }
  const char* interpreted()const{return rhythmCode[0]?rhythmCode:code;}
  int startErase(uint32_t now){clearCode();lastCode[0]=0;lastValue=0;lastExtra=false;wordArmed=false;erasing=true;firstRepeat=true;lastErase=now;return ERASE;}
public:
  enum { CONTROL=256, INVALID=257, DOWN=258, ERASE=259, SYMBOL=260, WORD_GAP=261, RELEASE=262, TOOLS_CUE=263 };
  void reset(){*this=AprsphMorseKey();}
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
// The T114 user switch is active-low. ISR only records level and RTC1 counter.
// The framework sets GPIOTE priority 3; do not call any FreeRTOS APIs here.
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
struct Sim {
 AprsphMorseKey k; uint32_t t=0; int last=0;
 void wait(bool v,unsigned d,bool on=true){for(unsigned i=0;i<d;i+=5){t+=5;int ev=k.poll(v,t,on);if(ev&&ev!=AprsphMorseKey::DOWN&&ev!=AprsphMorseKey::SYMBOL&&ev!=AprsphMorseKey::WORD_GAP&&ev!=AprsphMorseKey::RELEASE)last=ev;}}
 void begin(){wait(false,50);}
 void symbol(char ch){wait(true,ch=='.'?100:350);wait(false,100);}
 void code(const char* p,int expected){last=0;for(;*p;++p)symbol(*p);wait(false,1300);assert(last==expected);assert(!*k.pending());}
};
int oldTests(){
 assert(aprsphMorseDecode(".-")=='a');assert(aprsphMorseDecode(".--")=='w');assert(aprsphMorseDecode(".-.")=='r');assert(aprsphMorseDecode("....")=='h');assert(aprsphMorseDecode("-----")=='0');assert(aprsphMorseDecode("--..--")==',');
 Sim s;s.begin();s.code("....",'h');s.code(".",'e');s.code(".-..",'l');s.code(".-..",'l');s.code("---",'o');s.code("..--",' ');s.code("........",AprsphMorseKey::ERASE);s.code("...-.-",AprsphMorseKey::CONTROL);s.code(".....",'5');s.code("......",AprsphMorseKey::ERASE);s.code(".......",AprsphMorseKey::ERASE);s.code("............",AprsphMorseKey::ERASE);s.code("........-",AprsphMorseKey::ERASE);s.code(".--.-.",'@');s.code("..--.-",'_');
 s.last=0;s.wait(true,1550);s.wait(false,100);assert(s.last==AprsphMorseKey::CONTROL);
 Sim wake;wake.begin();wake.wait(true,100,false);wake.wait(false,100);wake.wait(false,1000);assert(!wake.last&&!*wake.k.pending());wake.code(".",'e');
 Sim entered;entered.wait(true,1000);entered.wait(false,100);assert(!entered.last&&!*entered.k.pending());entered.code("-",'t');
 for(unsigned speed=0;speed<3;++speed){aprsphMorseSpeed=speed;Sim v;v.begin();v.code(".....",'5');v.code("......",AprsphMorseKey::ERASE);v.code(".-",'a');v.code("--..--",',');}
 aprsphMorseSpeed=1;
 for(int n=1;n<=7;n++){Alpha4Taps k;uint32_t t=0;int event=0;auto poll=[&](bool v,unsigned d){for(unsigned i=0;i<d;i+=5){t+=5;int ev=k.poll(v,t);if(ev){assert(!event);event=ev;}}}; for(int i=0;i<n;i++){poll(true,100);poll(false,100);assert(event==0);}poll(false,400);assert(event==(n<=6?n:0));}
 return 0;
}

struct Words {
 AprsphMorseKey k; AprsphMorseWordSpace space; uint32_t t=0; std::string text; unsigned gaps=0;
 void event(int ev){
  if(ev==AprsphMorseKey::WORD_GAP){++gaps;space.mark(text.c_str(),text.size(),60);}
  else if(ev==AprsphMorseKey::ERASE){space.clear();if(!text.empty())text.pop_back();}
  else if(ev==' '){space.clear();if(!text.empty()&&text.back()!=' '&&text.size()<60)text+=' ';}
  else if(ev>0&&ev<128){if(space.take(ev,text.size(),60))text+=' ';if(text.size()<60)text+=(char)ev;}
 }
 void wait(bool v,unsigned d,bool on=true){for(unsigned i=0;i<d;i+=5){t+=5;event(k.poll(v,t,on));}}
 void code(const char* p){for(;*p;++p){wait(true,*p=='.'?100:400);wait(false,100);}wait(false,morseTiming[aprsphMorseSpeed].gap);}
};
int main(){
 assert(aprsphMorseRhythm);aprsphMorseRhythm=false; // Existing fixed timing tests.
 aprsphMorseSpeed=1;oldTests();
 for(unsigned speed=0;speed<3;++speed){aprsphMorseSpeed=speed;aprsphMorseWordChoice=0;Words w;w.wait(false,50);w.code("....");w.code("..");assert(w.text=="hi"&&!w.space.ready());w.wait(false,aprsphMorseWordGap());assert(w.text=="hi"&&w.space.ready()&&w.gaps==1);w.wait(false,10000);assert(w.gaps==1);w.code("-");assert(w.text=="hi t");w.wait(false,aprsphMorseWordGap());w.code(".-.-.-");assert(w.text=="hi t.");w.wait(false,aprsphMorseWordGap());w.code("..--");assert(w.text=="hi t. ");w.wait(false,10000);w.code(".");assert(w.text=="hi t. e");w.wait(false,aprsphMorseWordGap());w.code("......");assert(w.text=="hi t. "&&!w.space.ready());}
 aprsphMorseSpeed=1;aprsphMorseAutoSpace=false;Words off;off.wait(false,50);off.code(".");off.wait(false,5000);off.code("-");assert(off.text=="et"&&off.gaps==0);
 aprsphMorseAutoSpace=true;aprsphMorseWordChoice=7;Words custom;custom.wait(false,50);custom.code(".");custom.wait(false,2200);assert(!custom.space.ready());custom.wait(false,3000);assert(custom.space.ready());custom.code("-");assert(custom.text=="e t");
 AprsphMorseWordSpace p;p.mark("",0,60);assert(!p.ready());p.mark("(",1,60);assert(!p.ready());p.mark(std::string(59,'a').c_str(),59,60);assert(!p.ready());p.mark(std::string(58,'a').c_str(),58,60);assert(p.take('b',58,60));assert(!p.ready());
 aprsphMorseWordChoice=0;Words late;late.wait(false,50);late.wait(true,100);late.wait(false,100);late.t+=3800;late.event(late.k.poll(true,late.t,true));late.wait(true,100);late.wait(false,100);late.wait(false,900);assert(late.text=="e e");
 // Repeated deletion, menu boundary, reserved codes, and rapid edges.
 aprsphMorseSpeed=1;Words hold;hold.wait(false,50);hold.text="abcdef";
 hold.wait(true,2400);assert(hold.text=="abcdef");hold.wait(true,150);assert(hold.text=="abcde");hold.wait(true,500);assert(hold.text=="abcde");hold.wait(true,200);assert(hold.text=="abcd");hold.wait(true,300);assert(hold.text=="abc");hold.wait(false,100);hold.wait(false,4000);assert(hold.text=="abc");
 hold.wait(true,5000);assert(hold.text.empty());hold.wait(false,100);hold.code(".");assert(hold.text=="e");
 Words wake;wake.wait(false,50);wake.text="abc";wake.wait(true,4000,false);wake.wait(false,100,true);assert(wake.text=="abc");
 Sim special;special.begin();special.code("...-.-",AprsphMorseKey::CONTROL);special.code("...---...",AprsphMorseKey::INVALID);special.code("...-..-",'$');special.code("--..--",',');special.code(".-.-.--",AprsphMorseKey::ERASE);special.code(".-.-..",AprsphMorseKey::INVALID);
 special.last=0;special.wait(true,1550);special.wait(false,100);assert(special.last==AprsphMorseKey::CONTROL);
 aprsphMorseSpeed=2;Sim rapid;rapid.begin();for(int i=0;i<5;++i){rapid.wait(true,40);rapid.wait(false,35);}rapid.wait(false,650);assert(rapid.last=='5');
 // Edge-time classification even when the release debounce is completed late.
 Sim edge;edge.begin();edge.wait(true,160);edge.wait(false,5);edge.t+=50;edge.k.poll(false,edge.t,true);edge.wait(false,700);assert(!*edge.k.pending()&&edge.last=='e');
 // Verify relaxed defaults, no premature spacing, and one-character erase for long dit runs.
 for(unsigned speed=0;speed<3;++speed){aprsphMorseSpeed=speed;aprsphMorseWordChoice=0;Words gap;gap.wait(false,50);gap.code(".");gap.wait(false,aprsphMorseWordGap()-morseTiming[speed].gap-250);assert(!gap.space.ready());gap.wait(false,300);assert(gap.space.ready());gap.code("-");assert(gap.text=="e t");}
 aprsphMorseSpeed=1;Words words;words.wait(false,50);words.text="hello world!";
 words.code("......");assert(words.text=="hello world");words.code(".......");assert(words.text=="hello worl");words.code("........");assert(words.text=="hello wor");words.code("............");assert(words.text=="hello wo");words.code(".....");assert(words.text=="hello wo5");
 // Test PARIS timing formula and real sampled ideal keying across all settings.
 assert(aprsphMorseGapUnit(20,20)==60);assert(aprsphMorseGapUnit(20,10)==218);
 assert(aprsphMorseGapUnit(15,10)==185);
 for(unsigned speed=3;speed<MORSE_SPEED_COUNT;++speed){
  aprsphMorseSpeed=speed;unsigned c=aprsphMorseWpm();
  for(unsigned effective:morseWpms){if(effective>c)continue;aprsphMorseFarnsworth=effective;
   auto tm=aprsphMorseTiming();unsigned dit=(1200+c/2)/c,unit=aprsphMorseGapUnit(c,effective);
   assert(tm.dotLimit==2*dit&&tm.gap>dit&&tm.gap<3*unit);
   aprsphMorseWordChoice=MORSE_WORD_CHOICES-1;assert(aprsphMorseWordGap()==7*unit);
   Words cw;cw.wait(false,50);
   auto key=[&](const char* code){for(const char* p=code;*p;++p){cw.wait(true,*p=='.'?dit:3*dit);if(p[1])cw.wait(false,dit);}cw.wait(false,3*unit);};
   key(".--.");key(".-");key(".-.");key("..");key("...");assert(cw.text=="paris");
   cw.wait(false,4*unit+10);assert(cw.space.ready());key("-");assert(cw.text=="paris t");
   aprsphMorseWordChoice=0;assert(aprsphMorseWordGap()>=3500);
  }
 }
 aprsphMorseSpeed=7;aprsphMorseFarnsworth=10;char label[24];aprsphMorseSpeedLabel(label,sizeof(label));assert(std::string(label)=="15/10 WPM");
 aprsphMorseNextFarnsworth();assert(aprsphMorseFarnsworth==12);aprsphMorseNextFarnsworth();assert(!aprsphMorseFarnsworth);aprsphMorseNextFarnsworth();assert(aprsphMorseFarnsworth==5);
 // Retain symbols after commit and restore live at 15 WPM.
 aprsphMorseSpeed=7;aprsphMorseFarnsworth=10;aprsphMorseLive=true;
 Sim feedback;feedback.begin();feedback.symbol('.');assert(!feedback.k.deferFrame());feedback.wait(false,1300);assert(feedback.k.showingLast());assert(!strcmp(feedback.k.visibleCode(),"."));assert(feedback.k.visibleValue()=='e');
 aprsphMorseSpeed=8;Sim fast;fast.begin();fast.symbol('.');assert(fast.k.deferFrame());fast.wait(false,1300);assert(!fast.k.deferFrame()&&fast.k.showingLast());
 Sim cue;cue.begin();cue.wait(true,1490);assert(!cue.k.releaseForTools());cue.wait(true,50);assert(cue.k.releaseForTools());cue.wait(false,50);assert(cue.last==AprsphMorseKey::CONTROL&&!cue.k.releaseForTools());
 Sim del;del.begin();del.wait(true,1600);assert(del.k.releaseForTools());del.wait(true,1000);assert(del.k.deleting()&&!del.k.releaseForTools());del.wait(false,50);assert(!del.k.deleting());
 struct P{uint8_t ap_m_speed=7,ap_m_farn=10,ap_m_case=0,ap_m_space=1,ap_m_gap=0,ap_m_live=1,ap_m_rhythm=0;} setting;
 aprsphLoadMorsePrefs(setting);assert(aprsphMorseSpeed==7&&aprsphMorseFarnsworth==10&&aprsphMorseLive);
 aprsphMorseSpeed=6;aprsphMorseFarnsworth=8;aprsphMorseCase=1;aprsphMorseAutoSpace=false;aprsphMorseWordChoice=8;aprsphMorseLive=false;aprsphStoreMorsePrefs(setting);
 aprsphMorseSpeed=0;aprsphMorseFarnsworth=0;aprsphMorseCase=2;aprsphMorseAutoSpace=true;aprsphMorseWordChoice=0;aprsphMorseLive=true;
 aprsphLoadMorsePrefs(setting);assert(aprsphMorseSpeed==6&&aprsphMorseFarnsworth==8&&aprsphMorseCase==1&&!aprsphMorseAutoSpace&&aprsphMorseWordChoice==8&&!aprsphMorseLive);
 setting.ap_m_speed=setting.ap_m_farn=setting.ap_m_case=setting.ap_m_space=setting.ap_m_gap=setting.ap_m_live=255;aprsphLoadMorsePrefs(setting);assert(aprsphMorseSpeed==6&&aprsphMorseFarnsworth==8&&aprsphMorseCase==0&&aprsphMorseAutoSpace&&aprsphMorseWordChoice==0&&aprsphMorseLive);
 // Captured edges are replayed after a simulated stalled display; no polling in between.
 aprsphMorseSpeed=6;aprsphMorseFarnsworth=8;aprsphMorseAutoSpace=false;
 Words delayed;AprsphMorseReplay replay;replay.reset(false,100);
 auto feed=[&](bool level,uint32_t when){for(unsigned i=0;i<5;++i){int ev=delayed.k.poll(level,when,true);delayed.event(ev);if(!ev)break;}return true;};
 // H, then I. Several entire presses would disappear with polling alone.
 uint32_t edgeAt=200;for(unsigned i=0;i<4;++i){replay.edge(true,edgeAt,feed);replay.edge(false,edgeAt+100,feed);edgeAt+=200;}
 edgeAt+=700;for(unsigned i=0;i<2;++i){replay.edge(true,edgeAt,feed);replay.edge(false,edgeAt+100,feed);edgeAt+=200;}
 replay.advance(edgeAt+1000,feed);assert(delayed.text=="hi");
 // Contact bounce (shorter than debounce) must not create additional dits.
 Words bounce;AprsphMorseReplay br;br.reset(false,100);
 auto bf=[&](bool level,uint32_t when){for(unsigned i=0;i<5;++i){int ev=bounce.k.poll(level,when,true);bounce.event(ev);if(!ev)break;}return true;};
 br.edge(true,200,bf);br.edge(false,203,bf);br.edge(true,205,bf);br.edge(false,305,bf);br.edge(true,308,bf);br.edge(false,310,bf);br.advance(1500,bf);assert(bounce.text=="e");
 // Rhythm tests use 12 WPM with a nominal 200 ms dit/dah threshold.
 aprsphMorseSpeed=6;aprsphMorseFarnsworth=8;aprsphMorseRhythm=true;
 auto tm=aprsphMorseTiming();assert(tm.gap==aprsphMorseTimingBase().gap+aprsphMorseTimingBase().gap/4);
 auto irregular=[&](std::initializer_list<unsigned> v,int expected,const char* visible){Sim a;a.begin();for(auto x:v){a.wait(true,x);a.wait(false,100);}a.wait(false,1500);assert(a.last==expected);assert(!strcmp(a.k.visibleCode(),visible));};
 irregular({70,160,75},'r',".-."); // compressed dah
 irregular({205,425},'a',".-"); // slower hand, both nominal dahs
 irregular({85,100,90,105},'h',"...."); // no reliable split
 irregular({160},'e',"."); // one element cannot infer rhythm
 irregular({300,100,300,100},'c',"-.-.");
 irregular({100,100,100,100,100},'5',".....");
 irregular({100,100,100,100,100,100},AprsphMorseKey::ERASE,"......");
 irregular({100,100,100,300,100,300},AprsphMorseKey::CONTROL,"...-.-");
 aprsphMorseRhythm=false;irregular({70,160,75},'s',"...");
 setting.ap_m_rhythm=1;aprsphLoadMorsePrefs(setting);assert(aprsphMorseRhythm);aprsphMorseRhythm=false;aprsphStoreMorsePrefs(setting);assert(!setting.ap_m_rhythm);
 setting.ap_m_rhythm=255;aprsphLoadMorsePrefs(setting);assert(aprsphMorseRhythm);
 unsigned seen=0;for(auto a:morseControlOrder){assert(a<19);seen|=1u<<a;}for(auto a:morseSettingsOrder){assert(a<19);seen|=1u<<a;}for(auto a:morseEditOrder){assert(a<19);seen|=1u<<a;}assert(seen==((1u<<19)-1));
 assert(MORSE_CTRL_COUNT==7&&MORSE_SETTINGS_COUNT==8&&MORSE_EDIT_COUNT==5);
 assert(morseControlAction(0)==0&&morseControlAction(1)==3&&morseControlAction(2)==16&&morseControlAction(3)==17&&morseSettingsAction(0)==15&&morseSettingsAction(7)==18&&morseEditAction(2)==14&&morseEditAction(4)==18);
 std::cout<<"PASS: decoder, spacing, fast edges, reserved prosigns, repeat erase, wake and release handling\n";
}
