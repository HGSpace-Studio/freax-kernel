#include <freax/version.h>

const char *freax_build_date(void)
{
    return __DATE__;
}

const char *freax_build_time(void)
{
    return __TIME__;
}

const char *freax_build_commit(void)
{
#ifdef FREAX_BUILD_COMMIT
    return FREAX_BUILD_COMMIT;
#else
    return "unknown";
#endif
}
