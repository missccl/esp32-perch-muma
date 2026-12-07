---
title: Perch BirdNET Cloud
emoji: 🐦
colorFrom: blue
colorTo: green
sdk: docker
app_port: 7860
---

# Perch BirdNET Cloud Server (Zero Indoor PC Mode)

Host BirdNET v2.4 in the cloud for free so your **SpotPear ESP32-S3-AI-1.54-MUMA** can identify birds directly over your garden Wi-Fi without keeping any home PC or Raspberry Pi running.

## Option A: Free Hosting on Hugging Face Spaces (GitHub Login, No Credit Card)

1. Go to [huggingface.co/new-space](https://huggingface.co/new-space) and sign in with your **GitHub** account.
2. Create a Space:
   - **Space name:** e.g. `perch-birdnet`
   - **SDK:** **Docker** → **Blank**
   - **Hardware:** **CPU basic · 2 vCPU · 16 GB RAM · Free**
   - **Visibility:** Public (required so the ESP32 can reach the Space directly over HTTPS without Hugging Face login cookies).
3. Upload all 5 files from this folder (`cloud/huggingface-space/`) into the Space root:
   - `README.md`
   - `Dockerfile`
   - `requirements.txt`
   - `app.py`
   - `species-map.json`
4. Wait ~2–3 minutes for Docker to build (it pre-downloads the 51.7 MB BirdNET v2.4 model).
5. Your permanent HTTPS URL is:
   ```text
   https://<your-hf-username>-perch-birdnet.hf.space
   ```
   Open `https://<your-hf-username>-perch-birdnet.hf.space/health` in your browser — you should see `{"status":"ok", ...}`.

## Option B: Google Cloud Run (GCP Always-Free Tier)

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
