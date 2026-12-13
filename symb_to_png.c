#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "spng.h"
#include "symb_to_png.h"

#define SYMBOL_RATE 7200
#define SYMBOLS_PER_LINE 3600
#define PIXELS_PER_LINE 1800
#define TONE_WINDOW 3600
#define PHASE_WINDOW 3600
/* Existing decoder code describes a 25 ms white / 475 ms black line marker. */
#define PHASE_MARK_WHITE 180
#define START_TONE_HZ 300
#define STOP_TONE_HZ 450
#define TONE_THRESHOLD 0.25
#define START_WINDOWS_REQUIRED 10
#define PHASE_THRESHOLD 0.7
#define PHASE_TOLERANCE 12
#define OUTPUT_PATH_SIZE 4096

enum decoder_state
{
    WAIT_START,
    WAIT_PHASE,
    CAPTURE_IMAGE
};

struct tone_correlator
{
    double in_phase;
    double quadrature;
    unsigned int count;
};

static enum decoder_state state;
static char output_directory[OUTPUT_PATH_SIZE];
static int start_windows;
static struct tone_correlator start_correlator;
static int phase_ring[PHASE_WINDOW];
static unsigned int phase_position;
static unsigned int phase_filled;
static int phase_sum;
static int phase_in_marker;
static double phase_peak_score;
static uint64_t phase_peak_index;
static int have_previous_phase_peak;
static uint64_t previous_phase_peak;
static uint64_t symbol_index;
static int image_symbols[SYMBOLS_PER_LINE];
static unsigned int image_symbol_count;
static uint8_t image_row[PIXELS_PER_LINE];
static uint8_t *image;
static uint32_t image_rows;
static uint32_t image_capacity;

static void reset_image(void)
{
    free(image);
    image = NULL;
    image_rows = 0;
    image_capacity = 0;
    image_symbol_count = 0;
}

static void reset_phase_detector(void)
{
    memset(phase_ring, 0, sizeof(phase_ring));
    phase_position = 0;
    phase_filled = 0;
    phase_sum = 0;
    phase_in_marker = 0;
    phase_peak_score = 0.0;
    phase_peak_index = 0;
    have_previous_phase_peak = 0;
    previous_phase_peak = 0;
}

static double add_tone_sample(struct tone_correlator *correlator,
                              int symbol,
                              int frequency)
{
    const unsigned int period = SYMBOL_RATE / (unsigned int)frequency;
    const unsigned int quarter_period = period / 4;
    const unsigned int phase = correlator->count % period;
    const unsigned int quadrature_phase = (phase + quarter_period) % period;
    const double in_reference = phase < period / 2 ? 1.0 : -1.0;
    const double quadrature_reference =
        quadrature_phase < period / 2 ? 1.0 : -1.0;

    correlator->in_phase += symbol * in_reference;
    correlator->quadrature += symbol * quadrature_reference;
    correlator->count++;

    if (correlator->count != TONE_WINDOW)
    {
        return -1.0;
    }

    {
        const double score = hypot(correlator->in_phase, correlator->quadrature) /
                             TONE_WINDOW;
        correlator->in_phase = 0.0;
        correlator->quadrature = 0.0;
        correlator->count = 0;
        return score;
    }
}

static int append_image_row(const uint8_t *row)
{
    uint8_t *grown;
    uint32_t new_capacity;
    size_t new_size;

    if (image_rows == image_capacity)
    {
        new_capacity = image_capacity == 0 ? 128 : image_capacity * 2;
        if (new_capacity < image_capacity ||
            (size_t)new_capacity > SIZE_MAX / PIXELS_PER_LINE)
        {
            fprintf(stderr, "Fax image is too large to store\n");
            return -1;
        }

        new_size = (size_t)new_capacity * PIXELS_PER_LINE;
        grown = realloc(image, new_size);
        if (grown == NULL)
        {
            perror("Unable to grow fax image");
            return -1;
        }

        image = grown;
        image_capacity = new_capacity;
    }

    memcpy(image + (size_t)image_rows * PIXELS_PER_LINE,
           row,
           PIXELS_PER_LINE);
    image_rows++;
    return 0;
}

