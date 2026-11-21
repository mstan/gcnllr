/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_NETPLAY_H
#define GCNLLR_NETPLAY_H

#include "gcnllr/native_gx.h"
#include "recomp_net/session.h"

#include <stdbool.h>

typedef struct GcnNetplay {
    RNetSession* session;
    GcnllrPad local_pad;
    GcnllrPad pads[4];
    unsigned char ports[4];
    unsigned char count, local_slot;
    bool local_override;
} GcnNetplay;

typedef struct GcnNetplayView {
    unsigned x, y, columns, rows;
} GcnNetplayView;

typedef uint32_t (*GcnNetplayReadWord)(void* context, uint32_t address);
/* Title bindings run only at the generated draw observation entry. */
GcnNetplayView gcn_netplay_title_view(const GcnNetplay*, GcnNetplayReadWord,
                                     void* context, uint32_t self, uint32_t flags);

bool gcn_netplay_open(GcnNetplay*, const char* const arguments[7]);
void gcn_netplay_close(GcnNetplay*);
/* -1 means disconnected or incompatible, 0 means wait, 1 means ready. */
int gcn_netplay_ready(GcnNetplay*);
int gcn_netplay_admit(GcnNetplay*);
void gcn_netplay_advance(GcnNetplay*);
void gcn_netplay_wait(GcnNetplay*);

#endif
