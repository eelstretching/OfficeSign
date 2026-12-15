// Stand-ins for the PicoLEDs Animation/Canvas/RGB, just enough to run the
// screensavers on a desktop (host_test/test.cpp).
#pragma once
#include <stdint.h>
#include <string.h>
#include <stdio.h>
typedef unsigned int uint;
struct RGB { uint8_t r=0,g=0,b=0; RGB(){} RGB(int r_,int g_,int b_):r(r_),g(g_),b(b_){}
  RGB& nscale8(uint8_t s){r=r*s/255;g=g*s/255;b=b*s/255;return *this;}
  RGB& setHue(uint8_t h){r=255-h;g=h;b=128;return *this;} };
struct Canvas { int W=128,H=32; RGB px[32][128];
  uint getWidth(){return W;} uint getHeight(){return H;}
  void clear(){memset(px,0,sizeof px);}
  bool set(int x,int y,const RGB&c){ if(x<0||y<0||x>=W||y>=H){printf("OOB set %d %d\n",x,y);return false;} px[y][x]=c; return true;}
  void fillRect(uint x0,uint y0,uint x1,uint y1,const RGB&c){for(uint y=y0;y<=y1;y++)for(uint x=x0;x<=x1;x++)set(x,y,c);} };
struct ColorMap;
class Animation { protected: Canvas* canvas; uint64_t startUs=0,nowUs=0; uint32_t frameUs=0; char name[20];
 public: Animation(Canvas*c, ColorMap*):canvas(c){} virtual ~Animation(){}
  virtual int getFPS(){return 30;} virtual void init(){} virtual bool step(){return true;}
  void setName(const char*n){strncpy(name,n,15);} uint32_t getFrameUs() const {return frameUs;}
  void tick(uint64_t now){frameUs=now-nowUs;nowUs=now;} void start(uint64_t now){startUs=nowUs=now;} };
