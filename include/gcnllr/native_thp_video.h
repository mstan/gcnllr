/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_NATIVE_THP_VIDEO_H
#define GCNLLR_NATIVE_THP_VIDEO_H
#include <stdbool.h>
#include <stdint.h>

typedef struct GcnThpVideo GcnThpVideo;
typedef uint8_t* (*GcnThpPlane)(void* user,unsigned plane,uint32_t bytes);

GcnThpVideo* gcn_thp_video_open(void);
void gcn_thp_video_close(GcnThpVideo*);
/* Decode one bounded THP video component. Destination planes are in Y, U, V
 * order and use GameCube I8 tiles. The caller keeps ownership of the planes. */
bool gcn_thp_video_decode(GcnThpVideo*,const uint8_t*,uint32_t bytes,GcnThpPlane,void* user);
#endif
