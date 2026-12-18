// Host-only synthetic benchmark. Use the real word reader and dictionary;
// these two shims avoid linking unrelated wallet crypto for this benchmark.
#include "word_reader.h"
#include "seed_create.h"
#include <cstdio>
#include <stddef.h>
extern const char *const BIP39_ENGLISH[2048];
const char *seed_word(int i) { return i >= 0 && i < 2048 ? BIP39_ENGLISH[i] : ""; }
void secure_zero(void *p, size_t n) {
    volatile unsigned char *q = static_cast<volatile unsigned char *>(p);
    while (n--) *q++ = 0;
}
int main(int argc, char **argv) {
    if (!word_reader_init()) return 1;
    for (int i = 1; i < argc; ++i) {
        FILE *f = fopen(argv[i], "rb");
        if (!f) return 2;
        char header[64];
        uint8_t strip[WR_W * WR_H];
        for (int j = 0; j < 3; ++j)
            if (!fgets(header, sizeof(header), f)) { fclose(f); return 3; }
        size_t n = fread(strip, 1, sizeof(strip), f);
        fclose(f);
        if (n != sizeof(strip)) return 4;
        WordResult r;
        bool ok = word_reader_read(strip, nullptr, &r);
        printf("%s\t%s\t%d\n", argv[i], seed_word(r.word), ok);
        secure_zero(strip, sizeof(strip));
    }
    word_reader_free();
}
