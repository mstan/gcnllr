/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_NETPLAY_H
#define GCNLLR_NETPLAY_H

#include "gcnllr/native_gx.h"
#include "recomp_net/session.h"
#include "recomp_net/local_rollback.h"
#include "recomp_net/packet_pipe.h"
#include "gcnllr/netplay_input.h"

#include <stdbool.h>
#include <stdio.h>

typedef struct GcnNetplay {
    RNetSession* session;
    RNetPacketPipe* packet_pipe;
    GcnllrPad local_pad;
    GcnllrPad pads[4];
    GcnllrKeyboardMouseInput local_mouse, mouse[4];
    unsigned char mouse_slots;
    unsigned char ports[4];
    unsigned char count, local_slot;
    unsigned char aspect_width, aspect_height;
    bool local_override;
    bool local_mouse_enabled;
    bool local_mouse_override;
    bool local_connected;
    bool input_failed;
    char compatibility_sha256[65];
    unsigned char connected_slots;
    RNetSyncMode mode;
    void (*sample_host)(struct GcnNetplay*);
    FILE* input_recording;
    FILE* input_playback;
    const char* recording_path;
} GcnNetplay;

static inline bool gcn_netplay_active(const GcnNetplay* net) {
    return net->session || net->input_playback;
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

typedef struct GcnNetplayPipeConfig {
    uintptr_t input,output;
    unsigned char path;
} GcnNetplayPipeConfig;
bool gcn_netplay_open(GcnNetplay*, const char* const arguments[7],RNetSyncMode,bool blank_card,
                      const char* record_path,const char* playback_path,const GcnNetplayPipeConfig*);
void gcn_netplay_close(GcnNetplay*);
/* Writes the common session member and trailing comma inside a report object. */
void gcn_netplay_report_metadata(const GcnNetplay*,FILE*);
/* -1 means disconnected or incompatible, 0 means wait, 1 means ready. */
int gcn_netplay_ready(GcnNetplay*);
/* Admission also returns 2 at the end of a local recording. */
int gcn_netplay_admit(GcnNetplay*);
void gcn_netplay_advance(GcnNetplay*);
void gcn_netplay_wait(GcnNetplay*);
bool gcn_netplay_pump(GcnNetplay*);
bool gcn_netplay_publish(GcnNetplay*,rnet_u32,const RNetInputSample*,int,bool replay);
void gcn_netplay_record_rows(GcnNetplay*,const RNetInputSample*,int);

#endif
