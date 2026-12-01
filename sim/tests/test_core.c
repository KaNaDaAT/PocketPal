/* Tests for the parts of core that run without a screen. Run: .\sim\build.ps1 -Test */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <direct.h>
#define mkdir(path) _mkdir(path)

#include "../../core/src/frames.h"
#include "../../core/src/lz4.h"
#include "pocketpal/pet.h"
#include "pocketpal/ppk.h"
#include "pocketpal/sound.h"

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

/** Writes a 16-bit mono WAV of `frames` samples of `value`. */
static void wav_write(const char *path, int16_t value, uint32_t frames)
{
    FILE *f = fopen(path, "wb");
    const uint32_t bytes = frames * 2, rate = SOUND_RATE, byte_rate = SOUND_RATE * 2;
    const uint32_t riff = 36 + bytes, fmt = 16;
    const uint16_t pcm = 1, mono = 1, align = 2, bits = 16;
    fwrite("RIFF", 1, 4, f);
    fwrite(&riff, 4, 1, f);
    fwrite("WAVEfmt ", 1, 8, f);
    fwrite(&fmt, 4, 1, f);
    fwrite(&pcm, 2, 1, f);
    fwrite(&mono, 2, 1, f);
    fwrite(&rate, 4, 1, f);
    fwrite(&byte_rate, 4, 1, f);
    fwrite(&align, 2, 1, f);
    fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f);
    fwrite(&bytes, 4, 1, f);
    for (uint32_t i = 0; i < frames; i++) {
        fwrite(&value, 2, 1, f);
    }
    fclose(f);
}

