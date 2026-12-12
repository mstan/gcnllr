/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_SESSION_REPLAY_H
#define GCNLLR_SESSION_REPLAY_H
/* Gameplay Diagnostics: always-on session input recording and deterministic
 * playback for the production player (beads-dvy.1.57).
 *
 * A recording is a directory holding one text record stream
 * (`session.replay`) and its media blob file (`session.replay.state`), both
 * written by the shared recomp-diagnostics-core ReplayWriter worker: bounded
 * queue, flush every 100 ms, never waits on the disk from the game thread.
 * The recorder is host-only observation. It never changes what reaches the
 * guest; every host value that reaches guest state passes through one of the
 * admission calls below and is identical with recording on or off.
 *
 * Grammar (one line per record; header keys are words, records one letter):
 *   GCNREPLAY <format>
 *   BUILD ... ROM ... MODS ... RECORDS ... <GameCube keys, see machine glue>
 *   SRAM <hex> / RTC <counter> <running> / CARDA|CARDB <none|image size xxh3>
 *   RCACHE <none reason | files <n> seed <relpath|->>  renderer cache media
 *   RFILE<i> <size> <xxh3> <relpath>       one renderer cache file
 *   DIGEST <slice 524288 | full>
 *   S <offset> <size> <hash64> <A|B|R>     compressed card / cache file blob
 *   I <seq> <F|P> <field> <cycles> <connected> <port0> .. <port3>
 *                                          pad admission, only on change
 *   K <seq> <field> <port> <present> <yaw> <pitch> <strafe> <visor> <lock>
 *                                          keyboard/mouse admission, on change
 *   V <field> <mode> <width> <height>      host output view, on change
 *   H <field> <cycles> <cpu> <devices> <mem1> <aram>
 *                                          state digest at each field edge
 *   T <field> <wall_us> <underruns>        host timeline, never verified
 *   E <field> <cycles>                     recording ended normally
 *   X <field> <reason>                     recording stopped early
 * A pad port is 16 hex digits: buttons(4) stick x/y, c-stick x/y, L, R (2 each).
 * Memory parts are `m<slice>:<hash>` / `a<slice>:<hash>` for the rotating
 * slice digest, or `M:<hash>` / `A:<hash>` for --replay-verify-full. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { GCN_SESSION_PORTS = 4, GCN_SESSION_FORMAT = 1 };

typedef struct GcnSessionPad {
    uint16_t buttons;
    uint8_t stick_x, stick_y, substick_x, substick_y, trigger_l, trigger_r;
} GcnSessionPad;

typedef struct GcnSessionInput {
    uint32_t connected; /* bit per port; a disconnected port has a neutral pad */
    GcnSessionPad port[GCN_SESSION_PORTS];
} GcnSessionInput;

typedef struct GcnSessionMouse {
    float yaw, pitch, strafe;
    int32_t visor_step;
    uint32_t lock_on;
} GcnSessionMouse;

/* What the host display contributes to guest-visible framing: 0 unmodified
 * framing (ratio 1), 1 a host output size, 2 output size unavailable. */
typedef struct GcnSessionView {
    uint32_t mode, width, height;
} GcnSessionView;

enum GcnSessionSeverity {
    GCN_SESSION_REQUIRED = 0, /* playback refuses a different value */
    GCN_SESSION_WARNING = 1,  /* playback warns and continues */
    GCN_SESSION_INFO = 2,     /* written, never compared */
};
typedef struct GcnSessionHeaderLine {
    const char* key;   /* one word, two or more characters */
    const char* value; /* one line */
    uint8_t severity;
    const char* reason; /* playback message for a different value */
} GcnSessionHeaderLine;

/* The console media the runtime actually opened, captured right after the
 * firmware loaded them. Playback receives the recorded copies; the caller
 * opens them volatile, without any persistence path. */
typedef struct GcnSessionMedia {
    uint8_t sram[64];
    uint32_t rtc_counter;
    uint8_t rtc_running;
    struct {
        const uint8_t* data; /* NULL: empty slot */
        uint32_t size;
    } card[2];
} GcnSessionMedia;

typedef struct GcnSessionRegion {
    const uint8_t* data;
    size_t size;
} GcnSessionRegion;

/* Field-edge state. cpu/devices are part hashes the machine computes; the
 * session hashes the memory regions (rotating slice or full). */
typedef struct GcnSessionDigest {
    uint64_t cycles;
    uint64_t cpu, devices;
    GcnSessionRegion mem1, aram;
} GcnSessionDigest;

