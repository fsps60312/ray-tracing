# `render/current-videos/`

Web-optimized H.264 MP4 demo videos and poster JPEG thumbnails served by [`../../web/videos.html`](../../web/videos.html) on GitHub Pages (`https://fsps60312.github.io/ray-tracing/web/videos.html`).

## Files
- `taipei_fpv_tour.mp4` + `.jpg` — Taipei downtown street-level First-Person View (FPV) tour (Ren'ai Rd Sec. 4 → Shifu Rd → Xinyi Rd Sec. 5 → Songzhi Rd).
- `taipei_wenhu_line.mp4` + `.jpg` — Taipei MRT Wenhu Line front-cab end-to-end ride (`BR01`–`BR24`).
- `taipei_elevated_route.mp4` + `.jpg` — 4-act elevated MRT viaduct & expressway flythrough.
- `taipei_tour.mp4` + `.jpg` — Multi-lighting Taipei City overview, Taipei 101 & Dazhi Bridge tour.
- `showcase_tour.mp4` + `.jpg` — Studio Spheres Catmull-Rom material showcase.

## Transcoding Profile
All MP4s are re-encoded from `build/videos/*.mp4` with fast-start progressive streaming:
```bash
ffmpeg -y -i build/videos/<name>.mp4 \
  -c:v libx264 -profile:v main -level 3.1 -pix_fmt yuv420p \
  -crf 24 -maxrate 2200k -bufsize 4400k -preset slow -movflags +faststart -an \
  render/current-videos/<name>.mp4
```
