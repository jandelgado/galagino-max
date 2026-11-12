#ifdef DEBUG_PROFILE

#include "../profile.h"
#include "../hal_attr.h"
#include "rtos.h"

#include <driver/gptimer.h>
#include <freertos/idf_additions.h>
#include <xtensa_context.h>

// One general purpose timer per core. Its interrupt is allocated on the core
// that registers the callback, so a short task pinned to each core sets its
// timer up; the timers then live as long as the firmware.
namespace hal {

static const int CORES = 2;
static const uint32_t TIMER_HZ = 1000000;
static const uint32_t SETUP_STACK = 4096, SETUP_PRIORITY = 5;
static const uint32_t SETUP_TIMEOUT_MS = 1000;
static const int LEVEL_1 = 1;  // never nests into another handler

static ProfileSample sampleFn;
static gptimer_handle_t timers[CORES];
static TaskHandle_t idleTasks[CORES];
static uint32_t periodTicks;
static Signal *setupDone;
static bool ready, running;

// Interrupt entry (portasm.S _frxt_int_enter) leaves the interrupted
// context as an XtExcFrame on the task's stack and its address in the
// TCB's first field, pxTopOfStack.
static bool HAL_FAST_CODE onAlarm(gptimer_handle_t, const gptimer_alarm_event_data_t *, void *) {
  const int core = xPortGetCoreID();
  const TaskHandle_t task = xTaskGetCurrentTaskHandleForCore(core);
  const XtExcFrame *frame = *(const XtExcFrame *const *)task;
  sampleFn(core, (uint32_t)frame->pc, task == idleTasks[core]);
  return false;  // no task woken
}

static bool createTimer(int core) {
  gptimer_config_t config = {};
  config.clk_src = GPTIMER_CLK_SRC_DEFAULT;
  config.direction = GPTIMER_COUNT_UP;
  config.resolution_hz = TIMER_HZ;
  config.intr_priority = LEVEL_1;
  if (gptimer_new_timer(&config, &timers[core]) != ESP_OK) {
    timers[core] = nullptr;
    return false;
  }

  gptimer_event_callbacks_t callbacks = {};
  callbacks.on_alarm = onAlarm;
  gptimer_alarm_config_t alarm = {};
  alarm.alarm_count = periodTicks;
  alarm.flags.auto_reload_on_alarm = true;
  return gptimer_register_event_callbacks(timers[core], &callbacks, nullptr) == ESP_OK &&
         gptimer_set_alarm_action(timers[core], &alarm) == ESP_OK &&
         gptimer_enable(timers[core]) == ESP_OK;
}

static void setupTask(void *ok) {
  *(bool *)ok = createTimer(coreId());
  setupDone->give();
  taskExit();
}

bool profileInit(uint32_t hz, ProfileSample sample) {
  static Signal done;
  setupDone = &done;
  sampleFn = sample;
  periodTicks = TIMER_HZ / hz;

  ready = true;
  for (int core = 0; core < CORES; core++) {
    idleTasks[core] = xTaskGetIdleTaskHandleForCore(core);
    bool ok = false;
    done.clear();
    const bool ran = taskSpawn(setupTask, &ok, "profile", SETUP_STACK, SETUP_PRIORITY, core) &&
                     done.take(SETUP_TIMEOUT_MS);
    ready = ready && ran && ok;
  }
  return ready;
}

void profileRun(bool run) {
  if (!ready || run == running) {
    return;
  }

  running = run;
  for (int core = 0; core < CORES; core++) {
    if (run) {
      gptimer_start(timers[core]);
    } else {
      gptimer_stop(timers[core]);
    }
  }
}

} // namespace hal

#endif // DEBUG_PROFILE
