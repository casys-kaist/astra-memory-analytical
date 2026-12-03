/******************************************************************************
This source code is licensed under the MIT license found in the
LICENSE file in the root directory of this source tree.
*******************************************************************************/

// Regression tests for AnalyticalMemory's PIM channel queues.
//
// Each (device, PIM channel) pair owns one FIFO queue: requests to the same
// pair are serialized, requests to different pairs run independently. A
// device is a node for remote memory, and every node has pim_channels
// channels. Run through tests/run_tests.sh.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include <unistd.h>

#include "astra-sim/system/WorkloadLayerHandlerData.hh"
#include "extern/memory_backend/analytical/AnalyticalMemory.hh"

using namespace AstraSim;
using Analytical::AnalyticalMemory;

void Workload::call(EventType, CallData* data) {
    auto* wlhd = static_cast<WorkloadLayerHandlerData*>(data);
    finish[wlhd->node_id] = queue->now;
}

namespace {

struct Request {
    uint32_t device;
    uint32_t channel;
    uint64_t pim_runtime;
    uint64_t tensor_size = 0;
};

class Harness {
  public:
    Harness(const std::string& memory_type,
            uint32_t num_devices,
            uint32_t pim_channels,
            uint64_t mem_bw = 1,
            uint64_t mem_latency = 0)
        : workload(&queue) {
        char path[] = "/tmp/pim_queue_test_XXXXXX";
        int fd = mkstemp(path);
        if (fd < 0) {
            std::perror("mkstemp");
            std::exit(2);
        }
        close(fd);
        std::ofstream(path) << "{\"memory-type\": \"" << memory_type
                            << "\", \"memory-location\": \"REMOTE_MEMORY\""
                            << ", \"mem-bw\": " << mem_bw
                            << ", \"mem-latency\": " << mem_latency
                            << ", \"num-devices\": " << num_devices
                            << ", \"pim-channels\": " << pim_channels << "}";
        memory = std::make_unique<AnalyticalMemory>(path);
        std::remove(path);
        // One Sys per device is enough: the backend only looks it up by id.
        for (uint32_t d = 0; d < num_devices + 1; d++) {
            systems.push_back(std::make_unique<Sys>(d, &queue));
            memory->set_sys(d, systems.back().get());
        }
    }

    // Issues every request at t = 0, in order, and returns each one's
    // completion time.
    std::vector<Tick> run(const std::vector<Request>& requests) {
        for (size_t i = 0; i < requests.size(); i++) {
            issue(i, requests[i]);
        }
        queue.run();
        std::vector<Tick> out;
        for (size_t i = 0; i < requests.size(); i++) {
            out.push_back(workload.finish.count(i) ? workload.finish[i] : 0);
        }
        return out;
    }

    void issue(size_t id, const Request& r) {
        auto wlhd = std::make_unique<WorkloadLayerHandlerData>();
        wlhd->sys_id = static_cast<int>(r.device);
        wlhd->workload = &workload;
        wlhd->node_id = id;
        wlhd->device_id = r.device;
        wlhd->pim_enabled = true;
        wlhd->pim_channel_id = r.channel;
        wlhd->pim_runtime = r.pim_runtime;
        memory->issue(r.tensor_size, wlhd.get());
        handles.push_back(std::move(wlhd));
    }

