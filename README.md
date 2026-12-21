# DaliCam

DaliCam is a CardputerZero image, video, and chat workflow app for capturing photos, uploading test images, browsing galleries, generating new images with Gemini, OpenAI, and Meta models, and using a **Chatbot** on the device or in the WebUI. Text chat works with Gemini, OpenAI, Meta, or DeepSeek chat models; the device also supports optional voice input and spoken replies using Gemini transcription and Gemini TTS. **Voice mode requires a Gemini API key**, even when the text Chat provider uses OpenAI, Meta, or DeepSeek. DaliCam also includes a browser-based **Online Listings** workspace that turns an item photo into a copy-ready store listing, a **Video Editor / Video Gallery** powered by Meta Muse Video 2 or Gemini Omni 1.2 Flash using the provider selected in DaliCam settings, detached **Word Games & Stories** presets (Game Bot on the device and WebUI Games page), and a playable **Tetris vs CPU** game on the device.

It is designed to run **stand-alone on the device first**, with a WebUI companion on port `8080` for settings, gallery browsing, uploads, remote capture, and Online Listings.

## What DaliCam does

DaliCam currently provides:

- camera capture on the device, saved to the stock Camera gallery path
- on-device image preview using a canvas/raw-buffer render path
- prompt-driven image generation and editing
- **Image Style** preset selection (artist, cultural-style, and Reality Lab looks), including a custom style workflow
- model selection for Gemini, OpenAI, and Meta image models
- galleries for camera photos, generated images, and uploads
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
- **Word Games & Stories** presets in a detached **Game Bot** mode on the device and WebUI Games page, including **Illustrated Adventure** and **Photo Adventure** (one AI-generated illustration per gameplay turn; Photo Adventure anchors the adventure to a captured or uploaded starting photo), with a collapsed **Word Games** settings group and **Fn+I** shortcut for the last selected game
- 5-button device toolbar (**AI**, **Photos**, **Settings**, **Capture**, **Chat**) for switching between image and chat workflows
- QR code overlay in device settings for WebUI access, the eBay store, YouTube channel, and GitHub repository
- idle screensaver with selectable timeout, AI Gallery slideshow, live Camera preview, Mixed (Camera + AI) mode, and procedural Scope, Rain, Orbit, Pulse, CRT, Tetriminos, Plasma, and Fractal animations; **Scope** is audio-reactive using the device output monitor, and Chatbot screens default to a 10-second audio-reactive Scope with animated eyes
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

- a compact top toolbar over the preview with **AI**, **Photos**, **Settings**, **Capture**, and **Chat** buttons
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

- **API Keys** — collapsible group for Provider, API key, and Model (summary shows provider and whether a key is set)
- **Chat & Voice** — collapsible group for Chat provider/model, DeepSeek key, Chat persona, Voice mode, and Voice
- **Provider** — Gemini, OpenAI, or Meta
- **API key** — for the selected provider (Gemini, OpenAI, or Meta); each provider keeps its own saved key
- **Model** — for the selected provider
- **Chat provider** — Gemini, OpenAI, Meta, or DeepSeek (chat-only; DeepSeek is not an image provider)
- **Chat model** — text model used by the Chatbot for the selected chat provider
- **DeepSeek key** — DeepSeek API key for chat only (chat-only provider; separate from image providers)
- **Image Style** — image generation style preset (what the image should look like)
- **Chat Persona** — conversational persona used by the Chatbot (how it should talk)
- **FX Filter** — default live camera filter (Original, Solarize, Neon Edge, Thermal, Comic, Game Boy, VHS, Glitch, Noir, Bloom)
- **Voice mode** — Off/On for on-device voice input and spoken replies (**requires a Gemini API key**)
- **Voice** — Auto (chat persona voice) or one of 30 Gemini voice names (Gemini key required)
- **Screensaver** — Off, AI, Camera, Mixed, Scope, Rain, Orbit, Pulse, CRT, Tetriminos, Plasma, or Fractal. **Off** disables all screensavers, including the Chatbot idle Scope.
- **Timeout** — 30 seconds through 3 minutes in 30-second steps
- **WebUI QR** — shows the WebUI URL and password status; opens the QR overlay with the WebUI QR code
- **QR Codes** — opens a full-screen overlay with QR codes for the WebUI, eBay store, YouTube channel, and GitHub repository, plus the WebUI password hint
- **Word Games** — collapsed group for choosing a preset game (Brutal Survival, Relaxing Mystery, Detective Case, or Word Duel) and launching it with **Play**, **Enter**, or **Fn+I**
- **Games** — opens **Tetris vs CPU** (also available with the **Fn+U** global hotkey)

