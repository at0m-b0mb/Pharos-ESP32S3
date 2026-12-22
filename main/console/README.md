# The console

What you can type over USB. Each file is one topic, and each command is one
`cli_*()` function.

| File | Commands |
|---|---|
| `cmd_board.c` | `diag`, `alarm`, `motion`, `imu`: the board itself |
| `cmd_radio.c` | `air`, `listen`, `ble`: what the radio is doing and hearing |
| `cmd_watch.c` | `lens`, `rows`, `ring`, `tower`, `survey`, `devices`, `drill`: the watches and what they found |
| `cmd_screen.c` | `screen`, `rotate`, `nav`, `tap`, `guide`: draw on the screen and touch it |

- **The table is `k_bench` in `../console_glue.c`.** `help` prints commands in
  that order, and one that is not in it
  cannot be typed.
- **To add one:** write `cli_name()` in the file it belongs to, name it in
  `console_cmds.h`, and give it a row in `k_bench`. A new file also goes in
  `../CMakeLists.txt`; `tools/check_sources.sh` fails if it does not.
- **`status`, `watch`, `fence` and the other everyday commands are not here.**
  They live in `components/pharos_engine/pharos_console.c`, where the Mac tests
  can reach them, and `console_glue.c` connects them to the device.
- **A command files a request; it does not switch lenses itself.** This task
  has a 6 KB stack, and the screen's task owns the radio. See `glue_activate()`.
