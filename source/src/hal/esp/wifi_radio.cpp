// ESP32 radio for hal::Wifi (ASSETS_REMOTE builds, wifi_radio.h): driver
// up, scan, join, down. Only between game select and game ctor, never during
// gameplay. Every fix below was measured on the device.
//
// Why
//   No PSRAM. After Arena, the system heap has ~25 KB free, largest block
//   ~14 KB. The WiFi driver needs ~34 KB heap plus a ~6.6 KB task stack.
//   Stock esp_wifi_init does not fit without shrinking Arena for good.
//
// Problems solved
//   - Size: driver heap and task stack come from the caller's heap
//     (begin()): the loader passes Arena, which is empty between game
//     select and game ctor. System heap use while WiFi is on
//     drops from ~9.6 KB to small queues/semaphores.
//   - Fragmentation: driver blocks left in the system heap split its
//     largest block. After ~20 sessions the task stack no longer fit:
//     "wifi:create wifi task: failed to create task".
//   - Leaks: none on IDF 6.1 (20 sessions measured). IDF 4.4.7 (old
//     Arduino build) leaked key buffers and SAE H2E memory per session.
//
// IDF 6.1 (2026-10-26): menu heap ~53 KB free, largest block 32 KB after
// the first session (64.8 KB / 43 KB before). Stock allocation might fit
// now, but would bring back the fragmentation. Kept the Arena heap; to
// drop it (and --wrap=free), soak 20+ sessions with LOADER_FORCE_DOWNLOAD.
//
// How
//   Arena:  [ wifiHeap (multi_heap) ]   during WiFi only
//
//   esp_wifi_init(cfg.osi_funcs = osi)
//     osi alloc hooks   -> wifiHeap, system heap if full (fallbacks)
//     osi task create   -> static task, stack + TCB in wifiHeap
//   free/realloc        -> --wrap at link time, routed by address:
//                          IDF frees across components (driver frees
//                          supplicant mallocs, plain free() of IPC msgs)
//   teardown            -> deinit, wait until tasks gone,
//                          wifiHeap must be empty (else abort), caller
//                          reuses the heap memory
//
// free() routing (-Wl,--wrap=free)
//   The linker sends every reference to free, in all objects and
//   precompiled .a libs (the closed WiFi blobs too), to __wrap_free.
//   __real_free is the original newlib free. Not redirected: calls inside
//   the object that defines free (newlib itself, irrelevant here).
//
//   __wrap_free(p): p in wifiHeap ? multi_heap_free(wifiHeap, p)
//                                 : __real_free(p)
//
//   Arena blocks must go back to wifiHeap, not be ignored: IPC messages
//   are allocated all the time and teardown needs an empty wifiHeap.
//   Never call ::free() inside the wrapper: it loops back into it.
//   Needed because esp_wifi_ipc_internal and wifi_ipc_process free IPC
//   messages (allocated via our osi hook) with plain free() (IDF 4.4.7).
//   IDF 6.1: still ~2 Arena blocks per session reach plain free() (caller
//   not traced; measured 2026-10-26 with wFree bypassing free()).
//
// Build flag (platformio.ini, mode_remote): -Wl,--wrap=free
//   Missing flag fails the link: __real_free only exists with it.
//   Not wrapped: realloc, heap_caps_free/realloc. No WiFi caller passes
//   them an Arena pointer: the driver reallocs via osi hooks.
//
// Limits
//   - WiFi only while Arena is empty: never during a game.
//   - Pinned to the IDF osi table and task self-delete. Any IDF update:
//     recheck.
//   - Not routed, stays in the system heap: netif, tcpip task, event loop
//     (~9.6 KB, once per boot), lwIP pbufs/sockets/timers, driver queues.
//   - Task wait counts all tasks: no other task may start or end while
//     WiFi is on.
//   - --wrap=free costs an address compare on every free, firmware wide.
//   - Owner tracking (caller per block) only with WIFI_HEAP_DEBUG.
#ifdef ASSETS_REMOTE
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <esp_wifi.h>
#include <esp_netif.h>
#include <esp_wifi_default.h>
#include <esp_event.h>
#include <esp_heap_caps.h>
#include <esp_private/wifi_os_adapter.h>
#include <multi_heap.h>
#include "../../config.h"
#include "../wifi_radio.h"
#include "rtos.h"

