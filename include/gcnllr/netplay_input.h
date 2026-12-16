/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_NETPLAY_INPUT_H
#define GCNLLR_NETPLAY_INPUT_H
#include "gcnllr/native_gx.h"
#include <stdbool.h>
#include <stdint.h>

enum { GCN_NETPLAY_ROW_BYTES=32, GCN_NETPLAY_ROW_VERSION=1 };
/* Version, connected/mouse flags, BE buttons, four unsigned axes, two triggers,
 * two reserved bytes, BE float yaw/pitch/strafe, signed visor step, lock-on,
 * six reserved bytes. Every reserved byte is zero. Relative aim/visor events
 * are not held by prediction. Disconnected controllers have neutral controls. */
bool gcn_netplay_row_pack(uint8_t row[GCN_NETPLAY_ROW_BYTES],
    const GcnllrPad*,bool connected,const GcnllrKeyboardMouseInput*,bool mouse);
bool gcn_netplay_row_unpack(const uint8_t row[GCN_NETPLAY_ROW_BYTES],
    GcnllrPad*,bool* connected,GcnllrKeyboardMouseInput*,bool* mouse);
bool gcn_netplay_row_predict(uint8_t row[GCN_NETPLAY_ROW_BYTES]);
#endif
