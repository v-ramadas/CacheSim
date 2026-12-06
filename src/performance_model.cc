#include "performance_model.h"
#include <fstream>
#include <cstdio>
#include <cstdlib>

// Debug (2026-12-04): CACHESIM_DRAM_LOG=<file> records every DRAM request as 5 x uint64 {pkt_time fs, controller,
// queue delay fs, (core << 1) | is_write, address}; CACHESIM_DRAM_LOG_MAX caps the count (default 10M). Off when unset.
namespace {
FILE* dram_log = nullptr;
uint64_t dram_log_left = 0;
bool dram_log_init = false;
void log_dram(uint64_t pkt_time, uint64_t ctrl, uint64_t qdelay, uint32_t core, bool is_write, uint64_t address) {
    if (!dram_log_init) {
        dram_log_init = true;
        if (const char* f = std::getenv("CACHESIM_DRAM_LOG")) {
            dram_log = std::fopen(f, "wb");
            const char* m = std::getenv("CACHESIM_DRAM_LOG_MAX");
            dram_log_left = m ? std::strtoull(m, nullptr, 10) : 10000000ULL;
        }
    }
    if (!dram_log || !dram_log_left) return;
    uint64_t rec[5] = {pkt_time, ctrl, qdelay, (uint64_t(core) << 1) | (is_write ? 1 : 0), address};
    std::fwrite(rec, sizeof rec, 1, dram_log);
    if (--dram_log_left == 0) { std::fclose(dram_log); dram_log = nullptr; }
}
}

// Performance Model Initialization
PerformanceModel::PerformanceModel(const std::string& filename) {
    configs.resize(static_cast<size_t>(Params::numParameters), static_cast<ParamType>(0));
    populateModel(filename);
}

void PerformanceModel::populateModel(const std::string& filename) {
    //configs.resize(static_cast<size_t>(Params::numParameters)-1, 0);

    populateModel(PerformanceModel::parseConfigFile(filename), filename);
}

void PerformanceModel::populateModel(const std::unordered_map<std::string, ParamType>& params, const std::string& source) {
    for (const auto& [param, value]: params) {
        if (stringToEnumMap.find(param) == stringToEnumMap.end()) {
            throw std::runtime_error(fmt::format(
                "Fatal: Unrecognized parameter {} in {}.",
                    param, source
            ));
        } else {
            configs[static_cast<ParamType>(stringToEnumMap.at(param))] = value;
        }
    }

    memory.init();
}

std::vector<std::string> PerformanceModel::paramNames() {
    std::vector<std::string> names(static_cast<size_t>(Params::numParameters));
    for (const auto& [name, id]: stringToEnumMap)
        names[static_cast<size_t>(id)] = name;
    return names;
}

// Helper Functions

std::string PerformanceModel::trim(const std::string& str) {
    size_t first = str.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return "";
    size_t last = str.find_last_not_of(" \t\r\n");
    return str.substr(first, (last - first + 1));
}
    
std::unordered_map<std::string, ParamType> PerformanceModel::parseConfigFile(const std::string& filename) {
    std::unordered_map<std::string, ParamType> configData;
    std::ifstream file(filename);
    if (!file.is_open()) {
        std::cerr << "Error: Could not open file " << filename << std::endl;
        return configData;
    }
    std::string line;
    while (std::getline(file, line)) {
        line = PerformanceModel::trim(line);
        // 1. Skip empty lines or comment lines starting with // or #
        if (line.empty() || line.rfind("//", 0) == 0 || line.rfind("#", 0) == 0) {
            continue;
        }
        // 2. Locate the colon delimiter
        size_t colonPos = line.find(':');
        if (colonPos == std::string::npos) {
            continue; // Skip lines that don't match the "key: value" format
        }
        // 3. Extract and clean the key and value strings
        std::string key = PerformanceModel::trim(line.substr(0, colonPos));
        std::string valStr = PerformanceModel::trim(line.substr(colonPos + 1));
        // 4. Convert the value string to a float and store it
        try {
            float value = std::stof(valStr);
            configData[key] = value;
        } catch (const std::invalid_argument& e) {
            std::cerr << "Warning: Could not parse value for key '" << key << "': " << valStr << std::endl;
        }
    }

    file.close();
    return configData;
}


