#include <inttypes.h>
#include <stdio.h>
#include <math.h>
#include "spng.h"


#define LINES_PER_MINUTE 120
#define MINUTES_SCANNED 2   //for finding sync offset
#define PIXELS_PER_LINE 3600
#define PIXELS_PER_LINE_OUT (PIXELS_PER_LINE/2)
#define SCANNED_PIXELS (PIXELS_PER_LINE * MINUTES_SCANNED*LINES_PER_MINUTE)
#define CORR_PIXELS ((PIXELS_PER_LINE * MINUTES_SCANNED*LINES_PER_MINUTE)-PIXELS_PER_LINE)
#define FIXED_OFFSET  (int)(PIXELS_PER_LINE*25/500/2)
#define START_FREQ 300
#define STOP_FREQ 450
//#define LINES_SCANNED_START 120
#define LINES_SCANNED_START 2480

#define STAT_START 0
#define STAT_1ST_LINE_FOUND 1
#define STAT_1ST_PEAK_FOUND 2
#define STAT_SEARCHING_NEXT_LINE 3
#define STAT_NEXT_LINE_FOUND 4

int find_start( FILE *fptr_data_in )
{
	int i,j;	
	int start_period,start_half_period,start_quarter_period;	
	int stop_period,stop_half_period,stop_quarter_period;	
	char d_read,d_val;
	int start_sum1, start_sum2;
	int stop_sum1, stop_sum2;

   
  start_period = PIXELS_PER_LINE *2 / START_FREQ;  //period as in T = 1/f
  start_half_period = start_period/2;
  start_quarter_period = start_half_period/2;  //happens to be integers
  stop_period = PIXELS_PER_LINE *2 / STOP_FREQ;
  stop_half_period = stop_period/2;
  stop_quarter_period = stop_half_period/2;  //happens to be integers
  for (i=0; i < LINES_SCANNED_START; i++)
  {
	  start_sum1 = 0;
	  start_sum2 = 0;
	  stop_sum1 = 0;
	  stop_sum2 = 0;
	  for (j=0; j < PIXELS_PER_LINE; j++)
	  {
		fread((void *)&d_read, 1, 1, fptr_data_in);
		d_read &= 0x01; //use only LSB

		d_val = (char)((j % start_period) / start_half_period);  //value to compare with, square wave of 300 Hz 
		start_sum1 += 1-2*((int)d_read ^ d_val);  // d_read and d_val are 0 or 1, so multiplication = xor, sum is -1 or 1
		d_val = (char)(((j+start_quarter_period) % start_period) / start_half_period);   //value to compare with 90 degrees shift
		start_sum2 += 1-2*((int)d_read ^ d_val);

		d_val = (char)((j % stop_period) / stop_half_period); 
		stop_sum1 += 1-2*((int)d_read ^ d_val);
		d_val = (char)(((j+stop_quarter_period) % stop_period) / stop_half_period); 
		stop_sum2 += 1-2*((int)d_read ^ d_val);
	  }

          printf("line %d, start_sum=%d stop_sum=%d\n", i, 
                 (int)sqrt(start_sum1*start_sum1+start_sum2*start_sum2),
                 (int)sqrt(stop_sum1*stop_sum1+stop_sum2*stop_sum2)
		);

  }
}

int find_offset( FILE *fptr_data_in )
{
	int i,j;	
	char d_read;
        int max_corr;
        int max_index;
        int Fm[SCANNED_PIXELS];  //fm = first minute; 3600*120 (120 lines in a minutes, 3600 pixel values per line)
        int Corr[CORR_PIXELS];  //corr = correlation between test patern and actual pixels
                                //this array will contain correlation amount when starting the test patern at a certain pixel
	int skew_status;


  for (i = 0; i < SCANNED_PIXELS; ++i)
  {
        fread((void *)&d_read, 1, 1, fptr_data_in);
        if (d_read == 'A')
        {
                Fm[i]=-1;
        }
        else
        {
                Fm[i]=1;
        }
  }

 // calculate first correlation, do the full vector product (sumproduct)
         Corr[0]=0;
          for (j = 0; j < (PIXELS_PER_LINE); j++)
          {
                if( (j % PIXELS_PER_LINE) < 180 ) //partern of 25ms of white and 475ms of black ; 25ms = 180 pixels
                { // white part (+1)
                        Corr[0]+= (+1) * Fm[j];
                }
                else
                { // black part (-1)
                        Corr[0]+= (-1) * Fm[j];
                }
          }

        max_corr = Corr[0];
        max_index = 0;


  skew_status = STAT_START;
  for (i = 1; i < CORR_PIXELS; i++)
  {
        Corr[i] = Corr[i-1] - Fm[i-1] + 2*Fm[i-1+180] - Fm[i-1+PIXELS_PER_LINE] ;
        if(Corr[i] > max_corr)
        {
                max_corr=Corr[i];
                max_index=i;
	}

	switch(skew_status)
        {
		case STAT_START:    
		 break;  //optional  

        }

        if(Corr[i] > (PIXELS_PER_LINE/9 * 10) )
        {
        }

  }


    //printf("max_corr = %d; max_index = %d; offset = %d\n",max_corr,max_index,max_index % PIXELS_PER_LINE);

    return( (max_index+FIXED_OFFSET) % PIXELS_PER_LINE);


}





int main(int argc, char **argv)
{
        int i;
        FILE *fptr_png_out;
        FILE *fptr_data_in;

        char d_read1;
        char d_read2;
        int p_height;
        int p_width = PIXELS_PER_LINE_OUT;
        int p_size = p_height * p_width;
        int fmt;
        int ret;
        char *img;
        size_t png_size;
        void *png_buf = NULL;
	long int offset;
        long int f_size;
	int tot;


    /* Creating an encoder context requires a flag */
    spng_ctx *enc = spng_ctx_new(SPNG_CTX_ENCODER);

    /* Encode to internal buffer managed by the library */
    spng_set_option(enc, SPNG_ENCODE_TO_BUFFER, 1);

    fptr_data_in = fopen("/home/pi/Dev2/own_wfout","r");

   offset = find_offset( fptr_data_in );
   rewind(fptr_data_in);
   find_start( fptr_data_in );

   fseek(fptr_data_in, 0L, SEEK_END);
   f_size = ftell(fptr_data_in);
   rewind(fptr_data_in);

    p_height = f_size/PIXELS_PER_LINE-1;
    p_size = p_height * p_width;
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

 fseek(fptr_data_in, offset, SEEK_SET);
  for (i = 0; i < (p_size-offset-1); ++i)
  {
        fread((void *)&d_read1, 1, 1, fptr_data_in);
        fread((void *)&d_read2, 1, 1, fptr_data_in);
	
        if (d_read1 == 'A')
        {
                tot=0;
        }
        else
        {
                tot=128;
        }
        if (d_read2 != 'A')
        {
                tot+=127;
        }
        img[i]=(char) tot;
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
