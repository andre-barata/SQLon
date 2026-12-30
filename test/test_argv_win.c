/* SQLon - does a file named on the command line arrive as UTF-8, and open?
 *
 * This is the Windows half of the argument path, checked by running it: on Windows
 * argv[] is the ANSI code page, not UTF-8, so an accented name typed at the command
 * line arrives as bytes naming a different file - or none. sqlo_host_argv reads the
 * wide command line and converts it to UTF-8 (the form every path here is held in);
 * dat_file_read re-encodes to UTF-16 for _wfopen. Both halves are under test: the
 * name as bytes, and the bytes of the file that name points at.
 *
 * The Makefile's checkwin target builds this, runs it under wine with a name whose
 * bytes spell the program's own name in UTF-8, and compares what comes back.
 */
#define SQLO_HOST_IMPL
#include "../src/host.h"

#include <stdio.h>

int main(int argc, char** argv) {
    static char store[SQLO_ARGV_MAX][NG_PATH_MAX];
    char* out[SQLO_ARGV_MAX];

    int n = sqlo_host_argv(argc, argv, store, out, SQLO_ARGV_MAX);
    if (n < 0) { printf("REFUSED\n"); return 1; }

    for (int i = 0; i < n; i++) {
        printf("arg %d: [%s]\n", i, out[i]);
        /* the non-ASCII bytes printed on their own line: a name that went through
           the ANSI code page has different bytes, and bytes are the thing */
        for (int c = 0; out[i][c]; c++)
            if ((unsigned char)out[i][c] >= 0x80)
                printf("  byte %d: %02x\n", c, (unsigned char)out[i][c]);
    }

    static char data[512];
    for (int i = 1; i < n; i++) {
        int used = 0;
        int r = dat_file_read(out[i], data, sizeof data, &used);
        printf("read [%s]: %s %d bytes\n", out[i], r ? "refused," : "opened,", (int)used);
        if (!r) printf("first [%.*s]\n", used < 40 ? (int)used : 40, data);
    }
    return 0;
}
