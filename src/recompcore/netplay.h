/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_NETPLAY_H
#define GCNLLR_NETPLAY_H

#include "gcnllr/native_gx.h"
#include "recomp_net/packet_pipe.h"
#include "recomp_net/session_driver.h"
#include "recomp_net/local_rollback.h"
#include "gcnllr/netplay_input.h"

#include <stdbool.h>
#include <stdio.h>

typedef struct GcnNetplay {
    RNetSession* session;
    RNetSessionDriver* driver;
    unsigned long long startup_ms, next_report_ms;
    GcnllrPad local_pad;
    GcnllrPad pads[4];
    GcnllrKeyboardMouseInput local_mouse, mouse[4];
    unsigned char mouse_slots;
    unsigned char ports[4];
    unsigned char count, local_slot;
    unsigned char aspect_width, aspect_height;
    bool local_override;
    bool local_connected,local_mouse_override,input_failed,peer_left;
    unsigned char connected_slots;
    RNetSyncMode mode;
    const char* recording_path;
    void (*sample_live)(void*);
    void* sample_context;
    bool local_mouse_enabled;
    bool input_playback; /* Gameplay Diagnostics session playback supplies every seat */
    /* Online: the launcher keeps the lobby's ICE links and carries the match
     * over a private pipe pair this process inherited (--netplay-pipe). */
    const char* pipe_handles[2];
    RNetPacketPipe* pipe;
    unsigned reported_backlog;
} GcnNetplay;

static inline bool gcn_netplay_active(const GcnNetplay* net) {
    return net->driver || net->session || net->input_playback;
}

typedef struct GcnNetplayView {
    unsigned x, y, columns, rows;
    unsigned trim_lines;
} GcnNetplayView;

static inline GcnllrPad gcn_netplay_neutral_pad(void) {
    return (GcnllrPad){.stick_x=128,.stick_y=128,.substick_x=128,.substick_y=128};
}

typedef uint32_t (*GcnNetplayReadWord)(void* context, uint32_t address);
/* Title bindings run only at the generated draw observation entry. */
GcnNetplayView gcn_netplay_title_view(const GcnNetplay*, GcnNetplayReadWord,
                                     void* context, uint32_t self, uint32_t flags);

bool gcn_netplay_open(GcnNetplay*, const char* const arguments[7],bool blank_card,bool session_playback);
void gcn_netplay_close(GcnNetplay*);
/* During play distinguish an intentional peer exit from a transport error.
 * -1 means disconnected or incompatible, 0 means wait, 1 means ready. */
enum { GCN_NETPLAY_PEER_LEFT = -2 };
int gcn_netplay_ready(GcnNetplay*);
int gcn_netplay_admit(GcnNetplay*);
void gcn_netplay_advance(GcnNetplay*);
void gcn_netplay_wait(GcnNetplay*);
#if defined(GCNLLR_RECOMP_ROLLBACK) || defined(GCNLLR_RECOMP_LOCAL)
bool gcn_netplay_pump(GcnNetplay*);
#endif

#endif
