# SPIKE-W2 — WebHID / Gamepad / WebAudio / WebGL1 в Chromium

**Дата:** 2026-12-15. **Статус:** выполнен частично (проверка возможностей API в Chromium 150;
замер реальной задержки WebHID/аудио с физическим пультом не проводился).

## Условия
Встроенный браузер MultiTool (Chromium/Chrome 150, Windows 10 x64, GPU Radeon RX 550 / ANGLE D3D11).
Страница `tools/spike_w2.html`, локальный HTTP (secure context).

## Результаты
```json
{
  "ua": "... Chrome/150.0.0.0 Safari/537.36",
  "secure": true,
  "hid": true,
  "gamepad": true,
  "webgl1": true,
  "webgl2": true,
  "renderer": "ANGLE (AMD, Radeon RX550/550 Series (0x0000699F) Direct3D11 vs_5_0 ps_5_0, D3D11)",
  "glver": "WebGL 1.0 (OpenGL ES 2.0 Chromium)",
  "audio": { "sr": 48000, "base": 0.01, "out": 0, "worklet": true }
}
```
- `navigator.hid.requestDevice` доступен; `navigator.getGamepads` доступен;
- WebGL1 и WebGL2 работают, ANGLE D3D11 на RX 550;
- `AudioContext`: 48 кГц, `baseLatency` 10 мс, `audioWorklet` доступен;
- во встроенной панели MultiTool вкладка `document.hidden === true`, поэтому `requestAnimationFrame`
  не тикает (кадры не измерены). Для замера rAF/задержек нужен видимый таб Chrome/Edge,
  а для WebHID — физический ELRS/Crossfire-пульт с user gesture.

## Ограничения и следующие шаги
- Задержки (C7 ≤4 мс) относятся только к desktop; для web бюджет явно не гарантируется.
- Перед Stage 5: замерить rAF-частоту в видимом окне (ожидаемо 60 Гц), доставку WebHID
  событий и AudioWorklet на целевом ноутбуке; проверить Gamepad API fallback.

## Решение
API-контур для web подтверждён: WebHID → Gamepad → клавиатура; AudioWorklet доступен.
Замеры реальной латентности переносятся в Stage 4–5 и фиксируются в `docs/perf/platform_hid.md`.
