#!/usr/bin/env python3
"""Cloud BirdNET v2.4 HTTP API for SpotPear ESP32-S3 PERCH (zero indoor PC mode)."""

from __future__ import annotations

import inspect
import io
import json
import os
from pathlib import Path
import re
import tempfile
import threading
import urllib.request
import wave
import zlib

try:
    import spaces  # Pre-installed on Hugging Face Gradio Spaces (ZeroGPU / CPU)
except ImportError:
    spaces = None

from fastapi import FastAPI, Header, HTTPException, Query, Request
from fastapi.responses import HTMLResponse, JSONResponse, PlainTextResponse, Response
from PIL import Image, ImageOps

APP_DIR = Path(__file__).resolve().parent
os.environ.setdefault("BIRDNET_APP_DATA", "/tmp/birdnet-data")
CACHE_DIR = Path(os.environ.get("PERCH_CACHE_DIR", "/tmp/perch-cache"))
API_TOKEN = os.environ.get("PERCH_API_TOKEN", "").strip()

DATA_SNAPSHOT = "fb4463b12e2d93c7dfc4335a1fc92203fb9173df"
DATA_ROOT = f"https://raw.githubusercontent.com/alchaincyf/huashu-bird-sticker/{DATA_SNAPSHOT}"
STICKERS_URL = f"{DATA_ROOT}/data/stickers.json"
SPECIES_URL = f"{DATA_ROOT}/data/species.json"

PCM_BYTES = 48000 * 3 * 2
RGB565_BYTES = 224 * 224 * 2
MISSING = "暫無資料"

NON_BIRD_LABELS = {
    "human vocal", "human non-vocal", "human humming", "human whistle",
    "engine", "power tools", "siren", "dog", "cat",
    "fireworks", "gun", "noise", "environmental",
}

SPECIES_ALIASES = {
    "parus minor": "Parus cinereus",
    "pachycephala fulvotincta": "Pachycephala calliope",
    "porphyrio poliocephalus": "Porphyrio porphyrio",
    "chrysococcyx lucidus": "Chalcites lucidus",
    "colluricincla rufogaster": "Colluricincla megarhyncha",
    "cercotrichas coryphoeus": "Tychaedon coryphoeus",
    "pachycephala fuliginosa": "Pachycephala pectoralis",
    "habia cristata": "Driophlox cristata",
    "mirafra affinis": "Plocealauda affinis",
    "bubulcus ibis": "Ardea ibis",
    "lanius melanoleucus": "Urolestes melanoleucus",
    "apus nipalensis": "Apus affinis",
    "cercotrichas signata": "Tychaedon signata",
    "corvus cornix": "Corvus corone",
    "porphyrio melanotus": "Porphyrio porphyrio",
    "cecropis striolata": "Cecropis daurica",
    "streptopelia chinensis": "Spilopelia chinensis",
}

REVERSE_ALIASES = {v.lower(): k for k, v in SPECIES_ALIASES.items()}

app = FastAPI(title="Perch BirdNET Cloud")

_model_lock = threading.Lock()
_model = None
_species_map: dict | None = None
_resource_docs: tuple[dict, dict] | None = None


def normalize_scientific(name: str) -> str:
    return " ".join(name.replace("_", " ").lower().split())


def safe_name(scientific: str) -> str:
    return re.sub(r"[^A-Za-z0-9_.-]+", "_", scientific)


def clean_line(value: str) -> str:
    return " ".join(str(value or "").replace("\r", " ").replace("\n", " ").split())


def load_species_map() -> dict:
    global _species_map
    if _species_map is None:
        raw = json.loads((APP_DIR / "species-map.json").read_text(encoding="utf-8"))
        by_name = {
            normalize_scientific(entry["scientificName"]): int(entry["speciesIndex"])
            for entry in raw.get("entries", [])
        }
        _species_map = {
            "mapVersion": raw.get("mapVersion", ""),
            "by_name": by_name,
            "count": len(by_name),
        }
    return _species_map


def lookup_species_index(scientific: str) -> int:
    by_name = load_species_map()["by_name"]
    key = normalize_scientific(scientific)
    if key in by_name:
        return by_name[key]
    for alt in (SPECIES_ALIASES.get(key, ""), REVERSE_ALIASES.get(key, "")):
        if alt:
            alt_key = normalize_scientific(alt)
            if alt_key in by_name:
                return by_name[alt_key]
    return -1


