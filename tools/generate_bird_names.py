#!/usr/bin/env python3
"""Generate include/bird_names_zh.h from the IOC multilingual bird lists.

The 12 overrides cover older scientific names used by the Lyrebird corpus.
All other rows are matched by scientific name, then by a unique English name.
"""
import csv
import io
import json
import pathlib
import re
import urllib.request

ROOT = pathlib.Path(__file__).resolve().parents[1]
IOC15_URL = (
    "https://raw.githubusercontent.com/ljk5403/eBirdExtraNames/"
    "c0b291139b2862a4d0093e93535189e470343927/js_nameMap.txt"
)
AVILIST_URL = (
    "https://raw.githubusercontent.com/alchaincyf/huashu-bird-sticker/"
    "fb4463b12e2d93c7dfc4335a1fc92203fb9173df/data/names.csv"
)

OVERRIDES = {
    "parus minor": "遠東山雀",
    "pachycephala fulvotincta": "鏽胸嘯鶲",
    "chrysococcyx lucidus": "金鵑",
    "colluricincla rufogaster": "澳洲棕鵙鶲",
    "cercotrichas coryphoeus": "卡如藪鴝",
    "pachycephala fuliginosa": "西方嘯鶲",
    "habia cristata": "紅冠蟻唐納雀",
    "mirafra affinis": "傑氏歌百靈",
    "bubulcus ibis": "牛背鷺",
    "lanius melanoleucus": "白肩鵲鵙",
    "cercotrichas signata": "褐藪鴝",
    "cecropis striolata": "斑腰燕",
}

SIMPLIFIED_TO_TRADITIONAL = {
    "远": "遠", "东": "東", "鸮": "鴞", "绣": "繡", "鸟": "鳥", "绿": "綠",
    "锈": "鏽", "啸": "嘯", "鹟": "鶲", "鸡": "雞", "头": "頭", "蚁": "蟻",
    "鸫": "鶇", "欧": "歐", "亚": "亞", "鸲": "鴝", "奥": "奧", "鹀": "鵐",
    "热": "熱", "带": "帶", "胁": "脇", "鹩": "鷯", "树": "樹", "莺": "鶯",
    "罗": "羅", "鹃": "鵑", "鸭": "鴨", "岛": "島", "薮": "藪", "红": "紅",
    "马": "馬", "来": "來", "鹛": "鶥", "纳": "納", "台": "臺", "湾": "灣",
    "乌": "烏", "鸦": "鴉", "颈": "頸", "长": "長", "脚": "腳", "鹬": "鷸",
    "弯": "彎", "窜": "竄", "鸺": "鵂", "鹠": "鶹", "纹": "紋", "鹰": "鷹",
    "顶": "頂", "杰": "傑", "灵": "靈", "黄": "黃", "鹭": "鷺", "尔": "爾",
    "苍": "蒼", "鹊": "鵲", "细": "細", "娇": "嬌", "鹪": "鷦", "鹨": "鷚",
    "泽": "澤", "拟": "擬", "鸠": "鳩", "榄": "欖", "鹎": "鵯", "鸥": "鷗",
    "鹱": "鸌", "额": "額", "鹦": "鸚", "鹉": "鵡", "凤": "鳳", "麦": "麥",
    "蓝": "藍", "锥": "錐", "鹌": "鵪", "鹑": "鶉", "云": "雲", "丽": "麗",
    "华": "華", "双": "雙", "圣": "聖", "宽": "寬", "岭": "嶺", "峡": "峽",
    "广": "廣", "张": "張", "杂": "雜", "条": "條", "极": "極", "枫": "楓",
    "标": "標", "樱": "櫻", "沟": "溝", "浅": "淺", "滨": "濱", "点": "點",
    "烟": "煙", "独": "獨", "狭": "狹", "狮": "獅", "环": "環", "画": "畫",
    "异": "異", "盘": "盤", "睑": "瞼", "矶": "磯", "秃": "禿", "笔": "筆",
    "苇": "葦", "苏": "蘇", "莲": "蓮", "萨": "薩", "蜡": "蠟", "蝉": "蟬",
    "衔": "銜", "见": "見", "观": "觀", "贝": "貝", "辉": "輝", "达": "達",
    "连": "連", "逊": "遜", "针": "針", "钩": "鉤", "铁": "鐵", "银": "銀",
    "锦": "錦", "锡": "錫", "镜": "鏡", "门": "門", "闪": "閃", "阔": "闊",
    "阳": "陽", "阴": "陰", "陆": "陸", "隐": "隱", "雾": "霧", "须": "鬚",
    "领": "領", "颊": "頰", "颌": "頜", "风": "風", "飞": "飛", "饰": "飾",
    "鲜": "鮮", "鸢": "鳶", "鸣": "鳴", "鸨": "鴇", "鸱": "鴟", "鸪": "鴣",
    "鸬": "鸕", "鹚": "鶿", "鸯": "鴦", "鸵": "鴕", "鸳": "鴛", "鸷": "鷙",
    "鸸": "鴯", "鸹": "鴰", "鸻": "鴴", "鸽": "鴿", "鸾": "鸞", "鸿": "鴻",
    "鹁": "鵓", "鹂": "鸝", "鹄": "鵠", "鹅": "鵝", "鹆": "鵒", "鹇": "鷳",
    "鹈": "鵜", "鹋": "鴯", "鹏": "鵬", "鹕": "鶘", "鹖": "鶡", "鹗": "鶚",
    "鹘": "鶻", "鹙": "鶖", "鹜": "鶩", "鹞": "鷂", "鹡": "鶺", "鹤": "鶴",
    "鹧": "鷓", "鹫": "鷲", "鹮": "䴉", "鹳": "鸛", "齐": "齊", "齿": "齒",
    "龙": "龍", "龟": "龜",
}


