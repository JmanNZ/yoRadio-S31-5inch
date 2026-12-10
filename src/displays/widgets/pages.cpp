#include "../../core/options.h"
#if DSP_MODEL!=DSP_DUMMY
#include "../dspcore.h"
#include "pages.h"
#include "widgets.h"

void Pager::begin(){

}

void Pager::loop(){
  for(const auto& p: _pages)
    if(p->isActive()) p->loop();
}

Page& Pager::addPage(Page* page, bool setNow){
  _pages.push_back(page);
  if(setNow) setPage(page);
  return *page;
}

bool Pager::removePage(Page* page){
  page->setActive(false);
  dsp.clearDsp();
  auto i = std::find_if(_pages.begin(), _pages.end(), [&page](const Page* pn){ return page == pn; });
  if (i != _pages.end()){
    delete (*i);
    (*i) = nullptr;
    _pages.erase(i);
    return true;
  }
  return false;
  //return _pages.remove(page);
}

void Pager::setPage(Page* page, bool black){
  for(const auto& p: _pages) p->setActive(false);
  dsp.clearDsp(black);
  page->setActive(true);
}


/*******************************************************/

//Page::Page() : _widgets(LinkedList<Widget * >([](Widget * wd) { delete wd;})), _pages(LinkedList<Page*>([](Page* pg){ delete pg; })) {
//  _active = false;
//}

Page::~Page() {
  for (const auto& w : _widgets) removeWidget(w);
  // what about deleting _pages ???
}

#if DSP_MODEL==DSP_RGB800
// health (/get?health=1 "widgets"): CPU per widget loop over the last second, busiest first, as "y,x:ms"
static struct { const Widget* w; uint16_t top, left; uint32_t us; } prof[32];   // w: only compared, never used
static char profText[160] = "";
static uint32_t profBase = 0;
const char* widgetProfile() { return profText; }
static void profAdd(const Widget* w, uint32_t us) {
  for (auto& p : prof) {
    if (p.w == w) { p.us += us; return; }
    if (!p.w) { p.w = w; p.top = w->profTop(); p.left = w->profLeft(); p.us = us; return; }
  }
}
static void profFlush() {
  const uint32_t now = millis();
  if (now - profBase < 1000) return;
  const uint32_t span = now - profBase;
  profBase = now;
  int n = 0;
  profText[0] = 0;
  for (int k = 0; k < 6; k++) {                         // top 6
    int best = -1;
    for (int i = 0; i < 32; i++) if (prof[i].w && prof[i].us && (best < 0 || prof[i].us > prof[best].us)) best = i;
    if (best < 0) break;
    n += snprintf(profText + n, sizeof(profText) - n, "%s%u,%u:%lu", k ? " " : "", prof[best].top, prof[best].left,
                  (unsigned long)(prof[best].us * 1000 / span / 1000));
    prof[best].us = 0;
    if (n >= (int)sizeof(profText) - 1) break;
  }
  for (auto& p : prof) p = { nullptr, 0, 0, 0 };
}
#endif

void Page::loop() {
#if DSP_MODEL==DSP_RGB800
  if(_active) for (const auto& w : _widgets) { uint32_t t = micros(); w->loop(); profAdd(w, micros() - t); }
  profFlush();
#else
  if(_active) for (const auto& w : _widgets) w->loop();
#endif
}

Widget& Page::addWidget(Widget* widget) {
  _widgets.push_back(widget);
  widget->setActive(_active, _active);
  return *widget;
}

bool Page::removeWidget(Widget* widget){
  widget->setActive(false, _active);
  auto i = std::find_if(_widgets.begin(), _widgets.end(), [&widget](const Widget* wn){ return widget == wn; });
  if (i != _widgets.end()){
    delete (*i);
    (*i) = nullptr;
    _widgets.erase(i);
    return true;
  }
  return false;

  //return _widgets.remove(widget);
}

Page& Page::addPage(Page* page){
  _pages.push_back(page);
  return *page;
}

bool Page::removePage(Page* page){
  auto i = std::find_if(_pages.begin(), _pages.end(), [&page](const Page* pn){ return page == pn; });
  if (i != _pages.end()){
    delete (*i);
    (*i) = nullptr;
    _pages.erase(i);
    return true;
  }
  return false;
//  return _pages.remove(page);
}

void Page::setActive(bool act) {
  for(const auto& w: _widgets) w->setActive(act);
  for(const auto& p: _pages) p->setActive(act);
  _active = act;
}

bool Page::isActive() {
  return _active;
}

#endif // #if DSP_MODEL!=DSP_DUMMY