static int save_image(void)
{
    char filename[OUTPUT_PATH_SIZE];
    char path[OUTPUT_PATH_SIZE];
    char timestamp[32];
    time_t now;
    struct tm local_time;
    FILE *file;
    spng_ctx *encoder;
    struct spng_ihdr header;
    int result;
    int close_result;
    size_t image_size;

    if (image_rows == 0)
    {
        fprintf(stderr, "Ignoring fax stop signal: image has no complete lines\n");
        return 0;
    }

    now = time(NULL);
    if (now == (time_t)-1 || localtime_r(&now, &local_time) == NULL ||
        strftime(timestamp, sizeof(timestamp), "%Y%m%d_%H%M%S",
                 &local_time) == 0)
    {
        fprintf(stderr, "Unable to create timestamp for fax image filename\n");
        return -1;
    }

    if (snprintf(filename, sizeof(filename), "wefax_%s.png", timestamp) >=
        (int)sizeof(filename) ||
        snprintf(path, sizeof(path), "%s/%s", output_directory, filename) >=
        (int)sizeof(path))
    {
        fprintf(stderr, "Fax image output path is too long\n");
        return -1;
    }

    file = fopen(path, "wb");
    if (file == NULL)
    {
        perror(path);
        return -1;
    }

    encoder = spng_ctx_new(SPNG_CTX_ENCODER);
    if (encoder == NULL)
    {
        fprintf(stderr, "Unable to allocate PNG encoder\n");
        fclose(file);
        return -1;
    }

    result = spng_set_png_file(encoder, file);
    if (result != SPNG_OK)
    {
        fprintf(stderr, "spng_set_png_file() error: %s\n", spng_strerror(result));
        spng_ctx_free(encoder);
        fclose(file);
        return -1;
    }

    header.width = PIXELS_PER_LINE;
    header.height = image_rows;
    header.bit_depth = 8;
    header.color_type = SPNG_COLOR_TYPE_GRAYSCALE;
    header.compression_method = 0;
    header.filter_method = SPNG_FILTER_NONE;
    header.interlace_method = SPNG_INTERLACE_NONE;

    result = spng_set_ihdr(encoder, &header);
    if (result == SPNG_OK)
    {
        image_size = (size_t)image_rows * PIXELS_PER_LINE;
        result = spng_encode_image(encoder, image, image_size,
                                   SPNG_FMT_PNG, SPNG_ENCODE_FINALIZE);
    }
    if (result != SPNG_OK)
    {
        fprintf(stderr, "PNG encoding error: %s\n", spng_strerror(result));
    }

    spng_ctx_free(encoder);
    close_result = fclose(file);
    if (close_result != 0)
    {
        perror("Unable to close fax PNG");
        return -1;
    }
    if (result != SPNG_OK)
    {
        return -1;
    }

    printf("Saved %s (%u x %u)\n", path, PIXELS_PER_LINE, image_rows);
    return 0;
}

static int add_captured_symbol(int symbol)
{
    double stop_score;

    image_symbols[image_symbol_count++] = symbol;
    if (image_symbol_count != SYMBOLS_PER_LINE)
    {
        return 0;
    }

    {
        struct tone_correlator stop_correlator = {0.0, 0.0, 0};
        unsigned int i;

        for (i = 0; i < SYMBOLS_PER_LINE; i++)
        {
            stop_score = add_tone_sample(&stop_correlator,
                                         image_symbols[i], STOP_TONE_HZ);
        }

        for (i = 0; i < PIXELS_PER_LINE; i++)
        {
            const int first = image_symbols[i * 2] > 0;
            const int second = image_symbols[i * 2 + 1] > 0;
            image_row[i] = first == second ? (first ? 255 : 0) : 128;
        }
    }

    image_symbol_count = 0;
    if (stop_score >= TONE_THRESHOLD)
    {
        if (save_image() != 0)
        {
            reset_image();
            state = WAIT_START;
            return -1;
        }
        reset_image();
        state = WAIT_START;
        start_windows = 0;
        memset(&start_correlator, 0, sizeof(start_correlator));
        printf("Waiting for next 300 Hz fax start sequence\n");
        return 1;
    }

    if (append_image_row(image_row) != 0)
    {
        reset_image();
        state = WAIT_START;
        return -1;
    }
    return 0;
}