  private:
    EventQueue queue;
    Workload workload;
    std::unique_ptr<AnalyticalMemory> memory;
    std::vector<std::unique_ptr<Sys>> systems;
    std::vector<std::unique_ptr<WorkloadLayerHandlerData>> handles;
};

std::vector<Request> all_pairs(uint32_t devices, uint32_t channels, uint64_t runtime) {
    std::vector<Request> requests;
    for (uint32_t d = 0; d < devices; d++) {
        for (uint32_t c = 0; c < channels; c++) {
            requests.push_back({d, c, runtime});
        }
    }
    return requests;
}

int failures = 0;

void expect(const char* test, const std::vector<Tick>& got, const std::vector<Tick>& want) {
    if (got == want) {
        std::cout << "PASS " << test << std::endl;
        return;
    }
    failures++;
    std::cout << "FAIL " << test << ": completion times";
    for (size_t i = 0; i < got.size(); i++) {
        if (i >= want.size() || got[i] != want[i]) {
            std::cout << " [req " << i << " got " << got[i] << " want "
                      << (i < want.size() ? want[i] : 0) << "]";
        }
    }
    std::cout << std::endl;
}

void single_node_channels_run_in_parallel() {
    Harness h("PER_NODE_MEMORY_EXPANSION", 1, 4);
    expect(__func__, h.run(all_pairs(1, 4, 100)), std::vector<Tick>(4, 100));
}

void single_node_same_channel_is_fifo() {
    Harness h("PER_NODE_MEMORY_EXPANSION", 1, 4);
    expect(__func__, h.run({{0, 2, 100}, {0, 2, 50}, {0, 2, 25}}), {100, 150, 175});
}

void every_device_channel_pair_has_its_own_queue() {
    Harness h("PER_NODE_MEMORY_EXPANSION", 2, 64);
    expect(__func__, h.run(all_pairs(2, 64, 100)), std::vector<Tick>(128, 100));
}

void same_channel_on_different_nodes_is_independent() {
    Harness h("PER_NODE_MEMORY_EXPANSION", 2, 4);
    std::vector<Request> requests;
    for (uint32_t c = 0; c < 4; c++) {
        requests.push_back({0, c, 100});
        requests.push_back({1, c, 100});
    }
    expect(__func__, h.run(requests), std::vector<Tick>(8, 100));
}

void different_channels_on_one_node_are_independent() {
    Harness h("PER_NODE_MEMORY_EXPANSION", 2, 4);
    expect(__func__, h.run({{1, 0, 100}, {1, 1, 100}, {1, 2, 100}, {1, 3, 100}}),
           std::vector<Tick>(4, 100));
}

void same_channel_on_one_node_is_fifo() {
    // Legitimate contention: the three requests on node 1, channel 3 queue
    // behind each other in issue order; node 0's channel 3 does not.
    Harness h("PER_NODE_MEMORY_EXPANSION", 2, 4);
    expect(__func__, h.run({{1, 3, 100}, {1, 3, 50}, {0, 3, 100}, {1, 3, 25}}),
           {100, 150, 100, 175});
}

void more_devices_than_channels() {
    Harness h("PER_NODE_MEMORY_EXPANSION", 3, 2);
    expect(__func__, h.run(all_pairs(3, 2, 100)), std::vector<Tick>(6, 100));
}

void memory_pool_uses_the_same_layout() {
    Harness h("MEMORY_POOL", 2, 4);
    expect(__func__, h.run(all_pairs(2, 4, 100)), std::vector<Tick>(8, 100));
}

void load_store_time_is_added_to_pim_runtime() {
    // runtime = pim_runtime + mem_latency + tensor_size / mem_bw
    Harness h("PER_NODE_MEMORY_EXPANSION", 2, 4, /*mem_bw=*/10, /*mem_latency=*/5);
    expect(__func__, h.run({{1, 1, 100, 1000}, {1, 1, 100, 1000}}), {205, 410});
}

// Each of these must stop the simulation with a clear error rather than read
// or write another queue (or past the end of the queue vector).
int run_invalid(const std::string& which) {
    if (which == "channel-out-of-range") {
        Harness h("PER_NODE_MEMORY_EXPANSION", 2, 4);
        h.run({{0, 4, 100}});
    } else if (which == "device-out-of-range") {
        Harness h("PER_NODE_MEMORY_EXPANSION", 2, 4);
        h.run({{2, 0, 100}});
    } else if (which == "no-pim-queues") {
        // PIM queues exist only for PER_NODE_MEMORY_EXPANSION and MEMORY_POOL.
        Harness h("PER_NPU_MEMORY_EXPANSION", 2, 4);
        h.run({{0, 0, 100}});
    } else {
        std::cerr << "unknown case: " << which << std::endl;
        return 2;
    }
    return 0;  // reaching here means the invalid request was accepted
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::strcmp(argv[1], "--invalid") == 0) {
        return run_invalid(argv[2]);
    }
    single_node_channels_run_in_parallel();
    single_node_same_channel_is_fifo();
    every_device_channel_pair_has_its_own_queue();
    same_channel_on_different_nodes_is_independent();
    different_channels_on_one_node_are_independent();
    same_channel_on_one_node_is_fifo();
    more_devices_than_channels();
    memory_pool_uses_the_same_layout();
    load_store_time_is_added_to_pim_runtime();
    if (failures) {
        std::cout << failures << " test(s) failed" << std::endl;
        return 1;
    }
    std::cout << "all tests passed" << std::endl;
    return 0;
}