typedef struct GcnSessionOptions {
    uint64_t until_field;      /* playback: stop after this field (0: end of recording) */
    uint64_t paced_from_field; /* playback: unpaced and muted before this field */
    bool verify_full;          /* full MEM1+ARAM digest every field */
    uint64_t byte_cap;         /* 0: 256 MiB per session */
    size_t queue_bytes;        /* 0: writer default */
    const char* report_directory; /* playback reports; NULL: current directory */
} GcnSessionOptions;

enum GcnSessionMode { GCN_SESSION_OFF = 0, GCN_SESSION_RECORDING = 1, GCN_SESSION_PLAYING = 2 };

/* Opens <dir>/session.replay for recording. Returns false (with one
 * message) when the directory or worker cannot start; gameplay continues. */
bool gcn_session_record_begin(const char* dir, const GcnSessionHeaderLine* lines, size_t count,
                              const GcnSessionMedia* media, const GcnSessionOptions* options);
/* Opens a recording for playback, checks every expected header line and
 * returns the recorded media (owned by the session until gcn_session_close).
 * False: refused, with the reason printed; exit status 2. */
bool gcn_session_replay_begin(const char* dir, const GcnSessionHeaderLine* expected, size_t count,
                              const GcnSessionOptions* options, GcnSessionMedia* media);
/* A recorded header value, or NULL. Valid during playback. */
const char* gcn_session_header(const char* key);
/* Playback: checks one header line known only after begin (the GPU). */
bool gcn_session_check(const GcnSessionHeaderLine* line);
/* Playback refused for a reason found by the caller (exit status 2). */
void gcn_session_refuse(const char* why);
/* Recording stops (one message) or playback ends: a development
 * intervention the recording cannot express at a guest position. */
void gcn_session_suspend(const char* why);
/* "<exe xxh3> <module xxh3|none>" for the running executable. */
bool gcn_session_build_identity(const char* module_path, char* out, size_t size);

int gcn_session_mode(void);
bool gcn_session_active(void);   /* recording or playing, not stopped */
bool gcn_session_failed(void);   /* playback diverged or was refused */
bool gcn_session_finished(void); /* playback reached its end */
const char* gcn_session_directory(void);

/* Field edge: records or verifies H. Playback returns false once it has
 * finished or failed; the caller stops the machine. */
bool gcn_session_field(uint64_t field, const GcnSessionDigest* digest);
/* The single pad admission. Recording logs a changed input; playback
 * replaces it with the recorded one. tick: 'F' field edge, 'P' title tick. */
bool gcn_session_admit(char tick, uint64_t field, uint64_t cycles, GcnSessionInput* input);
bool gcn_session_mouse(uint64_t field, uint32_t port, bool* present, GcnSessionMouse* mouse);
bool gcn_session_view(uint64_t field, GcnSessionView* view);
/* Host timeline for a slow field (recording only; never verified). */
void gcn_session_host_field(uint64_t field, uint64_t wall_ns, uint64_t underruns);
/* Playback: true while fields before --replay-paced-from-field run. */
bool gcn_session_fast_forward(uint64_t field);
/* Recording: writes E and drains. Playback: final report. Idempotent. */
void gcn_session_close(uint64_t field, uint64_t cycles);
int gcn_session_exit_code(int host_code);

/* Disc identity. Recording hashes the image (SHA-256) on a background
 * thread at background I/O priority and writes <dir>/disc.sha256; playback
 * hashes synchronously before boot and refuses a different image. */
void gcn_session_hash_disc_async(const char* disc_path);
bool gcn_session_verify_disc(const char* disc_path);

/* Renderer recipe cache start state. Which compiled pipelines exist decides
 * whether a draw renders through its pipeline or the general fallback, and
 * GPU copy bytes the guest reads back (resident copy materialization) follow
 * from that, so the cache is console media of the session. Recording: call
 * before the renderer opens the cache (files up to 64 MiB, plus the recipe
 * seed when it lies outside); gcn_session_record_begin writes them as RCACHE/
 * RFILE<n> header lines and compressed S..R blobs. Playback: mounts the
 * recorded files in a new <report dir>/render-cache directory and returns it
 * and the seed path ("" without one); 1 mounted, 0 none recorded, -1 failure.
 * The player's own cache is never opened or changed by a replay. */
void gcn_session_capture_render_cache(const char* cache_dir, const char* seed_path);
int gcn_session_render_cache(char* dir, size_t dir_size, char* seed, size_t seed_size);

/* Shared digest (XXH3-64); machine parts and tests use the same function. */
uint64_t gcn_session_hash(const void* data, size_t size, uint64_t seed);
/* Writer statistics for the cost report: game-thread nanoseconds spent in
 * the session and records/bytes accepted. */
typedef struct GcnSessionStats {
    uint64_t fields, admissions, rows, bytes, digest_ns, writer_ns;
} GcnSessionStats;
GcnSessionStats gcn_session_stats(void);

#ifdef __cplusplus
}
#endif
#endif
