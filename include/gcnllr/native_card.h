/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_NATIVE_CARD_H
#define GCNLLR_NATIVE_CARD_H
#include "memcard/memcard.h"
typedef struct GcnNativeCard GcnNativeCard;
/* Mount an existing, correctly sized raw flash image without formatting it.
 * The store owns the device and holds an exclusive writer lock until close. */
GcnNativeCard* gcn_native_card_open(const char* path);
GcnMemcard* gcn_native_card_device(GcnNativeCard*);
/* Coalesce guest flash mutations; atomically replace the backing image.
 * A failed flush retains dirty data and preserves the previous backing file. */
bool gcn_native_card_flush(GcnNativeCard*);
bool gcn_native_card_close(GcnNativeCard*);
#endif