Up/Down moves between rows (skipping collapsed sections), Enter/Right opens a section or opens QR codes, Left collapses a section, Left/Right changes values, typing edits the active API or DeepSeek key, Backspace deletes characters, Enter saves on normal rows, and Esc returns. Global device hotkeys: **Fn+B** opens Chatbot, **Fn+E** opens Settings, **Fn+A** opens the AI Gallery, **Fn+W** opens the Photo/Capture Gallery, **Fn+O** opens camera capture, **Fn+Q** opens the WebUI QR popup, **Fn+H** toggles context-sensitive shortcut help, **Fn+P** toggles voice recording, **Fn+J** takes a screenshot, **Fn+S/Fn+D** adjust volume, **Fn+U** opens the Games screen, **Fn+I** opens the selected Word Game, and **Fn+K** remains the Home key. Select **QR Codes** and press Enter/Right (or click it) to open the QR overlay; press Esc/Back or click the backdrop to close it. Use **Chat** on the main toolbar to toggle into the on-device Chatbot screen; the Chatbot/Game Bot screen has a compact top icon row with tiny labels: **IMG** (or Esc) returns to the image workflow, **GAME / CHAT** switches live between Chatbot Persona mode and Game Bot mode, **NEW** starts a fresh chat or game session, **PREV** opens the saved list for the current mode to switch conversations, **CLEAR** deletes the current conversation after confirmation, and **VOICE** toggles voice replies. The top-bar status shows **CHAT** or **GAME BOT** so the active mode is always visible. Use **Fn+Z / Fn+C** (Fn+Left / Fn+Right) to focus and cycle the top icons, **Enter** to activate one, **Fn+F / Fn+X** to scroll messages, and **Fn+P** to toggle microphone recording when Voice mode is on. **Fn+P** starts and stops microphone recording directly from any natural-language text window (the image prompt box or Chat text input); when recording in Chat, stopping automatically transcribes, sends the message, and speaks the reply.

### Games

**Tetris vs CPU** is a separate playable game screen, not a screensaver. Launch it from **Settings → Games → Tetris vs CPU** or with the global **Fn+U** hotkey. You and the computer each play a 10×20 board at the same time; the goal is to clear more lines than the CPU. The game is endless and runs until you exit with Esc or a board tops out (Enter restarts after a top-out). Levels advance every 10 lines and cap at **level 15**. Speed increases slowly with level.

Before starting, the device start menu lets you choose the starting level (1–15) and game speed (Slow, Normal, or Fast). Use Up/Down (or W/S) to select a setting, Left/Right (or A/D) to change it, Enter to start, and Esc to exit. The game includes a ghost piece, Hold, 7-bag randomizer, wall kicks, and T-spin detection. Default controls are **A/D** move left/right, **S** soft drop, **Space** hard drop, **W/Q** rotate clockwise/counter-clockwise, and **C** hold. Hold left/right or soft drop to repeat the movement. The computer opponent uses a simple line-clearing AI and the same speed settings.

Controls and start-menu defaults can be changed in the WebUI **Games** page; the device start menu also lets you adjust them for each game. Game settings are stored in the `[games]` section of `settings.ini`.

### Word Games & Stories

Word Games & Stories are preset game-master prompts that use the same text chat readout, input, voice, and saved-conversation flow as the normal Chatbot. They are intentionally kept out of the main toolbar and collapsed in Settings so they stay out of the way. Six presets are included:

