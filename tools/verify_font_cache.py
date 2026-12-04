#!/usr/bin/env python3
import os
import pathlib
import subprocess
import tempfile

from verify_chinese_text import ARDUINO_STUB, BOARD_STUB, DISPLAY_STUB, SPI_STUB
from verify_ui_readouts import HEAP_STUB

ROOT = pathlib.Path(__file__).resolve().parents[1]

SDFAT_STUB = r'''
#pragma once
#include <cstdint>
#include <cstdio>
#define O_READ 0
#define SD_SCK_MHZ(mhz) (mhz)
const int USER_SPI_BEGIN = 2;
const int DEDICATED_SPI = 1;
struct SdSpiConfig {
    SdSpiConfig(int, int, int, void*) {}
};
static uint32_t g_fontIo = 0;
class FsFile {
public:
    FsFile() = default;
    explicit FsFile(const char* path) { fp_ = fopen(path, "rb"); }
    FsFile(FsFile&& other) : fp_(other.fp_) { other.fp_ = nullptr; }
    ~FsFile() { if (fp_) fclose(fp_); }
    explicit operator bool() const { return fp_ != nullptr; }
    bool seek(uint32_t offset) {
        g_fontIo++;
        return fp_ && fseek(fp_, (long)offset, SEEK_SET) == 0;
    }
    int read(void* buffer, size_t count) {
        g_fontIo++;
        return fp_ ? (int)fread(buffer, 1, count, fp_) : 0;
    }
    void close() { if (fp_) fclose(fp_); fp_ = nullptr; }
    uint32_t fileSize() {
        if (!fp_) return 0;
        const long current = ftell(fp_);
        fseek(fp_, 0, SEEK_END);
        const uint32_t size = (uint32_t)ftell(fp_);
        fseek(fp_, current, SEEK_SET);
        return size;
    }
private:
    FILE* fp_ = nullptr;
};
class FakeCard {
public:
    uint8_t errorCode() const { return 0; }
    uint8_t errorData() const { return 0; }
};
class SdFs {
public:
    bool begin(int, int) { return true; }
    template <typename Config>
    bool begin(const Config&) { return true; }
    void end() {}
    FsFile open(const char* path, int) { return FsFile(path); }
    bool exists(const char*) const { return true; }
    FakeCard* card() { return &card_; }
private:
    FakeCard card_;
};
'''

TEST_SOURCE = r'''
#include "src/chinese_text.cpp"
#include <iostream>

static FakeDisplay s_display;
FakeDisplay& displayGfx() { return s_display; }
SdFs s_sdfat;
void sdLock() {}
void sdUnlock() {}

int main() {
    if (FT_Init_FreeType(&s_library)) return 2;
    if (openFont("assets/fonts/NotoSansSC.ttf") != FT_Err_Ok) return 3;
    s_ready = true;

    chineseTextDrawBuffer(s_pixels, 480, 64, 0, 0, 3, 0xFFFF, 0x0000, "远东山雀");
    const int cachedWidth = chineseTextWidth("模式", 2);
    const int mixedWidth = chineseTextWidth("独奏", 2);
    if (mixedWidth != cachedWidth) {
        std::cerr << "FAIL: uncached glyph uses the stale title size: expected "
                  << cachedWidth << ", got " << mixedWidth << "\n";
        return 1;
    }

    g_fontIo = 0;
    chineseTextDraw(20, 394, 2, 0xFFFF, 0x0000, "模式");
    const uint32_t first = g_fontIo;
    chineseTextDraw(20, 394, 2, 0xFFFF, 0x0000, "模式");
    const uint32_t second = g_fontIo - first;
    if (second != 0) {
        std::cerr << "FAIL: repeated text still reads the font " << second << " times\n";
        return 1;
    }
    std::cout << "font cache checks passed\n";
    FT_Done_Face(s_face);
    FT_Done_FreeType(s_library);
    s_face = nullptr;
    s_library = nullptr;
    s_ready = false;
    return 0;
}
'''


def main():
    build_config = (ROOT / "platformio.ini").read_text(encoding="utf-8")
    renderer = (ROOT / "src" / "chinese_text.cpp").read_text(encoding="utf-8")
    if "FT_GlyphSlot_Embolden" not in renderer:
        raise AssertionError("title bold must use the target-supported FT_GlyphSlot_Embolden path")
    if "-DTT_CONFIG_OPTION_GX_VAR_SUPPORT" in build_config:
        raise AssertionError("OpenFontRender removes ttgxvar.c/.h; GX_VAR_SUPPORT cannot be enabled")
    with tempfile.TemporaryDirectory(prefix="lyrebird-font-cache-test-") as tmp:
        tmp_path = pathlib.Path(tmp)
        (tmp_path / "Arduino.h").write_text(ARDUINO_STUB, encoding="utf-8")
        (tmp_path / "SdFat.h").write_text(SDFAT_STUB, encoding="utf-8")
        (tmp_path / "SPI.h").write_text(SPI_STUB, encoding="utf-8")
        (tmp_path / "board_config.h").write_text(BOARD_STUB, encoding="utf-8")
        (tmp_path / "display.h").write_text(DISPLAY_STUB, encoding="utf-8")
        (tmp_path / "esp_heap_caps.h").write_text(HEAP_STUB, encoding="utf-8")
        source = tmp_path / "test.cpp"
        source.write_text(TEST_SOURCE, encoding="utf-8")
        binary = tmp_path / "test"
        flags = subprocess.check_output(["pkg-config", "--cflags", "--libs", "freetype2"], text=True).split()
        subprocess.run([
            "c++", "-std=c++17", "-I", str(tmp_path), "-I", str(ROOT / "include"),
            "-I", str(ROOT), str(source), "-o", str(binary), *flags
        ], check=True)
        env = dict(os.environ)
        env["DYLD_FALLBACK_LIBRARY_PATH"] = "/opt/homebrew/lib"
        subprocess.run([str(binary)], cwd=ROOT, env=env, check=True)


if __name__ == "__main__":
    main()
