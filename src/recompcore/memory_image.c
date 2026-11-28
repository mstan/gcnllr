/* SPDX-License-Identifier: MIT */
#include "gcnllr/memory_image.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
enum { IMAGE_PAGE_BYTES=4096 };
typedef struct {
    uint32_t references;
    uint64_t fingerprint;
    unsigned char bytes[IMAGE_PAGE_BYTES];
} GcnMemoryImagePage;
struct GcnMemoryImage {
    size_t size,count,copied,scanned;
    uint32_t references;
    GcnMemoryPageHash hash_page;
    uint64_t fingerprint;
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
    return gcn_memory_image_capture_hashed(source,size,previous,NULL);
}
static GcnMemoryImage* capture_pages(const void* source,size_t size,
    const GcnMemoryImage* previous,GcnMemoryPageHash hash_page,const uint8_t* dirty) {
    if(!source || !size || size>SIZE_MAX-(IMAGE_PAGE_BYTES-1) ||
       (previous && (previous->size!=size || previous->hash_page!=hash_page)))return NULL;
    const size_t count=(size+IMAGE_PAGE_BYTES-1)/IMAGE_PAGE_BYTES;
    if(count>(SIZE_MAX-sizeof(GcnMemoryImage))/sizeof(GcnMemoryImagePage*))return NULL;
    GcnMemoryImage* image=calloc(1,sizeof(*image)+count*sizeof(*image->pages));
    if(!image)return NULL;
    image->size=size;image->count=count;image->references=1;
    image->hash_page=hash_page;image->fingerprint=UINT64_C(0x9e3779b97f4a7c15)^(uint64_t)size;
    const unsigned char* bytes=source;
    for(size_t i=0;i<count;++i) {
        const size_t offset=i*IMAGE_PAGE_BYTES;
        const size_t length=size-offset<IMAGE_PAGE_BYTES ? size-offset:IMAGE_PAGE_BYTES;
        GcnMemoryImagePage* old=previous ? previous->pages[i]:NULL;
        if(!old || !dirty || dirty[i])image->scanned+=length;
        if(old && ((dirty && !dirty[i]) || !memcmp(old->bytes,bytes+offset,length))) {
            if(old->references==UINT32_MAX) {gcn_memory_image_release(image);return NULL;}
            ++old->references;image->pages[i]=old;
        } else {
            GcnMemoryImagePage* page=malloc(sizeof(*page));
            if(!page) {gcn_memory_image_release(image);return NULL;}
            page->references=1;memcpy(page->bytes,bytes+offset,length);
            page->fingerprint=hash_page ? hash_page(page->bytes,length):0;
            image->pages[i]=page;image->copied+=length;
        }
        // Ordered numeric mixing has no host padding or byte-order dependency.
        image->fingerprint^=image->pages[i]->fingerprint+UINT64_C(0x9e3779b97f4a7c15)+
            (image->fingerprint<<6)+(image->fingerprint>>2);
    }
    return image;
}
GcnMemoryImage* gcn_memory_image_capture_hashed(const void* source,size_t size,
    const GcnMemoryImage* previous,GcnMemoryPageHash hash_page) {
    return capture_pages(source,size,previous,hash_page,NULL);
}
GcnMemoryImage* gcn_memory_image_capture_dirty(const void* source,size_t size,
    const GcnMemoryImage* previous,GcnMemoryPageHash hash_page,const uint8_t* dirty,size_t count) {
    if(!dirty || !size || size>SIZE_MAX-(IMAGE_PAGE_BYTES-1) ||
       count!=(size+IMAGE_PAGE_BYTES-1)/IMAGE_PAGE_BYTES)return NULL;
    for(size_t i=0;i<count;++i)if(dirty[i]>1)return NULL;
    return capture_pages(source,size,previous,hash_page,dirty);
}
bool gcn_memory_image_fingerprint(const GcnMemoryImage* image,uint64_t* out) {
    if(!image || !out || !image->hash_page)return false;
    *out=image->fingerprint;return true;
}
bool gcn_memory_image_restore_from(const GcnMemoryImage* image,const GcnMemoryImage* current,
    void* destination,size_t size,GcnMemoryImagePrepare prepare,void* user,size_t* copied) {
    if(copied)*copied=0;
    if(!image || !destination || size!=image->size ||
       (current && (current->size!=size || current->count!=image->count)))return false;
    // Validate the complete image before committing any destination bytes.
    for(size_t i=0;i<image->count;++i)
        if(!image->pages[i] || (current && !current->pages[i]))return false;
    if(prepare)for(size_t i=0;i<image->count;) {
        if(current && image->pages[i]==current->pages[i]) {++i;continue;}
        const size_t first=i++;
        while(i<image->count && (!current || image->pages[i]!=current->pages[i]))++i;
        const size_t offset=first*IMAGE_PAGE_BYTES;
        const size_t end=i==image->count ? size:i*IMAGE_PAGE_BYTES;
        if(!prepare(user,offset,end-offset))return false;
    }
    unsigned char* bytes=destination;
    for(size_t i=0;i<image->count;++i) {
        if(current && image->pages[i]==current->pages[i])continue;
        const size_t offset=i*IMAGE_PAGE_BYTES;
        const size_t length=size-offset<IMAGE_PAGE_BYTES ? size-offset:IMAGE_PAGE_BYTES;
        memcpy(bytes+offset,image->pages[i]->bytes,length);
        if(copied)*copied+=length;
    }
    return true;
}
bool gcn_memory_image_restore(const GcnMemoryImage* image,void* destination,size_t size) {
    return gcn_memory_image_restore_from(image,NULL,destination,size,NULL,NULL,NULL);
}
bool gcn_memory_image_matches_range(const GcnMemoryImage* image,const void* source,size_t size,
                                    size_t offset,size_t length) {
    if(!image || !source || size!=image->size || offset>size || length>size-offset)return false;
    const unsigned char* bytes=source;
    const size_t end=offset+length;
    while(offset<end) {
        const size_t i=offset/IMAGE_PAGE_BYTES,within=offset%IMAGE_PAGE_BYTES;
        const size_t part=end-offset<IMAGE_PAGE_BYTES-within ? end-offset:IMAGE_PAGE_BYTES-within;
        if(!image->pages[i] || memcmp(image->pages[i]->bytes+within,bytes+offset,part))return false;
        offset+=part;
    }
    return true;
}
bool gcn_memory_image_matches(const GcnMemoryImage* image,const void* source,size_t size) {
    return gcn_memory_image_matches_range(image,source,size,0,size);
}
size_t gcn_memory_image_size(const GcnMemoryImage* image) {return image ? image->size:0;}
size_t gcn_memory_image_copied_bytes(const GcnMemoryImage* image) {return image ? image->copied:0;}
size_t gcn_memory_image_scanned_bytes(const GcnMemoryImage* image) {return image ? image->scanned:0;}
