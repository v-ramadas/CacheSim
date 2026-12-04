// Definitions of the simulator-wide globals (moved out of main.cc so the simulator links as a library).
#include "cachesim.h"

uint64_t cachesim::instCount = 0;
uint64_t cachesim::prevInstCount = 0;

uint64_t cachesim::BLOCK_SIZE = CACHELINE_SIZE;

bool cachesim::DEBUG = false;
bool cachesim::DEBUG_ALL = false;
bool cachesim::L1_DEBUG = false;
bool cachesim::LLC_DEBUG = false;
bool cachesim::REPLACEMENT_POLICY_DEBUG = false;
bool cachesim::NO_ISO_AREA = false;
bool cachesim::GEN_STATS = false;
bool cachesim::ENABLE_PREDICTOR = false;
//TODO: Figure out a good value
uint64_t cachesim::WARMUP_INSTRUCTIONS = 0;//2*16*2048;
bool cachesim::dropBlocks = false;
bool cachesim::useMemSignature = false;
bool cachesim::isoArea = false;
uint64_t cachesim::START_DEBUG = 0;
uint64_t cachesim::END_DEBUG = 10000000;

bool performance::DETAILED_DRAM = false;

bool cachesim::SET_DUELING = false;
int cachesim::NUM_DUELS = 64;
uint64_t cachesim::PSEL_MAX = 4096;
uint64_t cachesim::PSEL_THRESHOLD = cachesim::PSEL_MAX >> 1;
uint64_t cachesim::PSEL_HYSTERESIS = UINT64_MAX;   // unset: PSEL_MAX / 8
uint64_t cachesim::DUELING_PERIOD = 1000000;

DuelingMode cachesim::DUELING_MODE = DuelingMode::PSEL;
bool cachesim::LOG_DUELING_METRICS = false;

uint64_t cachesim::CONF_EPOCH = 10000;
uint64_t cachesim::CONF_MAX = 1;
uint64_t cachesim::CONF_MARGIN = cachesim::PSEL_THRESHOLD;
double cachesim::Z_THRESHOLD = 2.0;

// Validated against the 9-trace pr_spmv suite at CONF_EPOCH=10000: smaller
// windows (e.g. 20 checkpoints) have too little data to be safe at any
// reasonable threshold (false-locked on web-BerkStan even at z=7.0). 1600
// checkpoints / z=2.5 was the smallest safe combination found - 3 of 4
// known-negative traces stay safe, and the 5 true-positive traces converge
// noticeably faster than the cumulative-only test.
uint64_t cachesim::Z_WINDOW_SIZE = 1600;
double cachesim::WINDOW_Z_THRESHOLD = 2.5;

PerformanceModel cachesim::performanceModel;

bool cachesim::USE_GHOST_CACHE = false;
uint64_t cachesim::GHOST_CACHE_SIZE = 32;
GhostCache cachesim::ghostCache;
bool cachesim::GHOST_CACHE_DEBUG = false;
uint64_t cachesim::GHOST_CACHE_MIN_SERVICED = 1;
uint64_t cachesim::L1_NUM_SETS = 128;
uint64_t cachesim::L1_NUM_WAYS = 16;
bool cachesim::L2_ENABLED = false;
uint64_t cachesim::TAG_BDI_BASES = 8;
uint64_t cachesim::TAG_BDI_DELTA = 10;
bool cachesim::TAG_BDI_UNCONSTRAINED = false;
bool cachesim::DEBUG_TAG_BDI = false;
bool cachesim::DEBUG_TIMING = false;
bool cachesim::AMOEBA = false;
AmoebaInsert cachesim::AMOEBA_INSERT = AmoebaInsert::SPAN;
uint64_t cachesim::AMOEBA_WORDS = 0;
bool cachesim::AMOEBA_FREE_TAGS = false;
bool cachesim::L1_AMOEBA = false;
L1AmoebaFetch cachesim::L1_AMOEBA_FETCH = L1AmoebaFetch::HISTORY;
bool cachesim::L1_AMOEBA_KEEP_LLC = false;
uint64_t cachesim::TRACE_LINE = 0;
uint64_t cachesim::L2_NUM_SETS = 1024;
uint64_t cachesim::L2_NUM_WAYS = 16;
