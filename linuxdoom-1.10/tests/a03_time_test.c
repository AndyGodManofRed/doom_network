#include "../n_time.h"

#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <time.h>

static int injected_errno;
static bool inject_value;
static clockid_t last_clock;
static struct timespec injected_time;

int __real_clock_gettime(clockid_t id, struct timespec *out);

int __wrap_clock_gettime(clockid_t id, struct timespec *out)
{
    last_clock = id;
    if (injected_errno != 0) {
        errno = injected_errno;
        return -1;
    }
    if (inject_value) {
        *out = injected_time;
        return 0;
    }
    return __real_clock_gettime(id, out);
}

static void test_clocks(void)
{
    uint64_t before;
    uint64_t after;
    int error = -1;
    assert(dnet_now_ns(&before, &error) == DNET_OK && error == 0);
    assert(last_clock == CLOCK_MONOTONIC);
    assert(dnet_now_ns(&after, NULL) == DNET_OK && after >= before);

    inject_value = true;
    injected_time = (struct timespec){ .tv_sec = 3, .tv_nsec = 987654321L };
    assert(dnet_now_ns(&after, &error) == DNET_OK && after == UINT64_C(3987654321));

    int64_t wall;
    assert(dnet_realtime_unix_ms(&wall, &error) == DNET_OK && wall == 3987);
    assert(last_clock == CLOCK_REALTIME);
    injected_time = (struct timespec){ .tv_sec = -1, .tv_nsec = 999000000L };
    assert(dnet_realtime_unix_ms(&wall, NULL) == DNET_OK && wall == -1);

    injected_errno = EIO;
    after = 123;
    wall = -123;
    assert(dnet_now_ns(&after, &error) == DNET_ERR_SYSTEM && error == EIO && after == 123);
    assert(dnet_realtime_unix_ms(&wall, &error) == DNET_ERR_SYSTEM && error == EIO && wall == -123);
    assert(dnet_now_ns(NULL, &error) == DNET_ERR_ARGUMENT);
    assert(dnet_realtime_unix_ms(NULL, &error) == DNET_ERR_ARGUMENT);
    injected_errno = 0;

    injected_time = (struct timespec){ .tv_sec = -1 };
    assert(dnet_now_ns(&after, &error) == DNET_ERR_SYSTEM && error == EOVERFLOW && after == 123);
    injected_time = (struct timespec){ .tv_sec = 1, .tv_nsec = 1000000000L };
    assert(dnet_realtime_unix_ms(&wall, &error) == DNET_ERR_SYSTEM
           && error == EOVERFLOW && wall == -123);
    if (sizeof(time_t) >= sizeof(int64_t)) {
        injected_time = (struct timespec){ .tv_sec = (time_t)(INT64_MAX / 1000), .tv_nsec = 807000000L };
        assert(dnet_realtime_unix_ms(&wall, &error) == DNET_OK && wall == INT64_MAX);
        ++injected_time.tv_sec;
        assert(dnet_realtime_unix_ms(&wall, &error) == DNET_ERR_SYSTEM && error == EOVERFLOW);
        injected_time = (struct timespec){ .tv_sec = (time_t)(INT64_MIN / 1000 - 1), .tv_nsec = 192000000L };
        assert(dnet_realtime_unix_ms(&wall, &error) == DNET_OK && wall == INT64_MIN);
        injected_time.tv_nsec -= 1000000L;
        assert(dnet_realtime_unix_ms(&wall, &error) == DNET_ERR_SYSTEM && error == EOVERFLOW);
        injected_time = (struct timespec){ .tv_sec = (time_t)(UINT64_MAX / UINT64_C(1000000000)),
                                           .tv_nsec = (long)(UINT64_MAX % UINT64_C(1000000000)) };
        assert(dnet_now_ns(&after, &error) == DNET_OK && after == UINT64_MAX);
        ++injected_time.tv_nsec;
        assert(dnet_now_ns(&after, &error) == DNET_ERR_SYSTEM && error == EOVERFLOW);
    }
    inject_value = false;
}

static void test_deadlines(void)
{
    uint64_t deadline = 0;
    assert(dnet_deadline_after_ms(10, 2, &deadline) == DNET_OK && deadline == UINT64_C(2000010));
    assert(!dnet_deadline_expired(deadline - 1, deadline));
    assert(dnet_deadline_expired(deadline, deadline));
    assert(dnet_deadline_expired(deadline + 1, deadline));
    assert(dnet_deadline_after_ms(UINT64_MAX, 0, &deadline) == DNET_OK && deadline == UINT64_MAX);
    const uint64_t delay = (uint64_t)UINT32_MAX * UINT64_C(1000000);
    assert(dnet_deadline_after_ms(UINT64_MAX - delay, UINT32_MAX, &deadline) == DNET_OK
           && deadline == UINT64_MAX);
    assert(dnet_deadline_after_ms(UINT64_MAX - delay + 1, UINT32_MAX, &deadline) == DNET_ERR_ARGUMENT
           && deadline == UINT64_MAX);
    assert(dnet_deadline_after_ms(1, 1, NULL) == DNET_ERR_ARGUMENT);
}

int main(void)
{
    test_clocks();
    test_deadlines();
    puts("A03 time: clock sources, failure, and deadline boundaries passed");
    return 0;
}
