#define _XOPEN_SOURCE 700

#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "symb_to_png.h"

#define SYMBOLS_PER_LINE 3600

static void emit_symbols(unsigned int count, int (*symbol_at)(unsigned int))
{
    unsigned int i;

    for (i = 0; i < count; i++)
    {
        if (symb_in(symbol_at(i)) < 0)
        {
            fprintf(stderr, "decoder returned an error at symbol %u\n", i);
            exit(EXIT_FAILURE);
        }
    }
}

static int start_symbol(unsigned int i)
{
    return i % 24 < 12 ? 1 : -1;
}

static int phase_symbol(unsigned int i)
{
    return i % SYMBOLS_PER_LINE < 180 ? 1 : -1;
}

static int image_symbol(unsigned int i)
{
    return i % 24 < 12 ? 1 : -1;
}

static int stop_symbol(unsigned int i)
{
    return i % 16 < 8 ? 1 : -1;
}

int main(void)
{
    char temporary_directory[] = "/tmp/wefax-decoder-test-XXXXXX";
    DIR *directory;
    struct dirent *entry;
    char path[512] = {0};
    FILE *png;
    uint8_t header[24];
    uint32_t width;
    uint32_t height;
    int saved = 0;
    int status;
    unsigned int line;

    if (mkdtemp(temporary_directory) == NULL ||
        chdir(temporary_directory) != 0)
    {
        perror("Unable to create decoder test directory");
        return EXIT_FAILURE;
    }

    if (init_symb_stream(".") != 0)
    {
        return EXIT_FAILURE;
    }
    emit_symbols(10 * SYMBOLS_PER_LINE, start_symbol);
    emit_symbols(2 * SYMBOLS_PER_LINE, phase_symbol);

    for (line = 0; line < 3; line++)
    {
        emit_symbols(SYMBOLS_PER_LINE, image_symbol);
    }

    for (line = 0; line < 2; line++)
    {
        unsigned int i;
        for (i = 0; i < SYMBOLS_PER_LINE; i++)
        {
            status = symb_in(stop_symbol(i));
            if (status < 0)
            {
                fprintf(stderr, "decoder failed while detecting stop signal\n");
                return EXIT_FAILURE;
            }
            if (status == 1)
            {
                saved = 1;
            }
        }
    }

    if (!saved)
    {
        fprintf(stderr, "decoder did not finish the image on the 450 Hz stop tone\n");
        return EXIT_FAILURE;
    }

    directory = opendir(".");
    if (directory == NULL)
    {
        perror("Unable to open decoder test output directory");
        return EXIT_FAILURE;
    }
    while ((entry = readdir(directory)) != NULL)
    {
        if (strncmp(entry->d_name, "wefax_", 6) == 0)
        {
            snprintf(path, sizeof(path), "%s", entry->d_name);
            break;
        }
    }
    closedir(directory);

    if (path[0] == '\0')
    {
        fprintf(stderr, "decoder did not create a PNG file\n");
        return EXIT_FAILURE;
    }

    png = fopen(path, "rb");
    if (png == NULL || fread(header, 1, sizeof(header), png) != sizeof(header))
    {
        perror("Unable to read generated PNG header");
        return EXIT_FAILURE;
    }
    fclose(png);

    width = ((uint32_t)header[16] << 24) | ((uint32_t)header[17] << 16) |
            ((uint32_t)header[18] << 8) | header[19];
    height = ((uint32_t)header[20] << 24) | ((uint32_t)header[21] << 16) |
             ((uint32_t)header[22] << 8) | header[23];
    if (memcmp(header, "\x89PNG\r\n\x1a\n", 8) != 0 || width != 1800 ||
        height != 3)
    {
        fprintf(stderr, "unexpected PNG header: %u x %u\n", width, height);
        return EXIT_FAILURE;
    }

    if (unlink(path) != 0 || chdir("/") != 0 || rmdir(temporary_directory) != 0)
    {
        perror("Unable to clean decoder test output");
        return EXIT_FAILURE;
    }
    printf("Streaming start/phasing/stop test passed (%u x %u)\n", width, height);
    return EXIT_SUCCESS;
}
