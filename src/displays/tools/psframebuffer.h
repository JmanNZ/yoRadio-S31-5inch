#ifndef psframebuffer_h
#define psframebuffer_h

#ifdef PSFBUFFER
#include <Adafruit_GFX.h>
#if DSP_MODEL==DSP_RGB800
#include "../background.h"
#include "../../core/config.h"
#endif

class  psFrameBuffer : public Adafruit_GFX {
  public:
    psFrameBuffer(int16_t w, int16_t h):Adafruit_GFX(w, h){ setTextWrap(false); cp437(true); }
    ~psFrameBuffer(){ free(buffer); }   // not freeBuffer(): that also paints the area on the screen
    bool ready() { return _ready; }
    
    void freeBuffer(){
      _ready = false;
      if(buffer) {
        _dspl->fillRect(_ll, _tt, _ww, _hh, _bgcolor);
        free(buffer);
      }
      buffer = nullptr;
    }
    bool begin(yoDisplay *dspl, int16_t l, int16_t t, int16_t w, int16_t h, uint16_t bgcolor = 0){
      _dspl = dspl; _ll = l; _tt = t; _ww = w; _hh = h; _bgcolor = bgcolor;
      _createBuffer();
      return _ready;
    }
    void move(int16_t l, int16_t t, int16_t w, int16_t h){
      _ll = l; _tt = t; _ww = w; _hh = h;
      freeBuffer();
      _createBuffer();
    }
    // Csak a kijelzési pozíciót frissíti (buffer NEM allokálódik újra).
    void reposition(int16_t l, int16_t t) {
      _ll = l; _tt = t;
    }
    void drawPixel( int16_t x, int16_t y, uint16_t color){
      if (x < 0 || x >= _ww || y < 0 || y >= _hh) return;
      if(!buffer) return;
#if DSP_MODEL==DSP_RGB800
      if (color == config.theme.background) {          // transparent: the background picture at this spot
        const uint16_t* bg = bgPixels();
        const int sx = _ll + x, sy = _tt + y;
        if (bg && sx >= 0 && sx < BG_W && sy >= 0 && sy < BG_H) color = bg[sy * BG_W + sx];
      }
#endif
      buffer[x + y * _ww] = color;
    }
#if DSP_MODEL==DSP_RGB800
    // per-pixel virtual calls otherwise: the clock and the scrolling text clear themselves with this all the time.
    // The theme background colour copies the background picture in, so display() needs no compositing.
    void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) override {
      const uint16_t* bg = bgPixels();
      if (!bg || color != config.theme.background || !buffer) { fillRows16(buffer, _ww, _hh, x, y, w, h, color); return; }
      if (x < 0) { w += x; x = 0; }
      if (y < 0) { h += y; y = 0; }
      if (x + w > _ww) w = _ww - x;
      if (y + h > _hh) h = _hh - y;
      for (int r = y; r < y + h; r++) {
        uint16_t* d = buffer + r * _ww + x;
        const int sy = _tt + r;
        int sx = _ll + x, n = w;
        if (sy < 0 || sy >= BG_H) { for (int i = 0; i < n; i++) d[i] = color; continue; }
        int i = 0;
        for (; i < n && sx + i < 0; i++) d[i] = color;               // left of the screen
        int m = min(n, BG_W - sx);
        if (m > i) memcpy(d + i, bg + sy * BG_W + sx + i, (m - i) * 2);
        for (i = max(i, m); i < n; i++) d[i] = color;                 // right of the screen
      }
    }
#endif
    void display(){
      if(!buffer) return;
#if DSP_MODEL==DSP_RGB800
      _dspl->drawRGBBitmap(_ll, _tt, buffer, _ww, _hh);          // already has the background in it
      return;
#endif
      _dspl->startWrite();
      _dspl->setAddrWindow(_ll, _tt, _ww, _hh);
      _dspl->writePixels((uint16_t*)buffer,  _ww * _hh);
      _dspl->endWrite();
    }
    void clear(){
      if(!buffer) return;
      fillRect(0, 0, _ww, _hh, _bgcolor);
    }
    int16_t width(){ return _ww; }
    int16_t height(){ return _hh; }
  private:
    int16_t _ll, _tt, _ww, _hh;
    yoDisplay *_dspl;
    uint16_t *buffer=nullptr;
    bool _ready = false;
    uint16_t _bgcolor;
    void _createBuffer(){
      if(USE_FBUFFER){
        if(psramInit())
          buffer = (uint16_t*) ps_calloc(_hh * _ww, sizeof(uint16_t));
        #ifdef SFBUFFER
        else
          buffer = (uint16_t*) calloc(_hh * _ww, sizeof(uint16_t));
        #endif
      }
      if(buffer){
#if DSP_MODEL==DSP_RGB800
        fillRect(0, 0, _ww, _hh, _bgcolor);
#else
        for (int i = 0; i < _hh * _ww; i++)
          buffer[i] = _bgcolor;
#endif
        _ready = true;
      }
    }
};
#else
struct psFrameBuffer {
  bool ready() { return false; }
  void display() {}
};
#endif //#ifdef PSFBUFFER


#endif
