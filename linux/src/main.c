#include "lh_linux.h"

#include <stdio.h>
#include <string.h>

static void usage(const char *program)
{
    fprintf(stderr, "usage: %s --self-test | --probe /dev/dri/cardN\n", program);
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "--self-test") == 0) {
        int rc = lh_drm_self_test();
        puts(rc == 0 ? "SELF_TEST=PASS" : "SELF_TEST=FAIL");
        return rc == 0 ? 0 : 1;
    }

    if (argc == 3 && strcmp(argv[1], "--probe") == 0)
        return lh_drm_probe(argv[2]);

    usage(argv[0]);
    return 2;
}