- **Brutal Survival** — a hard, consequence-driven choose-your-own-adventure where bad choices can end the run
- **Relaxing Mystery** — a calm, curious exploration of a strange world with no fail state
- **Detective Case** — a fair-play mystery with clues, suspects, and a solution you can deduce
- **Word Duel** — a brisk, fair word-chain game with strict rules and scoring
- **Illustrated Adventure** — a choose-your-own AI adventure with one generated illustration per gameplay turn
- **Photo Adventure** — the same illustrated adventure flow anchored to a starting photo captured on the device or uploaded in the WebUI

On the device, open **Settings → Word Games**, expand the group, choose **Game**, and press **Play** (or press **Enter** on the Play row). The selected game is saved in `word_game_preset` under `[games]` in `settings.ini`. Press **Fn+I** from any screen to open the last selected word game directly, or tap the **GAME / CHAT** top toggle to switch between Chatbot Persona mode and Game Bot mode without leaving the screen. The top-bar status shows **CHAT** or **GAME BOT**; **PREV** lists only saved sessions for the current mode (**Previous chats** or **Previous games**), so regular chats and story sessions do not mix. Chatbot and game sessions keep separate selections in `chat/state.ini`, so switching to Game Bot never overwrites or hijacks your Chatbot persona or selected conversation. Toggling into an empty game mode shows a start hint without auto-sending; **NEW** starts a fresh game and sends its opening prompt, while **NEW** in Chat mode starts a blank regular chat. To return to ordinary chat, use **Fn+B** or the **CHAT** toggle. The **Word Game Bot** entry under **Chat → Personas** is a separate regular chatbot personality; the story presets above live under **Settings → Word Games** and on the WebUI **Games** page.

**Illustrated Adventure** starts with a short Game Bot questionnaire asking for genre, difficulty, and optional setting/character/item, and generates **at most one image per gameplay reply** using the image generation provider/model from Settings. The setup questionnaire itself does not generate an image. Each image prompt is produced by the adventure reply, with no Image Style preset forced; the game can be detective, horror, space travel, fantasy, survival, or anything the user describes. On the device, the image confirmation dialog names the image provider/model and warns that each turn generates one paid image; **Enter** continues and **Esc** cancels. Compact inline thumbnails (with a **VIEW** badge) remain in the Game Bot chat list so the chat layout stays small; tapping a thumbnail opens it full-screen. While scrolling, the image nearest the center of the message viewport gets a highlighted border; with an empty input, **Enter** opens that selected image full-screen. In the full-screen viewer, **Fn+Z / Fn+C** (or Left/Right, Up/Down) moves to the previous/next image in the session, and **Esc** or a tap closes the viewer back to the chat. Images are saved to `adventures/` (alongside `generated/`, `input/`, and `temp/`) and are never auto-retried if generation fails. Illustrated Adventure requires the existing **Allow text-only generation** setting and the selected image provider API key. The WebUI shows approximate image cost notes (**Meta ~$0.01/image**, **Gemini ~$0.02–$0.04/image**, **OpenAI ~$0.04+/image**) and asks for confirmation; these are approximate only and users should verify current provider pricing.

**Photo Adventure** requires a starting photo before the setup questionnaire. On the device, starting a new Photo Adventure opens the normal camera preview; once captured, the frozen preview is shown with **Use this photo? Y = use / N = retake / Esc = cancel**. Confirming saves the photo to the normal camera gallery and returns automatically to Game Bot with the photo attached and the questionnaire ready. The photo is not shown again in the chat and no new gallery is created; the session stores a reference to the captured camera photo. On the WebUI, the Game Bot panel shows a **Starting photo** upload control and preview; **Play new game** stays disabled until a photo is uploaded, and the uploaded image is saved in the normal uploads gallery. Every gameplay turn uses the same original starting photo as the image reference, with instructions to preserve its setting, main subject, architecture, lighting, color palette, and atmosphere as much as possible, while still generating exactly one image per turn. The survey includes an optional question to describe the photo or what should stay consistent so the text game master can reference the scene. If the starting photo is later missing, the game reports it clearly instead of generating unattached images.

