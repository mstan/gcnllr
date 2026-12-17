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
 *   GCNREPLAY <format>                     3 (see GCN_SESSION_FORMAT)
 *   BUILD ... ROM ... MODS ... RECORDS ... <GameCube keys, see machine glue>
 *   SRAM <hex> / RTC <counter> <running> / CARDA|CARDB <none|image size xxh3>
 *   RSTART <count> <xxh3> | RSTART none <reason>
 *                                          renderer pipelines usable at start
 *   DIGEST <slice 524288 | full>
 *   S <offset> <size> <hash64> <A|B|P>     compressed card / start-set blob
 *   R <draw> <pipeline> <field>            renderer path: the first draw that
 *                                          used <pipeline> specialized (not in
 *                                          the start set); <draw> counts every
 *                                          retail draw that reached pipeline
 *                                          selection (every decide call)
 *   D <draw> <pipeline> <requested> <drawn> <refusal> <host_refusal> <field>
 *                                          a draw whose actual path differed
 *                                          from the requested one (the general
 *                                          path refused it, e.g. capacity)
 *   I <seq> <F|P> <field> <cycles> <connected> <port0> .. <port3>
 *                                          pad admission, only on change
 *   K <seq> <field> <port> <present> <yaw> <pitch> <strafe> <visor> <lock>
 *                                          keyboard/mouse admission, on change
 *   V <field> <mode> <width> <height>      host output view, on change
 *   H <field> <cycles> <cpu> <devices> <mem1> <aram>
 *                                          state digest at each field edge
 *   T <field> <wall_us> <underruns>        host timeline, never verified
 *   E <field> <cycles>                     recording ended normally
 *   X <field> <cap|writer|renderer|intervention> <reason>
 *                                          recording stopped early: the byte
 *                                          cap, the writer or the renderer
 *                                          path hook cut it short
 *                                          (playback reports it truncated), or
 *                                          a development intervention ended it
 * A pad port is 16 hex digits: buttons(4) stick x/y, c-stick x/y, L, R (2 each).
 * Memory parts are `m<slice>:<hash>` / `a<slice>:<hash>` for the rotating
 * slice digest, or `M:<hash>` / `A:<hash>` for --replay-verify-full. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Format 3: the H row's cpu/devices parts are digests of explicitly
 * enumerated architectural state (GcnSessionDigestBuilder), never host
 * struct bytes. Format 2 recordings hashed raw structs (padding, host
 * bookkeeping) and are refused with a message asking for a new recording. */
enum { GCN_SESSION_PORTS = 4, GCN_SESSION_FORMAT = 3 };

/* Playback exit status (gcn_session_exit_code; replay-result.json "outcome"):
 *   0 complete        every recorded field replayed and verified (through the
 *                     recording's end, its own early stop or --replay-until-field)
 *   1                 the runtime itself failed (host failure, not a verdict)
 *   2 refused         this run cannot replay the recording (identity, format,
 *                     disc), corrupt (a damaged record) or diverged (strict)
 *   3 replayed-with-divergence  inputs-only playback saw a divergence
 *   4 incomplete      playback stopped before the recording ended (window
 *                     closed, development intervention): nothing diverged, the
 *                     rest was not verified */
enum {
    GCN_SESSION_EXIT_COMPLETE = 0,
    GCN_SESSION_EXIT_HOST_FAILURE = 1,
    GCN_SESSION_EXIT_FAILED = 2,
    GCN_SESSION_EXIT_DIVERGED = 3,
    GCN_SESSION_EXIT_INCOMPLETE = 4,
};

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
/* The value of an identity this side could not compute. It never matches,
 * not even another unavailable value: strict playback refuses a REQUIRED
 * line that is unavailable on either side; inputs-only playback warns for
 * BUILD/MODS as for any other difference; WARNING lines warn. */
#define GCN_SESSION_UNAVAILABLE "unavailable"
typedef struct GcnSessionHeaderLine {
    const char* key;   /* one word, two or more characters */
    const char* value; /* one line, or GCN_SESSION_UNAVAILABLE */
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
    /* Playback on a different build ("does my change alter the simulation?").
     * A different BUILD or MODS line is accepted with one warning. Recorded
     * inputs and host-derived values (view, keyboard/mouse, renderer path)
     * keep driving the guest by admission sequence; the first divergence is
     * reported once (replay-divergence.json), later ones are counted per
     * part, and playback continues to the end. Damaged records still fail.
     * Exit status: 0 no divergence, 3 replayed with divergence, 2 refused or
     * corrupt, 4 stopped before the recording's end without a divergence. */
    bool inputs_only;
    uint64_t byte_cap;         /* 0: 256 MiB per session */
    size_t queue_bytes;        /* 0: writer default */
    /* Playback reports and the replay's renderer cache. NULL: a new
     * replay-<id> directory in the recording's sessions directory
     * (<profile>/sessions/play-<id>/replay -> <profile>/sessions/replay-<id>,
     * bounded by title_runtime retention); never the working directory. */
    const char* report_directory;
} GcnSessionOptions;

