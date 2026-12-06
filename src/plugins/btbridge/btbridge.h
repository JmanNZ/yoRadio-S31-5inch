#ifndef BTBRIDGE_PLUGIN_H
#define BTBRIDGE_PLUGIN_H

#include "../../pluginsManager/pluginsManager.h"
#include "../../core/options.h"

// yoRadio-S31: Bluetooth A2DP transmitter on the S31 itself (Classic BT, needs the core rebuilt via
// s31_sdkconfig.txt). Same public interface as the Fusion build's UART bridge plugin, so the web
// Settings "bluetooth" tab, /get?bt=1 and the /set?bt* handlers are unchanged.
#if defined(BT_A2DP_LOCAL)
#define USE_BT_BRIDGE_PLUGIN
#endif

#ifdef USE_BT_BRIDGE_PLUGIN
#include <Arduino.h>
#include <WString.h>
#include <vector>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>

struct BtBridgeDevice {
    int    idx;
    String mac;
    int    rssi;
    String name;
};

struct BtUi {                       // snapshot for the LCD screen
    bool on = false, connected = false, connecting = false, scanning = false, scanDone = false;
    int  vol = 100;
    uint32_t scanId = 0;            // changes when a new scan clears the list
    String mac, name, lastMac, lastName;
    std::vector<BtBridgeDevice> devs;
};

class BtBridgePlugin : public Plugin {
  public:
    void on_setup() override;
    void on_loop() override;

    // Safe from any task (HTTP handlers): queued, executed by on_loop() on the main loop task.
    // "SCAN" | "CONNECT <idx|MAC>" | "DISCONNECT" | "BT ON" | "BT OFF" | "VOL 0-100"
    void sendCommand(const String& cmd);
    String getStatusJson();
    void   getUi(BtUi& u);
    bool   isConnected() const { return btOn && connected; }

    // Audio task: decoded output after volume/EQ (48 kHz, 32-bit stereo frames).
    void feed(const int32_t* frames, int16_t count);

    // Bluetooth stack callbacks (static trampolines call these)
    bool onDeviceFound(const char* name, const uint8_t* bda, int rssi);
    void onConnState(int state);
    int32_t pull(int16_t* out, int32_t frames);   // A2DP wants 44.1 kHz 16-bit stereo

  private:
    QueueHandle_t     cmdQueue   = nullptr;
    SemaphoreHandle_t cacheMutex = nullptr;

    bool     stackStarted = false;
    volatile bool btOn      = false;
    volatile bool connected = false;
    volatile bool scanning  = false;
    uint32_t scanStartMs = 0;
    String   mac  = "None";
    String   name = "";
    int      vol  = 100;
    std::vector<BtBridgeDevice> scanList;

    void execute(const String& cmd);
    void startStack();
    void setOn(bool on);
    void connectTo(const uint8_t* bda, const String& devName);
    void runOp();
    void applyMute();
};

void btbridgePluginInit();
extern BtBridgePlugin btbridgePlugin;

#endif // USE_BT_BRIDGE_PLUGIN
#endif
