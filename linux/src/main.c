#include "lh_linux.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(const char *program)
{
    fprintf(stderr,
            "usage:\n"
            "  %s --self-test\n"
            "  %s --probe /dev/dri/cardN\n"
            "  %s --modeset-test /dev/dri/cardN [seconds]\n",
            program, program, program);
}

static int parse_seconds(const char *text, unsigned int *seconds)
{
    char *end = NULL;
    unsigned long value;

    errno = 0;
    value = strtoul(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0' || value == 0 || value > 60)
        return -1;

    *seconds = (unsigned int)value;
    return 0;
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

    if ((argc == 3 || argc == 4) && strcmp(argv[1], "--modeset-test") == 0) {
        unsigned int seconds = 5;

        if (argc == 4 && parse_seconds(argv[3], &seconds) != 0) {
            fprintf(stderr, "seconds must be an integer from 1 to 60\n");
            return 2;
        }

        return lh_drm_modeset_test(argv[2], seconds);
    }

    usage(argv[0]);
    return 2;
}