static int finish_phasing_marker(uint64_t peak_index, uint64_t current_index)
{
    unsigned int i;
    uint64_t image_start;
    uint64_t index;

    if (have_previous_phase_peak)
    {
        const uint64_t distance = peak_index - previous_phase_peak;
        if (distance + PHASE_TOLERANCE >= SYMBOLS_PER_LINE &&
            distance <= SYMBOLS_PER_LINE + PHASE_TOLERANCE)
        {
            state = CAPTURE_IMAGE;
            reset_image();
            image_start = peak_index + 1;
            printf("Phasing locked; capturing image lines\n");
            for (index = image_start; index <= current_index; index++)
            {
                const uint64_t age = current_index - index;
                i = (phase_position + PHASE_WINDOW - 1 -
                     (unsigned int)age) % PHASE_WINDOW;
                if (add_captured_symbol(phase_ring[i]) != 0)
                {
                    return -1;
                }
            }
            return 1;
        }
    }

    previous_phase_peak = peak_index;
    have_previous_phase_peak = 1;
    return 0;
}

static double add_phase_sample(int symbol, uint64_t current_index)
{
    int oldest;
    int first_sum = 0;
    int late_sum;
    unsigned int i;
    double score;

    oldest = phase_ring[phase_position];
    phase_ring[phase_position] = symbol;
    phase_sum += symbol - oldest;
    phase_position = (phase_position + 1) % PHASE_WINDOW;
    if (phase_filled < PHASE_WINDOW)
    {
        phase_filled++;
    }
    if (phase_filled < PHASE_WINDOW)
    {
        return -1.0;
    }

    for (i = 0; i < PHASE_MARK_WHITE; i++)
    {
        first_sum += phase_ring[(phase_position + i) % PHASE_WINDOW];
    }
    late_sum = phase_sum - first_sum;
    score = (double)first_sum / PHASE_MARK_WHITE -
            (double)late_sum / (PHASE_WINDOW - PHASE_MARK_WHITE);

    if (score >= PHASE_THRESHOLD)
    {
        if (!phase_in_marker || score > phase_peak_score)
        {
            phase_peak_score = score;
            phase_peak_index = current_index;
        }
        phase_in_marker = 1;
    }
    else if (phase_in_marker)
    {
        phase_in_marker = 0;
        if (finish_phasing_marker(phase_peak_index, current_index) < 0)
        {
            return -2.0;
        }
        phase_peak_score = 0.0;
    }

    return score;
}

int init_symb_stream(const char *directory)
{
    const char *selected_directory = directory == NULL ? "." : directory;

    if (snprintf(output_directory, sizeof(output_directory), "%s",
                 selected_directory) >= (int)sizeof(output_directory))
    {
        fprintf(stderr, "Fax output directory path is too long\n");
        return -1;
    }

    reset_image();
    reset_phase_detector();
    memset(&start_correlator, 0, sizeof(start_correlator));
    start_windows = 0;
    state = WAIT_START;
    symbol_index = 0;
    printf("Waiting for a 300 Hz start sequence\n");
    return 0;
}

int symb_in(int symbol)
{
    int bit = symbol > 0 ? 1 : -1;
    uint64_t current_index = symbol_index++;

    if (state == WAIT_START)
    {
        const double score = add_tone_sample(&start_correlator, bit,
                                             START_TONE_HZ);
        if (score >= 0.0)
        {
            if (score >= TONE_THRESHOLD)
            {
                start_windows++;
            }
            else
            {
                start_windows = 0;
            }

            if (start_windows >= START_WINDOWS_REQUIRED)
            {
                state = WAIT_PHASE;
                reset_phase_detector();
                printf("300 Hz start detected; waiting for line phasing\n");
            }
        }
        return 0;
    }

    if (state == WAIT_PHASE)
    {
        const double score = add_phase_sample(bit, current_index);
        if (score == -2.0)
        {
            reset_image();
            state = WAIT_START;
            return -1;
        }
        return 0;
    }

    return add_captured_symbol(bit);
}
