/* Tests for the parts of core that run without a screen. Run: .\sim\build.ps1 -Test */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "../../core/src/frames.h"
#include "../../core/src/lz4.h"
#include "pocketpal/pet.h"

static int failures;

#define CHECK(cond)                                                       \
    do {                                                                  \
        if (!(cond)) {                                                    \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                   \
        }                                                                 \
    } while (0)

#define NEAR(a, b) CHECK(fabsf((a) - (b)) < 0.01f)

/** Unix time of a local time of day on a fixed date. */
static int64_t at(int hour, int minute)
{
    struct tm tm = {.tm_year = 2026 - 1900, .tm_mon = 9, .tm_mday = 5, .tm_hour = hour, .tm_min = minute, .tm_isdst = -1};
    return (int64_t)mktime(&tm);
}

static void test_lz4(void)
{
    uint8_t out[16];
    const uint8_t literals[] = {0x50, 'h', 'e', 'l', 'l', 'o'};
    CHECK(lz4_decode(literals, sizeof literals, out, 5) && memcmp(out, "hello", 5) == 0);

    const uint8_t overlap[] = {0x35, 'a', 'b', 'c', 0x03, 0x00};
    CHECK(lz4_decode(overlap, sizeof overlap, out, 12) && memcmp(out, "abcabcabcabc", 12) == 0);

    CHECK(!lz4_decode(overlap, sizeof overlap, out, 11));
    const uint8_t zero_offset[] = {0x10, 'a', 0x00, 0x00};
    CHECK(!lz4_decode(zero_offset, sizeof zero_offset, out, 5));
    const uint8_t far_offset[] = {0x10, 'a', 0x05, 0x00};
    CHECK(!lz4_decode(far_offset, sizeof far_offset, out, 5));
    const uint8_t cut[] = {0xF0, 0xFF};
    CHECK(!lz4_decode(cut, sizeof cut, out, sizeof out));
}

static void test_pet_day(void)
{
    pet_t pet;
    pet_init(&pet);
    pet_advance(&pet, at(14, 0), 2 * 3600);
    NEAR(pet.hunger, 42.0f);
    NEAR(pet.energy, 70.0f);
    NEAR(pet.mood, 66.0f);
    CHECK(!pet.asleep);
    CHECK(!strcmp(pet_base_state(&pet), "idle"));

    pet_advance(&pet, at(19, 0), 5 * 3600);
    CHECK(!strcmp(pet_base_state(&pet), "hungry"));
    CHECK(pet_feed(&pet, -40.0f, 3.0f));
    CHECK(pet.hunger < 70.0f);
    CHECK(pet_feed(&pet, -40.0f, 3.0f));
    const float mood = pet.mood;
    CHECK(!pet_feed(&pet, -40.0f, 3.0f));
    CHECK(pet.mood < mood);
}

static void test_pet_night(void)
{
    pet_t pet;
    pet_init(&pet);
    pet_advance(&pet, at(22, 1), 60);
    CHECK(pet.asleep);
    CHECK(!strcmp(pet_base_state(&pet), "sleep"));

    pet_act(&pet, PET_WAKE, at(22, 1));
    CHECK(!pet.asleep);
    pet_advance(&pet, at(22, 10), 9 * 60);
    CHECK(!pet.asleep);
    pet_advance(&pet, at(22, 20), 10 * 60);
    CHECK(pet.asleep);

    pet_advance(&pet, at(7, 30) + 24 * 3600, 9 * 3600 + 10 * 60);
    CHECK(!pet.asleep);
    CHECK(pet.energy > 98.0f);
}

static void test_pet_long_gap(void)
{
    pet_t pet;
    pet_init(&pet);
    pet_advance(&pet, at(12, 0), 30LL * 24 * 3600);
    NEAR(pet.hunger, 100.0f);
    CHECK(pet.mood >= 0.0f && pet.energy >= 0.0f);
}

static void test_pet_play(void)
{
    pet_t pet;
    pet_init(&pet);
    CHECK(pet_can_play(&pet));
    pet_play(&pet, 90);
    NEAR(pet.mood, 82.0f);
    NEAR(pet.energy, 68.0f);
    pet_play(&pet, 30 * 60);
    NEAR(pet.mood, 97.0f);
    NEAR(pet.energy, 0.0f);
    CHECK(!pet_can_play(&pet));
}

static void test_upscale(void)
{
    /* 2x1 RGB565A8: colors 0x1111 and 0x2222, then alphas 10 and 20 */
    uint16_t src_data[3] = {0x1111, 0x2222, 0};
    ((uint8_t *)src_data)[4] = 10;
    ((uint8_t *)src_data)[5] = 20;
    lv_image_dsc_t src = {.data = (const uint8_t *)src_data, .data_size = 6};
    src.header.w = 2;
    src.header.h = 1;
    src.header.stride = 4;
    src.header.cf = LV_COLOR_FORMAT_RGB565A8;

    uint16_t dst[27]; /* 6x3 colors (36 bytes) and 6x3 alphas (18 bytes) */
    lv_image_dsc_t out;
    frames_upscale(&src, 3, false, (uint8_t *)dst, &out);
    CHECK(out.header.w == 6 && out.header.h == 3 && out.header.stride == 12 && out.data_size == 54);
    for (int y = 0; y < 3; y++) {
        CHECK(dst[y * 6 + 2] == 0x1111 && dst[y * 6 + 3] == 0x2222);
    }
    const uint8_t *alpha = (const uint8_t *)dst + 36;
    CHECK(alpha[0] == 10 && alpha[2] == 10 && alpha[3] == 20 && alpha[17] == 20);
    CHECK(FRAMES_ALIGN(5) == 8 && FRAMES_ALIGN(8) == 8);

    uint16_t mirrored[3];
    frames_upscale(&src, 1, true, (uint8_t *)mirrored, &out);
    CHECK(mirrored[0] == 0x2222 && mirrored[1] == 0x1111);
    CHECK(((uint8_t *)mirrored)[4] == 20 && ((uint8_t *)mirrored)[5] == 10);
}

int main(void)
{
    test_lz4();
    test_upscale();
    test_pet_day();
    test_pet_night();
    test_pet_long_gap();
    test_pet_play();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    puts("all core tests passed");
    return 0;
}
