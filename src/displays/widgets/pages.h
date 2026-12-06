#ifndef pages_h
#define pages_h

#include <list>
#include <set>

class Widget;

class Page {
  protected:
    std::list<Widget*> _widgets;
    std::list<Page*> _pages;
    bool _active;
  public:
    //Page();
    ~Page();
    void loop();
    Widget& addWidget(Widget* widget);
    bool removeWidget(Widget* widget);
    Page& addPage(Page* page);
    bool removePage(Page* page);
    void setActive(bool act);
    bool isActive();
    // for freeing a replaced UI: widgets and sub pages are shared between pages, so collect them first
    void collect(std::set<Widget*>& w, std::set<Page*>& p) {
      if (!p.insert(this).second) return;
      w.insert(_widgets.begin(), _widgets.end());
      for (Page* s : _pages) s->collect(w, p);
    }
    void release() { _widgets.clear(); _pages.clear(); }   // forget the contents without deleting or drawing
};

class Pager{
  public:
    //Pager() : _pages(std::list<Page*>([](Page* pg){ delete pg; })) {}
    void begin();
    void loop();
    Page& addPage(Page* page, bool setNow = false);
    bool removePage(Page* page);
    void setPage(Page* page, bool black=false);
  private:
    std::list<Page*> _pages;
    
};


#endif
