/* SPDX-License-Identifier: MIT
 * Direct packed 1bpp renderer. No LVGL, heap, float, SPI or hardware control.
 * Logical portrait (68x160) is rotated to the native 160x68 row-major panel.
 */
#include "render.h"
#include <string.h>
#include "glyphs.inc"

static void raw_pixel(uint8_t *f,int x,int y,bool black) {
    if ((unsigned)x>=CORNE_LCD_WIDTH || (unsigned)y>=CORNE_LCD_HEIGHT) return;
    uint8_t *p=&f[y*CORNE_LCD_STRIDE+x/8];
    uint8_t mask=(uint8_t)(1u<<(x&7)); /* LS0xx: LSB first, 1 = white. */
    if(black)*p&=(uint8_t)~mask;else *p|=mask;
}
static void pixel(uint8_t *f,int x,int y,bool black) {
    if((unsigned)x>=CORNE_LCD_HEIGHT || (unsigned)y>=CORNE_LCD_WIDTH)return;
    raw_pixel(f,CORNE_LCD_WIDTH-1-y,x,black);
}
static void rect(uint8_t *f,int x,int y,int w,int h,bool black) {
    for(int yy=y;yy<y+h;yy++)for(int xx=x;xx<x+w;xx++)pixel(f,xx,yy,black);
}
static void frame_rect(uint8_t *f,int x,int y,int w,int h) {
    rect(f,x,y,w,1,true);rect(f,x,y+h-1,w,1,true);
    rect(f,x,y,1,h,true);rect(f,x+w-1,y,1,h,true);
}
static void line(uint8_t *f,int x0,int y0,int x1,int y1) {
    int dx=x1>=x0?x1-x0:x0-x1, sx=x0<x1?1:-1;
    int dy=y1>=y0?y0-y1:y1-y0, sy=y0<y1?1:-1, err=dx+dy;
    for(;;){
        pixel(f,x0,y0,true);if(x0==x1&&y0==y1)break;
        int e=2*err;
        if(e>=dy){err+=dy;x0+=sx;}
        if(e<=dx){err+=dx;y0+=sy;}
    }
}
static void glyph(uint8_t *f,int x,int y,unsigned ch,int scale,bool black) {
    if(ch<32||ch>126)ch='?';
    const uint8_t *rows=glyph_rows[ch-32];
    for(int r=0;r<7;r++)for(int c=0;c<5;c++)
        if(rows[r]&(1u<<(4-c)))rect(f,x+c*scale,y+r*scale,scale,scale,black);
}
static void ascii(uint8_t *f,int x,int y,const char *text,int scale,bool black) {
    for(unsigned i=0;i<11&&text[i];i++)
        glyph(f,x+(int)i*6*scale,y,(unsigned char)text[i],scale,black);
}
static void number(uint8_t *f,int x,int y,unsigned val,int scale) {
    if(val>999)val=999;
    unsigned d=val/100,t=(val/10)%10;
    if(d){glyph(f,x,y,'0'+d,scale,true);x+=6*scale;}
    if(d||t){glyph(f,x,y,'0'+t,scale,true);x+=6*scale;}
    glyph(f,x,y,'0'+val%10,scale,true);
}
static void battery(uint8_t *f,const struct corne_lcd_state *s) {
    unsigned pct=s->battery>100?100:s->battery;
    frame_rect(f,2,3,25,11);rect(f,27,6,3,5,true);
    rect(f,4,5,(int)((pct*21+50)/100),7,true);
    if(s->charging) {
        /* Small lightning icon, contrasting backdrop inside battery. */
        rect(f,11,3,8,11,false);
        line(f,16,3,12,9);line(f,12,9,17,9);line(f,17,9,13,14);
    }
    const char *status=s->link==CORNE_LCD_USB?"USB":
                       s->link==CORNE_LCD_CONNECTED?"LINK":
                       s->link==CORNE_LCD_BONDED?"OFF":"NEW";
    ascii(f,39,4,status,1,true);
}
static void profile(uint8_t *f,int cx,int cy,unsigned n,bool active,bool connected,bool bonded) {
    for(int dy=-12;dy<=12;dy++)for(int dx=-12;dx<=12;dx++){
        int r=dx*dx+dy*dy;
        /* Eight small breaks in the disconnected-but-paired outline. */
        int ax=dx<0?-dx:dx, ay=dy<0?-dy:dy;
        bool gap=(ax<2||ay<2||(ax-ay<2&&ay-ax<2));
        if((r>=100&&r<=144&&(connected||(bonded&&!gap)))||(active&&r<=81))
            pixel(f,cx+dx,cy+dy,true);
    }
    glyph(f,cx-5,cy-7,'1'+n,2,!active);
}
static void layer_label(uint8_t *f,const struct corne_lcd_state *s) {
    if(!s->layer_name[0]) {
        ascii(f,2,132,"LAYER",1,true);number(f,2,143,s->layer,1);return;
    }
    /* Full ASCII names up to the existing 32-byte limit, wrapped instead of
     * changing saved names. Unsupported Unicode is a single '?' per sequence. */
    unsigned col=0,row=0;
    for(unsigned i=0;i<CORNE_LCD_LABEL_BYTES-1&&s->layer_name[i];){
        unsigned char c=(unsigned char)s->layer_name[i++];
        if(c>=128){
            while(i<CORNE_LCD_LABEL_BYTES-1&&((unsigned char)s->layer_name[i]&0xc0)==0x80)i++;
            c='?';
        }
        glyph(f,1+(int)col*6,128+(int)row*8,c,1,true);
        if(++col==11){col=0;row++;if(row==4)break;}
    }
}
static void invert_if(uint8_t *f,bool invert){
    if(invert)for(unsigned i=0;i<CORNE_LCD_BYTES;i++)f[i]^=0xff;
}
void corne_lcd_render_left(uint8_t f[CORNE_LCD_BYTES],const struct corne_lcd_state *s,bool invert) {
    memset(f,0xff,CORNE_LCD_BYTES);
    battery(f,s);
    frame_rect(f,1,18,66,43);
    ascii(f,4,21,"WPM",1,true);number(f,44,21,s->wpm[9],1);
    unsigned lo=255,hi=0;
    for(unsigned i=0;i<10;i++){if(s->wpm[i]<lo)lo=s->wpm[i];if(s->wpm[i]>hi)hi=s->wpm[i];}
    unsigned range=hi>lo?hi-lo:1;
    for(unsigned i=1;i<10;i++)
        line(f,3+(int)(i-1)*6,57-(int)((s->wpm[i-1]-lo)*26/range),
             3+(int)i*6,57-(int)((s->wpm[i]-lo)*26/range));
    static const uint8_t centers[5][2]={{14,75},{53,75},{34,95},{14,114},{53,114}};
    for(unsigned i=0;i<CORNE_LCD_PROFILES;i++)
        profile(f,centers[i][0],centers[i][1],i,i==s->active_profile,s->connected[i],s->bonded[i]);
    layer_label(f,s);
    invert_if(f,invert);
}
void corne_lcd_render_right(uint8_t f[CORNE_LCD_BYTES],const struct corne_lcd_state *s,
                           const uint8_t art[CORNE_LCD_ART_BYTES],bool invert) {
    memset(f,0xff,CORNE_LCD_BYTES);
    /* The original upstream art is 140x68, indexed MSB-first, palette 0
     * black/1 white. The remaining 20 physical columns contain status. */
    for(int y=0;y<CORNE_LCD_HEIGHT;y++)for(int x=0;x<CORNE_LCD_ART_WIDTH;x++)
        raw_pixel(f,x,y,(art[y*CORNE_LCD_ART_STRIDE+x/8]&(0x80u>>(x&7)))==0);
    battery(f,s);
    invert_if(f,invert);
}
bool corne_lcd_dirty_rows(const uint8_t *f,const uint8_t *last,bool valid,
                         unsigned *first,unsigned *count) {
    if(!valid){*first=0;*count=CORNE_LCD_HEIGHT;return true;}
    unsigned lo=0,hi=CORNE_LCD_HEIGHT;
    while(lo<hi&&!memcmp(f+lo*CORNE_LCD_STRIDE,last+lo*CORNE_LCD_STRIDE,CORNE_LCD_STRIDE))lo++;
    if(lo==hi){*first=0;*count=0;return false;}
    while(hi>lo+1&&!memcmp(f+(hi-1)*CORNE_LCD_STRIDE,last+(hi-1)*CORNE_LCD_STRIDE,CORNE_LCD_STRIDE))hi--;
    *first=lo;*count=hi-lo;return true;
}
