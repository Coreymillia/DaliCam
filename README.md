# DaliCam

DaliCam is a CardputerZero image, video, and chat workflow app for capturing photos, uploading test images, browsing galleries, generating new images with Gemini, OpenAI, and Meta models, and using a **Chatbot** on the device or in the WebUI. Text chat works with Gemini, OpenAI, Meta, or DeepSeek chat models; the device also supports optional voice input and spoken replies using Gemini transcription and Gemini TTS. **Voice mode requires a Gemini API key**, even when the text Chat provider uses OpenAI, Meta, or DeepSeek. DaliCam also includes a browser-based **Online Listings** workspace that turns an item photo into a copy-ready store listing, a **Video Editor / Video Gallery** powered by Meta Muse Video 2 or Gemini Omni 1.2 Flash using the provider selected in DaliCam settings, detached **Word Games & Stories** presets (Game Bot on the device and WebUI Games page), a playable **Tetris vs CPU** game on the device, an optional **Falcon offline chat** that downloads the 56 MB Falcon-H1-Tiny-90M model on demand and runs a bundled llama.cpp server locally with no API key, and **AutoBot**, a Mote presence mode with Calm, Window Scene, Trivia, NWS/wiki/jokes/quotes content polling, and its own optional Groq key plus detached chat.

It is designed to run **stand-alone on the device first**, with a WebUI companion on port `8080` for settings, gallery browsing, uploads, remote capture, and Online Listings.

## What DaliCam does

DaliCam currently provides:

- camera capture on the device, saved to the stock Camera gallery path
- on-device image preview using a canvas/raw-buffer render path
- prompt-driven image generation and editing
- **Image Style** preset selection (artist, cultural-style, and Reality Lab looks), including a custom style workflow
- model selection for Gemini, OpenAI, and Meta image models
- galleries for camera photos, generated images, and uploads, plus a WebUI **Adventure Gallery** for Game Bot illustrations
- a WebUI for settings and image management
- image upload from the browser for testing and comparison
- remote capture from the WebUI
- per-image gallery actions in the WebUI
- day-grouped galleries in the WebUI
- compact camera-first device layout with a letterboxed preview and clean preview cancellation
- auto-hiding gallery overlays that stay out of the way while browsing
- compact scrollable settings with provider-aware API key and model controls
- **Chatbot** for text chat on the device and in the WebUI with separate chat-provider selection (Gemini, OpenAI, Meta, or DeepSeek), curated **Chat Personas**, custom persona editing, saved conversations, and DeepSeek thinking-mode control
- optional on-device **voice chatbot** using Gemini transcription and Gemini TTS with 30 voices, chat-persona-linked voice defaults, a single Voice on/off toggle, Fn+P push-to-talk, and physical volume-key support — **voice mode requires a Gemini API key**
- **READ mode** toggle (**Fn+2** or the Chat toolbar **READ** icon) that disables the screensaver and spoken replies while keeping voice input available, and pins the conversation view at the beginning of the newest assistant reply instead of auto-scrolling to the bottom
- regular Chatbot **Reading view** (**FOCUS** toolbar button) that shows only the latest assistant reply in a large top bubble with smooth auto-scroll, selectable speed, and optional restart-from-beginning after a brief pause (regular Chatbot only, not Game Bot)
- universal **Chat font** size setting (Small / Medium / Large) for all Chatbot and Game Bot text output, adjustable with **Fn+3** (smaller) and **Fn+4** (larger) without changing the message input size
- **Word Games & Stories** presets in a detached **Game Bot** mode on the device and WebUI Games page, including **Illustrated Adventure**, **Photo Adventure**, and **Portrait Story** (one AI-generated illustration per gameplay turn; Photo Adventure anchors the adventure to a starting scene photo, and Portrait Story casts a person from a starting portrait as the main character), with a collapsed **Word Games** settings group and **Fn+I** shortcut for the last selected game
- device toolbar (**Galleries**, **Settings**, **Capture**, **Chat**, **AutoBot**, plus a **Falcon** button when the offline model is installed) for switching between image, chat, and AutoBot workflows; **Galleries** opens a small AI Gallery / Photo Gallery chooser
- **AutoBot** presence mode with **Calm** (M1), **Window Scene** (M6), and **Trivia** modes, Mote character, WIKI/JOKES/QUOTES/NWS/CHATBOT/MIX content sources, **three-model Groq failover** (GPT-OSS 20B / GPT-OSS 120B / QWEN3.8 27B) with per-model quota tracking/counter, a detached AutoBot chat using either the Groq key or DaliCam's existing selectable chat provider/model, and optional **PixelJoy BLE LED panel live text streaming**
- browser **AutoBot** page (`/autobot`) for Mote chat, mode selection, current status, latest thought, trivia score, per-model Groq quota counters (from server headers), switch-at controls, and PixelJoy scan/test/status
- QR code overlay in device settings for WebUI access, the eBay store, YouTube channel, and GitHub repository
- idle screensaver with selectable timeout (10 seconds through 3 minutes), AI Gallery slideshow, live Camera preview, Mixed (Camera + AI) mode, and procedural Scope, Rain, Matrix Green, Matrix Amber, Jitter Bot, Story Bot, Orbit, Pulse, CRT, Tetriminos, Plasma, and Fractal animations; **Scope**, **Matrix Green**, **Jitter Bot**, and **Story Bot** are audio-reactive using the device output monitor
- playable **Tetris vs CPU** device game with an AI opponent, ghost piece, Hold, wall kicks, T-spin detection, selectable starting level/speed, and remappable controls in the WebUI **Games** page
- local camera FX filters (Solarize, Neon Edge, Thermal, Comic, Game Boy, VHS, Glitch, Noir, Bloom) that work offline and can feed filtered captures into AI generation
- in-process JPEG/PNG preview rendering with thumbnail caching for faster gallery, preview, and screensaver updates
- configurable chat-history storage limit, generated-image warning threshold, and safe cache cleanup in the WebUI
- browser-based Online Listings mode for writing store listings from item photos
- browser-only Video Editor and Video Gallery powered by the provider selected in DaliCam settings:
  Meta Muse Video 2 or Gemini Omni 1.2 Flash

## Quick start

1. Launch DaliCam on the device.
2. From a PC or phone on the same network, open a browser and go to:
   - `http://<device-ip>:8080`
3. Set your Gemini, OpenAI, or Meta API key. You can edit provider keys on the device in **Settings → API Keys** or in the WebUI; the WebUI is recommended for long keys because it is easier to paste. Each provider keeps its own saved key on the device, and DeepSeek has a separate key row under **Chat & Voice**. For Chatbot text chat, choose a Chat provider (Gemini, OpenAI, Meta, or DeepSeek) and enter its key. **On-device voice mode requires a Gemini API key regardless of the text Chat provider.**
4. Choose a model and **Image Style** preset.
5. Capture, upload, or select an image.
6. Add an optional prompt and generate.

If you leave the prompt empty, DaliCam uses the selected Image Style by itself.

Custom image style prompt text can be saved, tested, or deleted from the WebUI **Custom image style** section. Once a custom prompt is saved, the device **Image Style** dropdown can also select **Custom**.

## Media

