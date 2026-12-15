#include <cstdint>
#include <cstring>
#include <cassert>
#include <iostream>
#include <string>
#include <cstdio>
#include "../../src/helpers/ui/aprsph/CompanionInput.h"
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
