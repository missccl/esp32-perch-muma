#include "chinese_text.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H
#include <freetype/ftsynth.h>
#include <SdFat.h>
#include <SPI.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include <driver/gpio.h>
#endif

#include "bird_cache.h"
#include "board_config.h"
#include "display.h"

extern SdFs s_sdfat;

namespace {
FT_Library s_library = nullptr;
FT_Face s_face = nullptr;
FT_StreamRec s_stream = {};
bool s_ready = false;
bool s_sdMounted = false;
uint32_t s_fontWeight = 400;
#ifdef ESP_PLATFORM
uint16_t* s_pixels = nullptr;
uint16_t* ensureTextPixelBuffer() {
    if (!s_pixels) {
        s_pixels = (uint16_t*)heap_caps_malloc(
            480 * 64 * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    return s_pixels;
}
#else
uint16_t s_pixels[480 * 64];
uint16_t* ensureTextPixelBuffer() { return s_pixels; }
#endif
char s_sdLog[1024] = "";
size_t s_sdLogLen = 0;

void sdLogReset() {
    s_sdLog[0] = '\0';
    s_sdLogLen = 0;
}

void sdLogLine(const char* fmt, ...) {
    char line[160];
    va_list args;
    va_start(args, fmt);
    const int n = vsnprintf(line, sizeof(line), fmt, args);
    va_end(args);
    if (n <= 0) return;
    Serial.println(line);
    if (s_sdLogLen + 2 < sizeof(s_sdLog)) {
        const size_t avail = sizeof(s_sdLog) - s_sdLogLen - 2;
        const size_t copyLen = (size_t)n < avail ? (size_t)n : avail;
        memcpy(s_sdLog + s_sdLogLen, line, copyLen);
        s_sdLogLen += copyLen;
        s_sdLog[s_sdLogLen++] = '\n';
        s_sdLog[s_sdLogLen] = '\0';
    }
}

const char* const FONT_PATHS[] = {
    "/NotoSansSC.ttf",
    "/NotoSansSC[wght].ttf",
    "/NotoSansCJKsc-Regular.ttf",
    "/font.ttf",
};

unsigned long fontStreamRead(FT_Stream stream, unsigned long offset,
                             unsigned char* buffer, unsigned long count) {
    FsFile* file = static_cast<FsFile*>(stream->descriptor.pointer);
    if (!file) return count == 0 ? 1UL : 0UL;
    sdLock();
    if (!file->seek(offset)) {
        sdUnlock();
        return count == 0 ? 1UL : 0UL;
    }
    const unsigned long result = count == 0 ? 0UL : file->read(buffer, count);
    sdUnlock();
    return result;
}

void fontStreamClose(FT_Stream stream) {
    FsFile* file = static_cast<FsFile*>(stream->descriptor.pointer);
    if (file) {
        file->close();
        delete file;
        stream->descriptor.pointer = nullptr;
    }
}

FT_Error openFont(const char* path) {
    sdLock();
    FsFile* file = new FsFile(s_sdfat.open(path, O_READ));
    sdUnlock();
    if (!file || !*file) {
        delete file;
        return FT_Err_Cannot_Open_Resource;
    }
    memset(&s_stream, 0, sizeof(s_stream));
    s_stream.size = file->fileSize();
    s_stream.descriptor.pointer = file;
    s_stream.read = fontStreamRead;
    s_stream.close = fontStreamClose;
    FT_Open_Args args = {};
    args.flags = FT_OPEN_STREAM;
    args.stream = &s_stream;
    FT_Error error = FT_Open_Face(s_library, &args, 0, &s_face);
    if (error == FT_Err_Ok) s_fontWeight = 400;
    return error;
}

uint32_t nextCodepoint(const char*& text) {
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(text);
    const uint8_t first = *bytes++;
    if (first < 0x80) {
        text = reinterpret_cast<const char*>(bytes);
        return first;
    }
    uint32_t codepoint;
    int continuation;
    if ((first & 0xE0) == 0xC0) {
        codepoint = first & 0x1F;
        continuation = 1;
    } else if ((first & 0xF0) == 0xE0) {
        codepoint = first & 0x0F;
        continuation = 2;
    } else if ((first & 0xF8) == 0xF0) {
        codepoint = first & 0x07;
        continuation = 3;
    } else {
        text = reinterpret_cast<const char*>(bytes);
        return 0xFFFD;
    }
    for (int i = 0; i < continuation; i++) {
        if ((*bytes & 0xC0) != 0x80) {
            text = reinterpret_cast<const char*>(bytes);
            return 0xFFFD;
        }
        codepoint = (codepoint << 6) | (*bytes++ & 0x3F);
    }
    text = reinterpret_cast<const char*>(bytes);
    return codepoint;
}

unsigned int fontPixels(uint8_t size) { return 12U * size; }

uint16_t blendColor(uint16_t fg, uint16_t bg, uint8_t alpha) {
    if (alpha == 0xFF) return fg;
    const uint16_t a = alpha + 1;
    const uint16_t inv = 256 - a;
    const uint8_t r = ((fg >> 11) * a + (bg >> 11) * inv) >> 8;
    const uint8_t g = (((fg >> 5) & 0x3F) * a + ((bg >> 5) & 0x3F) * inv) >> 8;
    const uint8_t b = ((fg & 0x1F) * a + (bg & 0x1F) * inv) >> 8;
    return (r << 11) | (g << 5) | b;
}

struct CachedGlyph {
    uint32_t codepoint = 0;
    int16_t left = 0;
    int16_t top = 0;
    int16_t advance = 0;
    uint16_t width = 0;
    uint16_t rows = 0;
    uint8_t* pixels = nullptr;
};

CachedGlyph s_glyphCache[128];
uint16_t s_glyphCacheCount = 0;
int s_cacheHeight = 0;
int s_cacheBaseline = 0;
bool s_cacheBuilt = false;

CachedGlyph* findCachedGlyph(uint32_t codepoint) {
    for (uint16_t i = 0; i < s_glyphCacheCount; i++) {
        if (s_glyphCache[i].codepoint == codepoint) return &s_glyphCache[i];
    }
    return nullptr;
}

CachedGlyph* cachedGlyph(uint32_t codepoint, uint8_t size) {
    return size == 2 && s_cacheBuilt && s_fontWeight == 400 ? findCachedGlyph(codepoint) : nullptr;
}

bool setFontWeight(uint16_t weight) {
    if (!s_face || weight < 100 || weight > 900) return false;
    s_fontWeight = weight;
    return true;
}

void ensureGlyphCache() {
    if (s_cacheBuilt || !s_face) return;
    const uint32_t previousWeight = s_fontWeight;
    setFontWeight(400);
    s_cacheBuilt = true;
    FT_Set_Pixel_Sizes(s_face, 0, fontPixels(2));
    s_cacheHeight = s_face->size->metrics.height >> 6;
    s_cacheBaseline = s_face->size->metrics.ascender >> 6;
    static const char characters[] =
        "群鳥合唱音量聲上一隻模式下長按減暫停恢復增已正在關機獨標題"
        "0123456789/%DSPv .<>-"
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"
        ".,'()&";
    const char* text = characters;
    while (*text && s_glyphCacheCount < 128) {
        const uint32_t codepoint = nextCodepoint(text);
        if (findCachedGlyph(codepoint)) continue;
        if (FT_Load_Char(s_face, codepoint, FT_LOAD_RENDER) != FT_Err_Ok) continue;
        const FT_GlyphSlot glyph = s_face->glyph;
        const size_t bytes = (size_t)glyph->bitmap.width * glyph->bitmap.rows;
        uint8_t* pixels = nullptr;
        if (bytes) {
            pixels = (uint8_t*)heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (!pixels) continue;
            for (unsigned int row = 0; row < glyph->bitmap.rows; row++) {
                memcpy(pixels + row * glyph->bitmap.width,
                       glyph->bitmap.buffer + row * glyph->bitmap.pitch,
                       glyph->bitmap.width);
            }
        }
        CachedGlyph& entry = s_glyphCache[s_glyphCacheCount++];
        entry.codepoint = codepoint;
        entry.left = glyph->bitmap_left;
        entry.top = glyph->bitmap_top;
        entry.advance = glyph->advance.x >> 6;
        entry.width = glyph->bitmap.width;
        entry.rows = glyph->bitmap.rows;
        entry.pixels = pixels;
    }
    Serial.printf("font: cached %u glyphs\n", (unsigned)s_glyphCacheCount);
    setFontWeight(previousWeight);
}
}

bool chineseTextSetWeight(uint16_t weight) {
    return setFontWeight(weight);
}

bool sdCardMounted() { return s_sdMounted; }

void sdCardSetMounted(bool mounted) { s_sdMounted = mounted; }

const char* sdCardLastLog() { return s_sdLog; }

bool sdCardMount() {
    sdLock();
    sdLogReset();
    s_sdMounted = false;
    sdLogLine("sd: mount start pins sck=%d mosi=%d miso=%d cs=%d",
              (int)board::SD_SCK, (int)board::SD_MOSI, (int)board::SD_MISO, (int)board::SD_CS);

#ifdef ESP_PLATFORM
    struct Attempt {
        uint32_t hz;
        uint8_t mode;
        const char* label;
    };
    const Attempt attempts[] = {
        {SD_SCK_MHZ(10), DEDICATED_SPI, "10MHz-dedicated"},
        {SD_SCK_MHZ(4), DEDICATED_SPI, "4MHz-dedicated"},
        {SD_SCK_MHZ(1), SHARED_SPI, "1MHz-shared"},
        {400000UL, SHARED_SPI, "400kHz-shared"},
    };
    uint8_t lastErrCode = 0;
    uint8_t lastErrData = 0;
    bool cardDetected = false;

    for (const Attempt& attempt : attempts) {
        s_sdfat.end();
        SPI.end();
        pinMode(board::SD_CS, OUTPUT);
        digitalWrite(board::SD_CS, HIGH);
        // SdFat's plain begin() calls SPI.begin() with no pins and lands on the
        // ESP32-S3 defaults (11/12/13), which are the touch bus, not the TF slot.
        // Re-initializing SPI on every retry is required because s_sdfat.end()
        // calls SPI.end(), which otherwise leaves subsequent USER_SPI_BEGIN
        // retries talking to a closed bus.
        SPI.begin(board::SD_SCK, board::SD_MISO, board::SD_MOSI, -1);
        gpio_pullup_en((gpio_num_t)board::SD_MISO);
        gpio_pullup_en((gpio_num_t)board::SD_MOSI);
        delay(20);
        // Send >= 80 idle clocks with CS high before CMD0.
        SPI.beginTransaction(SPISettings(400000, MSBFIRST, SPI_MODE0));
        for (int i = 0; i < 10; i++) SPI.transfer(0xFF);
        SPI.endTransaction();

        const SdSpiConfig config(board::SD_CS, USER_SPI_BEGIN | attempt.mode, attempt.hz, &SPI);
        if (!s_sdfat.cardBegin(config)) {
            lastErrCode = s_sdfat.card() ? s_sdfat.card()->errorCode() : 0xFF;
            lastErrData = s_sdfat.card() ? s_sdfat.card()->errorData() : 0xFF;
            sdLogLine("sd: try %s cardBegin fail code=%02X data=%02X",
                      attempt.label, lastErrCode, lastErrData);
            continue;
        }
        cardDetected = true;
        const uint32_t sectors = s_sdfat.card()->sectorCount();
        const uint32_t mb = (uint32_t)(((uint64_t)sectors * 512ULL) / (1024ULL * 1024ULL));
        const uint8_t cardType = s_sdfat.card()->type();
        if (s_sdfat.volumeBegin()) {
            const uint8_t fatType = s_sdfat.vol()->fatType();
            const char* fsName = fatType == FAT_TYPE_EXFAT ? "exFAT"
                               : fatType == 32             ? "FAT32"
                               : fatType == 16             ? "FAT16"
                                                           : "FAT?";
            s_sdMounted = true;
            sdLogLine("sd: mounted via %s cardType=%u size=%luMB fs=%s",
                      attempt.label, (unsigned)cardType, (unsigned long)mb, fsName);
            break;
        }
        lastErrCode = s_sdfat.card()->errorCode();
        lastErrData = s_sdfat.card()->errorData();
        sdLogLine("sd: card OK via %s (type=%u size=%luMB) but volumeBegin failed (code=%02X data=%02X) — format needed?",
                  attempt.label, (unsigned)cardType, (unsigned long)mb, lastErrCode, lastErrData);
        // No need to retry slower speeds if the card responded cleanly and only the filesystem failed.
        break;
    }

    if (!s_sdMounted) {
        s_sdfat.end();
        sdLogLine("sd: mount failed cardDetected=%d code=%02X data=%02X",
                  cardDetected ? 1 : 0, lastErrCode, lastErrData);
    }
#else
    pinMode(board::SD_CS, OUTPUT);
    digitalWrite(board::SD_CS, HIGH);
    SPI.begin(board::SD_SCK, board::SD_MISO, board::SD_MOSI, -1);
    delay(50);
    const uint32_t speeds[] = {SD_SCK_MHZ(10), SD_SCK_MHZ(4), SD_SCK_MHZ(1)};
    for (uint32_t speed : speeds) {
        const SdSpiConfig config(board::SD_CS, USER_SPI_BEGIN | DEDICATED_SPI, speed, &SPI);
        if (s_sdfat.begin(config)) {
            s_sdMounted = true;
            break;
        }
        s_sdfat.end();
    }
    if (!s_sdMounted) {
        sdLogLine("sd: mount failed code=%02X data=%02X",
                  s_sdfat.card()->errorCode(), s_sdfat.card()->errorData());
    } else {
        sdLogLine("sd: TF card mounted");
    }
#endif
    sdUnlock();
    return s_sdMounted;
}

void chineseTextBegin() {
    if (!sdCardMount()) return;
    FT_Error error = FT_Init_FreeType(&s_library);
    if (error != FT_Err_Ok) {
        Serial.printf("font: FreeType init error %d\n", error);
        return;
    }
    for (const char* path : FONT_PATHS) {
        if (!s_sdfat.exists(path)) continue;
        error = openFont(path);
        if (error == FT_Err_Ok) {
            s_ready = true;
            Serial.printf("font: loaded %s\n", path);
            return;
        }
        Serial.printf("font: cannot load %s (error %d)\n", path, error);
    }
    Serial.println("font: no usable Chinese font on SD card");
}

bool chineseTextReady() { return s_ready; }

int chineseTextWidth(const char* text, uint8_t size) {
    if (!s_ready) return 0;
    ensureGlyphCache();
    if (FT_Set_Pixel_Sizes(s_face, 0, fontPixels(size)) != FT_Err_Ok) return 0;
    int width = 0;
    while (*text) {
        const uint32_t codepoint = nextCodepoint(text);
        const CachedGlyph* cached = cachedGlyph(codepoint, size);
        if (cached) {
            width += cached->advance;
            continue;
        }
        const FT_Int32 loadFlags = s_fontWeight > 400 ? FT_LOAD_RENDER : FT_LOAD_DEFAULT;
        if (FT_Load_Char(s_face, codepoint, loadFlags) != FT_Err_Ok) break;
        if (s_fontWeight > 400) FT_GlyphSlot_Embolden(s_face->glyph);
        width += s_face->glyph->advance.x >> 6;
    }
    return width;
}

namespace {
int renderText(uint16_t* pixels, int bufferWidth, int bufferHeight,
               int16_t x, int16_t y, uint8_t size, uint16_t fg, uint16_t bg,
               const char* text, int* outputHeight) {
    if (!s_ready || !pixels) return 0;
    const int width = chineseTextWidth(text, size);
    if (width <= 0 || x < 0 || y < 0 || x + width > bufferWidth) return 0;
    if (FT_Set_Pixel_Sizes(s_face, 0, fontPixels(size)) != FT_Err_Ok) return 0;
    const int height = size == 2 && s_fontWeight == 400
                           ? s_cacheHeight
                           : (s_face->size->metrics.height >> 6);
    if (height <= 0 || y + height > bufferHeight) return 0;
    for (int row = 0; row < height; row++) {
        for (int col = 0; col < width; col++) {
            pixels[(y + row) * bufferWidth + x + col] = bg;
        }
    }

    const int baseline = size == 2 && s_fontWeight == 400
                             ? s_cacheBaseline
                             : (s_face->size->metrics.ascender >> 6);
    int penX = 0;
    uint16_t written = 0;
    FT_Error error = FT_Err_Ok;
    while (*text) {
        const uint32_t codepoint = nextCodepoint(text);
        const CachedGlyph* cached = cachedGlyph(codepoint, size);
        int bitmapLeft;
        int bitmapTop;
        int advance;
        unsigned int bitmapWidth;
        unsigned int bitmapRows;
        int bitmapPitch;
        const uint8_t* bitmap;
        if (cached) {
            bitmapLeft = cached->left;
            bitmapTop = cached->top;
            advance = cached->advance;
            bitmapWidth = cached->width;
            bitmapRows = cached->rows;
            bitmapPitch = cached->width;
            bitmap = cached->pixels;
        } else {
            error = FT_Load_Char(s_face, codepoint, FT_LOAD_RENDER);
            if (error != FT_Err_Ok) break;
            if (s_fontWeight > 400) FT_GlyphSlot_Embolden(s_face->glyph);
            const FT_GlyphSlot glyph = s_face->glyph;
            bitmapLeft = glyph->bitmap_left;
            bitmapTop = glyph->bitmap_top;
            advance = glyph->advance.x >> 6;
            bitmapWidth = glyph->bitmap.width;
            bitmapRows = glyph->bitmap.rows;
            bitmapPitch = glyph->bitmap.pitch;
            bitmap = glyph->bitmap.buffer;
        }
        for (unsigned int row = 0; row < bitmapRows; row++) {
            const int py = baseline - bitmapTop + row;
            if (py < 0 || py >= height) continue;
            for (unsigned int col = 0; col < bitmapWidth; col++) {
                const uint8_t alpha = bitmap[row * bitmapPitch + col];
                if (alpha == 0) continue;
                const int px = penX + bitmapLeft + col;
                if (px >= 0 && px < width) {
                    pixels[(y + py) * bufferWidth + x + px] = blendColor(fg, bg, alpha);
                }
            }
        }
        penX += advance;
        written++;
    }
    if (error != FT_Err_Ok) {
        Serial.printf("font: glyph render error %d after %u characters\n",
                      error, (unsigned)written);
    }
    if (outputHeight) *outputHeight = height;
    return width;
}
}

void chineseTextDrawBuffer(uint16_t* pixels, int bufferWidth, int bufferHeight,
                           int16_t x, int16_t y, uint8_t size, uint16_t fg, uint16_t bg,
                           const char* text) {
    renderText(pixels, bufferWidth, bufferHeight, x, y, size, fg, bg, text, nullptr);
}

void chineseTextDraw(int16_t x, int16_t y, uint8_t size, uint16_t fg, uint16_t bg,
                     const char* text) {
    uint16_t* pixels = ensureTextPixelBuffer();
    if (!pixels) return;
    int height = 0;
    const int width = renderText(pixels, 480, 64, 0, 0, size, fg, bg, text, &height);
#if LYREBIRD_DEBUG_TOUCH
    if (y >= 384) Serial.printf("font direct: x=%d y=%d w=%d h=%d\n", x, y, width, height);
#endif
    if (width > 0) {
        for (int row = 1; row < height; row++) {
            memmove(pixels + row * width, pixels + row * 480,
                    (size_t)width * sizeof(uint16_t));
        }
        displayGfx().draw16bitRGBBitmap(x, y, pixels, width, height);
    }
}