// Performance Model Behavior

void PerformanceModel::updateCycles(const std::string& action, uint64_t numInstructions) {
    ParamType latency = getParam(action);
    numCycles += numInstructions*latency;
}

ParamType PerformanceModel::getParam(const std::string& param) {
    if (stringToEnumMap.find(param) == stringToEnumMap.end()) {
        fmt::print("[FATAL] {} not found\n", param);
        std::exit(1);
    }
    return configs[static_cast<ParamType>(stringToEnumMap.at(param))];
}

void PerformanceModel::printParams() {
    for (const auto& [param, value]: stringToEnumMap) {
        fmt::print("{}: {}\n",
                param, configs[static_cast<ParamType>(value)]);
    }
}

void PerformanceModel::processCPU(const uint64_t numInstructions) {
    // IPC 1: every instruction takes one cycle (a memory access's cycle is its L1D lookup; misses add the lower
    // levels' cycles separately). The caller passes the instructions retired since the core's previous access.
    numCycles += numInstructions;
}


void PerformanceModel::processL1D(uint64_t /*address*/, bool is_hit, bool is_fill) {
    if (is_fill) {
        numCycles += (getParam("l1d_latency")+1)/2;
    } else if (is_hit) {
        numCycles += ((getParam("l1d_latency")-1)/2);
    } else {
        numCycles += ((getParam("l1d_latency")-1)/2);
    }
}

// Optional L2 (--l2). l2_latency comes from the config (default.cfg: 11); it
// falls back to 11 cycles when a config file does not set it.
uint64_t PerformanceModel::l2LookupCycles() {
    uint64_t latency = getParam("l2_latency");
    if (latency == 0) latency = 11;
    return (latency-1)/2;
}

uint64_t PerformanceModel::llcLookupCycles() {
    return (getParam("llc_latency")-1)/2;
}

void PerformanceModel::processL2(uint64_t /*address*/, bool /*is_hit*/, bool is_fill) {
    uint64_t latency = getParam("l2_latency");
    if (latency == 0) latency = 11;
    if (is_fill) {
        numCycles += (latency+1)/2;
    } else {
        numCycles += l2LookupCycles();   // hit or miss
    }
}

void PerformanceModel::processLLC(uint64_t /*address*/, bool /*is_hit*/, bool is_fill) {
    if (is_fill) {
        numCycles += (getParam("llc_latency")+1)/2;
    } else {
        numCycles += llcLookupCycles();  // hit or miss
    }
}

uint64_t PerformanceModel::detailedMemoryTicks(const uint64_t address, uint64_t memoryTicks, bool shouldRefresh) {
    uint64_t processCycles = 0;
    //TODO: Implement bus turnaround to switch between read and write
    // Refresh
    if (shouldRefresh) {
        memory.lastRefresh = memoryTicks;
        processCycles += memory.tRFC;
        std::fill(memory.openRowList.begin(), memory.openRowList.end(), UINT64_MAX);
    }

    // Bank Access
    uint64_t rank = memory.get_value(address, memory.rank_idx_max, memory.rank_idx_min);;
    uint64_t bankgroup = memory.get_value(address, memory.bankgroup_idx_max, memory.bankgroup_idx_min); 
    bankgroup = rank*getParam("memory_bankgroups"s) + bankgroup;
    uint64_t bank = memory.get_value(address, memory.bank_idx_max, memory.bank_idx_min);
    bank = bankgroup*getParam("memory_banks"s) + bank;
    //TODO: Bus congestion
    if (memory.bankgroupReadyStall[bankgroup] > memoryTicks) {
        processCycles += (memory.bankgroupReadyStall[bankgroup]-memoryTicks) + memory.busReturnTime;
    } else {
        processCycles += memory.busReturnTime;
    }
    memory.bankgroupReadyStall[bankgroup] = memoryTicks + memory.busReturnTime + memory.busBankgroupStall;

    // Service Request
    uint64_t row = memory.get_value(address, memory.row_idx_max, memory.row_idx_min);
    if (memory.openRowList[bank] == row) {
        processCycles++;
    } else if (memory.openRowList[bank] == UINT64_MAX) {
        // No open row
        processCycles += memory.tRCD;
        memory.openRowList[bank] = row;
    } else {
        processCycles += memory.tRP + memory.tRCD;
        memory.openRowList[bank] = row;
    }
    processCycles += memory.tCAS;
    return processCycles;
}