namespace hal {

static constexpr uint32_t SETTLE_POLL_MS = 10;
static constexpr uint32_t SETTLE_POLLS_MAX = 20;

static wifi_osi_funcs_t osi;
static multi_heap_handle_t wifiHeap = nullptr;
static portMUX_TYPE wifiHeapMux = portMUX_INITIALIZER_UNLOCKED;
static uint32_t heapBytes = 0;
static uint8_t *heapStart = nullptr;
static uint8_t *heapEnd = nullptr;
static volatile uint32_t fallbacks = 0;  // allocations the Arena heap could not serve

extern "C" void __real_free(void *p);

static IRAM_ATTR bool inWifiHeap(const void *p) {
  return (const uint8_t *)p >= heapStart && (const uint8_t *)p < heapEnd;
}

#ifdef WIFI_HEAP_DEBUG
// WIFI_HEAP_DEBUG: caller of each live Arena heap block, printed when blocks
// survive deinit (resolve with addr2line on the .elf)
static constexpr uint32_t OWNERS_MAX = 128;

struct Owner {
  void *p;
  void *caller;
};

static Owner owners[OWNERS_MAX];
static volatile uint32_t ownersLost = 0;

static IRAM_ATTR void ownerSet(void *p, void *caller) {
  portENTER_CRITICAL_SAFE(&wifiHeapMux);
  uint32_t i = 0;
  while (i < OWNERS_MAX && owners[i].p) {
    i++;
  }
  if (i < OWNERS_MAX) {
    owners[i] = {p, caller};
  } else {
    ownersLost++;
  }
  portEXIT_CRITICAL_SAFE(&wifiHeapMux);
}

static IRAM_ATTR void ownerClear(void *p) {
  portENTER_CRITICAL_SAFE(&wifiHeapMux);
  for (uint32_t i = 0; i < OWNERS_MAX; i++) {
    if (owners[i].p == p) {
      owners[i].p = nullptr;
      break;
    }
  }
  portEXIT_CRITICAL_SAFE(&wifiHeapMux);
}
#else
static inline void ownerSet(void *, void *) { }
static inline void ownerClear(void *) { }
#endif

static IRAM_ATTR void heapFree(void *p) {
  ownerClear(p);
  multi_heap_free(wifiHeap, p);
}

extern "C" IRAM_ATTR void __wrap_free(void *p) {
  if (inWifiHeap(p)) {
    heapFree(p);
    return;
  }
  __real_free(p);
}

// Arena memory is internal DRAM: DMA-capable, like _malloc_internal's
static IRAM_ATTR void *heapAlloc(size_t n, void *caller) {
  void *p = wifiHeap ? multi_heap_malloc(wifiHeap, n) : nullptr;
  if (p) {
    ownerSet(p, caller);
    return p;
  }
  if (wifiHeap) {
    fallbacks++;
  }
  return g_wifi_osi_funcs._malloc_internal(n);
}

static IRAM_ATTR void *heapZalloc(size_t n, void *caller) {
  void *p = heapAlloc(n, caller);
  if (p) {
    memset(p, 0, n);
  }
  return p;
}

// Arena heap full: move the block to the system heap
static IRAM_ATTR void *reallocWifiHeap(void *p, size_t n, void *caller) {
  ownerClear(p);
  void *q = multi_heap_realloc(wifiHeap, p, n);
  if (q) {
    ownerSet(q, caller);
    return q;
  }
  if (!n) {
    return q;
  }
  fallbacks++;
  q = g_wifi_osi_funcs._malloc_internal(n);
  if (q) {
    const size_t old = multi_heap_get_allocated_size(wifiHeap, p);
    memcpy(q, p, old < n ? old : n);
    multi_heap_free(wifiHeap, p);
  } else {
    ownerSet(p, caller);  // realloc failed: old block stays
  }
  return q;
}

#define CALLER __builtin_return_address(0)

// pointers from before the Arena heap, or fallbacks, keep the default realloc
static IRAM_ATTR void *wReallocInt(void *p, size_t n) {
  if (!p) {
    return heapAlloc(n, CALLER);
  }
  return inWifiHeap(p) ? reallocWifiHeap(p, n, CALLER) : g_wifi_osi_funcs._realloc_internal(p, n);
}

static IRAM_ATTR void *wRealloc(void *p, size_t n) {
  if (!p) {
    return heapAlloc(n, CALLER);
  }
  return inWifiHeap(p) ? reallocWifiHeap(p, n, CALLER) : g_wifi_osi_funcs._wifi_realloc(p, n);
}

// WiFi task stack + TCB in the Arena heap (static task), so the system heap
// needs no big contiguous block. The task deletes itself on deinit
// (pp_delete_task), the idle task then still touches its TCB: memory is
// freed only after the task count drops back (tasksGone).
static constexpr uint32_t WIFI_TASKS_MAX = 4;
static constexpr uint32_t TASK_EXIT_TIMEOUT_MS = 1000;
static constexpr uint32_t TASK_EXIT_POLL_MS = 10;

struct TaskMem {
  StaticTask_t *tcb;
  StackType_t *stack;
};

static TaskMem taskMem[WIFI_TASKS_MAX];
static UBaseType_t tasksBefore = 0;

static int32_t wTaskCreatePinned(void *fn, const char *name, uint32_t stackBytes, void *param, uint32_t prio,
                                 void *handle, uint32_t core) {
  uint32_t i = 0;
  while (i < WIFI_TASKS_MAX && taskMem[i].tcb) {
    i++;
  }
  if (i == WIFI_TASKS_MAX) {
    return g_wifi_osi_funcs._task_create_pinned_to_core(fn, name, stackBytes, param, prio, handle, core);
  }

  // IDF stack depth is in bytes
  StaticTask_t *tcb = (StaticTask_t *)heapAlloc(sizeof(StaticTask_t), CALLER);
  StackType_t *stack = (StackType_t *)heapAlloc(stackBytes, CALLER);
  TaskHandle_t t = nullptr;
  if (tcb && stack) {
    t = xTaskCreateStaticPinnedToCore((TaskFunction_t)fn, name, stackBytes, param, prio, stack, tcb,
                                      core < portNUM_PROCESSORS ? core : tskNO_AFFINITY);
  }
  if (!t) {
    free(tcb);
    free(stack);
    return pdFAIL;
  }

  taskMem[i] = {tcb, stack};
  if (handle) {
    *(TaskHandle_t *)handle = t;
  }
  return pdPASS;
}

static int32_t wTaskCreate(void *fn, const char *name, uint32_t stackBytes, void *param, uint32_t prio,
                           void *handle) {
  return wTaskCreatePinned(fn, name, stackBytes, param, prio, handle, tskNO_AFFINITY);
}

// idle task done with the deleted WiFi tasks' TCBs
static bool tasksGone() {
  for (uint32_t ms = 0; ms < TASK_EXIT_TIMEOUT_MS; ms += TASK_EXIT_POLL_MS) {
    const bool gone = uxTaskGetNumberOfTasks() <= tasksBefore;
    // count drops right before prvDeleteTCB: one more poll lets it finish
    vTaskDelay(pdMS_TO_TICKS(TASK_EXIT_POLL_MS));
    if (gone) {
      return true;
    }
  }
  return false;
}

static void taskMemFree() {
  if (!tasksGone()) {
    printf("wifi: WiFi tasks still alive after deinit\n");
    abort();
  }
  for (uint32_t i = 0; i < WIFI_TASKS_MAX; i++) {
    free(taskMem[i].tcb);
    free(taskMem[i].stack);
    taskMem[i] = {};
  }
}

static IRAM_ATTR void *wMalloc(size_t n) { return heapAlloc(n, CALLER); }
static IRAM_ATTR void *wMalloc32(unsigned int n) { return heapAlloc(n, CALLER); }
static IRAM_ATTR void *wZalloc(size_t n) { return heapZalloc(n, CALLER); }
static IRAM_ATTR void *wCalloc(size_t n, size_t s) { return heapZalloc(n * s, CALLER); }
static IRAM_ATTR void wFree(void *p) { free(p); }

static void heapLog(const char *step) {
  multi_heap_info_t info = {};
  if (wifiHeap) {
    multi_heap_get_info(wifiHeap, &info);
  }
  printf("wifi: %-10s Free=%u MaxAlloc=%u MinFree=%u Arena heap now=%u peak=%u fallbacks=%u\n", step,
         heap_caps_get_free_size(MALLOC_CAP_8BIT), heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
         heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT), info.total_allocated_bytes,
         wifiHeap ? heapBytes - info.minimum_free_bytes : 0, fallbacks);
}

