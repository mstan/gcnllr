/* SPDX-License-Identifier: MIT */
#include "gcnllr/memory_image.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
enum { IMAGE_PAGE_BYTES=4096 };
typedef struct {
    uint32_t references;
    unsigned char bytes[IMAGE_PAGE_BYTES];
} GcnMemoryImagePage;
struct GcnMemoryImage {
    size_t size,count,copied;
    uint32_t references;
    GcnMemoryImagePage* pages[];
};
void gcn_memory_image_release(GcnMemoryImage* image) {
    if(!image || --image->references)return;
    for(size_t i=0;i<image->count;++i) {
        GcnMemoryImagePage* page=image->pages[i];
        if(page && !--page->references)free(page);
    }
    free(image);
}
bool gcn_memory_image_retain(GcnMemoryImage* image) {
    if(!image || image->references==UINT32_MAX)return false;
    ++image->references;return true;
}
GcnMemoryImage* gcn_memory_image_capture(const void* source,size_t size,const GcnMemoryImage* previous) {
    if(!source || !size || size>SIZE_MAX-(IMAGE_PAGE_BYTES-1) ||
       (previous && previous->size!=size))return NULL;
    const size_t count=(size+IMAGE_PAGE_BYTES-1)/IMAGE_PAGE_BYTES;
    if(count>(SIZE_MAX-sizeof(GcnMemoryImage))/sizeof(GcnMemoryImagePage*))return NULL;
    GcnMemoryImage* image=calloc(1,sizeof(*image)+count*sizeof(*image->pages));
    if(!image)return NULL;
    image->size=size;image->count=count;image->references=1;
    const unsigned char* bytes=source;
    for(size_t i=0;i<count;++i) {
        const size_t offset=i*IMAGE_PAGE_BYTES;
        const size_t length=size-offset<IMAGE_PAGE_BYTES ? size-offset:IMAGE_PAGE_BYTES;
        GcnMemoryImagePage* old=previous ? previous->pages[i]:NULL;
        if(old && !memcmp(old->bytes,bytes+offset,length)) {
            if(old->references==UINT32_MAX) {gcn_memory_image_release(image);return NULL;}
            ++old->references;image->pages[i]=old;
        } else {
            GcnMemoryImagePage* page=malloc(sizeof(*page));
            if(!page) {gcn_memory_image_release(image);return NULL;}
            page->references=1;memcpy(page->bytes,bytes+offset,length);
            image->pages[i]=page;image->copied+=length;
        }
    }
    return image;
}
bool gcn_memory_image_restore(const GcnMemoryImage* image,void* destination,size_t size) {
    if(!image || !destination || size!=image->size)return false;
    // Validate the complete image before committing any destination bytes.
    for(size_t i=0;i<image->count;++i)if(!image->pages[i])return false;
    unsigned char* bytes=destination;
    for(size_t i=0;i<image->count;++i) {
        const size_t offset=i*IMAGE_PAGE_BYTES;
        const size_t length=size-offset<IMAGE_PAGE_BYTES ? size-offset:IMAGE_PAGE_BYTES;
        memcpy(bytes+offset,image->pages[i]->bytes,length);
    }
    return true;
}
size_t gcn_memory_image_size(const GcnMemoryImage* image) {return image ? image->size:0;}
size_t gcn_memory_image_copied_bytes(const GcnMemoryImage* image) {return image ? image->copied:0;}