On the WebUI, open **Games** and use the detached **Game Bot** panel. Pick a game or story from the preset dropdown, then press **Play new game** to create a fresh story session and send its opening prompt, or continue the saved session shown in the panel. Game Bot uses its own preset, messages, and selection and never redirects to or modifies Chatbot; the WebUI Chatbot page now shows only regular persona chats. Illustrated Adventure replies show generated images inline in the Game Bot messages, and a separate **Adventure Gallery** page (`/adventures`) lists the saved images with their prompts and provider/model metadata. The selected Game Bot preset is still the one used by the device **Fn+I** shortcut, and game sessions remain shared with the device Game Bot mode.

### Screensaver

When DaliCam is idle for the configured timeout, the screensaver activates and consumes the next regular key press or click to wake (the Fn+S / Fn+D volume keys still adjust volume and show the volume OSD while it is showing without dismissing it). Screensaver activation is paused during live camera preview/capture, and the idle timer starts fresh after leaving the camera. In **AI** mode, DaliCam displays images from the AI Gallery full-screen with aspect ratio preserved and advances every 30 seconds. If there are no AI images yet, it shows a clean fallback message. **Camera** shows the live camera preview (using the selected FX Filter) scaled to 320×170 and reports if the camera is unavailable. **Mixed** alternates 15 seconds of live Camera with 15 seconds of AI Gallery slides; if the camera cannot start, it falls back to the AI slideshow. **Scope**, **Rain**, **Orbit**, **Pulse**, **CRT**, **Tetriminos**, **Plasma**, and **Fractal** are animated procedural screensavers rendered at 320×170. **Tetriminos** runs a self-playing retro falling-block animation with colored blocks, line clears, a next-piece preview, and a lines counter. **Plasma** is a slow-moving, full-screen multicolor plasma field with soft drifting waves. **Fractal** slowly zooms into the Mandelbrot set with smoothed coloring.

**Scope** is audio-reactive: while it is active, DaliCam monitors the default audio output with `parec` and draws the live waveform when the device is playing sound (including spoken chat replies), falling back to the animated Scope waves when silent. The audio monitor starts only while Scope is showing and stops when the screensaver wakes. In **Chat** and **Word Games** screens, the idle screensaver defaults to Scope after about **10 seconds** regardless of the normally selected screensaver mode, and adds a pair of animated eyes that blink and react while audio is playing. Any regular key wakes the chat Scope as usual, while volume keys keep their volume behavior; selecting **Screensaver → Off** disables all screensavers, including the Chatbot Scope. Standalone Scope remains selectable without the eyes.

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
- latest image preview
- **Chatbot** button for the text chat workspace and device voice settings
- collapsible **API keys & models**, **Custom image style**, **Storage & limits**, and **WebUI access** sections
- **Storage cleanup** controls for thumbnail cache and temporary files
- **Online Listings** button for the separate listing workspace
- **Games** button for Tetris settings/key remapping and Word Games & Stories presets

### WebUI Games page

Open **Games** from the top navigation on the Home page (or `/games`). This page is the hub for games and currently includes:

- **Game Bot** field for **Brutal Survival**, **Relaxing Mystery**, **Detective Case**, **Word Duel**, **Illustrated Adventure**, and **Photo Adventure**: choose a game or story from the preset dropdown and press **Play new game** to start a fresh session. Game Bot displays its own messages and input directly on the Games page, is completely detached from Chatbot, and updates the last selected word game preset for the device **Fn+I** shortcut. Illustrated Adventure and Photo Adventure show an image-provider/model/cost warning and confirmation, display one generated image per gameplay turn inline, and link to the separate **Adventure Gallery** (`/adventures`). Photo Adventure additionally requires a starting photo upload before Play, uses that same photo as the visual reference on every turn, and saves the uploaded source photo in the normal Uploads gallery.
- **Tetris vs CPU** device game settings are collapsed under a **Tetris vs CPU settings** section:
  - **Starting level (1–15)** and **Game speed** (Slow, Normal, Fast) become the defaults shown in the device start menu.
  - The collapsible **Controls (remap keys)** section lets you remap Move left, Move right, Soft drop, Hard drop, Rotate clockwise, Rotate counter-clockwise, and Hold piece to different letters, digits, or special keys (Space, arrows, Enter, Tab). Each action must use a different key.
  - Changes save to the `[games]` section of `settings.ini`.
