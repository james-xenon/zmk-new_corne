#pragma once
#include <stdint.h>
#define CORNE_COLUMN_COUNT 6u
#define CORNE_COLUMN_EFFECTS 40u
static inline int cc_divi(int a,int b){return a / b;}
static inline int cc_absint(int a){return a<0?-a:a;}
static inline int cc_maxint(int a,int b){return a>b?a:b;}
static inline int cc_clamp(int a,int lo,int hi){return a<lo?lo:a>hi?hi:a;}
static inline int cc_modint(int a,int b){return ((a%b)+b)%b;}
static inline int cc_triangle(int p){p=cc_modint(p,65536); return cc_divi((p<32768?p:65536-p)*1000,32768);}
static inline int cc_ease(int x){x=cc_clamp(x,0,1000); return cc_divi(x*x*(3000-2*x),1000000);}
static inline int cc_wave(int p){return cc_ease(cc_triangle(p));}
static inline int cc_peak(int x,int center,int width){return cc_ease(cc_clamp(1000-cc_divi(cc_absint(x-center)*1000,width),0,1000));}
static inline int cc_hashint(int n,int c,int seed){int x=cc_modint(n*173+c*337+seed*911,8191); return cc_modint(x*x+193*x+17,1001);}
static inline int cc_noise(int p,int c,int seed){p=cc_modint(p,65536); int n=cc_divi(p,8192); int f=cc_ease(cc_divi((p%8192)*1000,8192)); int a=cc_hashint(n,c,seed); int b=cc_hashint((n+1)%8,c,seed); return cc_divi(a*(1000-f)+b*f,1000);}
static inline int cc_trail(int c,int p,int offset,int width){int d=cc_modint(p+offset-c*10923,65536); return d>=width?0:cc_ease(1000-cc_divi(d*1000,width));}
static inline int cc_hsv(int h,int s,int b){h=cc_modint(h,360); s=cc_clamp(s,0,100); b=cc_clamp(b,0,100); int v=cc_divi(b*255+50,100); int chroma=cc_divi(v*s+50,100); int x=cc_divi(chroma*(60-cc_absint(h%120-60))+30,60); int m=v-chroma; int r=0; int g=0; int blue=0; int sector=cc_divi(h,60); if(sector==0){r=chroma;g=x;}else if(sector==1){r=x;g=chroma;}else if(sector==2){g=chroma;blue=x;}else if(sector==3){g=x;blue=chroma;}else if(sector==4){r=x;blue=chroma;}else{r=chroma;blue=x;} return ((r+m)<<16)|((g+m)<<8)|(blue+m);}
static inline int cc_paint(int h,int s,int b,int level){int rgb=cc_hsv(h,s,100); int scale=cc_clamp(b,0,100)*cc_clamp(level,0,1000);
 return (cc_divi(((rgb>>16)&255)*scale+50000,100000)<<16)|
        (cc_divi(((rgb>>8)&255)*scale+50000,100000)<<8)|
        cc_divi((rgb&255)*scale+50000,100000);}