def get_model():
    global _model
    with _model_lock:
        if _model is None:
            import birdnet
            _model = birdnet.load("acoustic", "2.4", "tf", library="litert")
        return _model


def _download_cached(url: str, cache_name: str) -> bytes:
    path = CACHE_DIR / "http" / cache_name
    if path.exists():
        return path.read_bytes()
    req = urllib.request.Request(url, headers={"User-Agent": "esp32-perch-cloud/1.0"})
    with urllib.request.urlopen(req, timeout=20) as resp:
        data = resp.read()
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return data


def _load_resource_docs() -> tuple[dict, dict] | None:
    global _resource_docs
    if _resource_docs is not None:
        return _resource_docs
    try:
        species_doc = json.loads(_download_cached(SPECIES_URL, "species.json").decode("utf-8"))
        sticker_doc = json.loads(_download_cached(STICKERS_URL, "stickers.json").decode("utf-8"))
        _resource_docs = (species_doc, sticker_doc)
        return _resource_docs
    except Exception:
        return None


def resolve_species_info(scientific: str) -> tuple[dict | None, dict | None]:
    docs = _load_resource_docs()
    if not docs:
        return None, None
    species_doc, sticker_doc = docs
    species_by_name = {
        normalize_scientific(row.get("scientificName", "")): row
        for row in species_doc.get("species", [])
    }
    stickers_by_name = {
        normalize_scientific(row.get("scientificName", "")): row
        for row in sticker_doc.get("stickers", [])
    }

    for candidate in (scientific, SPECIES_ALIASES.get(normalize_scientific(scientific), "")):
        if not candidate:
            continue
        key = normalize_scientific(candidate)
        sp = species_by_name.get(key)
        st = stickers_by_name.get(key)
        if sp or st:
            return sp, st
    return None, None