static void heapOpen(uint8_t *heap, uint32_t bytes) {
  heapBytes = bytes;
  heapStart = heap;
  heapEnd = heapStart + bytes;
  wifiHeap = multi_heap_register(heapStart, bytes);
  multi_heap_set_lock(wifiHeap, &wifiHeapMux);  // portMUX is recursive, as heap_caps uses it
}

// the caller reuses this memory next (the game unpacks into it): nothing
// may stay allocated
static void heapClose() {
  multi_heap_info_t info;
  multi_heap_get_info(wifiHeap, &info);
  if (info.allocated_blocks) {
    printf("wifi: Arena heap not empty after deinit: %u blocks, %u bytes\n",
           info.allocated_blocks, info.total_allocated_bytes);
#ifdef WIFI_HEAP_DEBUG
    printf("wifi: owners lost %u\n", ownersLost);
    for (uint32_t i = 0; i < OWNERS_MAX; i++) {
      if (owners[i].p) {
        printf("wifi:   %p %u bytes from %p\n", owners[i].p,
               multi_heap_get_allocated_size(wifiHeap, owners[i].p), owners[i].caller);
      }
    }
#endif
    abort();
  }
  wifiHeap = nullptr;
  heapStart = heapEnd = nullptr;
}

// failed driver call: print it, the boot log shows which step broke
static bool ok(esp_err_t err, const char *call) {
  if (err != ESP_OK) {
    printf("wifi: %s: %s\n", call, esp_err_to_name(err));
  }
  return err == ESP_OK;
}