static inline int cc_gate_paint(int h,int s,int b,int level,int threshold,int hard){return cc_paint(h,s,b,hard?(level>=threshold?1000:0):level);}
static inline uint32_t corne_column_color_mode(unsigned effect,int h,int s,int b,int p,int c,int hard){
 switch(effect){
 case 0: return cc_hsv(h,s,b);
 case 1: return cc_gate_paint(h,s,b,80+cc_divi(920*cc_wave(p),1000),540,hard);
 case 2: return cc_hsv(h+cc_divi(360*p,65536),s,b);
 case 3: return cc_hsv(h+60*c+cc_divi(360*p,65536),s,b);
 case 4: return cc_hsv(h+60*c,s,b);
 case 5: return cc_gate_paint(h+cc_divi(360*p,65536)+c*45,s,b,250+cc_divi(750*cc_wave(p-c*10923),1000),625,hard);
 case 6: return cc_gate_paint(h,s,b,100+cc_divi(900*cc_peak(c*1000,cc_divi(5000*cc_triangle(p),1000),1700),1000),550,hard);
 case 7: return cc_gate_paint(h,s,b,70+cc_divi(930*cc_peak(cc_absint(2*c-5)*500,cc_divi(6000*p,65536)-1750,1450),1000),535,hard);
 case 8: return cc_gate_paint(h,s,b,cc_divi(1000*cc_trail(c,p,4000,28000),1000),500,hard);
 case 9: return cc_gate_paint(h,s,b,100+cc_divi(900*cc_wave(p-c*10923),1000),550,hard);
 case 10: return cc_hsv(h+120*(c%2),s,b);
 case 11: return cc_hsv(h+cc_divi(120*cc_wave(p+c*6500),1000)-60,s,b);
 case 12: return cc_gate_paint(h+cc_divi(130*cc_wave(p+c*8100),1000)-65,s,b,220+cc_divi(780*cc_wave(p*2-c*5900),1000),610,hard);
 case 13: return cc_gate_paint(h+cc_divi(50*cc_noise(p,c,41),1000),cc_divi(s*80,100),b,140+cc_divi(860*cc_peak(cc_noise(p,c,43),1000,200),1000),570,hard);
 case 14: return cc_gate_paint(h-160+cc_divi(48*cc_noise(p,c,47),1000),s,b,400+cc_divi(600*cc_noise(p,c,49),1000),700,hard);
 case 15: return cc_gate_paint(h+120*(c%2),s,b,cc_hashint(cc_divi(p,8192),c,97)%3==0?1000:0,500,hard);
 case 16: return cc_gate_paint(h+cc_divi(80*cc_wave(p+c*7000),1000),cc_divi(s*45,100),b,620+cc_divi(380*cc_wave(p*2+c*3800),1000),810,hard);
 case 17: return cc_gate_paint(h+195+cc_divi(45*cc_wave(p+c*4900),1000)-160,s,b,180+cc_divi(820*cc_wave(p-c*7200),1000),590,hard);
 case 18: return cc_gate_paint(h-160+cc_divi(65*c,5)+cc_divi(28*cc_wave(p),1000),s,b,700+cc_divi(300*cc_wave(p+c*2500),1000),850,hard);
 case 19: return cc_gate_paint(h-160+cc_divi(25*cc_wave(p+c*9000),1000),s,b,180+cc_divi(820*cc_wave(p-c*6000)*cc_wave(p+c*4000),1000000),380,hard);
 case 20: return cc_gate_paint(h-160+90+cc_divi(55*cc_noise(p,c,13),1000),s,b,210+cc_divi(790*cc_noise(p,c,19),1000),605,hard);
 case 21: return cc_gate_paint(h+cc_divi(160*cc_wave(p*2+c*8500),1000),s,b,cc_divi(cc_wave(p+c*11000)+cc_wave(p*3-c*6000),2),500,hard);
 case 22: return cc_gate_paint(h+cc_divi(75*cc_trail(c,p,0,44000),1000),s,b,cc_trail(c,p,0,44000),500,hard);
 case 23: return cc_gate_paint(h+cc_divi(160*cc_trail(5-c,p,15000,18000),1000),s,b,cc_maxint(cc_trail(c,p,0,18000),cc_trail(5-c,p,15000,18000)),500,hard);
 case 24: return cc_gate_paint(h+90*(c>=3?1:0),s,b,80+cc_divi(920*cc_peak((c%3)*1000,cc_divi(2000*cc_triangle(p),1000),900),1000),540,hard);
 case 25: return cc_gate_paint(h,s,b,80+cc_divi(920*cc_peak((5-cc_absint(2*c-5))*500,cc_divi(6000*p,65536)-1750,1300),1000),540,hard);
 case 26: return cc_paint(h,s,b,1000-140*cc_absint(2*c-5));
 case 27: return cc_gate_paint(h+cc_divi(50*cc_wave(p*2-cc_absint(2*c-5)*7200),1000),s,b,cc_divi(cc_wave(p*2-cc_absint(2*c-5)*7200)*cc_wave(p),1000),250,hard);
 case 28: return cc_gate_paint(h+20*c,cc_divi(s*60,100),b,80+cc_divi(920*cc_wave(p*2+c*c*7300)*cc_wave(p+c*13300),1000000),310,hard);
 case 29: return cc_gate_paint(h-160+65+cc_divi(35*cc_wave(p+c*9200),1000),s,b,60+cc_divi(940*cc_peak(c*1000,cc_divi(5000*cc_wave(p),1000),1050)*cc_wave(p*3),1000000),280,hard);
 case 30: return cc_gate_paint(h-160+25+cc_divi(13*cc_noise(p,0,67),1000),s,b,620+cc_divi(380*cc_noise(p,0,69),1000),810,hard);
 case 31: return cc_gate_paint(h-160+cc_divi(24*cc_noise(p,c,73),1000),s,b,90+cc_divi(910*cc_noise(p,c,79)*cc_noise(p,c,83),1000000),320,hard);
 case 32: return cc_gate_paint(h-160+190+cc_divi(25*cc_noise(p,c,37),1000),s,b,80+cc_divi(920*cc_peak(c*1000,cc_divi(8200*p,65536)-1600,1300)*cc_noise(p,c,39),1000000),300,hard);
 case 33: return cc_gate_paint(h+85+cc_divi(110*cc_wave(p+c*9200),1000),s,b,180+cc_divi(600*cc_wave(p-c*7300)+220*cc_noise(p,c,71),1000),590,hard);
 case 34: return cc_gate_paint(h+cc_divi(35*cc_wave(p+c*6100),1000),cc_divi(s*35,100),b,450+cc_divi(550*cc_peak(cc_wave(p*3-c*9700),1000,350),1000),725,hard);
 case 35: return cc_gate_paint(h-160+100+cc_divi(100*cc_wave(p*3-c*12000),1000),s,b,100+cc_divi(900*cc_wave(p+c*10500)*cc_wave(p*2+c*2100),1000000),325,hard);
 case 36: return cc_gate_paint(h,s,b,cc_divi(cc_wave(p-c*10923)*cc_wave(p-c*10923),1000),350,hard);
 case 37: return cc_paint(h+180*((c+cc_divi(p,16384))%2),s,b,1000);
 case 38: return cc_gate_paint(h,s,b,c==cc_divi(p*6,65536)?1000:0,500,hard);
 case 39: return cc_gate_paint(h+120*cc_divi(c,2),s,b,cc_divi(c,2)==cc_divi(p*3,65536)?1000:0,500,hard);
 default: return cc_hsv(h,s,b);
 }
}
static inline uint32_t corne_column_color(unsigned effect,int h,int s,int b,int p,int c){return corne_column_color_mode(effect,h,s,b,p,c,0);}
static inline uint16_t corne_column_slew(uint16_t current,unsigned target,unsigned rise,unsigned fall){
 int desired=(int)target*256;int d=desired-current;
 unsigned ms=d>=0?rise:fall;
 if(!ms)return desired;
 int step=(255*256*25+ms-1)/ms;
 if(d>step)d=step;else if(d< -step)d= -step;
 return current+d;
}