static void test_sound(void)
{
    char dir[] = "sound_test_pack";
    mkdir(dir);
    mkdir("sound_test_pack/snd");
    FILE *m = fopen("sound_test_pack/manifest.json", "w");
    fputs("{\"sounds\": {\"jump\": \"boing\", \"music\": \"tune\"}}", m);
    fclose(m);
    wav_write("sound_test_pack/snd/boing.wav", 1000, 100);
    wav_write("sound_test_pack/snd/tune.wav", 200, 50);

    sound_bank_t *bank = sound_bank_load(dir);
    CHECK(bank != NULL);
    sound_set_banks(bank, NULL);
    CHECK(sound_play("jump"));
    CHECK(!sound_play("coin"));
    sound_music("music");
    int16_t out[120];
    sound_mix(out, 120);
    CHECK(out[0] == 1000 + 200 * 160 / 256);
    CHECK(out[99] == 1000 + 200 * 160 / 256);
    CHECK(out[100] == 200 * 160 / 256); /* the effect ended, the music looped on */
    sound_music(NULL);
    sound_mix(out, 10);
    CHECK(out[0] == 0);
    sound_bank_free(bank);
    remove("sound_test_pack/snd/boing.wav");
    remove("sound_test_pack/snd/tune.wav");
    remove("sound_test_pack/manifest.json");
    rmdir("sound_test_pack/snd");
    rmdir(dir);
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

typedef struct {
    const char *name;
    const char *data;
} zip_entry_t;

static uint32_t test_crc32(const uint8_t *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    while (n--) {
        crc ^= *p++;
        for (int k = 0; k < 8; k++) {
            crc = crc & 1 ? 0xEDB88320u ^ (crc >> 1) : crc >> 1;
        }
    }
    return ~crc;
}

static void put16(FILE *f, uint32_t v)
{
    fputc((int)(v & 0xFF), f);
    fputc((int)(v >> 8 & 0xFF), f);
}

static void put32(FILE *f, uint32_t v)
{
    put16(f, v & 0xFFFF);
    put16(f, v >> 16);
}

/** Writes a stored zip, as the studio does, with `bad_crc` breaking the checksum of the last entry. */
static void zip_write(const char *path, const zip_entry_t *entries, int count, bool bad_crc)
{
    FILE *f = fopen(path, "wb");
    for (int i = 0; i < count; i++) {
        const size_t len = strlen(entries[i].data);
        const uint32_t crc = test_crc32((const uint8_t *)entries[i].data, len) ^ (bad_crc && i == count - 1);
        put32(f, 0x04034b50u);
        put16(f, 20);
        put16(f, 0);
        put16(f, 0);
        put32(f, 0);
        put32(f, crc);
        put32(f, (uint32_t)len);
        put32(f, (uint32_t)len);
        put16(f, (uint32_t)strlen(entries[i].name));
        put16(f, 0);
        fputs(entries[i].name, f);
        fwrite(entries[i].data, 1, len, f);
    }
    put32(f, 0x06054b50u);
    fclose(f);
}

static bool file_has(const char *path, const char *text)
{
    char buf[256] = "";
    FILE *f = fopen(path, "rb");
    if (!f) {
        return false;
    }
    const size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = '\0';
    return strcmp(buf, text) == 0;
}

static void test_ppk(void)
{
    const char *manifest = "{\"format\":1,\"type\":\"scene\",\"id\":\"meadow\",\"name\":\"Meadow\",\"use\":[\"home\"]}";
    const zip_entry_t good[] = {{"manifest.json", manifest}, {"img/", ""}, {"img/sky.bin", "sky v2"}};
    mkdir("ppk_test");
    mkdir("ppk_test/packs");
    mkdir("ppk_test/packs/meadow");
    mkdir("ppk_test/packs/meadow/img");
    FILE *old = fopen("ppk_test/packs/meadow/img/old.bin", "wb");
    fclose(old);

    char id[32], err[96];
    zip_write("ppk_test/meadow.ppk", good, 3, false);
    CHECK(ppk_install("ppk_test/meadow.ppk", "ppk_test/packs", "ppk_test/staging", id, sizeof id, err, sizeof err));
    CHECK(strcmp(id, "meadow") == 0);
    CHECK(file_has("ppk_test/packs/meadow/img/sky.bin", "sky v2"));
    CHECK(!file_has("ppk_test/packs/meadow/img/old.bin", "")); /* replaced, not merged */
    CHECK(access("ppk_test/staging", 0) != 0);

    const zip_entry_t escape[] = {{"manifest.json", manifest}, {"../evil.bin", "x"}};
    zip_write("ppk_test/escape.ppk", escape, 2, false);
    CHECK(!ppk_install("ppk_test/escape.ppk", "ppk_test/packs", "ppk_test/staging", id, sizeof id, err, sizeof err));
    CHECK(strstr(err, "unsafe") != NULL);
    CHECK(access("ppk_test/evil.bin", 0) != 0);

    const zip_entry_t other[] = {{"manifest.json", manifest}, {"img/sky.bin", "sky v3"}};
    zip_write("ppk_test/damaged.ppk", other, 2, true);
    CHECK(!ppk_install("ppk_test/damaged.ppk", "ppk_test/packs", "ppk_test/staging", id, sizeof id, err, sizeof err));
    CHECK(file_has("ppk_test/packs/meadow/img/sky.bin", "sky v2")); /* the installed pack stays */

    const zip_entry_t no_id[] = {{"manifest.json", "{\"type\":\"scene\",\"name\":\"X\"}"}};
    zip_write("ppk_test/no_id.ppk", no_id, 1, false);
    CHECK(!ppk_install("ppk_test/no_id.ppk", "ppk_test/packs", "ppk_test/staging", id, sizeof id, err, sizeof err));

    zip_write("ppk_test/packs/meadow.ppk", other, 2, false);
    zip_write("ppk_test/packs/broken.ppk", other, 2, true);
    CHECK(ppk_install_all("ppk_test/packs", "ppk_test/staging") == 1);
    CHECK(file_has("ppk_test/packs/meadow/img/sky.bin", "sky v3"));
    CHECK(access("ppk_test/packs/meadow.ppk", 0) != 0);
    CHECK(access("ppk_test/packs/broken.ppk", 0) != 0);
    CHECK(access("ppk_test/packs/broken.ppk.bad", 0) == 0);

    remove("ppk_test/packs/broken.ppk.bad");
    remove("ppk_test/packs/meadow/img/sky.bin");
    remove("ppk_test/packs/meadow/manifest.json");
    rmdir("ppk_test/packs/meadow/img");
    rmdir("ppk_test/packs/meadow");
    rmdir("ppk_test/packs");
    const char *const ppks[] = {"meadow", "escape", "damaged", "no_id"};
    for (size_t i = 0; i < sizeof ppks / sizeof ppks[0]; i++) {
        char path[64];
        snprintf(path, sizeof path, "ppk_test/%s.ppk", ppks[i]);
        remove(path);
    }
    rmdir("ppk_test");
}

int main(void)
{
    test_lz4();
    test_upscale();
    test_pet_day();
    test_pet_night();
    test_pet_long_gap();
    test_pet_play();
    test_sound();
    test_ppk();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    puts("all core tests passed");
    return 0;
}