// set by join(), then by the driver's events (event loop task)
static volatile WifiRadio::Link linkState = WifiRadio::Link::FAILED;

static void onEvent(void *, esp_event_base_t base, int32_t id, void *data) {
  if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    linkState = WifiRadio::Link::UP;
    return;
  }
  if (base != WIFI_EVENT) {
    return;
  }

  if (id == WIFI_EVENT_STA_CONNECTED) {
    const wifi_event_sta_connected_t *e = (const wifi_event_sta_connected_t *)data;
    printf("wifi: associated, channel %u, auth %u\n", e->channel, e->authmode);
  } else if (id == WIFI_EVENT_STA_DISCONNECTED) {
    // reason codes: wifi_err_reason_t (201 no AP found, 2 auth expired, 8 we left)
    const wifi_event_sta_disconnected_t *e = (const wifi_event_sta_disconnected_t *)data;
    printf("wifi: disconnected, reason %u, rssi %d\n", e->reason, e->rssi);
    linkState = WifiRadio::Link::FAILED;
  }
}

// persistent across game starts: tcpip task, event loop, netif
static void initOnce() {
  static bool done = false;
  if (done) {
    return;
  }
  done = true;
  esp_netif_init();
  esp_event_loop_create_default();
  esp_netif_create_default_wifi_sta();
  esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, onEvent, nullptr);
  esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, onEvent, nullptr);
}

// a task that deleted itself (the emulation task, just stopped) is counted
// until the idle task frees it: wait until the count settles, or the
// tasksGone() check in stop() could free a WiFi task stack too early
static void tasksSettle() {
  UBaseType_t n = uxTaskGetNumberOfTasks();
  for (uint32_t i = 0; i < SETTLE_POLLS_MAX; i++) {
    sleepMs(SETTLE_POLL_MS);
    const UBaseType_t now = uxTaskGetNumberOfTasks();
    if (now == n) {
      return;
    }
    n = now;
  }
}

