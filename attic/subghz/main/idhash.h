// SPDX-License-Identifier: AGPL-3.0-or-later
// IDs for Sub-GHz finds: SipHash-2-4 of the decoded bits under a key made once per board (NVS).
// The same remote gets the same ID on this board, but the ID can't be turned back into its code,
// so nothing replayable is ever logged or sent.
#pragma once
#include <stddef.h>
#include <stdint.h>

void idhash_init(void);
uint32_t idhash(const void *data, size_t n);
