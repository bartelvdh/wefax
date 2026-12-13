#include <inttypes.h>
#include <stdio.h>
#include "spng.h"
#define FIXED_OFFSET 1100

int main(int argc, char **argv)
{
        int i;
        FILE *fptr_png_out;
        FILE *fptr_data_in;

        char d_read;
        int p_height = 2400;
        int p_width = 3600;
        int p_size = p_height * p_width;
        int fmt;
        int ret;
        char *img;
        size_t png_size;
        void *png_buf = NULL;


    /* Creating an encoder context requires a flag */
    spng_ctx *enc = spng_ctx_new(SPNG_CTX_ENCODER);

    /* Encode to internal buffer managed by the library */
    spng_set_option(enc, SPNG_ENCODE_TO_BUFFER, 1);

    /* In this case we're reencoding to the same PNG format */
    struct spng_ihdr ihdr =
        {
            .height = p_height,
            .width = p_width,
            .bit_depth = 8,
            .color_type = SPNG_COLOR_TYPE_GRAYSCALE,
            .filter_method = SPNG_FILTER_NONE,
            .interlace_method = SPNG_INTERLACE_NONE
        };

    spng_set_ihdr(enc, &ihdr);


    /* SPNG_FMT_PNG is a special value that matches the format in ihdr */

    img = malloc(p_width*p_height+2);

        fptr_data_in = fopen("/home/pi/Dev/own_wfout","r");

  for (i = 0; i < FIXED_OFFSET; ++i)
  {
        fread((void *)&d_read, 1, 1, fptr_data_in);
  }
  for (i = 0; i < (p_size-FIXED_OFFSET); ++i)
  {
        fread((void *)&d_read, 1, 1, fptr_data_in);
        if (d_read == 'A')
        {
                img[i]=(char) 0;
        }
        else
        {
            img[i]=(char) 255;
        }
  }

    /* SPNG_ENCODE_FINALIZE will finalize the PNG with the end-of-file marker 
    int spng_encode_image(spng_ctx *ctx, const void *img, size_t len, int fmt, int flags)

Encodes the image from img in the source format fmt to the specified PNG format set with spng_set_ihdr().

The width, height, color type, bit depth and interlace method must be set with spng_set_ihdr().

img must point to a buffer of length len, len must be equal to the expected image size for the given format fmt.

This function may call spng_encode_chunks(), writing any pending chunks before the image data.

If the SPNG_ENCODE_FINALIZE flag is set this function will call spng_encode_chunks() on the last scanline/row, writing any pending chunks after the image data and finalize the PNG with the end-of-file (IEND) marker before returning. In most cases the only data after the image is the 12-byte IEND marker.
    SPNG_ENCODE_FINALIZE will finalize the PNG with the end-of-file marker */

    fmt = SPNG_FMT_PNG;
    ret = spng_encode_image(enc, (void *)img, p_size, fmt, SPNG_ENCODE_FINALIZE);
    if(ret)
    {
        printf("spng_encode_image() error: %s\n", spng_strerror(ret));
        exit(1);
    }

    /* Get the internal buffer of the finished PNG */
    png_buf = spng_get_png_buffer(enc, &png_size, &ret);

    if(png_buf == NULL)
    {
        printf("spng_get_png_buffer() error: %s\n", spng_strerror(ret));
    }
    fptr_png_out = fopen("/home/pi/Dev/own.png","w");
    fwrite(png_buf, png_size, 1, fptr_png_out);

    /* User owns the buffer after a successful call */
    free(png_buf);
    spng_ctx_free(enc);
    free(img);
    return ret;
}
