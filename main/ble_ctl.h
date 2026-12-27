// From sigil-sense (MIT, (c) 2026 Baph0Mau5); ble_ctl_quiet() added for sigil-scope.
// Bluetooth control service: lets a phone or computer control a board directly (no cable needed).
//
// One GATT service, advertised as "Sigil-<ID>":
//   service  53494749-4c53-454e-5345-000000000000   ("SIGILSENSE")
//   CMD      53494749-4c53-454e-5345-000000000001   write: one text command line, exactly what the
//                                                   serial console takes ("role node", "logs", ...)
//   EVT      53494749-4c53-454e-5345-000000000002   notify: the board's status lines, the JSON after
//                                                   "@SIGIL ", each ended by '\n' and split to fit
//
// Security: commands and status need an encrypted, bonded link. A new phone can only pair in
// the first PAIR_WINDOW_S seconds after power-on; later, only phones already bonded get in
// (a bond made after the window is deleted and the link dropped). Boards with a screen show
// a 6-digit number: Rune shows the same one and the user confirms it on Rune (numeric comparison),
// or, with a central that can only type, types it. Screenless boards pair without one.
//
// NimBLE is shut down and restarted around an upload, so ble_ctl_register() runs after every
// nimble_port_init() and ble_ctl_on_sync() from every sync callback.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define PAIR_WINDOW_S 120

typedef void (*ble_ctl_cmd_fn)(char *line);       // runs a command line (in the ble_cmd task)

void ble_ctl_init(ble_ctl_cmd_fn fn, bool has_screen);   // once at boot, before the first register
void ble_ctl_register(void);       // GATT services + security config; after nimble_port_init()
void ble_ctl_on_sync(void);        // start advertising; from the host's sync callback
void ble_ctl_stop(void);           // before NimBLE is shut down (upload)

// Sends one status line (JSON, no "@SIGIL " prefix, no newline) to the connected phone, if any.
void ble_ctl_send(const char *json, int len);
bool ble_ctl_connected(void);      // an encrypted phone is connected
bool ble_ctl_stream(void);         // the phone asked for every capture line ("stream on")
void ble_ctl_set_stream(bool on);
uint32_t ble_ctl_passkey(void);    // pairing code to show on screen, or 0
bool ble_ctl_comparing(void);      // the code is a number to check against Rune (confirmed on Rune)
bool ble_ctl_pairing_open(void);   // still inside the pairing window
int ble_ctl_bond_count(void);      // phones paired with this board
void ble_ctl_unpair_all(void);
void ble_ctl_emit_bonds(void (*emit)(const char *line, int len));
// Radio sharing with the cell scanner: mode 0 hold the link (slow, high latency), 1 drop it.
int ble_ctl_quiet(bool on, int mode);
int ble_ctl_conn_itvl(void);   // current connection interval in 1.25 ms units, 0 = no link
