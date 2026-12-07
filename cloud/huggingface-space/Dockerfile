FROM python:3.12-slim

ENV PYTHONDONTWRITEBYTECODE=1 \
    PYTHONUNBUFFERED=1 \
    HOME=/home/user \
    XDG_DATA_HOME=/app/birdnet-data \
    BIRDNET_APP_DATA=/app/birdnet-data \
    PERCH_CACHE_DIR=/app/cache \
    PORT=7860

RUN apt-get update && apt-get install -y --no-install-recommends \
        libsndfile1 \
        ca-certificates \
    && rm -rf /var/lib/apt/lists/* \
    && useradd -m -u 1000 user

WORKDIR /app

COPY requirements.txt .
RUN pip install --no-cache-dir -r requirements.txt && \
    mkdir -p /app/birdnet-data /app/cache && \
    chown -R user:user /app

USER user

# Pre-download the BirdNET v2.4 acoustic model as the runtime user so Space
# startups are fast and never re-download 52 MB on cold boot.
RUN python3 -c 'import birdnet; birdnet.load("acoustic", "2.4", "tf", library="litert"); print("BirdNET v2.4 ready")'

COPY --chown=user:user species-map.json app.py ./

EXPOSE 7860

CMD ["sh", "-c", "uvicorn app:app --host 0.0.0.0 --port ${PORT:-7860}"]