/* V35: each address follows its own target. A proportional step makes
 * rise/fall duration meaningful even at low RGB brightness. The parameter
 * is the approximate settling time (95%), not a full-scale 255 ramp.
 * No float, heap or blocking; a 25 ms frame is the minimum transition. */
static inline uint16_t corne_column_envelope(uint16_t current,unsigned target,unsigned rise,unsigned fall){
 int desired=(int)target*256,delta=desired-(int)current;
 unsigned ms=delta>=0?rise:fall;
 unsigned distance=delta>=0?(unsigned)delta:(unsigned)-delta;
 if(ms<=25u||distance<=128u)return (uint16_t)desired;
 unsigned step=(distance*75u+ms+49u)/(ms+50u);
 if(step>=distance)return (uint16_t)desired;
 return (uint16_t)((int)current+(delta>=0?(int)step:-(int)step));
}
/* V39: independent brightness envelope, not RGB channel interpolation.
 * The source waveform supplies on/off targets. Color is retained while
 * fading out; a hue change at equal brightness never restarts the ramp.
 * One tick = 25 ms. Duration is rounded up to the next rendered frame. */
struct corne_led_fade {
 uint16_t level,start,target,elapsed,duration;
 uint8_t r,g,b,peak;
};
static inline uint32_t corne_led_fade_tick(struct corne_led_fade *f,uint32_t rgb,unsigned rise,unsigned fall){
 unsigned r=(rgb>>16)&255u,g=(rgb>>8)&255u,b=rgb&255u;
 unsigned peak=r>g?r:g; if(b>peak)peak=b;
 unsigned desired=peak*256u;
 if(peak){f->r=r;f->g=g;f->b=b;f->peak=peak;}
 unsigned ms=desired>=f->level?rise:fall;
 if(desired!=f->target||(f->level!=desired&&ms!=f->duration)){
  f->start=f->level;f->target=desired;f->elapsed=0;f->duration=ms;
 }
 if(!ms||f->level==desired){f->level=desired;}
 else{
  unsigned elapsed=f->elapsed+25u;
  if(elapsed>=f->duration){f->level=desired;f->elapsed=f->duration;}
  else{f->elapsed=elapsed;f->level=(uint16_t)((int32_t)f->start+((int32_t)f->target-(int32_t)f->start)*(int32_t)elapsed/(int32_t)f->duration);}
 }
 if(!f->peak||!f->level)return 0;
 unsigned denom=(unsigned)f->peak*256u;
 return ((uint32_t)cc_clamp((f->r*(uint32_t)f->level+denom/2u)/denom,0,255)<<16)|
        ((uint32_t)cc_clamp((f->g*(uint32_t)f->level+denom/2u)/denom,0,255)<<8)|
        (uint32_t)cc_clamp((f->b*(uint32_t)f->level+denom/2u)/denom,0,255);
}
static inline unsigned corne_column_phase_step(unsigned speed){
 static const uint16_t steps[]={96,160,256,416,640};
 return steps[speed>=1&&speed<=5?speed-1:2];
}
