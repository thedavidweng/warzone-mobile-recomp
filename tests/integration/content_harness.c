/* Prints where runtime/content.c finds the content, one path per line. */
#include <stdio.h>
#include <string.h>
const char *rt_content_path(const char *rel, char *out, size_t n);
const char *rt_content_shards(const char *guest, const char *pkg, char *out, size_t n);
int main(int argc, char **argv) {
    char out[2048];
    for (int i = 1; i < argc; i++) {
        const char *r = argv[i][0] == '/' ? rt_content_shards(argv[i], "game", out, sizeof out) : rt_content_path(argv[i], out, sizeof out);
        FILE *f = r ? fopen(r, "rb") : NULL;
        printf("%s %s\n", r ? r : "-", f ? "found" : "missing");
        if (f) fclose(f);
    }
    return 0;
}
