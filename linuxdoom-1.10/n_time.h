#ifndef DNET_N_TIME_H
#define DNET_N_TIME_H

#include <stdint.h>

#include "n_types.h"

/* Monotonic timestamps can only be compared on the same host. */
dnet_result_t dnet_now_ns(uint64_t *out_monotonic_ns, int *out_errno);

/* Wall-clock milliseconds since the Unix epoch, for log timestamps. */
dnet_result_t dnet_realtime_unix_ms(int64_t *out_unix_ms, int *out_errno);

/* An out-of-range deadline returns DNET_ERR_ARGUMENT without a write. */
dnet_result_t dnet_deadline_after_ms(uint64_t now_ns, uint32_t delay_ms,
                                    uint64_t *out_deadline_ns);

/* The deadline is expired once now_ns reaches it. */
int dnet_deadline_expired(uint64_t now_ns, uint64_t deadline_ns);

#endif
