# Image size and memory per stage

Measured at every stage (CLAUDE.md, rule 6). The figures come from
`tools/build.sh <board> size` (ESP-IDF v5.2.6, `esp_idf_size`) on a clean
build. "Static" memory is what the image reserves at link time. Free heap at
run time is lower and has to be measured on the hardware: `relay8-pico` has
no PSRAM, and Ghostlight's figures show a low-water mark of about 17 KB under
load even on a board with PSRAM.

- **App slot**: the smaller OTA app partition. 4 MB boards
  (`partitions_4mb.csv`) have two 1.75 MB slots.
- **Static DRAM / IRAM** (classic ESP32): `.data` + `.bss`, and IRAM code. The
  classic ESP32's IRAM is the tight one: Stage 3 adds the LAN8720 driver next
  to the W5500.
- **D/IRAM** (ESP32-S3): data and IRAM code share one region.

The `relay8-pico` bench checklist passed with 1.0.0-beta.1 (29 November 2026); run-time heap figures were not recorded here.

## 1.0.1: wired DMX glitch filter and switch log (1 December 2026)

Every board and the minimal builds compile without warnings; 311 host tests
pass. Compiled and host-tested only: the bench check (BENCH-STAGE1.md 2.13
to 2.15) has not run. The filter adds 1 KB of static DRAM per DMX port; no
IRAM.

| Build | App image | App slot | Slot free | Static DRAM (ESP32) / D+IRAM (S3) | Static IRAM (ESP32) |
|---|---|---|---|---|---|
| `relay8-pico` | 1,102,049 B | 1,835,008 B | 732,959 B (40%) | 52,628 B used, 128,108 B left (29.1%) | 107,658 B used, 23,414 B left (82.1%) |
| `relay8-pico-minimal` | 1,040,117 B | 1,835,008 B | 794,891 B (43%) | 50,524 B used, 130,212 B left (28.0%) | 104,322 B used, 26,750 B left (79.6%) |
| `esp32-devkitc` | 1,153,777 B | 1,835,008 B | 681,231 B (37%) | 54,756 B used, 125,980 B left (30.3%) | 114,550 B used, 16,522 B left (87.4%) |
| `esp32s3-devkitc` | 1,099,089 B | 1,703,936 B | 604,847 B (35%) | 138,691 B used, 207,165 B left (40.1%) | n/a (S3 D/IRAM shared) |