enum GcnSessionMode { GCN_SESSION_OFF = 0, GCN_SESSION_RECORDING = 1, GCN_SESSION_PLAYING = 2 };

/* Opens <dir>/session.replay for recording. Returns false (with one
 * message) when the directory or worker cannot start; gameplay continues. */
bool gcn_session_record_begin(const char* dir, const GcnSessionHeaderLine* lines, size_t count,
                              const GcnSessionMedia* media, const GcnSessionOptions* options);
/* Opens a recording for playback, checks every expected header line and
 * returns the recorded media (owned by the session until gcn_session_close).
 * False: refused or corrupt, with the reason printed; exit status 2. */
bool gcn_session_replay_begin(const char* dir, const GcnSessionHeaderLine* expected, size_t count,
                              const GcnSessionOptions* options, GcnSessionMedia* media);
/* A recorded header value, or NULL. Valid during playback. */
const char* gcn_session_header(const char* key);
/* Playback: checks one header line known only after begin (the GPU). */
bool gcn_session_check(const GcnSessionHeaderLine* line);
/* Playback refused for a reason found by the caller (exit status 2). */
void gcn_session_refuse(const char* why);
/* Recording stops (one message) or playback ends: a development
 * intervention the recording cannot express at a guest position. The
 * intervention itself always takes effect; a playback it ends is incomplete
 * (exit status 4). */
void gcn_session_suspend(const char* why);
/* "<exe xxh3> <module xxh3|none>" for the running executable (Windows module
 * path, macOS _NSGetExecutablePath, /proc/self/exe elsewhere). False when it
 * cannot be computed; the caller records GCN_SESSION_UNAVAILABLE. */
bool gcn_session_build_identity(const char* module_path, char* out, size_t size);
/* "<game id> rev<n> <size>" from the disc header (UTF-8 path; on Windows an
 * ANSI path also opens). False when the image cannot be read. */
bool gcn_session_disc_identity(const char* disc_path, char* out, size_t size);

int gcn_session_mode(void);
bool gcn_session_active(void);   /* recording or playing, not stopped */
bool gcn_session_failed(void);   /* playback refused, corrupt or diverged (strict) */
bool gcn_session_diverged(void); /* inputs-only playback saw a divergence and continued */
/* Transfer control only after the requested digest and renderer path verified. */
bool gcn_session_finish_review(uint64_t field);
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
/* Recording: writes E and drains. Playback: final report (replay-result.json).
 * A playback still running here (the host stopped it) is incomplete.
 * Idempotent. */
void gcn_session_close(uint64_t field, uint64_t cycles);
int gcn_session_exit_code(int host_code);

/* Disc identity. Recording hashes the image (SHA-256) on a background
 * thread at background I/O priority and writes <dir>/disc.sha256; playback
 * hashes synchronously before boot and refuses a different image. */
void gcn_session_hash_disc_async(const char* disc_path);
bool gcn_session_verify_disc(const char* disc_path);

/* Renderer path. A retail draw renders through its specialized pipeline or,
 * while that compiles asynchronously, the general fallback; the two produce
 * different bytes, which reach guest memory through GPU copies and EFB peeks.
 * Compile completion is host timing, so the session owns the choice. The
 * native GX service (gcnllr/native_render_path.h) reports every retail draw
 * that reaches pipeline selection twice, on its FIFO translation thread, in
 * guest command-stream order: decide, then drawn once the path is final.
 *   - gcn_session_render_start, before gcn_session_record_begin: the
 *     pipelines usable at session start (RSTART + S..P blob), or none with
 *     the reason (a renderer without such a choice, or not captured);
 *   - gcn_session_render_decide, for every such draw. Its answer applies only
 *     when draw->choice (specialized, and the general path can draw it).
 *     Recording returns draw->ready unchanged (host-only observation: the
 *     live choice is readiness, as without a session) and writes R for the
 *     first choice draw that uses a pipeline outside the start set. Playback
 *     returns the recorded choice whatever this run has compiled: the general
 *     path until the recorded draw, the specialized pipeline from it on (the
 *     caller compiles it first when not ready; a stall), and never for a
 *     pipeline the recording did not draw specialized. A different pipeline,
 *     or a draw without a choice, at a recorded switch is a divergence,
 *     reported at the next field edge;
 *   - gcn_session_render_drawn, for the same draw with requested/drawn.
 *     Recording writes D when they differ (the general path refused the draw,
 *     with its reason). Playback compares: a D the recording has and this run
 *     did not repeat, or the reverse, or another outcome, is a divergence.
 * The draw ordinal counts decide calls. It is guest-deterministic: the FIFO
 * command stream is a pure function of guest execution and the renderer
 * reaches selection once per draw command in stream order, independent of
 * host capabilities, however bytes are chunked or which thread translates
 * them. Fields are informational (a worker translator lags). */
