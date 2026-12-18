#include "n_time.h"

#include <errno.h>
#include <time.h>

#define NS_PER_SECOND UINT64_C(1000000000)
#define NS_PER_MS UINT64_C(1000000)
#define MS_PER_SECOND INT64_C(1000)

static dnet_result_t clock_error(int *out_errno, int error)
{
    if (out_errno != NULL) {
        *out_errno = error;
    }
    return DNET_ERR_SYSTEM;
}

dnet_result_t dnet_now_ns(uint64_t *out_monotonic_ns, int *out_errno)
{
    if (out_monotonic_ns == NULL) {
        return DNET_ERR_ARGUMENT;
    }
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) < 0) {
        return clock_error(out_errno, errno);
    }
    if (now.tv_sec < 0 || now.tv_nsec < 0 || (uint64_t)now.tv_nsec >= NS_PER_SECOND) {
        return clock_error(out_errno, EOVERFLOW);
    }
    const uint64_t nanoseconds = (uint64_t)now.tv_nsec;
    const uint64_t seconds = (uint64_t)now.tv_sec;
    if (seconds > (UINT64_MAX - nanoseconds) / NS_PER_SECOND) {
        return clock_error(out_errno, EOVERFLOW);
    }
    *out_monotonic_ns = seconds * NS_PER_SECOND + nanoseconds;
    if (out_errno != NULL) {
        *out_errno = 0;
    }
    return DNET_OK;
}

dnet_result_t dnet_realtime_unix_ms(int64_t *out_unix_ms, int *out_errno)
{
    if (out_unix_ms == NULL) {
        return DNET_ERR_ARGUMENT;
    }
    struct timespec now;
    if (clock_gettime(CLOCK_REALTIME, &now) < 0) {
        return clock_error(out_errno, errno);
    }
    if (now.tv_nsec < 0 || (uint64_t)now.tv_nsec >= NS_PER_SECOND) {
        return clock_error(out_errno, EOVERFLOW);
    }
    int64_t seconds = now.tv_sec;
    int64_t fraction = (int64_t)((uint64_t)now.tv_nsec / NS_PER_MS);
    if (seconds < 0) {
        /* Keep both terms non-positive, including at INT64_MIN. */
        ++seconds;
        fraction -= MS_PER_SECOND;
        if (seconds < (INT64_MIN - fraction) / MS_PER_SECOND) {
            return clock_error(out_errno, EOVERFLOW);
        }
    } else if (seconds > (INT64_MAX - fraction) / MS_PER_SECOND) {
        return clock_error(out_errno, EOVERFLOW);
    }
    *out_unix_ms = seconds * MS_PER_SECOND + fraction;
    if (out_errno != NULL) {
        *out_errno = 0;
    }
    return DNET_OK;
}

dnet_result_t dnet_deadline_after_ms(uint64_t now_ns, uint32_t delay_ms,
                                    uint64_t *out_deadline_ns)
{
    /* Converting even UINT32_MAX milliseconds fits in uint64_t. */
    const uint64_t delay_ns = (uint64_t)delay_ms * NS_PER_MS;
    if (out_deadline_ns == NULL || delay_ns > UINT64_MAX - now_ns) {
        return DNET_ERR_ARGUMENT;
    }
    *out_deadline_ns = now_ns + delay_ns;
    return DNET_OK;
}

int dnet_deadline_expired(uint64_t now_ns, uint64_t deadline_ns)
{
    return now_ns >= deadline_ns;
}
