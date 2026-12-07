#!/usr/bin/env python3
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]


def species_entries(source):
    return re.findall(r'^\s*\{"([^"]+)",\s*\d+,\s*syl_([A-Za-z0-9_]+),', source, re.M)


def main():
    bird_path = ROOT / "include" / "bird_data.h"
    names_path = ROOT / "include" / "bird_names_zh.h"
    if not names_path.exists():
        print(f"FAIL: missing {names_path.relative_to(ROOT)}", file=sys.stderr)
        return 1

    entries = species_entries(bird_path.read_text(encoding="utf-8"))
    names_source = names_path.read_text(encoding="utf-8")
    chinese_names = re.findall(r'^\s*"([^"]*)",?\s*$', names_source, re.M)
    failures = []
    if len(entries) != 2423:
        failures.append(f"expected 2423 species, found {len(entries)}")
    if len(chinese_names) != len(entries):
        failures.append(f"{len(entries)} species but {len(chinese_names)} Chinese names")
    for index, name in enumerate(chinese_names):
        if not name:
            failures.append(f"empty Chinese name at species index {index}")
        elif not re.search(r"[\u3400-\u9fff]", name):
            failures.append(f"no Chinese characters at species index {index}: {name}")

    expected_overrides = {
        "parus_minor": "遠東山雀",
        "pachycephala_fulvotincta": "鏽胸嘯鶲",
        "chrysococcyx_lucidus": "金鵑",
        "colluricincla_rufogaster": "澳洲棕鵙鶲",
        "cercotrichas_coryphoeus": "卡如藪鴝",
        "pachycephala_fuliginosa": "西方嘯鶲",
        "habia_cristata": "紅冠蟻唐納雀",
        "mirafra_affinis": "傑氏歌百靈",
        "bubulcus_ibis": "牛背鷺",
        "lanius_melanoleucus": "白肩鵲鵙",
        "cercotrichas_signata": "褐藪鴝",
        "cecropis_striolata": "斑腰燕",
    }
    for index, (_, symbol) in enumerate(entries):
        if symbol in expected_overrides and index < len(chinese_names):
            expected = expected_overrides[symbol]
            if chinese_names[index] != expected:
                failures.append(
                    f"{symbol}: expected {expected}, found {chinese_names[index]}"
                )

    if failures:
        for failure in failures[:50]:
            print(f"FAIL: {failure}", file=sys.stderr)
        if len(failures) > 50:
            print(f"FAIL: and {len(failures) - 50} more", file=sys.stderr)
        return 1
    print(f"all {len(chinese_names)} Chinese bird-name checks passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