// driver init on the Arena heap + start, station mode, no connect
static bool driverStart() {
  osi = g_wifi_osi_funcs;
  osi._malloc = wMalloc32;
  osi._free = wFree;
  osi._malloc_internal = wMalloc;
  osi._realloc_internal = wReallocInt;
  osi._calloc_internal = wCalloc;
  osi._zalloc_internal = wZalloc;
  osi._wifi_malloc = wMalloc;
  osi._wifi_realloc = wRealloc;
  osi._wifi_calloc = wCalloc;
  osi._wifi_zalloc = wZalloc;
  osi._task_create_pinned_to_core = wTaskCreatePinned;
  osi._task_create = wTaskCreate;
  tasksSettle();
  tasksBefore = uxTaskGetNumberOfTasks();

  wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
  cfg.osi_funcs = &osi;
  cfg.nvs_enable = 0;  // no flash writes on connect
  // Arduino's values: IDF defaults reserve 8 static TX + 8 RX buffers at
  // init (~1.6 KB each) and run out of heap
  cfg.static_tx_buf_num = 0;
  cfg.dynamic_tx_buf_num = 32;
  cfg.tx_buf_type = 1;
  cfg.cache_tx_buf_num = 4;
  cfg.static_rx_buf_num = 4;
  cfg.dynamic_rx_buf_num = 32;
  if (!ok(esp_wifi_init(&cfg), "esp_wifi_init")) {
    return false;
  }

  ok(esp_wifi_set_storage(WIFI_STORAGE_RAM), "esp_wifi_set_storage");
  ok(esp_wifi_set_mode(WIFI_MODE_STA), "esp_wifi_set_mode");
#ifdef GALAGINO_WIFI_COUNTRY
  // default "01" (world safe) scans channels 1-11 only: fixed country, AP's
  // 802.11d country ignored
  ok(esp_wifi_set_country_code(GALAGINO_WIFI_COUNTRY, false), "esp_wifi_set_country_code");
#endif
  linkState = WifiRadio::Link::FAILED;
  return ok(esp_wifi_start(), "esp_wifi_start");
}

bool WifiRadio::start(uint8_t *heap, uint32_t heapBytes) {
  initOnce();
  heapOpen(heap, heapBytes);
  return driverStart();
}

// blocking all-channel scan (~1.5 s); the records are driver memory, fetched one by one
uint32_t WifiRadio::scan(const char *ssid, Ap *out, uint32_t max) {
  wifi_scan_config_t cfg = {};
  cfg.ssid = (uint8_t *)ssid;
  cfg.scan_type = WIFI_SCAN_TYPE_ACTIVE;
  if (!ok(esp_wifi_scan_start(&cfg, true), "esp_wifi_scan_start")) {
    return 0;
  }

  uint32_t count = 0;
  wifi_ap_record_t record;
  while (esp_wifi_scan_get_ap_record(&record) == ESP_OK) {
    Ap ap;
    memcpy(ap.bssid, record.bssid, sizeof(ap.bssid));
    ap.channel = record.primary;
    ap.rssi = record.rssi;
    addAp(out, count, max, ap);
  }
  esp_wifi_clear_ap_list();
  return count;
}

// this BSSID only: the driver probes the AP's channel, no scan
bool WifiRadio::join(const char *ssid, const char *pass, const Ap &ap) {
  wifi_config_t sta = {};
  strncpy((char *)sta.sta.ssid, ssid, sizeof(sta.sta.ssid));
  strncpy((char *)sta.sta.password, pass, sizeof(sta.sta.password));
  sta.sta.bssid_set = true;
  memcpy(sta.sta.bssid, ap.bssid, sizeof(ap.bssid));
  sta.sta.channel = ap.channel;
  sta.sta.scan_method = WIFI_FAST_SCAN;

  linkState = Link::JOINING;
  if (!ok(esp_wifi_set_config(WIFI_IF_STA, &sta), "esp_wifi_set_config") ||
      !ok(esp_wifi_connect(), "esp_wifi_connect")) {
    linkState = Link::FAILED;
    return false;
  }
  return true;
}

WifiRadio::Link WifiRadio::link() {
  return linkState;
}

void WifiRadio::stop() {
  esp_wifi_disconnect();
  esp_wifi_stop();
  esp_wifi_deinit();
  taskMemFree();
  heapLog("down");
  heapClose();
}
} // namespace hal
#endif
