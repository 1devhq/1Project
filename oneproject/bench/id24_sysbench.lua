-- SPDX-License-Identifier: GPL-2.0-only
-- Sysbench measures identical fresh logical allocations for each event.
local ffi = require("ffi")
ffi.cdef[[
typedef struct { double init_ms, read_ms, cleanup_ms; } id24_bench_result;
uint64_t id24_bench_expected(uint64_t count, unsigned rounds, unsigned reads,
                            unsigned random);
int id24_bench_event(unsigned mode, uint64_t count, unsigned rounds,
                     unsigned reads, unsigned random, uint64_t expected,
                     id24_bench_result *out);
]]
sysbench.cmdline.options = {
  id24_mode = {"eager, native, direct, or gather", "eager"},
  id24_mib = {"Logical size per event in MiB", 128},
  id24_rounds = {"Recipe arithmetic rounds (0-64)", 0},
  id24_reads = {"u64 accesses per event", 200000},
  id24_pattern = {"sequential or random", "sequential"},
  id24_helper = {"C helper shared library", "./oneproject/.build/libid24_sysbench.so"}
}

local lib, mode, count, rounds, reads, random, expected, result
local events, init, read, cleanup

function thread_init()
  local modes = {eager=0, native=1, direct=2, gather=3}
  mode = assert(modes[sysbench.opt.id24_mode], "invalid ID24 mode")
  count = sysbench.opt.id24_mib * 1024 * 1024 / 8
  reads = sysbench.opt.id24_reads
  rounds = sysbench.opt.id24_rounds
  local pattern = sysbench.opt.id24_pattern
  assert(pattern == "sequential" or pattern == "random")
  random = pattern == "random" and 1 or 0
  assert(count > 0 and count <= 134217728 and count == math.floor(count))
  assert(reads > 0 and reads <= 4294967295 and reads == math.floor(reads)
         and (random == 1 or reads <= count))
  assert(rounds >= 0 and rounds <= 64 and rounds == math.floor(rounds))
  assert(count * 8 * sysbench.opt.threads <= 1073741824,
         "native aggregate logical budget is 1 GiB")
  lib = ffi.load(sysbench.opt.id24_helper)
  expected = lib.id24_bench_expected(count, rounds, reads, random)
  result = ffi.new("id24_bench_result[1]")
  events, init, read, cleanup = 0, 0, 0, 0
end

function event()
  local rc = lib.id24_bench_event(mode, count, rounds, reads, random, expected, result)
  assert(rc == 0, "ID24 event failed: " .. tonumber(rc))
  events = events + 1
  init = init + result[0].init_ms
  read = read + result[0].read_ms
  cleanup = cleanup + result[0].cleanup_ms
end

function thread_done()
  if events > 0 then
    print(string.format("ID24 mode=%s events=%d init=%.3f ms read=%.3f ms cleanup=%.3f ms total=%.3f ms checksum=PASS",
      sysbench.opt.id24_mode, events, init/events, read/events, cleanup/events,
      (init+read+cleanup)/events))
  end
end
