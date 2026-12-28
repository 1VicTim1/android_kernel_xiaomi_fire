#include <errno.h>
#include <string.h>
#include <sys/system_properties.h>
#include <time.h>

static int prop_is(const char *key, const char *value) {
    char buf[PROP_VALUE_MAX] = {0};
    return __system_property_get(key, buf) > 0 && strcmp(buf, value) == 0;
}

int main(void) {
    if (!prop_is("ro.debuggable", "1") || prop_is("ro.bootmode", "recovery") ||
        prop_is("ro.bootmode", "charger") || prop_is("ro.bootmode", "fastboot") ||
        prop_is("sys.boot_completed", "1")) return 0;

    struct timespec deadline;
    if (clock_gettime(CLOCK_BOOTTIME, &deadline) != 0) return 1;
    deadline.tv_sec += 300;
    int err;
    do {
        err = clock_nanosleep(CLOCK_BOOTTIME, TIMER_ABSTIME, &deadline, NULL);
    } while (err == EINTR);
    if (err != 0) return 1;
    if (prop_is("sys.boot_completed", "1"))
        return 0;
    return __system_property_set("sys.fire.boot_timeout", "1") == 0 ? 0 : 1;
}