Against 1.0.0, `relay8-pico`'s image grows 1,356 B and static DRAM 1,064 B
(the filter's state for its one port).

## Release 1.0.0 (29 November 2026)

`relay8-pico` only (the released board), same code as 1.0.0-beta.1 plus the
version number. No warnings; 299 host tests pass. The bench checklist passed
on the first unit with 1.0.0-beta.1.

| Build | App image | App slot | Slot free | Static DRAM | Static IRAM |
|---|---|---|---|---|---|
| `relay8-pico` | 1,100,693 B | 1,835,008 B | 734,315 B (40%) | 51,564 B used, 129,172 B left (28.5%) | 107,658 B used, 23,414 B left (82.1%) |

## Strip-down: one output universe, receive only (29 November 2026)

The strip-down (DESIGN.md, "Strip-down"): no DMX to network, no DMX
output, no scenes, DMX tools, tester, port rules, signal check or RDM
finder, one output universe, one simple web page. Compiled only: nothing
has run on hardware. No compiler warnings in any build. `make -C tests/host
test` passed 292 tests in 15 suites, plus the fuzz seed replays (the suites
for the removed features went with them). Fuzzers not run this time.

| Build | App image | App slot | Slot free | Static DRAM (ESP32) / D+IRAM (S3) | Static IRAM (ESP32) |
|---|---|---|---|---|---|
| `relay8-pico` | 1,105,200 B | 1,835,008 B | 729,808 B (40%) | 51,724 B used, 129,012 B left (28.6%) | 108,314 B used, 22,758 B left (82.6%) |
| `relay8-pico-minimal` | 1,043,376 B | 1,835,008 B | 791,632 B (43%) | 49,620 B used, 131,116 B left (27.5%) | 104,978 B used, 26,094 B left (80.1%) |
| `esp32-devkitc` | 1,155,520 B | 1,835,008 B | 679,488 B (37%) | 52,988 B used, 127,748 B left (29.3%) | 114,782 B used, 16,290 B left (87.6%) |
| `esp32-devkitc-minimal` | 1,044,144 B | 1,835,008 B | 790,864 B (43%) | 50,476 B used, 130,260 B left (27.9%) | 104,978 B used, 26,094 B left (80.1%) |
| `esp32s3-devkitc` | 1,102,416 B | 1,703,936 B | 601,520 B (35%) | 137,495 B used, 208,361 B left (39.8%) | n/a (S3 D/IRAM shared) |

Against Stage 1, `relay8-pico` reserves 26 KB less static DRAM (the per-port
universes, scene store, tester and second merge slot buffers) and its image
is 100 KB smaller. IRAM barely moves: the DMX driver's IRAM code is still
there (the unused output and RDM controller paths are a later clean-up).

The LED brightness setting added 560 B to the `relay8-pico` image and no
static DRAM or IRAM.

After the clean-up (receive-only `dmx_handler.c`, same day): every build
without warnings, 297 host tests in 15 suites, each fuzzer 30 s with no
crash. Compiled only.

| Build | App image | Static DRAM (ESP32) / D+IRAM (S3) | Static IRAM (ESP32) |
|---|---|---|---|
| `relay8-pico` | 1,100,576 B | 51,564 B used, 129,172 B left (28.5%) | 107,658 B used, 23,414 B left (82.1%) |
| `relay8-pico-minimal` | 1,038,480 B | 49,452 B used, 131,284 B left (27.4%) | 104,322 B used, 26,750 B left (79.6%) |
| `esp32-devkitc` | 1,152,192 B | 52,652 B used, 128,084 B left (29.1%) | 114,550 B used, 16,522 B left (87.4%) |
| `esp32-devkitc-minimal` | 1,039,120 B | 50,132 B used, 130,604 B left (27.7%) | 104,322 B used, 26,750 B left (79.6%) |
| `esp32s3-devkitc` | 1,097,552 B | 136,587 B used, 209,269 B left (39.5%) | n/a (S3 D/IRAM shared) |

The 10 s source timeout (settings version 4, sACN capped at 2.5 s) added
117 B to the `relay8-pico` image and no static DRAM or IRAM.

`relay8-pico` lost 4.6 KB of image and 656 B of IRAM. Most of the DMX IRAM
is the vendored `esp_dmx` UART interrupt, which receiving needs.

## Stage 1, relay output (29 November 2026)

Ghost Relay 0.1.0 with Stage 1. Compiled only: nothing has run on hardware.
No compiler warnings in any build. `make -C tests/host test` passed 362
tests in 18 suites. Each fuzzer ran 30 s with no crash (`fuzz_artnet`
9.5 M runs, `fuzz_sacn` 11.0 M, `fuzz_config` 23 k, with builds running),
plus a new `outputs.json` config seed.

| Build | App image | App slot | Slot free | Static DRAM (ESP32) / D+IRAM (S3) | Static IRAM (ESP32) |
|---|---|---|---|---|---|
| `relay8-pico` | 1,235,552 B | 1,835,008 B | 599,456 B (33%) | 72,820 B used, 107,916 B left (40.3%) | 108,486 B used, 22,586 B left (82.8%) |
| `relay8-pico-minimal` | 1,156,912 B | 1,835,008 B | 678,096 B (37%) | 63,892 B used, 116,844 B left (35.4%) | 104,978 B used, 26,094 B left (80.1%) |
| `esp32-devkitc` | 1,290,816 B | 1,835,008 B | 544,192 B (30%) | 76,548 B used, 104,188 B left (42.4%) | 114,954 B used, 16,118 B left (87.7%) |
| `esp32-devkitc-minimal` | 1,161,824 B | 1,835,008 B | 673,184 B (37%) | 66,804 B used, 113,932 B left (37.0%) | 104,978 B used, 26,094 B left (80.1%) |
| `esp32s3-devkitc` | 1,236,704 B | 1,703,936 B | 467,232 B (27%) | 161,055 B used, 184,801 B left (46.6%) | n/a (S3 D/IRAM shared) |
| `esp32s3-devkitc-minimal` | 1,155,456 B | 1,703,936 B | 548,480 B (32%) | 148,115 B used, 197,741 B left (42.8%) | n/a (S3 D/IRAM shared) |

Against Stage 0, `relay8-pico` grows 27.6 KB of flash and only 148 B of
IRAM (the panic hook and the GPIO safe-off). Static DRAM *falls* by 5.2 KB
(14.6 KB on `esp32-devkitc`) because the merge engine now allocates its
per-slot contexts (about 9.6 KB each) on the heap, and only for slots in
use: DMX ports that can output, plus each enabled output universe. So on
`relay8-pico` the heap pays about 9.6 KB per enabled output universe (one
by default) and nothing for its receive-only DMX port. Free heap and its
low-water mark under load were checked on the bench
([`BENCH-STAGE1.md`](BENCH-STAGE1.md), 7.1, passed 29 November 2026; the
figures were not recorded here).

## Stage 0, after the rename and `relay8-pico` (29 November 2026)

Ghost Relay 0.1.0. Compiled only. No compiler warnings in any build (now
with `-Werror` on this repository's components). `make -C tests/host test`
passed 332 tests in 14 suites. Each fuzzer ran 60 s with no crash
(`fuzz_artnet` 19.3 M runs, `fuzz_sacn` 20.9 M, `fuzz_config` 59 k, on a
machine busy with builds).

| Build | App image | App slot | Slot free | Static DRAM (ESP32) / D+IRAM (S3) | Static IRAM (ESP32) |
|---|---|---|---|---|---|
| `relay8-pico` | 1,207,936 B | 1,835,008 B | 627,072 B (34%) | 77,972 B used, 102,764 B left (43.1%) | 108,338 B used, 22,734 B left (82.7%) |
| `relay8-pico-minimal` | 1,129,712 B | 1,835,008 B | 705,296 B (38%) | 69,044 B used, 111,692 B left (38.2%) | 104,830 B used, 26,242 B left (80.0%) |
| `esp32-devkitc` | 1,264,208 B | 1,835,008 B | 570,800 B (31%) | 91,372 B used, 89,364 B left (50.6%) | 114,806 B used, 16,266 B left (87.6%) |
| `esp32-devkitc-minimal` | 1,136,128 B | 1,835,008 B | 698,880 B (38%) | 81,636 B used, 99,100 B left (45.2%) | 104,830 B used, 26,242 B left (80.0%) |
| `esp32s3-devkitc` | 1,210,448 B | 1,703,936 B | 493,488 B (29%) | 175,731 B used, 170,125 B left (50.8%) | n/a (S3 D/IRAM shared) |
| `esp-node-2rdm` | 1,271,056 B | 3,145,728 B | 1,874,672 B (60%) | 192,419 B used, 153,437 B left (55.6%) | n/a (S3 D/IRAM shared) |
| `ghostlight-rev1` | 1,260,944 B | 1,703,936 B | 442,992 B (26%) | 182,607 B used, 163,249 B left (52.8%) | n/a (S3 D/IRAM shared) |
| `esp-node-2rdm-minimal` | 1,139,840 B | 3,145,728 B | 2,005,888 B (64%) | 171,079 B used, 174,777 B left (49.5%) | n/a (S3 D/IRAM shared) |

`relay8-pico` takes 13 KB less static DRAM and 6.5 KB less IRAM than
`esp32-devkitc`: it has one DMX port instead of two and no W5500 driver.

## Baseline: Ghostlight 1.2.1, unmodified (29 November 2026)

Commit `80ee490c34d7`, before any change. All six CI builds passed with no
compiler warnings, and `make -C tests/host test` passed 331 tests in 14
suites. Each fuzzer ran 60 s with no crash (`fuzz_artnet` 36.2 M runs,
`fuzz_sacn` 25.7 M, `fuzz_config` 111 k).

| Build | App image | App slot | Slot free | Static DRAM (ESP32) / D+IRAM (S3) | Static IRAM (ESP32) |
|---|---|---|---|---|---|
| `esp-node-2rdm` | 1,271,040 B | 3,145,728 B | 1,874,688 B (60%) | 192,419 B used, 153,437 B left (55.6%) | n/a (S3 D/IRAM shared) |
| `ghostlight-rev1` | 1,260,944 B | 1,703,936 B | 442,992 B (26%) | 182,607 B used, 163,249 B left (52.8%) | n/a (S3 D/IRAM shared) |
| `esp32-devkitc` | 1,264,240 B | 1,835,008 B | 570,768 B (31%) | 91,372 B used, 89,364 B left (50.6%) | 114,806 B used, 16,266 B left (87.6%) |
| `esp32s3-devkitc` | 1,210,448 B | 1,703,936 B | 493,488 B (29%) | 175,731 B used, 170,125 B left (50.8%) | n/a (S3 D/IRAM shared) |
| `esp-node-2rdm-minimal` | 1,139,824 B | 3,145,728 B | 2,005,904 B (64%) | 171,079 B used, 174,777 B left (49.5%) | n/a (S3 D/IRAM shared) |
| `esp32-devkitc-minimal` | 1,136,144 B | 1,835,008 B | 698,864 B (38%) | 81,636 B used, 99,100 B left (45.2%) | 104,830 B used, 26,242 B left (80.0%) |