- **Adventure Gallery** link for browsing images generated by Illustrated Adventure, saved in the dedicated `adventures/` folder.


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

There are three gallery pages:

- Camera gallery
- Generated gallery
- Uploads gallery

Each gallery shows the latest/selected image with its date at the top, then a compact **month → day** browser:

- months are collapsible and the newest month is open by default
- a **Jump to month** dropdown gives quick access to older months
- each month lists day rows with a cover thumbnail, image count, and latest time
- clicking a day opens the day view with only that date’s image thumbnails
- day view includes **All dates**, **Newer**, and **Older** navigation
- thumbnails are cached resized PNGs served from `/thumb/` instead of full-resolution files
- **lightbox viewer**: click a thumbnail to open it full-size with previous/next buttons, arrow-key navigation, Esc to close, metadata, open raw, download, and delete
- **multi-select bulk actions** in day view: select all/clear, download selected images individually, or bulk delete selected images
- open months, scroll position, and selected files are preserved across auto-refresh/navigation
- the device gallery footer shows date/time and position (for example `AI • Dec 17 15:00 • 12/47`) and `Z/C` jumps between days
- generated images save lightweight metadata (raw prompt, provider, model, Image Style, source image, timestamp) in `.meta/`
- the preview card, thumbnail cards, and lightbox show generation metadata when available
- **Remix**: opens the prompt/source in the WebUI with the original prompt loaded; adjust prompt/Image Style/model and Generate. On the device gallery, press `R` to load the image’s prompt and use the image as the next source.

Each image card includes:

- a cached thumbnail that opens the lightbox/raw image
- the file name
- the date and time it was saved
- **Select for editing**
- **Remix**
- **Open raw**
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
- an optional reference image selected from the Camera, Generated, or Uploads galleries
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

The Chat screen uses a single **Voice** toggle instead of separate Talk/Mute controls. When Voice is on, **Fn+P** records a short clip with the device microphone, stops, transcribes, sends the text message, and speaks the reply. Toggling Voice off persists the global Voice mode setting to **Off**, stops current recording/playback, and prevents Gemini transcription and TTS calls for replies. There is no separate mute control; use **Fn+S / Fn+D** volume keys if you want to silence output while leaving Voice mode enabled.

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
- one shared conversation history between the device and WebUI

**Chat history limits:** DaliCam keeps up to **10 saved chat sessions** and a configurable chat-history size limit (default **1 GB / 1024 MB**, set in WebUI **Settings → Storage & limits**; set 0 for no size cap). When either limit is exceeded, the oldest chat history/session is automatically removed so chat storage stays bounded. **Generated and captured images are never auto-deleted**; generated images have a configurable warning threshold instead (default 1024 MB).

### Device Chat screen controls

The on-device Chat screen keeps the persona/model header on the right and uses small icon buttons on the left:

- **Image** — return to the image workflow
- **New Chat** — start a fresh saved conversation while keeping previous chats in history
- **Clear Chat** — asks for confirmation, deletes the current saved conversation, and starts a blank chat
- **Previous Chats** — opens a collapsible dropdown list of saved conversations (shared with the WebUI); Up/Down selects, Enter loads, Esc closes. Loading cancels any current speech playback first.
- **Voice** — toggles global Voice mode on/off and persists the setting; when off, Gemini transcription and TTS are not called for chat, and current recording/playback stops

Keyboard controls: **Fn+Z / Fn+C** (Fn+Left / Fn+Right) focus and cycle the top icons, **Enter** activates the focused icon, **Fn+F / Fn+X** scroll message history, **Tab** also cycles focus, and **Esc** closes the history list, closes the image viewer, or returns to Images. With an empty Chat/Game Bot input and at least one generated image, **Enter** opens the selected inline image full-screen; inside the viewer, **Fn+Z / Fn+C** moves between images and **Esc** returns to the chat. **New Chat, Clear Chat, and Previous Chats are disabled while a DeepSeek reply is in progress or while recording/transcribing.**