enum {
    GCN_SESSION_PATH_SPECIALIZED = 1, /* = GCNLLR_RENDER_PATH_SPECIALIZED */
    GCN_SESSION_PATH_GENERAL = 2,     /* = GCNLLR_RENDER_PATH_GENERAL */
    GCN_SESSION_PATH_SKIPPED = 3,     /* = GCNLLR_RENDER_PATH_SKIPPED */
};
/* One draw as the native GX service reports it (GcnllrRenderPathDraw). */
typedef struct GcnSessionRenderDraw {
    uint64_t pipeline;    /* the specialized pipeline; 0 when !specialized */
    uint32_t refusal;     /* why the general path cannot draw it (0: it can) */
    uint8_t host_refusal; /* the refusal follows from a host capability */
    uint8_t specialized, ready, choice;
    uint8_t requested, drawn; /* GCN_SESSION_PATH_*; drawn only */
} GcnSessionRenderDraw;
void gcn_session_render_start(const uint64_t* pipelines, size_t count, const char* none_reason);
int gcn_session_render_decide(const GcnSessionRenderDraw* draw, uint64_t field);
void gcn_session_render_drawn(const GcnSessionRenderDraw* draw, uint64_t field);
/* The renderer path hook could not be installed or cleared: recording stops
 * (X ... renderer, a truncated recording); playback is refused. */
void gcn_session_render_failed(const char* why);
/* Playback renders with a new, empty renderer cache in the report directory
 * (<report>/render-cache[-n]); correctness never depends on its contents. A
 * recipe seed (seed_in) is copied in as a compile speed-up only; the player's
 * own cache and seed file are never opened by the renderer. Returns 1 with
 * the directory and the copied seed ("" without one), 0 when not playing,
 * -1 on failure. */
int gcn_session_render_cache(char* dir, size_t dir_size, const char* seed_in, char* seed, size_t seed_size);

/* Shared digest (XXH3-64); machine parts and tests use the same function. */
uint64_t gcn_session_hash(const void* data, size_t size, uint64_t seed);

/* State digest over an explicit field list. Every value is serialized
 * little-endian at its architectural width (bool as one byte 0/1, f64 as its
 * IEEE-754 bits), so padding, host pointers and bookkeeping never reach the
 * digest and the value is the same on every host. The stream is folded in
 * 1024-byte blocks: seed = XXH3_64(block, seed); end folds the remainder and
 * the total length. Callers enumerate fields; never pass a struct to bytes(). */
typedef struct GcnSessionDigestBuilder {
    uint64_t seed, length;
    uint32_t used;
    uint8_t buffer[1024];
} GcnSessionDigestBuilder;
void gcn_session_digest_begin(GcnSessionDigestBuilder* b, uint64_t seed);
void gcn_session_digest_u8s(GcnSessionDigestBuilder* b, const uint8_t* values, size_t count);
void gcn_session_digest_bools(GcnSessionDigestBuilder* b, const bool* values, size_t count);
void gcn_session_digest_u16s(GcnSessionDigestBuilder* b, const uint16_t* values, size_t count);
void gcn_session_digest_u32s(GcnSessionDigestBuilder* b, const uint32_t* values, size_t count);
void gcn_session_digest_u64s(GcnSessionDigestBuilder* b, const uint64_t* values, size_t count);
void gcn_session_digest_f64s(GcnSessionDigestBuilder* b, const double* values, size_t count);
uint64_t gcn_session_digest_end(GcnSessionDigestBuilder* b);
static inline void gcn_session_digest_u8(GcnSessionDigestBuilder* b, uint8_t v) { gcn_session_digest_u8s(b, &v, 1); }
static inline void gcn_session_digest_u32(GcnSessionDigestBuilder* b, uint32_t v) { gcn_session_digest_u32s(b, &v, 1); }
static inline void gcn_session_digest_u64(GcnSessionDigestBuilder* b, uint64_t v) { gcn_session_digest_u64s(b, &v, 1); }
/* Writer statistics for the cost report: game-thread nanoseconds spent in
 * the session and records/bytes accepted. */
typedef struct GcnSessionStats {
    uint64_t fields, admissions, rows, bytes, digest_ns, writer_ns;
    /* Renderer path: draws decided, R transitions written or replayed,
     * playback switches to a pipeline this run had not compiled yet, and D
     * outcomes (drawn != requested) written or replayed. */
    uint64_t render_draws, render_transitions, render_waits, render_outcomes;
} GcnSessionStats;
GcnSessionStats gcn_session_stats(void);
uint64_t gcn_session_writer_cpu_ns(void);

#ifdef __cplusplus
}
#endif
#endif
