# Perch BirdNET Cloud Server (Zero Indoor PC Mode)

Host BirdNET v2.4 in the cloud for **free** (no Docker paid plan, no credit card) so your **SpotPear ESP32-S3-AI-1.54-MUMA** can identify birds directly over your garden Wi-Fi without keeping any home PC or Raspberry Pi running.

## Option A: Free Hosting on Hugging Face Spaces (Gradio SDK · ZeroGPU Free)

> **Note:** On Hugging Face's free tier, **Gradio** Spaces run on **ZeroGPU (Free)** (Docker and CPU Basic now require PRO). `app.py` automatically handles ZeroGPU's startup check while running BirdNET v2.4 LiteRT on **CPU** — so your ESP32 uses **0 seconds of daily GPU quota** and still gets the full `/health`, `/api/recognize`, and `/api/sticker/...` endpoints on port `7860`!

1. Go to [huggingface.co/new-space](https://huggingface.co/new-space) and sign in with your **GitHub** account.
2. Create a Space:
   - **Space name:** e.g. `perch-birdnet`
   - **Space SDK:** **Gradio** → **Blank** *(do NOT pick Docker!)*
   - **Space hardware:** **ZeroGPU · Free** *(or **CPU basic** if you have PRO — the same `app.py` works on both!)*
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

1. Open the online web installer and flash the latest firmware. It defaults to `https://huggingfaced-chan-perch-zh.hf.space`.
2. Set your 2.4 GHz Wi-Fi SSID and password in **Step 05（Wi-Fi 與雲端識別伺服器設定）** or the board's phone QR-code portal. To use your own server instead, enter its URL in Step 05 of the online installer. The restore button removes the override and returns to the built-in server.
3. Click **測試雲端連接** to verify `CLOUD_TEST_OK code=200`.
4. Unplug USB, take the SpotPear board into your garden, and press **BOOT** or tap the screen to record 3 seconds and identify birds!