Clipboard shortcuts: **Ctrl+C** copies the last assistant reply in the current conversation to the in-app clipboard (or shows `No reply to copy`), and **Ctrl+V** pastes the clipboard into the Chat input. The clipboard is in memory for the current app session; switch to the Image screen and press **Ctrl+V** to paste the copied reply into the image prompt, and **Ctrl+X** to clear the image prompt.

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
- `~/.local/share/DaliCam/videos/` — downloaded video clips and `jobs.ini` job state
- `~/.local/share/DaliCam/temp/` — temporary render/voice/API files and derived thumbnail cache (`temp/thumbnails/`); cleanable from WebUI Storage settings
- `~/.local/share/DaliCam/logs/` — runtime logs
- `~/.local/share/DaliCam/listings/uploads/` — Online Listings item images
- `~/.local/share/DaliCam/listings/personalities.ini` — saved listing styles (file name kept for compatibility)
- `~/.local/share/DaliCam/listings/state.ini` — active listing image, custom instructions, and last draft
- `~/.local/share/DaliCam/chat/personalities.ini` — saved Chat Personas (file name kept for compatibility)
- `~/.local/share/DaliCam/chat/state.ini` — selected Chat Persona and active conversation
- `~/.local/share/DaliCam/chat/sessions/` — saved Chatbot conversations (10 sessions; configurable size cap, default 1 GB; oldest history auto-pruned)

## Installation

### Recommended: CardputerZero App Store

DaliCam is packaged for the CardputerZero App Store, with store metadata, screenshots, and asset paths kept in sync with the current release build so it is ready for upload.

### Developer install

If you are working from source, the repository includes the usual CardputerZero workflow build and deploy path.

Typical build:

```bash
cmake --workflow --preset cp0-cross-package
```

If your local CMake is older than the preset minimum, you will need a newer CMake release to run the package workflow.

Typical deploy:

```bash
REMOTE_USER=pi REMOTE_HOST=192.168.1.10 ./deploy.sh
```

Adjust the target host and credentials for your device.

## Updates

DaliCam keeps user data outside the package itself, so normal package updates should preserve:

- saved settings and WebUI password
- captured images
- generated images
- uploaded images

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
- Streaming Chatbot replies and additional chat providers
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
- Word Games & Stories use a separate Game Bot flow on both device and WebUI. Story sessions are tagged with their preset, shared between the device and WebUI, and launched from Settings → Word Games, the Fn+I hotkey, or the WebUI Games page. On the device, a **GAME / CHAT** top toggle switches between Chatbot Persona mode and Game Bot mode in place, the title bar shows **CHAT** or **GAME BOT**, the toolbar icons are labeled (IMG/GAME/NEW/PREV/CLEAR/VOICE), and Previous Chats/Previous Games filters saved sessions by mode. On the WebUI, the Games page hosts a detached **Game Bot** panel with a preset dropdown, Play button, and its own chat input/messages; the Chatbot page shows only regular persona chats and sessions. Chat and game sessions also keep separate saved selections so the Chatbot selection is not overwritten when you play a game. Illustrated Adventure and Photo Adventure store generated images in the dedicated `adventures/` folder and WebUI **Adventure Gallery**, show inline images in Game Bot messages on both device and WebUI with tap/Enter full-screen viewing, require the existing **Allow text-only generation** setting plus the image provider key, warn/confirm paid image generation, and enforce one image per gameplay turn without automatic retries. Photo Adventure also requires a starting photo (device camera capture with use/retake/cancel confirmation returning to Game Bot, or WebUI upload), saves the source photo to the normal camera/uploads gallery rather than creating a new gallery, stores a source reference in the session, and uses the same original photo as the reference image for every turn.
- The audio-reactive Scope screensaver uses `parec` from `pulseaudio-utils` to monitor the default output sink and falls back to animated waves if audio is silent or unavailable. In Chat and Word Games, Scope with animated eyes activates after about 10 seconds unless Screensaver is set to Off. Any regular key wakes it; volume keys keep their volume/OSD behavior.
- The repository is MIT licensed.
- "Good artists copy; great artists steal”
