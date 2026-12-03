/******************************************************************************
This source code is licensed under the MIT license found in the
LICENSE file in the root directory of this source tree.
*******************************************************************************/

// Test-only stand-in for ASTRA-Sim's Sys and Workload.
//
// AnalyticalMemory uses exactly one Sys member, register_event(), and hands
// completions to the issuing Workload. This header replaces the real
// astra-sim/system/Sys.hh on the include path of tests/test_pim_queues.cc so
// the backend can be driven by a deterministic event queue without building
// the rest of ASTRA-Sim.

#ifndef __ANALYTICAL_MEMORY_TEST_SYS_STUB_HH__
#define __ANALYTICAL_MEMORY_TEST_SYS_STUB_HH__

#include <cstdint>
#include <map>
#include <queue>
#include <tuple>
#include <unordered_map>  // AnalyticalMemory.hh gets it through the real Sys.hh
#include <vector>

#include "astra-sim/system/CallData.hh"
#include "astra-sim/system/Callable.hh"
#include "astra-sim/system/Common.hh"

namespace AstraSim {

class EventQueue {
  public:
    void push(Tick delta, Callable* callable, EventType type, CallData* data) {
        events.push(Event{now + delta, next_seq++, callable, type, data});
    }

    // Fire events in time order; events registered at the same time fire in
    // registration order, as ASTRA-Sim's event list does.
    void run() {
        while (!events.empty()) {
            Event e = events.top();
            events.pop();
            now = e.time;
            e.callable->call(e.type, e.data);
        }
    }

    Tick now = 0;

  private:
    struct Event {
        Tick time;
        uint64_t seq;
        Callable* callable;
        EventType type;
        CallData* data;
        bool operator>(const Event& o) const {
            return std::tie(time, seq) > std::tie(o.time, o.seq);
        }
    };
    std::priority_queue<Event, std::vector<Event>, std::greater<Event>> events;
    uint64_t next_seq = 0;
};

class Sys {
  public:
    Sys(int id, EventQueue* queue) : id(id), queue(queue) {}

    void register_event(Callable* callable,
                        EventType event,
                        CallData* callData,
                        Tick delta_cycles) {
        queue->push(delta_cycles, callable, event, callData);
    }

    int id;
    EventQueue* queue;
};

// Records when each memory request (keyed by WorkloadLayerHandlerData::node_id)
// is reported complete to the workload.
class Workload : public Callable {
  public:
    explicit Workload(EventQueue* queue) : queue(queue) {}
    void call(EventType type, CallData* data) override;

    EventQueue* queue;
    std::map<uint64_t, Tick> finish;
};

}  // namespace AstraSim

#endif /* __ANALYTICAL_MEMORY_TEST_SYS_STUB_HH__ */
