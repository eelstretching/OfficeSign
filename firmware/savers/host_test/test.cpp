// Desktop check for the screensavers: runs drips, snake and sideways Tetris
// for four hours of simulated 40 fps frames against a stub canvas and prints
// how the two games did, then the last Tetris frame. See README.md.
//   g++ -std=c++17 -O2 -I. -I.. test.cpp ../Drips.cpp ../Snake.cpp ../SideTetris.cpp -o savers_test && ./savers_test
#include <stdlib.h>
#define private public
#include "Drips.h"
#include "Snake.h"
#include "SideTetris.h"
int main(){
  srandom(1);
  Canvas c;
  sign::Drips d(&c); d.start(0); d.init();
  sign::Snake s(&c); s.start(0); s.init();
  sign::SideTetris t(&c); t.start(0); t.init();
  uint64_t now=0;
  int snakeGames=0, snakeMax=0, snakeSum=0, wins=0; bool sOver=false;
  int tGames=0, lines=0; bool tOver=false, tClr=false; int linesThisGame=0, maxLines=0;
  for(int f=0; f<40*60*60*4; f++){ now+=25000;
    d.tick(now); d.step();
    s.tick(now); s.step();
    if(s.over && !sOver){snakeGames++; snakeSum+=s.len; if(s.len>snakeMax)snakeMax=s.len; wins+=s.won;}
    sOver=s.over; if(f%(40*60*30)==0) printf("t=%d min len %d\n", f/2400, s.len);
    t.tick(now); t.step();
    if(t.clearing && !tClr){ for(int k=0;k<42;k++) {lines+=t.full[k]; linesThisGame+=t.full[k];} }
    tClr=t.clearing;
    if(t.over && !tOver){tGames++; if(linesThisGame>maxLines)maxLines=linesThisGame; linesThisGame=0;}
    tOver=t.over;
  }
  printf("snake now: len %d, over %d\n", s.len, s.over);
  printf("4 h: snake games %d avg len %d max %d wins %d (grid %d)\n", snakeGames, snakeGames?snakeSum/snakeGames:0, snakeMax, wins, s.n);
  printf("4 h: tetris games over %d, lines %d, max lines/game %d, current lines %d\n", tGames, lines, maxLines, linesThisGame);
  for(int y=31;y>=0;y--){for(int x=0;x<128;x++){RGB p=c.px[y][x]; putchar(p.r||p.g||p.b?'#':'.');} putchar('\n');}
}