def clean_hant(text):
    text = text.replace("(共鳥)", "䳍")
    text = re.sub(r"〔[^〕]*〕", "", text)
    return text.strip()


def to_traditional(text):
    return clean_hant("".join(SIMPLIFIED_TO_TRADITIONAL.get(ch, ch) for ch in text))


def download(url):
    request = urllib.request.Request(url, headers={"User-Agent": "Lyrebird-name-generator"})
    with urllib.request.urlopen(request, timeout=90) as response:
        return response.read().decode("utf-8-sig")


def main():
    bird_source = (ROOT / "include" / "bird_data.h").read_text(encoding="utf-8")
    entries = re.findall(
        r'^\s*\{"([^"]+)",\s*\d+,\s*syl_([A-Za-z0-9_]+),', bird_source, re.M
    )
    if len(entries) != 2423:
        raise RuntimeError(f"expected 2423 species, found {len(entries)}")

    ioc_text = download(IOC15_URL)
    ioc_names = {
        scientific.lower(): chinese
        for scientific, chinese in re.findall(
            r'^"([^"]+)":\s*"([^"]*)",?\s*$', ioc_text, re.M
        )
        if chinese
    }
    avilist_rows = list(csv.DictReader(io.StringIO(download(AVILIST_URL))))
    avilist_scientific_hant = {
        row["scientific_name"].lower(): row["zh-Hant"].strip()
        for row in avilist_rows
        if row.get("zh-Hant", "").strip()
    }
    avilist_english_hant = {}
    avilist_scientific_hans = {
        row["scientific_name"].lower(): row["zh-Hans"].strip()
        for row in avilist_rows
        if row.get("zh-Hans", "").strip()
    }
    avilist_english_hans = {}
    for row in avilist_rows:
        if row.get("zh-Hant", "").strip():
            avilist_english_hant.setdefault(row["en"].strip().lower(), []).append(row)
        if row.get("zh-Hans", "").strip():
            avilist_english_hans.setdefault(row["en"].strip().lower(), []).append(row)

    names = []
    sources = {
        "override": 0,
        "AviList zh-Hant scientific": 0,
        "AviList zh-Hant English": 0,
        "IOC 15.1 -> zh-Hant": 0,
        "AviList zh-Hans -> zh-Hant": 0,
        "AviList English zh-Hans -> zh-Hant": 0,
    }
    missing = []
    for common, symbol in entries:
        scientific = symbol.replace("_", " ")
        key = scientific.lower()
        if key in OVERRIDES:
            chinese = OVERRIDES[key]
            source = "override"
        elif key in avilist_scientific_hant:
            chinese = clean_hant(avilist_scientific_hant[key])
            source = "AviList zh-Hant scientific"
        elif len(avilist_english_hant.get(common.lower(), [])) == 1:
            chinese = clean_hant(avilist_english_hant[common.lower()][0]["zh-Hant"].strip())
            source = "AviList zh-Hant English"
        elif key in ioc_names:
            chinese = to_traditional(ioc_names[key])
            source = "IOC 15.1 -> zh-Hant"
        elif key in avilist_scientific_hans:
            chinese = to_traditional(avilist_scientific_hans[key])
            source = "AviList zh-Hans -> zh-Hant"
        else:
            matches = avilist_english_hans.get(common.lower(), [])
            if len(matches) != 1:
                missing.append((common, scientific, len(matches)))
                continue
            chinese = to_traditional(matches[0]["zh-Hans"].strip())
            source = "AviList English zh-Hans -> zh-Hant"
        names.append(chinese)
        sources[source] += 1

    if missing:
        details = "\n".join(f"{common} ({scientific}): {count} English matches"
                            for common, scientific, count in missing)
        raise RuntimeError(f"unresolved Chinese names:\n{details}")

    output = [
        "// Generated by tools/generate_bird_names.py — do not edit.",
        "// Indexed exactly like SPECIES in include/bird_data.h.",
        "// Traditional Chinese (zh-Hant) names from AviList / IOC World Bird List:",
        "// https://www.worldbirdnames.org/",
        "// IOC 15.2 / AviList multilingual name compilation, CC BY 3.0 / CC BY 4.0:",
        "// https://github.com/alchaincyf/huashu-bird-sticker",
        "// Twelve Lyrebird legacy-name overrides are documented in the generator.",
        "#pragma once",
        "",
        f"#define SPECIES_ZH_COUNT {len(names)}",
        "static const char* const SPECIES_ZH[SPECIES_ZH_COUNT] = {",
    ]
    output.extend(f"    {json.dumps(name, ensure_ascii=False)}," for name in names)
    output.extend(["};", ""])
    destination = ROOT / "include" / "bird_names_zh.h"
    destination.write_text("\n".join(output), encoding="utf-8")
    print(f"wrote {destination.relative_to(ROOT)}: {len(names)} names")
    for source, count in sources.items():
        print(f"  {source}: {count}")


if __name__ == "__main__":
    main()
