# Perch BirdNET Cloud Server (Zero Indoor PC Mode)

Host BirdNET v2.4 in the cloud for **free** (no Docker paid plan, no credit card) so your **SpotPear ESP32-S3-AI-1.54-MUMA** can identify birds directly over your garden Wi-Fi without keeping any home PC or Raspberry Pi running.

## Option A: Free Hosting on Hugging Face Spaces (Gradio SDK — Free, GitHub Login)

> **Note:** On Hugging Face Spaces, **Docker** requires a paid plan, whereas **Gradio** is **100% free** (2 vCPU, 16 GB RAM). `app.py` runs directly inside a free Gradio Space on port `7860` and exposes `/health`, `/api/recognize`, and `/api/sticker/...` for the ESP32!

1. Go to [huggingface.co/new-space](https://huggingface.co/new-space) and sign in with your **GitHub** account.
2. Create a Space:
   - **Space name:** e.g. `perch-birdnet`
   - **Space SDK:** **Gradio** → **Blank** *(the free option — do NOT pick Docker!)*
   - **Hardware:** **CPU basic · 2 vCPU · 16 GB RAM · Free**
   - **Visibility:** **Public** (required so the ESP32 can reach the Space directly over HTTPS without Hugging Face login cookies).
3. Open your new Space's **Files** tab → **Contribute** → **Upload files**, and upload these **4 files** from `cloud/huggingface-space/` into the Space root *(keep Hugging Face's auto-generated `README.md` so its `sdk: gradio` header stays intact!)*:
   - `app.py`
   - `requirements.txt`
   - `packages.txt`
   - `species-map.json`
4. Click **Commit changes to main** and wait ~2–3 minutes for the Space to finish building (`Running`).
5. Your permanent HTTPS URL is:
   ```text
   https://<your-hf-username>-perch-birdnet.hf.space
   ```
   Open `https://<your-hf-username>-perch-birdnet.hf.space/health` in your browser — you should see `{"status":"ok", ...}`.

## Option B: Google Cloud Run (GCP Always-Free Tier, Docker)

```bash
cd cloud/huggingface-space
gcloud run deploy perch-birdnet \
  --source . \
  --region asia-east2 \
  --memory 2Gi \
  --cpu 2 \
  --allow-unauthenticated
```

## Connect Your SpotPear Board

1. Open the online web installer and flash the latest firmware.
2. In **Step 05 (Wi-Fi 与云端识别服务器配置)** — or via the phone **QR Code** portal on the board — enter:
   - Your 2.4 GHz garden Wi-Fi SSID & password
   - **云端 BirdNET 服务器 URL:** `https://<your-hf-username>-perch-birdnet.hf.space`
3. Click **测试云端连接** to verify `CLOUD_TEST_OK code=200`.
4. Unplug USB, take the SpotPear board into your garden, and press **BOOT** or tap the screen to record 3 seconds and identify birds!
