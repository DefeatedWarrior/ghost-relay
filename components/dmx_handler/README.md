# dmx_handler

DMX512 receive ports for Ghost Relay, on top of the vendored `esp_dmx`
driver. A port is off, a DMX input or an RDM responder. Ghost Relay never
sends DMX: `dmx_handler_configure_port()` refuses DMX output and RDM
controller, as do `config_sanitize()` and the board's mode list
(`BOARD_MODES_RECEIVE`). Keep all three checks.

Each running port has one input task on the DMX core:

- level frames go to the rx callback (`app_on_dmx_input()` in
  `main/app_routing.c`), taken from the copy the driver's interrupt saves
  as each frame ends, so a frame is never a mix of two;
- in responder mode it answers RDM requests and reports identify, and saves
  what RDM set every 2 s;
- it keeps the input analyser (`dmx_handler_get_analysis()`) and calls the
  loss callback after 1 s without a frame.

The responder's personality, footprint, category and start address come
from `dmx_handler_set_responder_info()` (`main/app_config.c`).

Host tests: `tests/host/test_dmx_handler.c` (this file with a fake driver),
`test_dmx_rx.c` and `test_dmx_rdm.c` (the esp_dmx driver itself). The
hardware checks are in `docs/BENCH-STAGE1.md`.
