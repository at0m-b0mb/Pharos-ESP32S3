/* Pharos console - the bench commands, by the file each lives in.
 *
 * Each takes a typed line the way main() does and returns 0 when it worked.
 * Adding one: write it in the file it belongs to, name it here, and give it a
 * row in k_bench in ../console_glue.c. */
#pragma once

/* cmd_board.c */
int cli_diag(int argc, char **argv);
int cli_alarm(int argc, char **argv);
int cli_motion(int argc, char **argv);
int cli_imu(int argc, char **argv);

/* cmd_radio.c */
int cli_air(int argc, char **argv);
int cli_listen(int argc, char **argv);
int cli_ble(int argc, char **argv);

/* cmd_watch.c */
int cli_lens(int argc, char **argv);
int cli_rows(int argc, char **argv);
int cli_ring(int argc, char **argv);
int cli_tower(int argc, char **argv);
int cli_survey(int argc, char **argv);
int cli_devices(int argc, char **argv);
int cli_drill(int argc, char **argv);

/* cmd_screen.c */
int cli_screen(int argc, char **argv);
int cli_rotate(int argc, char **argv);
int cli_nav(int argc, char **argv);
int cli_tap(int argc, char **argv);
int cli_guide(int argc, char **argv);