Demo video: [YouTube Shorts](https://www.youtube.com/shorts/sAD5fTfU66A)

These screenshots were captured from the current device and WebUI build.

### Photo gallery

| Device | WebUI | WebUI |
| --- | --- | --- |
| <img src="Images/IMG_20261123_000516548_HDR.jpg" width="300" alt="DaliCam AI Gallery on device"><br>AI Gallery on device | <img src="Images/IMG_20261123_000703110_HDR.jpg" width="300" alt="DaliCam device showing a generated image"><br>Device generation result | <img src="Images/IMG_20261123_000857331_HDR.jpg" width="300" alt="DaliCam WebUI image view"><br>WebUI image view |
| <img src="Images/IMG_20261123_000933252_HDR.jpg" width="300" alt="DaliCam WebUI settings"><br>WebUI settings | <img src="Images/IMG_20261217_142500901_HDR.jpg" width="300" alt="DaliCam device with generated preview"><br>Device preview | <img src="Images/IMG_20261217_142612665_HDR.jpg" width="300" alt="DaliCam device showing a generated result"><br>Generated result on device |
| <img src="Images/IMG_20261217_142650061.jpg" width="300" alt="DaliCam WebUI home page"><br>WebUI DaliCam Home | <img src="Images/IMG_20261217_142710313.jpg" width="300" alt="DaliCam Online Listings workspace"><br>Online Listings | <img src="Images/IMG_20261217_142801521_HDR.jpg" width="300" alt="DaliCam Video Editor with Gemini Omni selected"><br>Gemini Omni Video Editor |

These photos show DaliCam running on the device and its WebUI companion, including the AI Gallery, settings, Online Listings, the Video Editor, and Tetris vs CPU.

### Games

| Device |
| --- |
| <img src="Images/IMG_20261220_144236041_HDR.jpg" width="300" alt="DaliCam Tetris vs CPU game on device"><br>Tetris vs CPU on device |

## Device user guide

### Main screen

The main screen is the primary workflow screen.

It includes:

- a compact top toolbar over the preview with **Galleries** (opens **AI Gallery** or **Photo Gallery**), **Settings**, **Capture**, **Chat**, and **AutoBot** buttons, plus a **Falcon** button when the offline model is installed
- an aspect-preserving, letterboxed preview that fills the main content area
- a slim prompt strip along the bottom for optional generation instructions
- a compact header showing the app name, current model, Image Style, and status

Use Left/Right to move across the top toolbar, Down or Esc to return to the prompt strip, and Up from the prompt strip to return to the toolbar.

### What the prompt box does

The prompt box is for **optional extra instructions**.

- If you type text, DaliCam uses it as extra guidance for image generation.
- If you leave it blank, DaliCam uses the selected Image Style only.
- It is not a chat box and does not require a command word.
- Press **Enter** to submit the current prompt.
- When an image is selected, submitting opens a confirmation with three choices: **Y = edit image** (use the current image plus the prompt), **G = new image** (generate from the prompt and Image Style only, ignoring the selected image), or **N / Esc = cancel**. Prompt wording is never used to decide between editing and generating a new image.
- Press **Fn+P** to start or stop voice dictation into the prompt box when Voice mode is on and a Gemini API key is configured. The transcript is appended to the prompt text; press **Enter** afterward to generate.
- Press **Ctrl+V** to paste the in-app clipboard (for example, a prompt copied from the Chatbot with **Ctrl+C**) into the prompt box.
- Press **Ctrl+X** to clear the prompt box between image generations.

### Camera FX filters

DaliCam includes a small local filter set that runs directly on the live camera frame:

- **Original** — no filter
- **Solarize** — folded high/low color response
- **Neon Edge** — dark base with cyan/magenta edge glow
- **Thermal** — false-color heat map
- **Comic** — saturated posterized colors
- **Game Boy** — four-tone green palette with dithering
- **VHS** — analog scanlines, chroma bleed, tracking wobble, and tape noise
- **Glitch** — digital RGB split, block displacement, and corrupted bands
- **Noir** — high-contrast black-and-white with film grain and vignette
- **Bloom** — soft highlight glow with lifted shadows

Open **Capture** for the live preview, then use **Left/Right** to cycle filters. The active filter is shown in the chip at the top of the preview and is saved in `settings.ini`. You can also pick the default filter from **Settings → FX Filter**.

The filters work without an API key. When you capture, **N** saves the filtered frame directly to the Photo Gallery. **Y** sends the same filtered frame to the selected AI provider/model, so local effects can be used before AI editing. Use **ESC** to leave preview without saving. Press **Fn+O** from any screen to capture quickly: from the prompt view it enters the camera preview, and from live preview it saves the current filtered frame to the Photo Gallery.

### Image workflow on the device

Typical flow:

1. Capture a photo, upload a test image in the WebUI, or choose a gallery image.
2. The selected image stays on the thumbnail.
3. Type an optional prompt.
4. Press **Enter** to generate.
5. The resulting image is saved and becomes available in the galleries.
6. USER NOTE: I did not focus on the live preview for V1, so what this means is that there is a fairly long delay when using the camera. So, it may appear to be lagging up, but it is not. I tried to "stabilize" the image while testing it, so, hold still while taking photo. It is going to be the first thing I try to fix if I get back to it. 

### Device galleries

The device has two gallery modes:

- **AI Gallery** — generated images
- **Photo Gallery** — camera captures and uploaded images

Game Bot adventure illustrations from **Illustrated Adventure**, **Photo Adventure**, and **Portrait Story** are **not** added to the device AI Gallery. They appear inline in Game Bot chats and are browsable in the WebUI **Adventure Gallery** (`/adventures`). Photo Adventure and Portrait Story starting photos stay in the normal camera or uploads gallery.

Gallery controls:

- **F** or **Up**: move to the previous image
- **X** or **Down**: move to the next image
- **Z** or **Left**, **C** or **Right**: jump to the previous / next day
- **R**: load the image's Remix prompt and use the image as the next source
- **Enter**: select the highlighted image for editing
- **D**: delete the highlighted image
- **Y / N**: confirm or cancel delete
- **Esc**: go back

Gallery title, info, and Back overlays auto-hide after about 1.5 seconds so the image is unobstructed. Any navigation key or tap/click brings them back briefly.

The Photo Gallery is linked to the stock Camera app save location, so camera photos stay alongside the native camera workflow.

The galleries are intentionally simple: one image at a time, with the selected image returning to the prompt screen.

### Capture confirmation

From live preview, pressing **Enter** opens the capture confirmation before continuing (pressing **N** directly in preview also saves the current frame):

- **Y** sends the captured frame to the selected AI provider/model for generation
- **N** saves the captured frame to the Photo Gallery and returns to preview mode
- **Esc** cancels the preview flow and returns to the prompt screen

### Device settings

The settings screen uses a compact scrollable row layout with collapsible sections:

- **API Keys** — collapsible group containing:
  - **Provider** — Gemini, OpenAI, or Meta
  - **API key** — for the selected provider; each provider keeps its own saved key
  - **Model** — for the selected provider
- **Chat & Voice** — collapsible group containing:
  - **Chat provider** — Gemini, OpenAI, Meta, or DeepSeek (chat-only; DeepSeek is not an image provider)
  - **Chat model** — text model used by the Chatbot for the selected chat provider
  - **DeepSeek key** — DeepSeek API key for chat only (separate from image providers)
  - **Chat Persona** — conversational persona used by the Chatbot (how it should talk)
  - **Chat font** — Small, Medium, or Large text size for all Chatbot and Game Bot message output (input field size is unchanged)
  - **Chat theme** — Default, Sepia, Slate, or Sage color theme for all Chatbot and Game Bot message bubbles and text
  - **Reading view** — Standard or Reading view for the regular Chatbot (not Game Bot); Reading shows only the latest reply in a large top bubble
  - **Read scroll** — Auto scroll, Restart after pause (scrolls back to the beginning after a short hold at the end), or Manual
  - **Scroll speed** — Slow, Normal, or Fast reading-view auto-scroll speed
  - **Voice mode** — Off/On for on-device voice input and spoken replies (**requires a Gemini API key**)
  - **Voice** — Auto (chat persona voice) or one of 30 Gemini voice names (Gemini key required)
- **Image Style** — image generation style preset (what the image should look like)
- **Word Games** — collapsed group for choosing a preset game (**Brutal Survival**, **Relaxing Mystery**, **Detective Case**, **Word Duel**, **Illustrated Adventure**, **Photo Adventure**, or **Portrait Story**) and launching it with **Play**, **Enter**, or **Fn+I**. The collapsed row shows the currently selected game name.
- **FX Filter** — default live camera filter (Original, Solarize, Neon Edge, Thermal, Comic, Game Boy, VHS, Glitch, Noir, Bloom)
- **Screensaver** — Off, AI, Camera, Mixed, Scope, Rain, Matrix Green, Matrix Amber, Jitter Bot, Story Bot, Orbit, Pulse, CRT, Tetriminos, Plasma, or Fractal. **Off** disables all screensavers.
- **Timeout** — 10 seconds, then 30 seconds through 3 minutes in 30-second steps
- **WebUI QR** — shows the WebUI URL and password status; opens the QR overlay with the WebUI QR code
- **QR Codes** — opens a full-screen overlay with QR codes for the WebUI, eBay store, YouTube channel, and GitHub repository, plus the WebUI password hint
- **Games** — opens **Tetris vs CPU** (also available with the **Fn+U** global hotkey)
- **Falcon** — optional offline chat; press Enter/click to download the 56 MB Falcon-H1-Tiny-90M model from HuggingFace on demand. When installed, a **Falcon** toolbar button appears on the Home screen for basic offline chat with no API key. While the row shows **Installed**, press Enter/click twice to delete the downloaded model and free 56 MB. The model is stored in `~/.local/share/DaliCam/models/`. Falcon refuses to start if another local model server (for example Kesha) is running or if available RAM is below about 64 MB; close other apps and retry.
- **AutoBot** — collapsed group for the Mote presence mode:
  - **Groq key** — optional AutoBot-only Groq API key (not shared with the main image/chat provider selectors)
  - **Switch at** — per-model request cap (10–100, default **90**); when a model reaches the cap or returns HTTP 429, the same request fails over to the next model in order
  - **Q 20B / Q 120B / Q Qwen** — read-only per-model quota counters (`used/limit`) using the actual limit and used count returned in Groq response headers (no software total cap)
  - **Bot chat** / **Bot model** — AutoBot chat provider/model; when **Groq** is selected, **Bot model** is the single model selector for **GPT-OSS 20B**, **GPT-OSS 120B**, or **QWEN3.8 27B** (and AutoBot thoughts/trivia reuse the last selected Groq model). Other selectable chat providers are Gemini, OpenAI, Meta, and DeepSeek.
  - **Mode** — Calm (M1), Scene (M6), or Trivia
  - **Source** — Chatbot, Wiki, Jokes, Quotes, Mix, or NWS
  - **NWS/day** — number of NWS turns per day in Mix
  - **Mix categories (WebUI)** — per-category toggles for Chatbot, Wiki, Jokes, Quotes, and NWS when Source is Mix; Jokes defaults off and can be re-enabled anytime
  - **Latitude** / **Longitude** — NWS coordinates for free forecast/alerts and the Mode 6 sky
  - **Pause Groq** — pauses AutoBot Groq requests without closing AutoBot
  - **PJ replies** — Off/On; enables PixelJoy BLE LED mirroring
  - **Scan PixelJoy** — opens the on-device PixelJoy scanner overlay; finds nearby PixelJoy panels with name/address/RSSI, Up/Down selects, Enter saves both the address and model PID (so later sends connect directly without scanning), or choose **Auto (first PixelJoy found)** to scan each time
  - **PJ color** — dropdown of LED text colors (Red, Green, Blue, Cyan, Yellow, Orange, Purple, White, or Mixed / Rainbow cycling colors across words; default Red)
  - **PJ font** — LED glyph size dropdown: Small (10px, default), Medium (12px), or Large (16px). This changes only the PixelJoy rendering, not DaliCam's on-device display or chat text size.
  - **PJ speed** — LED marquee scroll speed: Slow (12), Normal (25, default), or Fast (50)
  - **PJ flip** — Off/On; On rotates the PixelJoy text 180° and uses rightward hardware scrolling so the marquee reads correctly when the panel is mounted upside down
  - **PJ source** — LED content source: **Chat replies** (new AutoBot chat replies only), **Thoughts** (latest AutoBot thought), or **Both** (default). Only the newest message is sent to the panel; it is repeated on the same BLE connection until a new message arrives. On DaliCam startup/open the latest saved AutoBot message is loaded automatically.

Up/Down moves between rows (skipping collapsed sections), Enter/Right opens a section or opens QR codes, Left collapses a section, Left/Right changes values, typing edits the active API or DeepSeek key, Backspace deletes characters, Enter saves on normal rows, and Esc returns. Global device hotkeys: **Fn+1** starts the screensaver immediately, **Fn+2** toggles READ mode, **Fn+3 / Fn+4** decrease / increase the universal Chatbot/Game Bot text size, **Fn+5** opens AutoBot, **Fn+B** opens Chatbot, **Fn+E** opens Settings, **Fn+A** opens the AI Gallery, **Fn+W** opens the Photo/Capture Gallery, **Fn+O** opens camera capture, **Fn+Q** opens the WebUI QR popup, **Fn+H** toggles context-sensitive shortcut help, **Fn+P** toggles microphone recording, **Fn+J** takes a screenshot, **Fn+S/Fn+D** adjust volume, **Fn+U** opens the Games screen, **Fn+I** opens the selected Word Game, and **Fn+K** remains the Home key. **Fn+H** opens the categorized Keyboard help overlay; use **Left/Right**, **Fn+Z/C**, or **L/R** to move between topics and **Esc** or **Fn+H** to close it. Select **QR Codes** and press Enter/Right (or click it) to open the QR overlay; press Esc/Back or click the backdrop to close it. **Fn+P** starts and stops microphone recording directly from any natural-language text window (the image prompt box or Chat/Game Bot text input); when recording in Chat, stopping automatically transcribes, sends the message, and speaks the reply. For the on-device Chat/Game Bot toolbar, mode toggle, saved-session list, image viewer, and keyboard controls, see **Device Chat / Game Bot screen controls** below.

### AutoBot

**AutoBot** is a device-first Mote presence mode opened from the **AutoBot** Home toolbar button or **Fn+5**. AutoBot is only active while its screen is open, and it disables the screensaver while active.

- **Calm (M1)** — typewriter thought text, blinking cursor, mood colour, auto-scroll/replay for long thoughts.
- **Window Scene (M6)** — procedural room/window/Mote scene whose sky follows local time of day and NWS weather; the window is width-matched to the cream speech bubble and clouds drift fully across the glass; thoughts are packed at sentence boundaries into the larger bubble text with shorter cross-bubble holds, plus a next-thought/status countdown.
- **Trivia** — five categories (Science, History, Geography, Math, Words), multiple-choice questions with explanations, local answering, score/streak/best persistence, and next/new-game controls.

Controls:
- **Left/Right** (or **Z/C**) cycles **Calm → Scene → Trivia** and saves `autobot_mode`.
- **Enter** (Calm/Scene) or **Tab** opens the detached **AutoBot Chat** overlay; inside chat type a message and press Enter to send, **Esc**/**Tab** closes.
- **R** replays the current thought.
- Trivia chooser: **Up/Down** or **1–5** selects a category, **Enter** starts. Trivia question: **A–D** or **1–4** answers; after answering **Enter/N** loads the next question and **G** returns to the new-game chooser.
- **Esc** returns to Home.

While waiting for a new thought, **Calm** and **Scene** both play back saved AutoBot history (newest thought first, then older entries, looping until a new thought arrives). When a new thought arrives it becomes the newest entry and playback restarts from it.

AutoBot chat uses the provider/model selected under **Settings → AutoBot** (Groq is available only there, not in the main Chat provider list). If Groq is selected it shares AutoBot's three-model quota/failover system; choosing an existing DaliCam chat provider uses that provider's key/model without consuming Groq requests. AutoBot thoughts, trivia, and Groq chat use the **Bot model** selected while **Bot chat** is Groq (default `openai/gpt-oss-20b`, with `openai/gpt-oss-120b` and `qwen/qwen3.8-27b` as failover models), with free WIKI/JOKES/QUOTES/NWS fetches falling back to chatbot if a source fails. A successful chat reply briefly appears in the active Calm/Scene view before the normal thought playback resumes.

Groq's response headers (`x-ratelimit-limit-requests`, `x-ratelimit-remaining-requests`, `x-ratelimit-used-requests`, `x-ratelimit-reset-requests`, and `retry-after`) drive per-model used/limit/reset tracking. The counter uses the server-reported `used` count and limit (falling back to `limit - remaining` when no used header is present), not a local guess; `x-ratelimit-reset-requests` is a relative duration, so resets follow the server's rolling reset timer rather than a fixed clock time. Models switch at the configured **Switch at** cap before hitting 429s; HTTP 400/404 or empty-content models are skipped to the next model. The AutoBot screen shows three per-model counters in the top-right (`20B used/limit`, `120B used/limit`, `Qwen used/limit`), device Settings shows the same three counters, and the WebUI AutoBot page shows the per-model counters plus a total used figure.

### AutoBot PixelJoy LED replies

> **Known issue:** PixelJoy upside-down Flip (`PJ flip` / `pixeljoy_flip=yes`) is not rendering text correctly yet — flipped output is garbled. Leave **PJ flip Off** and mount the panel upright until this is fixed later. The flip setting value itself saves and resends correctly; only the flipped glyph rendering is broken.

AutoBot can mirror text to a **PixelJoy** BLE LED matrix panel (tested with `P0AF_4D87` 32×16 and `P0AD_2207` 96×16). Enable **PJ replies** under Settings → AutoBot, run the on-device **Scan PixelJoy** overlay to pick a panel (or leave Auto), choose a content source, color preset, LED font size, scroll speed, and flip orientation. The helper keeps one direct BLE connection open while DaliCam runs and repeats the latest message automatically (PixelJoy firmware scrolls text once and then holds/blank-fills the final glyph, so resending is required for a continuous marquee). Full messages are split into panel-sized chunks (<=99 characters each for non-600 panels) and streamed sequentially on the same connection so no words/characters are dropped with `...`. New AutoBot thoughts/replies replace the live text immediately on the same connection; on startup the latest saved AutoBot message is loaded. Changing PixelJoy color/font/size/speed/flip updates the live stream immediately. No BLE scanning is done for these sends; scanning is paused/only runs for the explicit Scan/Test tools. Leaving DaliCam stops the helper and disconnects BLE.

PixelJoy text uses the firmware's left-scrolling marquee mode (`font_mode=1`) instead of the default paging mode that flashed whole chunks of text. The helper sends `speed` values 12/25/50 for Slow/Normal/Fast; the firmware advances the marquee by `speed / 25` pixels per frame. Font size is controlled independently by the helper script: glyphs are rasterised at 10/12/16 px and vertically centred inside the panel's native glyph height, so a smaller font fits more characters on screen without touching DaliCam's device UI or chat fonts. Color presets map to `pixeljoy_color` values (`red`, `green`, `blue`, `cyan`, `yellow`, `orange`, `purple`, `white`, or `mixed`), `pixeljoy_font_size` stores `small`, `medium`, or `large`, `pixeljoy_speed` stores `slow`, `normal`, or `fast`, and `pixeljoy_flip` stores `yes`/`no`. In **Mixed** mode the helper sends per-word color runs using the PixelJoy protocol's multi-color text support. In **Flip** mode the helper rotates the complete glyph strip 180° (reversing glyph order, rotating each glyph, and mirroring the color runs) and sends it using the firmware's right-scrolling mode, so after mounting the panel upside down the text appears upright and scrolls naturally.

The scan overlay stores both the BLE address and model PID (for example `P0AD`) in `pixeljoy_address` / `pixeljoy_model`. When both are present the helper connects directly to the address with Bleak and does **not** run the discovery scan used by `--scan`; it only scans when the address/model is missing (or in the explicit Scan/Test tools). The live helper keeps the BLE connection open until DaliCam exits or PixelJoy is disabled, uploads each chunk under a fresh `txtXXXXXX` file name (keeping the two newest and deleting older files) so a file previously used/open on the panel is never overwritten, preserves its current chunk position across a reconnect instead of restarting from the beginning, and gracefully disconnects on SIGTERM. The WebUI Settings page also exposes the optional model PID field and content source selector. `pixeljoy_source` stores `replies`, `history`, or `both`.

Text is limited per panel capability: panels reporting `support600Txt` accept up to 600 characters, while older panels such as the tested `P0AD_2207` (firmware 1.6.5) accept up to **100 glyphs per send** (matching the vendor app). The live stream splits longer AutoBot messages into multiple <=99-character chunks plus one blank spacer glyph and plays them sequentially on the same BLE connection, looping through the chunks until a new message arrives. One-shot test/CLI sends still trim long text at a clause boundary with `...`. The blank spacer glyph keeps PixelJoy's scroll seam blank instead of repeating the final character (`oooo…` / `TTTT…`). Lowercase glyphs are rendered using the full ascender+descender extent and centred in the panel height, so descenders (`p`, `g`, `y`, `q`, `j`) are no longer clipped at the 10/12/16 px font sizes. The helper also probes BlueZ's negotiated BLE MTU via `AcquireWrite` when the characteristic still reports the default 20-byte write size; otherwise large text uploads fragment into hundreds of writes and time out.

The bridge uses a bundled Python helper (`/usr/share/dalicam/scripts/pixeljoy_send.py`) and vendored PixelJoy protocol client; it requires `python3` with `bleak` and `Pillow` (present on CardputerZero). The helper forces the BLE MTU to 512 to avoid a Linux/BlueZ MTU misdetection in the upstream CLI that fragments text uploads and makes the panel time out. On CardputerZero, the LE connection supervision timeout should be increased so BLE stays connected while 2.4 GHz Wi-Fi is active; the tested setting in `/etc/bluetooth/main.conf` under `[LE]` is `ConnectionSupervisionTimeout = 400` (4 seconds), along with `MinConnectionInterval = 24`, `MaxConnectionInterval = 40`, and `ConnectionLatency = 0`.

### Games

**Tetris vs CPU** is a separate playable game screen, not a screensaver. Launch it from **Settings → Games → Tetris vs CPU** or with the global **Fn+U** hotkey. You and the computer each play a 10×20 board at the same time; the goal is to clear more lines than the CPU. The game is endless and runs until you exit with Esc or a board tops out (Enter restarts after a top-out). Levels advance every 10 lines and cap at **level 15**. Speed increases slowly with level.

Before starting, the device start menu lets you choose the starting level (1–15) and game speed (Slow, Normal, or Fast). Use Up/Down (or W/S) to select a setting, Left/Right (or A/D) to change it, Enter to start, and Esc to exit. The game includes a ghost piece, Hold, 7-bag randomizer, wall kicks, and T-spin detection. Default controls are **A/D** move left/right, **S** soft drop, **Space** hard drop, **W/Q** rotate clockwise/counter-clockwise, and **C** hold. Hold left/right or soft drop to repeat the movement. The computer opponent uses a simple line-clearing AI and the same speed settings.

Controls and start-menu defaults can be changed in the WebUI **Games** page; the device start menu also lets you adjust them for each game. Game settings are stored in the `[games]` section of `settings.ini`.

### Word Games & Stories / Game Bot

Word Games & Stories use the same text chat readout, input, voice, and saved-conversation layout as the normal Chatbot, but run in a detached **Game Bot** mode. They are kept out of the main toolbar and collapsed in Settings so they stay out of the way.

Seven presets are included:

- **Brutal Survival** — a hard, consequence-driven choose-your-own-adventure where bad choices can end the run
- **Relaxing Mystery** — a calm, curious exploration of a strange world with no fail state
- **Detective Case** — a fair-play mystery with clues, suspects, and a solution you can deduce
- **Word Duel** — a brisk, fair word-chain game with strict rules and scoring
- **Illustrated Adventure** — a choose-your-own AI adventure with one generated illustration per gameplay turn
- **Photo Adventure** — the illustrated adventure flow anchored to a starting photo captured on the device or uploaded in the WebUI
- **Portrait Story** — a choose-your-own adventure starring a person from a starting portrait captured on the device or uploaded in the WebUI

#### Device Game Bot quick start

1. Open **Settings → Word Games**, expand the group, choose **Game**, and press **Play** (or press **Enter** on the Play row). The selected game is saved in `word_game_preset` under `[games]` in `settings.ini`.
2. Press **Fn+I** from any screen to open the selected game directly, or tap the **GAME / CHAT** top toggle while on the Chat screen to switch between Chatbot Persona mode and Game Bot mode.
3. Use **NEW** to choose a game type and start a fresh game session (the prior session stays saved), **PREV** to browse and continue saved games across all game types, **CLEAR** to delete/restart the current game, and **GAME / CHAT** to return to ordinary Chatbot mode. **Fn+B** also opens ordinary Chatbot mode.
4. **Word Game Bot** under **Chat Persona** (device Settings → Chat & Voice, or the WebUI Chatbot page) is a separate regular chatbot personality. The six Game Bot presets live under **Settings → Word Games** and the WebUI **Games** page.

What happens when a new game starts:

- **Classic text presets** (Brutal Survival, Relaxing Mystery, Detective Case, Word Duel): pressing **Play/Fn+I** on a fresh session starts the game and sends its opening prompt to the chat provider. If you enter an empty classic game through the mode toggle, it shows a start hint without auto-sending; press **NEW** or type a move to begin.
- **Illustrated Adventure**: a fresh session shows the setup questionnaire and does not generate an image. Your reply to the questionnaire starts the adventure and produces the opening illustration.
- **Photo Adventure / Portrait Story**: a fresh session opens the camera capture flow first. In camera preview, press **Enter** or **Fn+O** to freeze the frame, then choose **Y = use / N = retake / Esc = cancel**. Confirming saves the photo to the normal camera gallery and returns automatically to Game Bot with the photo attached and the questionnaire ready. Canceling returns to Game Bot without looping back into the camera. The source photo is not shown in the chat and is not added to a new gallery.

#### Illustrated Adventure

- Starts with a short Game Bot questionnaire asking for genre, difficulty, and an optional setting/character/item. The questionnaire itself generates **no image**.
- Each gameplay reply generates **at most one image per turn** using the Generation provider/model/key from Settings. The text Chat provider can be different (for example DeepSeek chat with Meta images).
- The adventure reply supplies a hidden `<scene_image>` image prompt; no Image Style preset is forced, so the adventure itself decides the look.
- On the device, the first send shows a confirmation naming the image provider/model and warning that each turn generates one paid image. **Enter** continues; **Esc** cancels.
- Requires the existing **Allow text-only generation** setting and the selected image provider API key.
- Generated images are saved in `~/.local/share/DaliCam/adventures/` with metadata sidecars in `adventures/.meta/`.
- The WebUI shows approximate image cost notes (**Meta ~$0.01/image**, **Gemini ~$0.02–$0.04/image**, **OpenAI ~$0.04+/image**) and asks for confirmation. These are approximate only; confirm current pricing with your provider.

#### Photo Adventure

- Requires a starting photo before the questionnaire.
- On the device, the flow uses the normal camera preview/capture described above and returns to Game Bot after confirmation. The captured source photo is stored in the normal camera gallery.
- On the WebUI Games page, select **Photo Adventure**, upload a **Starting photo** (PNG/JPEG), preview it, then press **Play new game**. Uploading saves the source photo in the normal **Uploads** gallery; **Play new game** stays disabled until a photo is uploaded.
- Every gameplay turn uses the **same original starting photo** as the image reference, with instructions to preserve its setting, main subject, architecture, lighting, color palette, and atmosphere as much as possible.
- The survey adds an optional question to describe the photo or what should stay consistent, so the text game master can reference the scene. The questionnaire still generates no image.
- The source reference is stored in the game session so reopening the session works later. If the source photo is deleted or missing, the game reports a clear error instead of generating unattached images.
- Paid-image confirmation, one-image-per-turn limits, no automatic retries, and `Allow text-only generation` requirements match Illustrated Adventure.

#### Portrait Story

- Requires a starting portrait before the questionnaire. On the device this uses the same camera capture flow as Photo Adventure; on the WebUI Games page, upload a **Starting portrait** (PNG/JPEG), preview it, then press **Play new game**.
- Every gameplay turn uses the **same starting portrait** as the character reference. The prompt preserves the person's recognizable facial identity, hair, skin tone, build, and requested consistent details while adapting clothing, pose, lighting, and environment to the current story moment.
- By default the protagonist's outfit and surroundings can change with the story. The setup questionnaire includes an optional **keep outfit?** request: say `keep outfit` or describe what they wear to keep it consistent across turns.
- The setup also asks for genre, difficulty, optional character details (name, pronouns, personality), and optional consistent details, plus which person is the hero if the photo has multiple people.
- The source portrait reference is stored in the game session so reopening the session works later. If the portrait is deleted or missing, the game reports a clear error instead of generating unattached images.
- Paid-image confirmation, one-image-per-turn limits, no automatic retries, and `Allow text-only generation` requirements match Illustrated Adventure. Use only photos of yourself or someone who consents to have their likeness sent to the selected image provider.

#### Game Bot illustration viewer (device)

- Compact inline image cards with a **VIEW** badge remain inside the Game Bot message list, keeping the chat layout small.
- Tap/click any thumbnail to open it full-screen; or scroll with Up/Down or **Fn+F/Fn+X** until the desired image is nearest the viewport center (it gets a highlighted border), then press **Enter** with an empty input to open it.
- In the full-screen viewer, **Fn+Z / Fn+C** (or Left/Right, Up/Down) moves previous/next through the current session's images. **Esc** or a tap closes the viewer back to the chat without changing gameplay state.
- The viewer does not auto-open when an image finishes generating, and failed image turns show an error message rather than silently retrying.

#### WebUI Game Bot

On the WebUI, open **Games** (`/games`) and use the detached **Game Bot** panel. Game Bot keeps its own preset, messages, and saved session selection and never redirects to or modifies Chatbot; the WebUI **Chatbot** page shows only regular persona chats and sessions.

- Pick a preset from the dropdown and press **Play new game** to create a fresh session. Game Bot remains on the Games page instead of redirecting to Chatbot.
- **Illustrated Adventure** starts with its setup message and no image. **Photo Adventure** shows the Starting photo upload panel and **Portrait Story** shows the Starting portrait panel; both require an upload before Play.
- Illustrated Adventure, Photo Adventure, and Portrait Story show the image provider/model, one-image-per-turn notice, approximate cost warning, and explicit confirmation before starting and before the first send in a resumed image adventure.
- Generated illustrations appear inline in Game Bot messages. Failed turns show an inline image error.
- The selected Game Bot preset syncs with the device `word_game_preset` / **Fn+I** shortcut, and saved game sessions are shared with the device.
- Generated adventure illustrations are browsable in the WebUI-only **Adventure Gallery** at `/adventures`, linked from Games, Settings, and gallery headers. Starting photos stay in the normal Camera/Uploads galleries and are not mixed into the Adventure Gallery.

### Screensaver

When DaliCam is idle for the configured timeout, the screensaver activates and consumes the next regular key press or click to wake (the Fn+S / Fn+D volume keys still adjust volume and show the volume OSD while it is showing without dismissing it). Screensaver activation is paused during live camera preview/capture, and the idle timer starts fresh after leaving the camera. In **AI** mode, DaliCam displays images from the AI Gallery full-screen with aspect ratio preserved and advances every 30 seconds. If there are no AI images yet, it shows a clean fallback message. **Camera** shows the live camera preview (using the selected FX Filter) scaled to 320×170 and reports if the camera is unavailable. **Mixed** alternates 15 seconds of live Camera with 15 seconds of AI Gallery slides; if the camera cannot start, it falls back to the AI slideshow. **Scope**, **Rain**, **Matrix Green**, **Matrix Amber**, **Jitter Bot**, **Story Bot**, **Orbit**, **Pulse**, **CRT**, **Tetriminos**, **Plasma**, and **Fractal** are animated procedural screensavers rendered at 320×170. **Matrix Green** renders falling green glyph trails that pulse with the audio bands; **Matrix Amber** is a warm amber glyph-rain variant. **Jitter Bot** is the original retro CRT robot head with blinking eyes, rotating idle emotions (calm, happy, curious, surprised, sleepy, grumpy), and a Scope-style waveform mouth that reacts to audio. **Story Bot** is a calmer CRT companion whose expression follows audio tone cues (brightness, pitch, and onset activity) with slow blinks, inward-pointing sideways-V eyes, and a smoothed waveform mouth. **Tetriminos** runs a self-playing retro falling-block animation with colored blocks, line clears, a next-piece preview, and a lines counter. **Plasma** is a slow-moving, full-screen multicolor plasma field with soft drifting waves. **Fractal** slowly zooms into the Mandelbrot set with smoothed coloring.

**Scope**, **Matrix Green**, **Jitter Bot**, and **Story Bot** are audio-reactive: while one of them is active, DaliCam monitors the default audio output with `parec` and uses live level, band, waveform, brightness, pitch, and onset-flux data when the device is playing sound (including spoken chat replies), falling back to idle animation when silent. The audio monitor starts only while an audio-reactive screensaver is showing and stops when the screensaver wakes. Screensaver selection and timeout are global settings that apply on every screen; Chat and Word Games no longer switch to a special screensaver automatically. Press **Fn+1** from any screen to start the screensaver immediately (if Screensaver is set to Off, a brief notice appears instead). When **READ mode** is on, the screensaver is disabled and **Fn+1** reports that in a brief notice. Any regular key wakes the screensaver as usual, while volume keys keep their volume behavior.

## WebUI user guide

Open the WebUI at:

- `http://<device-ip>:8080`

The WebUI requires a password. The default password is **`dali`**. After logging in for the first time, change it from the **WebUI access** card on the Home page. Passwords are stored as a salted hash in `webui-auth.ini`, and all WebUI pages, APIs, and media files are protected by the login session. Use the WebUI only on a trusted local network; the connection is plain HTTP.

### WebUI home page

The WebUI home page contains:

- Gemini/OpenAI/Meta API key and selected-provider controls
- model selector
- **Image Style** selector
- prompt box
- Generate button
- Remote capture button
- upload area
- latest image preview with **Clear image** to deselect the current image (files remain in the galleries); generating after clearing creates a fresh image without using the previous image as a source
- **Chatbot** button for the text chat workspace and device voice settings
- collapsible **API keys & models**, **Custom image style**, **Storage & limits**, and **WebUI access** sections
- **Storage cleanup** controls for thumbnail cache and temporary files
- **Online Listings** button for the separate listing workspace
- **Games** button for the detached Game Bot (Word Games & Stories presets) and Tetris settings/key remapping
- **AutoBot** button/page for the detached Mote chat window, mode selector, latest thought, trivia score, and quota view
- **Open adventure gallery** button for the WebUI Game Bot illustration gallery (`/adventures`)

### WebUI Games page

Open **Games** from the top navigation on the Home page (or `/games`). This page is the hub for games and currently includes:

- **Game Bot** field for **Brutal Survival**, **Relaxing Mystery**, **Detective Case**, **Word Duel**, **Illustrated Adventure**, **Photo Adventure**, and **Portrait Story**: choose a game or story from the preset dropdown and press **Play new game** to start a fresh session. Game Bot displays its own messages and input directly on the Games page, is completely detached from Chatbot, and updates the last selected word game preset for the device **Fn+I** shortcut. Illustrated Adventure, Photo Adventure, and Portrait Story show an image-provider/model/cost warning and confirmation, display one generated image per gameplay turn inline, and link to the separate **Adventure Gallery** (`/adventures`). Photo Adventure requires a starting photo upload and Portrait Story requires a starting portrait upload before Play; both use that same source image as the reference on every turn and save the uploaded source image in the normal Uploads gallery.
- **Tetris vs CPU** device game settings are collapsed under a **Tetris vs CPU settings** section:
  - **Starting level (1–15)** and **Game speed** (Slow, Normal, Fast) become the defaults shown in the device start menu.
  - The collapsible **Controls (remap keys)** section lets you remap Move left, Move right, Soft drop, Hard drop, Rotate clockwise, Rotate counter-clockwise, and Hold piece to different letters, digits, or special keys (Space, arrows, Enter, Tab). Each action must use a different key.
  - Changes save to the `[games]` section of `settings.ini`.
- **Adventure Gallery** link for browsing illustrations generated by **Illustrated Adventure**, **Photo Adventure**, and **Portrait Story**, saved in the dedicated `adventures/` folder with prompt/provider/model/game metadata. Starting photos remain in the normal Camera/Uploads galleries.


### WebUI AutoBot page

Open **AutoBot** from the top navigation or `/autobot`. The page provides a detached Mote chat window using AutoBot's own provider/model settings, a device mode selector (Calm / Scene / Trivia), total requests used, per-model Groq quota (`used/limit` from server headers: GPT-OSS 20B / GPT-OSS 120B / QWEN3.8 27B), switch-at cap, PixelJoy LED reply status plus **Scan PixelJoy panels** and **Test PixelJoy (MOTE TEST)** buttons, latest private thought, trivia score/current question, and links to Settings → AutoBot (Groq).

### WebUI prompt box

The WebUI prompt box behaves the same way as the device prompt box:

- enter extra instructions if you want them
- leave it blank to use the selected Image Style only
- press Generate to continue
- choose from the confirmation dialog: **Y · Edit current image**, **G · Generate new image**, or **N / Esc · Cancel**
  - **Edit current image** sends the current/selected image with the prompt
  - **Generate new image** ignores the selected image and generates from the prompt and Image Style only
  - the choice is explicit and never guessed from prompt wording

### Storage limits and cleanup

The WebUI Home/Settings page includes a **Storage & limits** section:

- **Chat history limit (MB)** — defaults to **1024 MB (1 GB)**. The oldest chat sessions/messages are pruned automatically when the limit is reached (up to 10 saved chats are kept). Set to **0** to disable the size cap while keeping the 10-chat limit.
- **Generated image warning (MB)** — defaults to **1024 MB**. When generated images reach this size, the WebUI shows a warning banner with the current usage. This is **warning only**; captured and generated images are **never deleted automatically**. Set to **0** to disable the warning.
- The section also shows current disk usage for chat history, generated images, captured photos, uploads, thumbnails, and temporary files.
- **Storage cleanup** (separate buttons below the settings form) can clear the thumbnail cache and delete temporary files older than 10 minutes. Cleanup only touches derived caches and temp files; it never removes captured, uploaded, or generated images.
- Deleting an image manually from a gallery also removes its cached thumbnail.

### WebUI galleries

The WebUI uses gallery pages instead of simple viewer pages.

There are four gallery pages:

- Camera gallery
- Generated gallery
- Uploads gallery
- Adventure Gallery (`/adventures`) — WebUI-only gallery for Game Bot illustrations from Illustrated Adventure, Photo Adventure, and Portrait Story. It shows the image, file name, size, provider, model, game preset, and prompt; starting photos are not mixed in.

Each gallery shows the latest/selected image with its date at the top, then a compact **month → day** browser:

- months are collapsible and the newest month is open by default
- a **Jump to month** dropdown gives quick access to older months
- each month lists day rows with a cover thumbnail, image count, and latest time
- clicking a day opens the day view with only that date’s image thumbnails
- day view includes **All dates**, **Newer**, and **Older** navigation
- thumbnails are cached resized PNGs served from `/thumb/` instead of full-resolution files
- **lightbox viewer**: click a thumbnail to open it full-size with previous/next buttons, arrow-key navigation, Esc to close, metadata, image/video editor actions, download, and delete
- **multi-select bulk actions** in day view: select all/clear, download selected images individually, or bulk delete selected images
- open months, scroll position, and selected files are preserved across auto-refresh/navigation
- the device gallery footer shows date/time and position (for example `AI • Dec 17 15:00 • 12/47`) and `Z/C` jumps between days
- generated images save lightweight metadata (raw prompt, provider, model, Image Style, source image, timestamp) in `.meta/`
- the preview card, thumbnail cards, and lightbox show generation metadata when available
- **Remix prompt**: opens the Home Generate form with the selected image as the source and its saved prompt preloaded; adjust the prompt/Image Style/model and Generate. On the device gallery, press `R` to load the image’s prompt and use the image as the next source.
- **Use for image editor**: selects the image as the current image for the Home Generate form.
- **Use for video editor**: opens the Video Editor with the image preselected as the reference image.

Each image card includes:

- a cached thumbnail that opens the lightbox/raw image
- the file name
- the date and time it was saved
- **Use for image editor**
- **Use for video editor**
- **Remix prompt**
- **Download**
- **Delete**

### Online Listings mode

Online Listings is a separate browser page for anyone who runs an online store and needs to turn item photos into listing copy. It works for eBay listings, Etsy-style shops, or any store that needs clear item descriptions, titles, keywords, and shipping notes.

Open it from the **Online Listings** button on the DaliCam home page, or go directly to:

- `http://<device-ip>:8080/listings`

#### Online Listings workflow

1. **Upload an item image** — choose a PNG or JPEG photo of the item. You can preview it and clear it before generating.
2. **Choose a listing style** — use a saved listing style, or create, edit, and delete your own listing styles. Built-in styles include **eBay Listing - Standard** and **Hand Engraved Coins - Storyteller**.
3. **Optional: edit custom listing instructions** — reusable extra rules that are appended to every listing request.
4. **Tell me what you want** — add any seller notes or specific guidance, such as the item details, condition, or tone you want.
5. **Click Run Request** — DaliCam sends the uploaded item image to the selected listing AI provider and model, along with the assembled prompt.

**DeepSeek listing mode:** The **DeepSeek listing mode** collapsible section lets you enable DeepSeek for Online Listings only. It uses your existing DeepSeek API key and chat model from the Chatbot settings and supports the same reasoning choices (**Off / Low / High / Max**). Enabling it overrides the main provider **only for Online Listings** and does not change image generation, Chat, or Video generation. DeepSeek accepts the uploaded image as input and returns text for the listing.

**The AI views the uploaded image automatically.** When DeepSeek listing mode is disabled, the image goes to the provider selected in DaliCam settings (Meta listings automatically use `muse-spark-1.3`); when enabled, it goes to DeepSeek. There is no separate listing model selector and no handoff to an image-description step. The **Tell me what you want** field is optional supporting context, not a description the AI requires. If you leave it blank, the AI still analyzes the image and uses the selected listing style and custom instructions.

**Daily upload counter:** The Online Listings header shows **Today: N uploads**. It increments only when a new item image is uploaded — re-running the request or re-prompting the same active image does not increase it. The counter resets automatically when the local calendar day changes; clearing the active image does not decrease it.

Run Request **always generates a listing**, never an image. It removes the old intent-routing confusion where listing prompts could accidentally trigger image generation. The result is a copy-ready draft with sections for:

1. Title
2. Listing description
3. What is included
4. Shipping / notes
5. Suggested search keywords

Use **Copy Listing** or **Download Draft** to take the result into your store. DaliCam does not detect years, mint marks, denominations, or prices unless they are visible in the image or supplied in your notes.

### Video Editor and Video Gallery

Video generation is a **WebUI-only** feature. The Video Editor follows the **Provider** selected in DaliCam settings, using the same API key as image generation:

- **Meta** → `muse-video-2.0` (Meta Muse Video 2)
- **Gemini** → `gemini-omni-1.2-flash` (Gemini Omni 1.2 Flash)
- **OpenAI** → video generation is not available yet and is disabled in the editor

Opening the Video Editor does not change or interrupt the device UI.

Open it from the **Video Editor** button on the DaliCam home page, or go directly to:

- `http://<device-ip>:8080/videos`

The editor supports:

- text prompts
- an optional reference image chosen by opening the Camera, Generated, or Uploads gallery and clicking **Use for video editor** on an image (or cleared with **Clear reference**)
- provider-aware durations:
  - Meta Muse Video 2: 4 to 30 seconds
  - Gemini Omni 1.2 Flash: 3 to 15 seconds
- provider-aware aspect ratios:
  - Meta Muse Video 2: 16:9, 9:16, 4:3, 3:4, 1:1, 21:9
  - Gemini Omni 1.2 Flash: 16:9, 9:16
- Gemini Omni resolutions: 360p, 720p, 1080p, and 4K
- a live cost estimate (Meta $0.08/second; Gemini approximately $0.07/second at 720p, with resolution-dependent pricing from ~$0.023/s at 360p to ~$0.209/s at 4K)
- an explicit confirmation before starting a paid job

Video jobs are asynchronous. DaliCam stores each job in `videos/jobs.ini`, polls the selected provider while jobs are queued or rendering, and downloads completed MP4s locally. Gemini Omni runs through the Gemini Interactions API using background execution and downloads the finished clip into the local video gallery.

Saved clips appear in the **Video Gallery** page linked from the DaliCam home page (`/video-gallery`) and inside the Video Editor page. Videos can be played directly in the browser, downloaded, or deleted.

### Chatbot (text and voice)

The **Chatbot** is available from the **Chatbot** button on the DaliCam Home page (`/chatbot`) and from the **Chat** button on the device main toolbar. Text chat works on both the device and in the WebUI and uses the selected **Chat provider**, matching API key, and chat model. Device voice mode is optional and adds microphone transcription and spoken replies; it uses Gemini for both speech-to-text and text-to-speech, so **voice mode only works with a Gemini API key** (even if text chat uses OpenAI, Meta, or DeepSeek). On the device, press **Fn+P** in the Chat text input or image prompt box to start/stop microphone recording.

The WebUI Chatbot page and device CHAT mode are strictly regular persona chats. Word Games & Stories (Game Bot) are detached on the WebUI **Games** page and device **GAME BOT** mode; they keep separate session selections so playing a game never overwrites or continues a Chatbot conversation.

Chat models:

- **Gemini** — `gemini-3.5-flash-lite` (default), `gemini-4-hydrogen`
- **OpenAI** — `gpt-6-luna` (default), `gpt-5.6-luna`
- **Meta** — `muse-spark-1.3` (default), `muse-ember-1.1`
- **DeepSeek** — `deepseek-flash` (default; DeepSeek-V4.1 Flash), `deepseek-v4-pro` (stronger reasoning/research-style answers)

DeepSeek is **chat-only** and is not available as an image generation provider. Select **DeepSeek** as the Chat provider and enter the DeepSeek API key in the Chatbot page (or the **DeepSeek key** row in device Settings). DeepSeek has no separate research model ID in the current API; `deepseek-v4-pro` is the closest option for deeper reasoning.

DeepSeek thinking mode is **off by default** for fast casual chat and can be changed from the WebUI Chatbot page between **Off**, **Low**, **High**, and **Max**. DeepSeek's off-peak hours are half price: peak is 01:00–04:00 and 06:00–10:00 UTC on weekdays (excluding Chinese public holidays); all other times are off-peak. DeepSeek context caching is automatic and uses the stable system prompt + conversation prefix; no extra cache setup is required.

### Device voice mode

**Voice mode only works with a Gemini API key.** Gemini is used for both speech-to-text and text-to-speech regardless of the text Chat provider; without a Gemini key, use text chat instead. Voice input and playback run only on the device — the WebUI can configure voice settings but does not record or play browser audio. Voice mode is **Off by default** and persists in `settings.ini`.

When enabled, the on-device Chatbot uses:

1. **Speech to text:** `gemini-transcribe-1`
2. The normal selected text Chat provider/model and Chat Persona
3. **Text to speech:** `gemini-3.8-flash-lite-tts` with the selected Gemini voice

The transcript becomes the normal user message and the assistant reply stays in the same shared text chat history. Spoken replies are synthesized in sentence-sized chunks: the first chunk starts playing as soon as it is ready while later chunks are prepared in the background. Chunk synthesis is paced ahead of playback and brief Gemini rate limits are retried automatically; if a daily Gemini TTS quota is reached, playback reports that the limit was reached instead of repeatedly failing requests.

The Chat screen uses a single **Voice** toggle instead of separate Talk/Mute controls. When Voice is on, **Fn+P** records a short clip with the device microphone, stops, transcribes, sends the text message, and speaks the reply. Toggling Voice off persists the global Voice mode setting to **Off**, stops current recording/playback, and prevents Gemini transcription and TTS calls for replies. **READ mode** also suppresses spoken replies and cancels current playback while leaving microphone recording and transcription available. There is no separate mute control; use **Fn+S / Fn+D** volume keys if you want to silence output while leaving Voice mode enabled.

**Microphone shortcut:** press **Fn+P** to start recording and **Fn+P** again to stop. This works from the image prompt box or the Chat text input without focusing the top icons. In Chat, stopping transcribes the clip, sends it as the next message, and speaks the reply when voice mode is enabled; in the image prompt box, the transcript is appended to the prompt. On the Chat screen you can also focus the **Voice** icon with **Fn+Z/Fn+C** or **Tab** and press **Enter** or **Space** to toggle Voice mode.

Physical volume keys adjust the system output volume through `wpctl`; on the CardputerZero keyboard these are **Fn+S** (volume down) and **Fn+D** (volume up), and they also work while the screensaver is showing. While a volume key is pressed, a temporary volume-level overlay appears on the device above all screens and hides shortly after the key is released. The **Sym** key types symbols such as `?`, `!`, `@`, and brackets in the Chat input. Use Up/Down or PageUp/PageDown (Fn+F/Fn+X, Fn+L/Fn+M on the device keyboard) or Home/End to scroll the chat history; Tab moves focus to the top controls.

Voice selection supports all 30 Gemini TTS voices. Both the WebUI and the device show each voice with its tone/ID tag (for example `Kore — Firm`). **Auto** uses the selected chat persona's default voice:

| Chat Persona | Default voice | Tone |
| --- | --- | --- |
| Neutral | Schedar | Even |
| Friendly | Achird | Friendly |
| Tutor | Charon | Informative |
| Detective | Algenib | Gravelly |
| Philosopher | Algieba | Smooth |
| Zen | Achernar | Soft |
| Mythic Oracle | Enceladus | Breathy |
| Roast Bot | Fenrir | Excitable |
| Word Game Bot | Sadachbia | Lively |
| Occam's Razor | Iapetus | Clear |
| Quanta | Sadaltager | Knowledgeable |
| Prompt Smith | Rasalgethi | Informative |

Custom chat personas fall back to `Kore` in Auto mode. Selecting a specific voice overrides the persona default until set back to Auto.

Chatbot features:

- text chat on the device and in the WebUI with Gemini, OpenAI, Meta, or DeepSeek chat providers
- multi-turn conversation history sent to the selected provider
- optional device-only voice conversations: Fn+P push-to-talk recording, Gemini transcription, a reply from the selected text Chat provider, and Gemini TTS playback with sentence-chunked synthesis for faster first audio
- 30 Gemini TTS voices with chat-persona-linked Auto defaults and WebUI/device voice selection
- single Voice on/off toggle that persists global Voice mode, stops current speech/recording, and makes no Gemini voice calls while off; volume keys provide output silence without disabling voice
- **Fn+P** microphone shortcut from the image prompt or Chat text input (start/stop recording; requires Voice mode and a Gemini API key)
- device Chat keyboard support for Sym symbols, history scrolling with Up/Down, PageUp/PageDown, Home/End, and Tab focus navigation
- 12 curated chat personas: Neutral, Friendly, Tutor, Detective, Philosopher, Zen, Mythic Oracle, Roast Bot, Word Game Bot, Occam's Razor, Quanta (a deep quantum-physics persona), and Prompt Smith (an image-prompt editor)
- in-app clipboard: **Ctrl+C** on the Chat screen copies the last assistant reply; **Ctrl+V** pastes it into the Chat input or the image prompt box
- create, edit, delete, and select chat personas from the WebUI
- select the active Chat Persona from the device Settings screen
- start a new conversation, restore a previous conversation, continue a saved conversation, or delete a saved conversation
- regular Chatbot conversations are shared between the device and WebUI, while Game Bot sessions are shared separately in the detached Game Bot flow

**Chat history limits:** DaliCam keeps up to **10 saved sessions total** across regular Chatbot chats and Game Bot games, plus a configurable chat-history size limit (default **1 GB / 1024 MB**, set in WebUI **Settings → Storage & limits**; set 0 for no size cap). When either limit is exceeded, the oldest saved session/history is automatically removed so chat storage stays bounded. Regular chat sessions and game sessions use separate selected-session IDs in `chat/state.ini`. **Generated, captured, uploaded, and adventure images are never auto-deleted**; generated images in `generated/` have a configurable warning threshold (default 1024 MB), while Game Bot adventure illustrations in `adventures/` are not included in that generated-image counter.

### Device Chat / Game Bot screen controls

The on-device Chat and Game Bot screens share one toolbar and one conversation layout. The title bar shows **CHAT** in Chatbot Persona mode or **GAME BOT** in Game Bot mode.

Top toolbar controls (left to right):

- **IMG** — return to the image workflow (or press **Esc**)
- **GAME / CHAT** — switch between Chatbot Persona mode and Game Bot mode in place. In Chat mode the button caption reads **GAME**; in Game Bot mode it reads **CHAT**. Switching never changes or overwrites the selected Chat persona or regular conversation.
- **NEW** — start a fresh session for the current mode. In **CHAT** mode this creates a blank regular chat. In **GAME** mode this opens a **New Game** picker listing all presets; choosing one saves it as the last-selected game preset and starts a brand-new session while leaving the previous game saved. Classic text presets send their opening prompt, **Illustrated Adventure** shows its setup questionnaire, and **Photo Adventure / Portrait Story** open the camera capture flow.
- **PREV** — open the saved session list for the current mode: **Previous chats** lists only regular persona chats; **Previous games** lists saved games across all game presets and shows each game's preset name. Up/Down selects, Enter loads, and Esc closes. Loading a previous game switches the active Game Bot mode to that session's preset and continues it. Loading cancels current speech playback.
- **CLEAR** — asks for confirmation, deletes the current saved session, and starts fresh for the current mode (blank chat, new game, or Photo Adventure / Portrait Story camera capture).
- **VOICE** — toggles global Voice mode on/off and persists the setting; when off, Gemini transcription and TTS are not called for chat, and current recording/playback stops.
- **READ** — toggles persistent READ mode on/off: disables the screensaver and spoken replies, keeps voice input/transcription available, and pins the message view at the beginning of the newest assistant reply instead of auto-scrolling to the bottom. The same toggle is available globally with **Fn+2**.
- **FOCUS** — regular Chatbot-only Reading view toggle (hidden in Game Bot). Reading view hides the top toolbar and message list, shows only the latest assistant reply in a large top bubble, keeps the input field available, disables typewriter animation, and smoothly auto-scrolls using the **Read scroll** and **Scroll speed** settings. **Esc** returns to Standard view; Up/Down or Fn+L/M scroll manually.

Game Bot mode also keeps its own saved session selection in `chat/state.ini` (`selected_game_session_id`) separate from the regular Chatbot selection (`selected_session_id`).

Keyboard controls:

- **Fn+Z / Fn+C** (Fn+Left / Fn+Right) focus and cycle the top icons; **Tab** also cycles focus; **Enter** activates the focused icon. **READ** and **FOCUS** are the rightmost toolbar controls; **FOCUS** is hidden in Game Bot.
- In Reading view, **Esc** exits Reading view, **Up/Down** or **Fn+L/M** scrolls manually, and **Enter** sends a typed message.
- **Fn+3 / Fn+4** make Chatbot/Game Bot message text smaller/larger across Small, Medium, and Large sizes; the text input field keeps its normal size.
- **Fn+F / Fn+X** (or Up/Down, PageUp/PageDown, Home/End) scroll message history.
- In Game Bot chats with generated illustrations, scrolling highlights the image nearest the center of the message viewport. With an empty input, **Enter** opens that selected image full-screen.
- Inside the full-screen image viewer: **Fn+Z / Fn+C** or Left/Right/Up/Down moves previous/next through the current session's images; **Esc** or a tap closes the viewer back to the chat.
- **Esc** closes the history list, close-confirm dialogs, the paid-image confirmation, or the image viewer, or returns to the Image screen when no overlay is open.
- **NEW, CLEAR, and PREV** are disabled while a reply or image is being generated, while recording, or while transcribing. Explicit **Chat** (**Fn+B**), **Game Bot** (**Fn+I**), and the **GAME/CHAT** button cancel any in-flight reply and switch cleanly; Chat always opens regular Chatbot by default.

Clipboard shortcuts: **Ctrl+C** copies the last assistant reply in the current conversation to the in-app clipboard (or shows `No reply to copy`), **Ctrl+V** pastes the clipboard into the Chat/Game Bot input or the image prompt box, and **Ctrl+X** clears the image prompt box. The clipboard is in memory for the current app session.

### Remote capture

The WebUI includes a **Remote capture** button so you can take a photo without holding the device.

When clicked, it:

1. asks for confirmation
2. captures a photo on the device
3. saves it into the camera gallery
4. refreshes the WebUI so the new photo is available immediately

## Presets and models

### Supported image models

Current supported Gemini image models include:

- `gemini-nano-banana-2.1` — Nano Banana 2.1 (default)
- `gemini-3.1-flash-lite-image` — Gemini 3.1 Flash Lite Image
- `gemini-3-pro-image` — Gemini 3 Pro Image

Current OpenAI image models:

- `gpt-image-2.5-flare` — GPT Image 2.5 Flare (default)
- `gpt-image-2.5-sunburst` — GPT Image 2.5 Sunburst
- `gpt-image-2.6-flare` — GPT Image 2.6 Flare
- `gpt-image-2.6-sunburst` — GPT Image 2.6 Sunburst

Current Meta models:

- `muse-image-2.0` — Muse Image 2
- `muse-image-1.0` — Muse Image 1

Meta Online Listings requests automatically use `muse-spark-1.3` for image understanding and listing text.

### Supported video models

- `muse-video-2.0` — Meta Muse Video 2 (requires Meta API key)
- `gemini-omni-1.2-flash` — Gemini Omni 1.2 Flash (requires Gemini API key)

OpenAI video generation is not available yet.

### Supported chat models

- `gemini-3.5-flash-lite` — Gemini 3.5 Flash Lite (default Gemini chat model)
- `gemini-4-hydrogen` — Gemini 4 Hydrogen
- `gpt-6-luna` — OpenAI GPT-6 Luna (default OpenAI chat model)
- `gpt-5.6-luna` — OpenAI GPT-5.6 Luna
- `muse-spark-1.3` — Meta Muse Spark 1.3 (default Meta chat model)
- `muse-ember-1.1` — Meta Muse Ember 1.1
- `deepseek-flash` — DeepSeek Flash / V4.1 (default DeepSeek chat model)
- `deepseek-v4-pro` — DeepSeek V4 Pro (reasoning/research-style answers)

### Supported voice models

Voice mode requires a Gemini API key; text chat can still use any supported Chat provider.

- `gemini-transcribe-1` — Gemini Transcribe 1 (device speech-to-text)
- `gemini-3.8-flash-lite-tts` — Gemini 3.8 Flash-Lite TTS (device spoken replies)

### Included chat personas

- Neutral
- Friendly
- Tutor
- Detective
- Philosopher
- Zen
- Mythic Oracle
- Roast Bot
- Word Game Bot
- Occam's Razor
- Quanta
- Prompt Smith

Quanta is a quantum-physics persona that speaks in quantum-mechanical terms—state vectors, superposition, operators, entanglement, decoherence, quantum fields, and interpretations—while keeping answers rigorous and clearly separating established theory from open questions.

Prompt Smith is an image-prompt editor. Give it a rough idea or an existing prompt and it returns a single refined, paste-ready image prompt (no preamble or Markdown), keeping the subject you described and leaving the Image Style to the separate Image Style selector. If the idea is too vague to refine responsibly, it asks at most two short clarifying questions instead of guessing.

### Included image styles

The **Image Style** selector chooses the look or visual treatment for generated images. It is separate from the **Chat Persona**, which controls conversation style in the Chatbot.

Current image styles include:

- Salvador Dali
- Van Gogh
- Picasso
- Alex Grey
- M.C. Escher
- Vector Sheet

Style presets:

- Chinese Ink Wash
- Chinese Gongbi Painting
- Blue-Green Chinese Landscape
- Japanese Ukiyo-e
- Madhubani
- Warli Tribal Art
- Gond Art
- Mughal Miniature
- Persian Miniature
- Mexican Muralism
- Ndebele Art
- Australian Aboriginal Dot Painting

Reality Lab presets:

- Gravity Failure
- Broken Reflection
- Scale Anomaly
- Impossible Architecture
- Double Exposure
- Liquid Chrome
- Infrared Vision
- Glass Distortion
- Bioluminescence
- Alien Horizon
- Frozen Moment

The Image Style selector is available on both the device and the WebUI. The Chat Persona selector is in the device **Chat & Voice** settings group and in the WebUI Chatbot page.

## Storage layout

DaliCam stores app data under the user profile on the SD-backed filesystem by default.

Typical paths:

- `~/Pictures/DCIM/Camera/` — camera captures and the stock Camera app save location
- `~/.local/share/DaliCam/settings.ini` — saved settings, including chat history limit and generated-image warning threshold
- `~/.local/share/DaliCam/webui-auth.ini` — salted WebUI password hash (created after changing the default password)
- `~/.local/share/DaliCam/input/uploads/` — browser-uploaded images
- `~/.local/share/DaliCam/generated/` — Gemini/OpenAI/Meta output images (never auto-deleted)
- `~/.local/share/DaliCam/generated/.meta/` — lightweight generation metadata sidecars for new images
- `~/.local/share/DaliCam/adventures/` — Game Bot illustrations from Illustrated Adventure, Photo Adventure, and Portrait Story (never auto-deleted; not counted in the `generated/` warning threshold)
- `~/.local/share/DaliCam/adventures/.meta/` — adventure illustration metadata sidecars (prompt, provider, model, game preset, session reference)
- `~/.local/share/DaliCam/videos/` — downloaded video clips and `jobs.ini` job state
- `~/.local/share/DaliCam/temp/` — temporary render/voice/API files and derived thumbnail cache (`temp/thumbnails/`); cleanable from WebUI Storage settings
- `~/.local/share/DaliCam/logs/` — runtime logs (including `falcon-server.log` and `pixeljoy.log`)
- `~/.local/share/DaliCam/models/` — optional downloaded offline Falcon GGUF model
- `~/.local/share/DaliCam/autobot/memory.ini` — AutoBot memory, mood, wonders, and mirrored total Groq quota state
- `~/.local/share/DaliCam/autobot/quota.ini` — per-model Groq quota counters (used/limit/reset timers) for GPT-OSS 20B, GPT-OSS 120B, and QWEN3.8 27B
- `~/.local/share/DaliCam/autobot/history.ini` — AutoBot 12-thought history
- `~/.local/share/DaliCam/autobot/chat.ini` — AutoBot detached chat history and thread state
- `~/.local/share/DaliCam/autobot/trivia.ini` — AutoBot trivia score/streak/current question
- `~/.local/share/DaliCam/autobot/weather.ini` — cached NWS forecast/alerts for Mode 6 and NWS content
- `~/.local/share/DaliCam/listings/uploads/` — Online Listings item images
- `~/.local/share/DaliCam/listings/personalities.ini` — saved listing styles (file name kept for compatibility)
- `~/.local/share/DaliCam/listings/state.ini` — active listing image, custom instructions, and last draft
- `~/.local/share/DaliCam/chat/personalities.ini` — saved Chat Personas (file name kept for compatibility)
- `~/.local/share/DaliCam/chat/state.ini` — selected Chat Persona, active regular chat (`selected_session_id`), and active Game Bot session (`selected_game_session_id`)
- `~/.local/share/DaliCam/chat/sessions/` — saved Chatbot and Game Bot sessions (10 sessions total; configurable size cap, default 1 GB; oldest history auto-pruned). Game sessions store their `preset_id`, generated-image filenames and prompts, and Photo Adventure / Portrait Story `source_image` references to photos in the normal Camera/Uploads galleries.

## Installation

### Recommended: CardputerZero App Store

DaliCam is packaged for the CardputerZero App Store, with store metadata, screenshots, and asset paths kept in sync with the current release build so it is ready for upload.

### Developer install

If you are working from source, the repository includes the usual CardputerZero workflow build and deploy path.

Typical build:

```bash
cmake --workflow --preset cp0-cross-package
```

If your local CMake is older than the preset minimum, you will need a newer CMake release to run the package workflow. The aarch64 package bundles the prebuilt llama.cpp server runtime (`APP_LLAMA_CPP_VERSION`, default `b13735`) under `/usr/lib/dalicam/llama/`; configure downloads and caches the runtime archive under `.cache/llama.cpp-<version>/` when `APP_BUNDLE_FALCON_RUNTIME=ON`.

Typical deploy:

```bash
REMOTE_USER=pi REMOTE_HOST=192.168.1.10 ./deploy.sh
```

Adjust the target host and credentials for your device.

## Updates

DaliCam keeps user data outside the package itself, so normal package updates should preserve:

- saved settings, Chat Personas, WebUI password, and saved Chatbot/Game Bot sessions
- captured images (including Photo Adventure and Portrait Story starting photos)
- generated images and Game Bot adventure illustrations
- uploaded images (including WebUI Photo Adventure and Portrait Story starting photos)

If you want a full reset, remove the `~/.local/share/DaliCam/` data directory on the device.

## Project goals

The current direction is to keep DaliCam simple, device-first, and practical:

- the device should work stand-alone as much as possible
- the WebUI should mirror the device workflow instead of replacing it
- galleries should make it easy to compare camera, uploaded, and generated images
- the prompt workflow should stay quick and direct

## Future ideas

These are the next ideas being considered for later work:

- save multiple named custom image styles in the dropdown list
- more Image Style presets
- more listing style templates for different store styles
- better photo management tools
- ZIP download for selected galleries/images
- Video Gallery month/day grouping and thumbnails
- Streaming cloud Chatbot replies (Falcon offline chat already streams) and additional chat providers
- Ambient photo frame mode
- Timelapse capture
- Live preview tuning and configurable preview refresh cadence (deferred; live preview currently refreshes at 50 ms)
- Probably other things, maybe nothing. IF you see this then thanks.
- 

## Notes

- The preview on the device now uses a canvas/raw-buffer path, which fixed the mosaic-style rendering issue.
- The latest selected, captured, uploaded, or generated image remains available as the active thumbnail. When generating from a prompt, the confirmation always asks explicitly whether to **edit the current image (Y)** or **generate a new image without it (G)**; `N`/Esc cancels. The **Allow text-only generation** setting gates the new-image option.
- Generation may take up to about a minute depending on the selected model and provider.
- The WebUI is meant for testing, administration, and image management while still keeping the device usable on its own.
- Online Listings is browser-only; it uses the uploaded item image and the AI provider selected in DaliCam settings (Meta uses `muse-spark-1.3` for listing text). Optional DeepSeek listing mode overrides the provider for Online Listings only, using the DeepSeek API key/model and reasoning setting from its collapsible section.
- Video generation is WebUI-only and uses the provider selected in DaliCam settings: Meta `muse-video-2.0` or Gemini `gemini-omni-1.2-flash`; it does not add controls to the device UI. OpenAI video generation is not available yet.
- Chatbot text chat is available on both the device and WebUI. It uses the selected Chat provider (Gemini, OpenAI, Meta, or DeepSeek), matching API key, and chat model, shares bounded conversation history, and automatically prunes the oldest chat history after 10 saved sessions or the configurable chat-history size limit (default 1 GB). DeepSeek is chat-only and does not appear in the image provider selector.
- Device voice mode adds Gemini Transcribe 1 and Gemini 3.8 Flash-Lite TTS to the Chatbot, persists Voice mode/voice selection in `settings.ini`, supports 30 Gemini voices with chat-persona defaults and a global override, includes a single persisted Voice on/off toggle and Fn+P push-to-talk, and routes physical volume keys through `wpctl`. **Voice mode only works with a Gemini API key**, even when the text Chat provider is OpenAI, Meta, or DeepSeek.
- Device Settings can edit Gemini, OpenAI, and Meta provider API keys directly, plus the separate DeepSeek chat key. The WebUI remains easier for pasting long keys.
- Device builds enforce a single DaliCam instance with a per-user lock file so duplicate launches cannot process chat or voice requests twice.
- The device UI shows a progress overlay while generating images, and the WebUI keeps a clear generation status message with a disabled button until the request finishes.
- The WebUI uses a simple password login (default `dali`, changeable from the WebUI access card) with hashed password storage, HttpOnly session cookies, login throttling, and same-origin checks for POST requests.
- Tetris vs CPU is a separate on-device game screen (the Tetriminos screensaver remains a screensaver); its start level, speed, and controls are configured in the WebUI Games page and stored under `[games]` in `settings.ini`.
- Word Games & Stories use a separate Game Bot flow on both device and WebUI. Story sessions are tagged with their preset, shared between the device and WebUI, and launched from Settings → Word Games, the Fn+I hotkey, or the WebUI Games page. On the device, a **GAME / CHAT** top toggle switches between Chatbot Persona mode and Game Bot mode in place, the title bar shows **CHAT** or **GAME BOT**, the toolbar icons are labeled (IMG/GAME/NEW/PREV/CLEAR/VOICE), and the Game Bot **NEW** button opens a New Game preset picker while **PREV** lists saved games across all presets (regular **Previous chats** remains chat-only). On the WebUI, the Games page hosts a detached **Game Bot** panel with a preset dropdown, Play button, and its own chat input/messages; the Chatbot page shows only regular persona chats and sessions. Chat and game sessions also keep separate saved selections so the Chatbot selection is not overwritten when you play a game. Illustrated Adventure, Photo Adventure, and Portrait Story store generated images in the dedicated `adventures/` folder and WebUI **Adventure Gallery**, show inline images in Game Bot messages on both device and WebUI with tap/Enter full-screen viewing, require the existing **Allow text-only generation** setting plus the image provider key, warn/confirm paid image generation, and enforce one image per gameplay turn without automatic retries. Photo Adventure and Portrait Story also require a starting photo/portrait (device camera capture with use/retake/cancel confirmation returning to Game Bot, or WebUI upload), save the source image to the normal camera/uploads gallery rather than creating a new gallery, store a source reference in the session, and use the same original image as the reference every turn. Portrait Story uses the portrait as the main character reference and supports an optional setup request to keep the original outfit.
- Chat text size is stored as `[chat] font_size` in `settings.ini` (`small`, `medium`, or `large`; default `small`) and applies to all Chatbot and Game Bot message output on the device while leaving the message input font unchanged. **Fn+3** and **Fn+4** step down/up and persist the value; the same setting is available as **Chat font** under Settings → Chat & Voice.
- Chat colors are stored as `[chat] color_theme` in `settings.ini` (`default`, `sepia`, `slate`, or `sage`; default `default`) and apply universally to all Chatbot and Game Bot message bubbles and text. The same setting is available as **Chat theme** under Settings → Chat & Voice.
- Chat reading view settings persist under `[chat] reading_view`, `reading_scroll_mode` (`auto`, `restart`, or `manual`), and `reading_scroll_speed` (`slow`, `normal`, or `fast`) in `settings.ini`, and are also editable in Settings → Chat & Voice and the WebUI settings page.
- READ mode persists under `[ui] read_mode` in `settings.ini`. While enabled, it disables automatic and manual screensaver activation (without changing the selected screensaver mode), suppresses Gemini TTS playback for chat replies while leaving voice recording/transcription intact, and anchors the Chat/Game Bot message panel at the beginning of the newest assistant reply with manual scrolling still available. The `READ` toolbar icon and **Fn+2** share the same persisted toggle.
- The audio-reactive Scope, Matrix Green, Jitter Bot, and Story Bot screensavers use `parec` from `pulseaudio-utils` to monitor the default output sink and fall back to idle animation if audio is silent or unavailable. Screensaver mode and timeout apply globally on every screen, including Chat and Word Games. Press **Fn+1** to start the screensaver immediately; any regular key wakes it, while volume keys keep their volume/OSD behavior.
- Falcon offline chat runs a bundled `llama-server` on `127.0.0.1:9932` with a small context (`-c 768`), batch size `128`, ubatch `64`, and 3 CPU threads at reduced priority, then streams replies as they generate. The server stops when you leave the Falcon screen, on app exit, or automatically if DaliCam exits. A low-memory check and another-local-server check run before each start to avoid swap thrashing on the 352 MB device.
- The repository is MIT licensed.
- "Good artists copy; great artists steal”
