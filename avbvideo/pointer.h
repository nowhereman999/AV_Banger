/* Desktop HDMI-window pointer input. Coordinates are in SDL window points. */
#ifndef AVB_POINTER_H
#define AVB_POINTER_H
#include <SDL.h>
void av_pointer_event(int fd,const SDL_Event *event,int window_w,int window_h,
                      int pixel_w,int pixel_h,SDL_Rect display,int canvas_w,int canvas_h);
#endif
