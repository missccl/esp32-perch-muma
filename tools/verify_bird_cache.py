#!/usr/bin/env python3
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
failures = []


def require(condition, message):
    if not condition:
        failures.append(message)


def read(path):
    file = ROOT / path
    if not file.exists():
        failures.append(f"missing {path}")
        return ""
    return file.read_text(encoding="utf-8")


def body(source, signature):
    start = source.find(signature)
    if start < 0:
        return ""
    opening = source.find("{", start + len(signature))
    if opening < 0:
        return ""
    depth = 0
    for index in range(opening, len(source)):
        if source[index] == "{":
            depth += 1
        elif source[index] == "}":
            depth -= 1
            if depth == 0:
                return source[opening + 1:index]
    return ""


header = read("include/bird_cache.h")
source = read("src/bird_cache.cpp")
for field in ("zh", "en", "scientific", "matchScientific", "authority", "length", "mass", "months", "places",
              "speciesIndex", "stickerCrc", "mapVersion"):
    require(field in header, f"CacheEntry lacks {field}")
for status in ("CACHE_HIT", "CACHE_MISS", "CACHE_STALE", "CACHE_CORRUPT", "CACHE_SD_ERROR"):
    require(status in header, f"missing cache status {status}")
for function in ("cacheLookup", "cacheWriterBegin", "cacheWriterWrite", "cacheWriterFinish",
                 "cacheWriterAbort", "crc32File", "validScientific", "sdLock", "sdUnlock"):
    require(function in source, f"cache lacks {function}")
require("malloc" not in source and "new " not in source,
        "cache parser must use bounded storage, not dynamic allocation")
require("100352" in header or "100352" in source, "sticker size must be exactly 100352 bytes")
require("formatVersion" in source and "mapVersion" in source and "stickerCrc" in source,
        "cache pairing requires format/map/sticker CRC")
require("s_writer.sync" in source, "cache write must sync before close")
require("crc32File" in body(source, "bool cacheWriterFinish"),
        "finish must re-read and verify CRC")
require("validatePair" in body(source, "CacheStatus cacheLookup"),
        "lookup must validate the sticker/meta pair")
require("CACHE_STALE" in body(source, "CacheStatus cacheLookup"),
        "lookup must reject stale mapVersion")
require("scientificMatches(entry.scientific, scientificName)" in body(source, "CacheStatus cacheLookup"),
        "cache lookup must treat safe underscores and display spaces as the same scientific name")
lookup = body(source, "CacheStatus cacheLookup")
require("scientificPathName(scientificName, safeName, sizeof(safeName))" in lookup,
        "display scientific names must be converted to safe TF path names before validation")
require("makePath(metaPath, sizeof(metaPath), safeName" in lookup
        and "makePath(stickerPath, sizeof(stickerPath), safeName" in lookup,
        "cache files must be looked up by their normalized TF paths")
require("validatePair(safeName, entry)" in lookup,
        "pair validation must use the normalized TF path")
require("matchScientific" in lookup,
        "cache lookup must validate the original BirdNET cache key separately from the display name")
for field in ("entry.zh", "entry.scientific", "entry.authority"):
    require(field in lookup, f"cache lookup must reject incomplete display data: {field}")
require("entry.speciesIndex < -1" in lookup,
        "cache lookup must allow complete no-synthesis entries at -1 and reject invalid lower indices")
require("暫無資料" in lookup and "暂无资料" in lookup,
        "cache lookup must reject placeholder text instead of displaying it")
require("rename" in body(source, "bool cacheWriterFinish"),
        "finish must commit with rename")
require("meta.part" in source and "sticker.part" in source,
        "cache must use temporary files and commit meta last")

font = read("src/chinese_text.cpp")
require("sdLock" in font and "sdUnlock" in font,
        "font stream must share the SdFs mutex")
font_read = body(font, "unsigned long fontStreamRead")
require("sdLock" in font_read and "sdUnlock" in font_read,
        "font seek/read must be serialized with cache writes")

if failures:
    for failure in failures:
        print(f"FAIL: {failure}")
    sys.exit(1)
print("TF cache checks passed: safe paths, paired CRC, meta-last commit, stale/error states and SdFs locking")
