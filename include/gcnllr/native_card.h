/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_NATIVE_CARD_H
#define GCNLLR_NATIVE_CARD_H
#include "memcard/memcard.h"
typedef struct GcnNativeCard GcnNativeCard;
/* Mount an existing, correctly sized raw flash image without formatting it.
 * The store owns the device and holds an exclusive writer lock until close. */
GcnNativeCard* gcn_native_card_open(const char* path);
GcnNativeCard* gcn_native_card_open_volatile_blank(void);
/* A private RAM copy of a raw image with no backing file or lock: session
 * playback mounts recorded media without any persistence path. */
GcnNativeCard* gcn_native_card_open_volatile_image(const u8* bytes,u32 size);
GcnMemcard* gcn_native_card_device(GcnNativeCard*);
/* Coalesce guest flash mutations; atomically replace the backing image.
 * A failed flush retains dirty data and preserves the previous backing file. */
bool gcn_native_card_flush(GcnNativeCard*);
bool gcn_native_card_close(GcnNativeCard*);
/* Use the same exclusive temporary file and atomic replacement for other
 * native console persistence. The caller owns any profile-level lock. */
bool gcn_native_persist_bytes(const char* path, const u8* bytes, u32 size);
#endif