void PerformanceModel::initDram(uint32_t num_cores) {
    if (getParam("cpu_frequency") == 0)
        throw std::runtime_error("Fatal: cpu_frequency is 0 (needed to convert DRAM nanoseconds to cycles)");
    sniper_dram.init(sniper_cfg, num_cores, 64);
    fs_remainder.assign(num_cores, 0);
}

void PerformanceModel::processMemory(const uint64_t address, uint64_t now_cycles, uint32_t core) {
    uint64_t memoryTicks = (now_cycles*1000000.0d/getParam("cpu_frequency"));
    bool shouldRefresh = memoryTicks >= memory.lastRefresh + memory.tREF;

    if (dram_model == DramModel::SIMPLE) {
        uint64_t processCycles = 0;
        if (performance::DETAILED_DRAM) {
            processCycles = detailedMemoryTicks(address, memoryTicks, shouldRefresh);
        } else {
            processCycles += memory.tCAS + memory.tRCD + memory.busReturnTime;
            if (shouldRefresh) {
                memory.lastRefresh = memoryTicks;
                processCycles += memory.tRFC;
            }
        }
        numCycles += uint64_t((processCycles/1000000.0d)*getParam("cpu_frequency"));
        return;
    }

    // Sniper: the request reaches its controller at the core's true time (cycles plus carried femtoseconds).
    if (core >= fs_remainder.size())
        fs_remainder.resize(core + 1, 0);
    const uint64_t period = periodFs();
    const sniper::fs_t pkt_time = now_cycles * period + fs_remainder[core];
    sniper::DramController& ctrl = sniper_dram.controller(address);
    sniper::fs_t latency;
    if (performance::DETAILED_DRAM) {
        uint64_t ours = uint64_t((detailedMemoryTicks(address, memoryTicks, shouldRefresh)/1000000.0d)*getParam("cpu_frequency"));
        latency = ctrl.getQueueAndTransfer(pkt_time, 64) + ours * period;
    } else {
        latency = ctrl.getAccessLatency(pkt_time, 64);
    }
    log_dram(pkt_time, sniper_dram.home(address), ctrl.last_queue_delay, core, false, address);
    sniper_dram.reads++;
    sniper_dram.read_latency_sum += latency;
    sniper_dram.read_queue_sum += ctrl.last_queue_delay;
    sniper::fs_t owed = latency + fs_remainder[core];
    numCycles += owed / period;
    fs_remainder[core] = owed % period;
}

void PerformanceModel::writebackMemory(const uint64_t address, uint64_t now_cycles, uint32_t core) {
    if (dram_model == DramModel::SIMPLE)
        return;
    if (core >= fs_remainder.size())
        fs_remainder.resize(core + 1, 0);
    const sniper::fs_t pkt_time = now_cycles * periodFs() + fs_remainder[core];
    sniper::DramController& ctrl = sniper_dram.controller(address);
    // Sniper's putDataToDram goes through the same getAccessLatency; the evicting core does not wait for it.
    if (performance::DETAILED_DRAM)
        ctrl.getQueueAndTransfer(pkt_time, 64);
    else
        ctrl.getAccessLatency(pkt_time, 64);
    log_dram(pkt_time, sniper_dram.home(address), ctrl.last_queue_delay, core, true, address);
    sniper_dram.writes++;
    sniper_dram.write_queue_sum += ctrl.last_queue_delay;
}

void PerformanceModel::printDramStats() {
    if (dram_model == DramModel::SNIPER && sniper_dram.ready())
        sniper_dram.print_stats();
}
