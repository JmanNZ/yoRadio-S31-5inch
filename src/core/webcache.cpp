#include "webcache.h"
#include <SPIFFS.h>
#include <esp_heap_caps.h>
#include <vector>
#include "../AsyncWebServer/ESPAsyncWebServer.h"

struct WebFile { String url, type, etag; bool gz; uint8_t* data; size_t len; };
static std::vector<WebFile> files;
static SemaphoreHandle_t mtx = nullptr;

static String typeOf(const String& u) {
  if (u.endsWith(".html")) return "text/html";
  if (u.endsWith(".js"))   return "application/javascript";
  if (u.endsWith(".css"))  return "text/css";
  if (u.endsWith(".svg"))  return "image/svg+xml";
  if (u.endsWith(".json")) return "application/json";
  if (u.endsWith(".png"))  return "image/png";
  if (u.endsWith(".ico"))  return "image/x-icon";
  return "application/octet-stream";
}

static bool load(File& f, const String& path) {                     // path: "/www/style.css.gz"
  WebFile w;
  w.len = f.size();
  w.gz = path.endsWith(".gz");
  w.url = path.substring(4);
  if (w.gz) w.url.remove(w.url.length() - 3);
  w.type = typeOf(w.url);
  w.data = (uint8_t*)heap_caps_malloc(w.len ? w.len : 1, MALLOC_CAP_SPIRAM);
  if (!w.data || f.read(w.data, w.len) != w.len) { free(w.data); return false; }
  uint32_t h = 2166136261u;                                          // FNV-1a: changes when the file does
  for (size_t i = 0; i < w.len; i++) h = (h ^ w.data[i]) * 16777619u;
  char t[24];
  snprintf(t, sizeof t, "\"%08lx%x\"", (unsigned long)h, (unsigned)w.len);
  w.etag = t;
  xSemaphoreTake(mtx, portMAX_DELAY);
  for (auto& o : files) if (o.url == w.url) {
    // the old copy stays allocated: a response that is being sent may still read it (only on a re-upload)
    o = w;
    xSemaphoreGive(mtx);
    return true;
  }
  files.push_back(w);
  xSemaphoreGive(mtx);
  return true;
}

class MemFileHandler : public AsyncWebHandler {
  static int find(const String& url) {
    for (size_t i = 0; i < files.size(); i++) if (files[i].url == url) return i;
    return -1;
  }
 public:
  bool canHandle(AsyncWebServerRequest* r) override {
    if (r->method() != HTTP_GET) return false;
    xSemaphoreTake(mtx, portMAX_DELAY);
    bool ok = find(r->url()) >= 0;
    xSemaphoreGive(mtx);
    if (ok) r->addInterestingHeader("If-None-Match");
    return ok;
  }
  void handleRequest(AsyncWebServerRequest* r) override {
    xSemaphoreTake(mtx, portMAX_DELAY);
    int i = find(r->url());
    WebFile w;
    if (i >= 0) w = files[i];
    xSemaphoreGive(mtx);
    if (i < 0) { r->send(404); return; }
    AsyncWebServerResponse* p;
    if (r->hasHeader("If-None-Match") && r->header("If-None-Match") == w.etag) p = r->beginResponse(304);
    else {
      p = r->beginResponse_P(200, w.type, w.data, w.len);
      if (w.gz) p->addHeader("Content-Encoding", "gzip");
    }
    p->addHeader("Cache-Control", "no-cache");                       // = keep it, but ask if it changed (tiny 304 reply)
    p->addHeader("ETag", w.etag);
    r->send(p);
  }
};
static MemFileHandler handler;

bool webCacheBegin(AsyncWebServer& server) {
  if (!mtx) mtx = xSemaphoreCreateMutex();
  uint32_t t = millis();
  size_t bytes = 0;
  if (files.empty()) {
    File dir = SPIFFS.open("/www");
    for (File f = dir ? dir.openNextFile() : File(); f; f = dir.openNextFile())
      if (!f.isDirectory()) load(f, f.path());
  }
  for (auto& w : files) bytes += w.len;
  log_i("[WEB] %u page files, %u bytes in memory, %lu ms", (unsigned)files.size(), (unsigned)bytes, (unsigned long)(millis() - t));
  if (files.empty()) return false;
  server.addHandler(&handler);
  return true;
}

void webCacheRefresh(const String& path) {
  if (!mtx || files.empty()) return;
  File f = SPIFFS.open(path, "r");
  if (f) load(f, path);
}
