/* SPDX-License-Identifier: MIT */
#include <stdatomic.h>
/* Native sync/eieio helper. The machine owns asynchronous GPU/device queues;
 * their required drains occur at service observations. Retain the portable
 * host memory barrier without linking an instruction decoder for this helper. */
void ppc_memory_fence(void) {
    atomic_thread_fence(memory_order_seq_cst);
}
