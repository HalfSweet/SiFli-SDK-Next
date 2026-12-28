/* Decode the Python-generated SF32LB57-LCD artifact through the portable C API. */
#include "components/ftab/ftab.h"
#include <stdio.h>
#include <string.h>

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            fprintf(stderr, "line %d: %s\n", __LINE__, #condition);                                \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

/* Independent ROM fixture values. The test must catch a shifted wire layout. */
enum { TABLE = 0x12000000, TABLE_SIZE = 0x2c10 };

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    FILE *file = fopen(argv[1], "rb");
    CHECK(file);
    _Alignas(4) uint8_t bytes[TABLE_SIZE + 1];
    uint8_t *data = bytes + 1; /* Also exercise unaligned copies on the host. */
    CHECK(fread(data, 1, TABLE_SIZE, file) == TABLE_SIZE);
    CHECK(fgetc(file) == EOF && !ferror(file));
    CHECK(fclose(file) == 0);

    sf_ftab_info_t info;
    CHECK(sf_ftab_read_image(data, TABLE_SIZE, TABLE, SF_FTAB_BOOTLOADER, &info));
    CHECK(info.base == 0x12010000 && info.exec_base == 0x20020000);
    CHECK(info.capacity == 0x10000 && info.length == info.capacity);
    CHECK(sf_ftab_read_image(data, TABLE_SIZE, TABLE, SF_FTAB_HCPU, &info));
    CHECK(info.base == 0x12020000 && info.exec_base == info.base);
    CHECK(info.capacity == 0x700000 && info.length == info.capacity);

    CHECK(!sf_ftab_read_image(NULL, TABLE_SIZE, TABLE, SF_FTAB_HCPU, &info));
    CHECK(!sf_ftab_read_image(data, TABLE_SIZE, TABLE, SF_FTAB_HCPU, NULL));
    CHECK(!sf_ftab_read_image(data, TABLE_SIZE, TABLE, (sf_ftab_image_t)42, &info));
    CHECK(!sf_ftab_read_image(data, TABLE_SIZE, TABLE + 4, SF_FTAB_HCPU, &info));
    CHECK(!sf_ftab_read_image(data, TABLE_SIZE - 1, TABLE, SF_FTAB_HCPU, &info));

    /* Bad magic, table, running pointer, block size, image flags, partition
     * flags, length, and overflowing storage or execution ranges. */
    static const size_t offsets[] = {0, 4, 8, 0x2c08, 0x1404, 0x1406, 0x50, 0x1400, 0x44, 0x4c};
    for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); ++i) {
        uint8_t *field = data + offsets[i];
        uint8_t saved[4];
        memcpy(saved, field, sizeof(saved));
        memset(field, 0xff, sizeof(saved));
        CHECK(!sf_ftab_read_image(data, TABLE_SIZE, TABLE, SF_FTAB_HCPU, &info));
        CHECK(info.base == 0x12020000 && info.length == 0x700000);
        memcpy(field, saved, sizeof(saved));
    }
    return 0;
}
