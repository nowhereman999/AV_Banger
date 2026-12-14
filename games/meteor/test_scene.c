/* GPL-2.0-or-later: actual renderer movement/collision regression. */
#include "scene.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
static void sp(scene *s,int id,int x,int y,int f) {
 uint8_t a[]={0x40,0x10,id,0,f},b[]={0x40,0x11,id,x>>8,x,y>>8,y};scene_apply(s,a);scene_apply(s,b);
}
static void path(scene *s,int id,int x,int y,int speed) {
 uint8_t a[]={0x41,6,0x83,id,x>>8,x,y>>8,y},b[]={0x40,0x14,id,id,speed,0};scene_apply(s,a);scene_apply(s,b);
}
int main(int argc,char **argv) {
 assert(argc==2);scene *s=calloc(1,sizeof *s);assert(scene_init(s,1920,1080,4,argv[1]));
 scene *bank=read_bank(argv[1],4,42);assert(bank);install_bank(s,bank);
 sp(s,1,896,-288,1);path(s,1,896,870,18);
 int last=s->sprites[1].y16;
 for(int i=0;i<600;i++){scene_tick(s);assert(s->sprites[1].y16-last==18);last=s->sprites[1].y16;}
 assert(s->sprites[1].path_on); /* ten seconds, no movement commands, no pause */
 sp(s,0,896,884,0);path(s,0,1712,884,128);
 for(int i=0;i<30;i++)scene_tick(s);
 assert(s->sprites[0].x==1136);
 uint8_t stop[]={0x40,0x20,0};scene_apply(s,stop);
 for(int i=0;i<30;i++)scene_tick(s);
 assert(s->sprites[0].x==1136);
 sp(s,1,896,400,1);path(s,1,896,870,18);
 sp(s,4,896,748,10);path(s,4,896,-128,64);
 int hits=0,first=-1,last_hit=-1;int16_t words[4];
 for(int i=0;i<240;i++){scene_tick(s);scene_ask(s,2,4,0,words);if(words[0]==1){hits++;if(first<0)first=i;last_hit=i;}}
 assert(hits>20);assert(s->sprites[4].y==-128);
 printf("PASS actual renderer: 600 uninterrupted asteroid ticks; held ship/release; laser hit window %d frames (%d..%d)\n",hits,first,last_hit);
 scene_free(s);free(s);return 0;
}