def rgb565_from_image(data: bytes) -> bytes:
    with Image.open(io.BytesIO(data)) as source:
        source = source.convert("RGBA")
        fitted = ImageOps.contain(source, (224, 224), Image.Resampling.LANCZOS)
        canvas = Image.new("RGBA", (224, 224), (0, 0, 0, 255))
        canvas.alpha_composite(
            fitted,
            ((224 - fitted.width) // 2, (224 - fitted.height) // 2),
        )
        rgb = canvas.convert("RGB")
        out = bytearray(RGB565_BYTES)
        idx = 0
        for r, g, b in rgb.getdata():
            value = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
            out[idx] = value & 0xFF
            out[idx + 1] = value >> 8
            idx += 2
        return bytes(out)


def ensure_sticker_rgb565(scientific: str, sticker_row: dict | None) -> tuple[Path | None, str]:
    if not sticker_row or not sticker_row.get("file"):
        return None, ""
    slug = safe_name(scientific)
    out_path = CACHE_DIR / "stickers" / f"{slug}.rgb565"
    if out_path.exists() and out_path.stat().st_size == RGB565_BYTES:
        crc = zlib.crc32(out_path.read_bytes()) & 0xFFFFFFFF
        return out_path, f"{crc:08x}"
    try:
        rel = str(sticker_row["file"]).lstrip("/")
        raw_img = _download_cached(f"{DATA_ROOT}/{rel}", f"raw_{slug}_{Path(rel).name}")
        pixels = rgb565_from_image(raw_img)
        out_path.parent.mkdir(parents=True, exist_ok=True)
        out_path.write_bytes(pixels)
        crc = zlib.crc32(pixels) & 0xFFFFFFFF
        return out_path, f"{crc:08x}"
    except Exception:
        return None, ""


def extract_pcm_48k_mono(body: bytes) -> bytes:
    if len(body) == PCM_BYTES:
        return body
    if len(body) >= 44 and body[:4] == b"RIFF" and body[8:12] == b"WAVE":
        with wave.open(io.BytesIO(body), "rb") as wav:
            if wav.getframerate() != 48000 or wav.getsampwidth() != 2:
                raise HTTPException(
                    status_code=400,
                    detail="WAV must be 48000 Hz 16-bit PCM",
                )
            channels = wav.getnchannels()
            frames = wav.readframes(wav.getnframes())
            if channels == 2:
                mono = bytearray()
                for i in range(0, len(frames), 4):
                    mono.extend(frames[i : i + 2])
                frames = bytes(mono)
            if len(frames) < PCM_BYTES:
                frames = frames + bytes(PCM_BYTES - len(frames))
            return frames[:PCM_BYTES]
    raise HTTPException(
        status_code=400,
        detail=f"Expected {PCM_BYTES} bytes raw 48kHz 16-bit mono PCM or 48kHz WAV, got {len(body)}",
    )


def recognize_pcm(pcm: bytes) -> dict:
    model = get_model()
    with tempfile.NamedTemporaryFile(suffix=".wav", delete=False) as handle:
        wav_path = Path(handle.name)
    try:
        with wave.open(str(wav_path), "wb") as wav:
            wav.setnchannels(1)
            wav.setsampwidth(2)
            wav.setframerate(48000)
            wav.writeframes(pcm)
        with _model_lock:
            predictions = model.predict(
                str(wav_path),
                top_k=10,
                n_workers=1,
                default_confidence_threshold=0.0,
            )
    finally:
        wav_path.unlink(missing_ok=True)

    rows = predictions.to_structured_array()
    if not len(rows):
        raise HTTPException(status_code=500, detail="BirdNET returned no predictions")

    candidates = []
    for row in rows:
        species_name = str(row["species_name"])
        scientific, sep, english = species_name.partition("_")
        if not sep:
            english = scientific
        candidates.append({
            "scientific": scientific,
            "english": english,
            "confidence": float(row["confidence"]),
            "speciesIndex": lookup_species_index(scientific),
        })

    birds = [
        c for c in candidates
        if " " in normalize_scientific(c["scientific"])
        and normalize_scientific(c["scientific"]) not in NON_BIRD_LABELS
    ]
    selected = max(birds or candidates, key=lambda c: c["confidence"])

    species_row, sticker_row = resolve_species_info(selected["scientific"])
    names = (species_row or {}).get("names", {})
    raw_zh = names.get("zh-Hant") or names.get("zh-Hans") or selected["english"]
    raw_zh = re.sub(r"〔[^〕]*〕", "", str(raw_zh).replace("(共鳥)", "䳍"))
    zh = clean_line(raw_zh)
    en = clean_line(names.get("en") or selected["english"])
    authority = clean_line((species_row or {}).get("authority") or "unknown")
    sticker_path, sticker_crc = ensure_sticker_rgb565(selected["scientific"], sticker_row)
    slug = safe_name(selected["scientific"])

    return {
        "ok": 1,
        "scientific": clean_line(selected["scientific"]),
        "en": en,
        "zh": zh,
        "authority": authority,
        "confidence": round(selected["confidence"], 4),
        "speciesIndex": int(selected["speciesIndex"]),
        "mapVersion": load_species_map()["mapVersion"],
        "hasSticker": 1 if sticker_path else 0,
        "stickerPath": f"/api/sticker/{slug}.rgb565" if sticker_path else "",
        "stickerCrc": sticker_crc,
        "candidates": candidates,
    }


def _check_token(token: str | None) -> None:
    if API_TOKEN and (token or "").strip() != API_TOKEN:
        raise HTTPException(status_code=401, detail="Invalid X-Perch-Token")


@app.get("/", response_class=HTMLResponse)
def index():
    return """<!doctype html>
<html lang="zh-Hant-HK">
<head><meta charset="utf-8"><title>Perch BirdNET 雲端識別服務</title>
<style>body{font-family:system-ui,sans-serif;max-width:560px;margin:40px auto;padding:0 16px;color:#111}
code{background:#f2f4f7;padding:2px 6px;border-radius:4px}pre{background:#f7f8fa;padding:12px;overflow:auto}</style>
</head>
<body>
<h1>Perch BirdNET 雲端識別服務</h1>
<p>供 SpotPear ESP32-S3-AI-1.54-MUMA 使用的 BirdNET v2.4 HTTPS 鳥聲識別端點（預設回傳繁體中文鳥名）。</p>
<p>狀態檢查：<a href="/health"><code>GET /health</code></a> · 鳥聲識別：<code>POST /api/recognize</code></p>
<h3>瀏覽器快速測試（48 kHz WAV）</h3>
<input id="f" type="file" accept=".wav,audio/wav"><button onclick="run()">開始識別</button>
<pre id="out">請選擇一個 48 kHz WAV 音訊檔作測試…</pre>
<script>
async function run(){
  const file=document.getElementById('f').files[0];
  if(!file) return;
  const out=document.getElementById('out');
  out.textContent='正在執行 BirdNET v2.4 識別…';
  const r=await fetch('/api/recognize?format=json',{method:'POST',body:await file.arrayBuffer()});
  out.textContent=await r.text();
}
</script>
</body></html>"""


@app.get("/health")
def health():
    smap = load_species_map()
    return {
        "status": "ok",
        "service": "perch-birdnet-cloud",
        "model": "birdnet-v2.4",
        "speciesMapCount": smap["count"],
    }


@app.post("/api/recognize")
async def api_recognize(
    request: Request,
    format: str = Query(default="kv"),
    x_perch_token: str | None = Header(default=None),
):
    _check_token(x_perch_token)
    body = await request.body()
    pcm = extract_pcm_48k_mono(body)
    result = recognize_pcm(pcm)
    if format.lower() == "json":
        return JSONResponse(result)
    lines = [
        f"ok={result['ok']}",
        f"scientific={result['scientific']}",
        f"en={result['en']}",
        f"zh={result['zh']}",
        f"authority={result['authority']}",
        f"confidence={result['confidence']:.4f}",
        f"speciesIndex={result['speciesIndex']}",
        f"mapVersion={result['mapVersion']}",
        f"hasSticker={result['hasSticker']}",
        f"stickerPath={result['stickerPath']}",
        f"stickerCrc={result['stickerCrc']}",
    ]
    return PlainTextResponse("\n".join(lines) + "\n")


@app.get("/api/sticker/{filename}")
def api_sticker(filename: str, x_perch_token: str | None = Header(default=None)):
    _check_token(x_perch_token)
    if not re.fullmatch(r"[A-Za-z0-9_.-]+\.rgb565", filename):
        raise HTTPException(status_code=400, detail="Invalid sticker filename")
    path = CACHE_DIR / "stickers" / filename
    if not path.exists():
        raise HTTPException(status_code=404, detail="Sticker not cached")
    return Response(content=path.read_bytes(), media_type="application/octet-stream")


def _warmup_model() -> None:
    try:
        get_model()
        print("Perch BirdNET v2.4 model ready", flush=True)
    except Exception as exc:
        print(f"Perch BirdNET warmup error: {exc}", flush=True)


def _register_zerogpu_if_needed() -> None:
    if os.environ.get("SPACES_ZERO_GPU", "").lower() not in ("1", "true"):
        return
    if spaces is None:
        return
    import gradio as gr

    @spaces.GPU(duration=5)
    def _zerogpu_ping() -> str:
        return "ok"

    with gr.Blocks(title="Perch BirdNET Cloud") as demo:
        btn = gr.Button("Ping")
        out = gr.Textbox()
        btn.click(_zerogpu_ping, outputs=out)

    # ZeroGPU's startup check hooks Blocks.launch() to verify at least one
    # @spaces.GPU handler is wired to Gradio; otherwise startup fails with
    # "No @spaces.GPU function detected during startup". Launch once on
    # loopback :7861 purely for registration, while uvicorn serves the real
    # FastAPI endpoints on 0.0.0.0:7860 using BirdNET LiteRT on CPU (0 GPU quota).
    launch_kwargs = dict(
        prevent_thread_lock=True,
        server_name="127.0.0.1",
        server_port=7861,
        quiet=True,
        show_error=False,
    )
    if "ssr_mode" in inspect.signature(demo.launch).parameters:
        launch_kwargs["ssr_mode"] = False
    demo.launch(**launch_kwargs)
    print("Perch BirdNET ZeroGPU startup registration complete", flush=True)


if __name__ == "__main__":
    import uvicorn

    _register_zerogpu_if_needed()
    # Pre-warm the 51.7 MB BirdNET model in the background so port 7860 starts
    # answering Hugging Face Spaces health checks immediately.
    threading.Thread(target=_warmup_model, daemon=True).start()
    uvicorn.run(app, host="0.0.0.0", port=int(os.environ.get("PORT", "7860")))
