# cardputer-grok

A proof of concept for running Grok and Grok Bot on an ESP32. This build is a terminal on the [M5Stack Cardputer-ADV](https://docs.m5stack.com/en/core/Cardputer-Adv) (ESP32-S3). It is groundwork for a future charm, a small wearable or pocket companion. It is a working prototype, not a product.

Grok Bot is an assistant app. The home screen is bot mode. Type a line and press Enter, or hold **opt**, speak, release, then Enter. The device POSTs the task to a Grok Bot routine webhook. The routine does the work and publishes the reply to an ntfy topic. The Cardputer picks that up and can chime, and optionally speak it.

Grok chat is the other screen (`/grok`). By default (`"mode": "account"`) it uses the same routine webhook as a task, so text chat does not need an xAI API key. Set `"mode": "api"` and add a key to stream from the public API instead. Push-to-talk and spoken replies need an xAI API key in either mode.

This is an independent hobby project. It uses xAI's public API and Grok Bot's documented routine webhooks. It is not affiliated with, endorsed by, or maintained by xAI.

## Screenshots

<!-- ![Cardputer-ADV](docs/screenshots/device.gif) -->

Device photos or a GIF belong in `docs/screenshots/`. Uncomment the line above once a file is there.

## What it does

- Retro terminal on the 240×135 panel: monospace text, a prompt, a blinking cursor, scrollback, and a status bar (Wi-Fi, battery, mode, pending tasks, volume).
- **Bot mode** (default). One line, then Enter. That is the whole typed path.
- **Push-to-talk** for bot mode and Grok mode. Hold **opt**, speak, release. The transcript lands in the prompt. Enter sends it, Esc drops it. You can edit it first.
- **Grok mode** (`/grok`). In account mode, the same webhook and an ntfy reply, with a short rolling history and no token stream. In api mode, streamed chat against the public API.
- **Sound.** Key click, sent, and reply chimes, each toggleable. Volume from the keyboard, shown in the status bar, saved across reboots. The same playback path feeds the speaker and the 3.5 mm jack. Optional speech uses xAI text-to-speech and is off until `/voice on`.
- Config and secrets live on the microSD card. Nothing secret is in this repository, and the firmware does not print secrets on serial.

## Architecture

Two layers, on purpose.

`src/logic` and `src/pipeline` are the portable round trip: parse config, parse commands, parse SSE and ntfy, match a reply to a request id, open one TLS connection, POST the webhook, poll ntfy, stream speech-to-text, and pull PCM for speech. They do not include the display, the keyboard, or the codec.

`src/cardputer` is the ADV: the terminal, the TCA8418 keyboard, the ES8311 microphone and speaker. A later charm, a small wearable or pocket companion, would replace `src/cardputer` and keep calling `net_start`, `net_push_mic`, `net_submit_task`, and `net_take_pcm`. The pipeline has no display or keyboard types, so that board can stay screenless.

```mermaid
sequenceDiagram
  participant You
  participant Card as Cardputer
  participant STT as xAI STT
  participant Hook as Routine webhook
  participant Bot as Grok Bot run
  participant Ntfy as ntfy
  participant TTS as xAI TTS

  You->>Card: type, or hold opt and speak
  Card->>STT: PCM, only when an API key is set
  STT-->>Card: transcript
  You->>Card: Enter
  Card->>Hook: POST id, kind task, text, source
  Hook->>Bot: run starts (HTTP 200 means accepted, not finished)
  Bot->>Ntfy: POST id and text
  Card->>Ntfy: poll every 15s while waiting
  Ntfy-->>Card: reply, matched on id
  Card->>TTS: PCM, only when an API key is set
  TTS-->>Card: play on speaker or headphones
```

`/grok` in the default account mode uses that same webhook, with `"kind":"chat"` and the last four history messages as `context`, then waits for the ntfy reply. There is no token streaming. A spinner stays on the status line until the reply arrives.

```mermaid
sequenceDiagram
  participant You
  participant Card as Cardputer
  participant Hook as Routine webhook
  participant Bot as Grok Bot run
  participant Ntfy as ntfy

  You->>Card: /grok, then a line
  Card->>Hook: POST {"id","kind":"chat","text","context"}
  Hook->>Bot: run starts
  Bot->>Ntfy: POST {"id","text"}
  Ntfy-->>Card: reply drawn in full when it arrives
```

`"mode": "api"` keeps the direct stream instead:

```mermaid
sequenceDiagram
  participant You
  participant Card as Cardputer
  participant API as api.x.ai

  You->>Card: /grok, then a line
  Card->>API: POST /v1/chat/completions, stream true
  API-->>Card: SSE deltas, drawn as they arrive
```

The network runs on its own task. The keyboard and the screen keep working while a bot reply takes tens of seconds. Only one TLS connection is open at a time: this chip has no PSRAM, and a second handshake can run the heap out.

## Hardware

From the [Cardputer-ADV docs](https://docs.m5stack.com/en/core/Cardputer-Adv) and the [schematic](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1178/Sch_M5CardputerAdv_v1.0_2025_06_20_17_19_58.pdf):

| | |
| --- | --- |
| Module | Stamp-S3A, ESP32-S3FN8, 8 MB flash, no PSRAM |
| Display | ST7789V2, 1.14", 240×135 |
| Keyboard | 56 keys, TCA8418 on I2C G8/G9, interrupt G11 |
| Audio | ES8311 codec, MEMS mic, NS4150B amp, 1 W speaker, 3.5 mm jack |
| Storage | microSD on SPI: CS G12, MOSI G14, CLK G40, MISO G39 |
| Motion | BMI270 (not used) |
| Battery | ADC on G10, through a 1/2 divider |

The original Cardputer is a different board: a GPIO key matrix and a different mic. This firmware is for the ADV.

M5Stack's own PlatformIO snippet is what this project uses: `espressif32@6.7.0`, board `esp32-s3-devkitc-1`, Arduino. The resolved board is the N8 (8 MB quad flash, no PSRAM). `BOARD_HAS_PSRAM` is not set.

[M5Cardputer 1.1.1](https://github.com/m5stack/M5Cardputer) does support this hardware. `Keyboard_Class::begin()` picks `TCA8418KeyboardReader` when `M5.getBoard()` is `board_M5CardputerADV`. Audio goes through M5Unified 0.2.29: `_speaker_enabled_cb_cardputer_adv` and `_microphone_enabled_cb_cardputer_adv` program the ES8311, including headphone-driver register `0x13`. Battery percent uses M5Unified's GPIO10 reading with the ×2 divider. There was no reason to drop down to ESP-IDF.

That 1.1.1 keyboard API reports Fn, Opt, Enter, and backspace (`del`). It does not report the arrow legends. The firmware reads those from the key coordinates, which match the caps: Fn and backtick is Esc, Fn+`;` is volume up, Fn+`.` is volume down, Fn+`,` scrolls back, Fn+`/` scrolls forward.

### Speaker and headphone jack

Playback is one I2S stream into the ES8311. On the schematic, ES8311 `OUTP` (net `DAC_P`) feeds the NS4150B and the PJ-342 jack. `HP_DET` turns the amp off through a 2N7002 when a plug is inserted, which is the behavior M5Stack documents: headphones disable the speaker amp. The codec headphone driver stays enabled, so the same samples should be heard in the speaker or in the jack. This was checked against the schematic and the M5Unified register write. The typed account-mode path has been run on a Cardputer-ADV. The jack itself has not been listened to.

Chimes are short square waves. They do not use the network. Speech is optional and off by default.

## Build and flash

```bash
pio run -e cardputer-adv
pio test -e native
pio run -e cardputer-adv -t upload
pio device monitor
```

Download mode, from M5Stack: power switch **OFF**, hold **G0**, plug in USB-C, release G0 after the board powers. Then upload.

`pio test -e native` compiles the parsers on the host. It does not need the board. GitHub Actions runs that test, builds the firmware, and uploads an artifact named `cardputer-grok-<version>` whose file is `cardputer-grok-<version>.bin`. The version string is `kFirmwareVersion` in `src/logic/budget.h` (currently `0.1.0`).

There is no GitHub Release. Download the bin from a successful run on the [Actions tab](https://github.com/hypernova256/cardputer-grok/actions), or with:

```bash
gh run download -R hypernova256/cardputer-grok -n cardputer-grok-<version>
```

`gh run download -R hypernova256/cardputer-grok` takes the latest artifact. Actions artifacts expire. When a `v*` tag is pushed, the workflow attaches that bin to a GitHub Release. That release asset is the stable URL for an M5Launcher Favorite. Tagged releases will come later. None is published.

Turn speech off at compile time with `-DCARDPUTER_GROK_ENABLE_TTS=0` in `platformio.ini` if a build or a heap trace says the PCM path is too tight. Chimes stay either way.

The image Launcher installs is `.pio/build/cardputer-adv/firmware.bin`. It is only the application. It does not contain a partition table, OTA data, SPIFFS, or LittleFS. `default_8MB.csv` in `platformio.ini` is used when you flash over USB. Launcher ignores it and creates or picks the app slot itself. Config stays at `/cardputer-grok/config.json` on the SD card. Volume and chime toggles are in `/cardputer-grok/prefs.json` on that same card.

## Install with M5Launcher

This is separate from the USB steps above. [M5Launcher](https://github.com/bmorcelli/Launcher) installs an app by copying a `.bin` onto the SD card and choosing Install. It accepts PlatformIO's app binary and creates or chooses the app partition itself.

Get `cardputer-grok-<version>.bin` from the Actions artifact above. No release has been published, including `v0.1.0`.

1. Format the card FAT32 with an MBR partition table.
2. Copy `cardputer-grok-<version>.bin` onto the card. The same card holds `/cardputer-grok/config.json`.
3. Boot Launcher. Open **SD**, select the file, choose **Install**. Or upload it from Launcher's web UI (WUI).
4. The current CI image is 1,218,208 bytes (about 1.16 MiB). Launcher needs a free slot at least that large. Partitions are 64 KB aligned, so a 1280 KB slot (0x140000) still has about 90 KB free. Cardputer flash leaves about 6.5 MB for apps, so this is a small slot next to something like Bruce.

USB flashing with `pio run -t upload` is still there if you want it. Download mode: power switch **OFF**, hold **G0**, plug in USB-C, release G0 after the board powers.

## Config

Copy `config.example.json` to the card as `/cardputer-grok/config.json`. FAT32. No real keys in git; `.gitignore` ignores `config.json` and `prefs.json`.

```json
{
  "mode": "account",
  "wifi": [
    {"ssid": "home", "password": "PASTE_WIFI_PASSWORD"}
  ],
  "xai_api_key": "",
  "model": "grok-4.7",
  "stt_language": "en",
  "tts_voice": "eve",
  "tts_language": "en",
  "webhook_url": "https://example.com/your-routine-webhook",
  "webhook_header_name": "Authorization",
  "webhook_header_value": "Bearer PASTE_THE_SENDER_KEY",
  "ntfy_base_url": "https://ntfy.sh",
  "ntfy_topic": "cg-PASTE_openssl_rand_hex_16",
  "ntfy_token": ""
}
```

`mode` is `account` (the default) or `api`. Account mode sends tasks and `/grok` through the routine webhook and does not need `xai_api_key` for text. `"mode": "api"` streams `/grok` from `api.x.ai` and refuses to send until the key is set (`api mode needs an xAI API key`). With no key, push-to-talk and spoken replies stay off and the device shows `voice needs an xAI API key`. Chimes still play. No call is made to api.x.ai. With a key, voice works in either mode.

`ntfy_base_url` defaults to `https://ntfy.sh` and is the origin only, no path. `ntfy_token` is optional. The Authorization header is sent only when the token is non-empty, so a later self-hosted server can require one without a firmware change.

`webhook_header_name` and `webhook_header_value` are both configurable. The default matches the current routine panel: the header is `Authorization: Bearer <sender key>`. If the panel shows a different header, paste that name and value and do not change the firmware.

### Account mode and API credit

A Grok account and an X Premium plan do not include Grok API credit. Billing for Grok and for the Grok API is separate: API usage is billed in the Grok Console, and a Grok subscription is billed on grok.com or through the store you bought it from. See [Accounts](https://docs.grok.com/developers/faq/accounts). Account mode is the default so chat and tasks both go through the routine webhook, which uses the Grok Bot you already have, and the device does not spend API credit. Set `"mode": "api"` only when you want streamed chat billed as API usage.

Volume and the chime toggles are stored in `/cardputer-grok/prefs.json`, which the device writes. That file is not a copy of the secrets. Optional `volume`, `key_click`, `sent_chime`, `reply_chime`, and `speak_replies` in `config.json` are the defaults used until prefs exist.

Every URL must be `https://`. The TLS client uses the ESP-IDF 4.4.7 CA bundle (135 roots, packed into `src/pipeline/ca_bundle.cpp`). `setInsecure` is not called. Serial logs run through a redactor, and `CORE_DEBUG_LEVEL` is 1 so the Arduino HTTP stack does not print headers.

## Keys

| Key | Action |
| --- | --- |
| Type, Enter | Send the line (a task, or a Grok message) |
| Hold **opt** | Record, if `xai_api_key` is set. Otherwise one line: voice needs an xAI API key |
| Enter after speech | Send the transcript |
| Esc (Fn and the backtick key) | Drop a transcript, cancel a recording, stop speech |
| Backspace | Delete. Repeats if held |
| Fn+`;` / Fn+`.` | Volume up / down, saved on the card |
| Fn+`,` / Fn+`/` | Scroll back / toward the latest line |
| `/help` | The short list, on the device |

A line that starts with `/` is a command, not a task.

| Command | |
| --- | --- |
| `/bot` | Bot mode, the home screen |
| `/grok` | Grok chat |
| `/voice on` or `/voice off` | Speak replies. Off by default. `/voice` alone toggles |
| `/click` `/sent` `/reply` | Key click, sent chime, reply chime. `on` or `off`, or toggle |
| `/vol 7` `/vol up` `/vol down` | Volume 0–10 |
| `/clear` | Clear the transcript |
| `/status` | Heap, RSSI, battery, pending task |
| `/cancel` | Forget the oldest wait locally. It does not stop a run that already started |

## Grok Bot routine

The device only calls the documented webhook. It does not use any private client API.

1. In Grok Bot, add a webhook trigger to the routine and save it. The panel shows the URL (POST to), the sender key, and the full `Authorization: Bearer …` header. Copy those into `webhook_url`, and into `webhook_header_name` / `webhook_header_value`. See [Routine triggers](https://docs.grok.com/grok-bot/routine-triggers).
2. Use the same ntfy topic string in `ntfy_topic` and in the routine's curl. On ntfy.sh that topic is the only secret for the reply path. A self-hosted server can also use `NTFY_TOKEN`.
3. Point the routine at the body. `kind` is `task` for the home screen and `chat` for `/grok`. Chat may include `context`, the last few short turns.

```text
A webhook JSON body arrives with "id", "kind", "text", and "source".
"source" is "cardputer".
If kind is "task", do the task in "text".
If kind is "chat", answer "text". When "context" is present it is the
recent turns, each {"role","content"}. Use it as prior conversation.
Then POST the reply to https://ntfy.sh/<the same topic as the device>.
No Authorization header is required on ntfy.sh.
The body is plain text, not the ntfy JSON publish API, and it must be
exactly {"id":"<the same id>","text":"<short reply>"}.
Keep the reply under 300 characters, with no markdown.
If you move the topic to a server that requires a token, add
Authorization: Bearer and the NTFY_TOKEN secret.
```

The routine can publish with curl. `text/plain` matters: a JSON content type posted at the ntfy root is a different API. On ntfy.sh there is no token:

```bash
TOPIC=cg-$(openssl rand -hex 16)
curl -s \
  -H "Content-Type: text/plain" \
  --data '{"id":"ab12","text":"Next event is standup at 10:30."}' \
  "https://ntfy.sh/$TOPIC"
```

Put that same `cg-…` value in `ntfy_topic`. A self-hosted server adds the token header:

```bash
curl -s \
  -H "Authorization: Bearer $NTFY_TOKEN" \
  -H "Content-Type: text/plain" \
  --data '{"id":"ab12","text":"Next event is standup at 10:30."}' \
  "$NTFY_URL"
```

The device shows the first 319 characters. A longer reply still arrives and ends in `...`.

HTTP 200 from the webhook means the run was accepted. It does not mean the run finished. The Cardputer shows `queued ab12` and waits. The reply is done when ntfy delivers a body whose `id` matches. If the body is plain text, it is matched only when exactly one task is waiting. Anything else is shown and left unmatched, so two in-flight tasks cannot get crossed.

## ntfy

The default server is the free public tier at `https://ntfy.sh`, with no account and no token. Generate a long topic and use that exact string in `config.json` and in the routine's curl:

```bash
openssl rand -hex 16
```

Prefix it, for example `cg-` plus those 32 hex characters, so it does not collide with a short public name. Anyone who knows the topic can publish and subscribe. On ntfy.sh the topic is the password, and the public server can see message contents. Treat the topic like a secret. Do not put private text in a guessable name.

To move to a self-hosted server later, change `ntfy_base_url` to that origin and set `ntfy_token`. The device sends `Authorization: Bearer <token>` only when the token is non-empty. Leave the token empty on ntfy.sh.

The device polls `GET /<topic>/json?poll=1&since=<last id>` ([subscribe API](https://docs.ntfy.sh/subscribe/api/)). `poll=1` returns the cache and closes, which is a normal request. Polling runs only while something is waiting, every 15 seconds. On boot it reads `since=latest` once and ignores that message. If that first poll fails, the device keeps trying, and until one works it shows only replies whose `id` it has sent since boot.

[ntfy.sh limits](https://docs.ntfy.sh/publish/#limitations) allow an anonymous visitor a burst of 60 requests, then a refill of one request every 5 seconds. Fifteen seconds is one request per 15 seconds, a third of that sustained rate, and only while a task or chat is in flight. The daily message cap on ntfy.sh is 250 published messages, which is the routine's posts, not these polls. HTTP 429 doubles the wait, up to two minutes, then the gap returns to 15 seconds after a successful poll.

## xAI APIs

Checked against the public docs. Defaults are in `config.example.json` and can be changed there.

| Use | Call | Default |
| --- | --- | --- |
| Chat | `POST https://api.x.ai/v1/chat/completions` with `stream: true` | model `grok-4.7` |
| Speech to text | `wss://api.x.ai/v1/stt` binary PCM frames, then `{"type":"audio.done"}` | `grok-voice-transcribe-2.0`, 16 kHz, `interim_results=true` |
| Speech | `POST https://api.x.ai/v1/tts` | voice `eve`, `output_format.codec` `pcm`, 16 kHz |

Docs:

- [Streaming](https://docs.grok.com/developers/model-capabilities/text/streaming), including the chat-completions frame (`choices[0].delta.content`, then `data: [DONE]`). The Responses API is the newer stream. This firmware posts to chat completions, because that SSE shape is small enough to parse here. The parser also accepts a `response.output_text.delta` event.
- [Speech to text](https://docs.grok.com/developers/model-capabilities/audio/speech-to-text) and the [voice reference](https://docs.grok.com/developers/rest-api-reference/inference/voice).
- [Text to speech](https://docs.grok.com/developers/model-capabilities/audio/text-to-speech). PCM is documented as 16-bit little-endian. A RIFF header is skipped if one shows up anyway.
- [Voice overview](https://docs.x.ai/docs/guides/voice).

Streaming STT is used instead of uploading a whole clip. The microphone writes into a one-second ring (32 KB) while the socket connects, then 50 ms PCM frames go out as binary websocket messages. The server asked for realtime pacing. Audio captured before the socket is ready is sent as fast as the socket will take it, so that one-second ring does not have to hold the whole handshake. If it overflows, the status bar says `clip`.

TTS is PCM for the same reason. An MP3 decoder next to an open TLS session is the wrong trade on a chip with no PSRAM. The HTTP body is played as it arrives, in 512-sample blocks. `/voice` is off by default so a demo does not spend TTS quota until you ask. Compile it out with `CARDPUTER_GROK_ENABLE_TTS=0` if you need the flash or you see the low-heap warning.

Chat history keeps the last eight messages, each cut to 180 characters. Account mode attaches the last four of those as `context`. Api mode includes the stored history in the chat request, with `max_tokens` 100. In api mode, reasoning deltas are not printed; the status note says `think` until answer text arrives, and the system prompt asks for one or two short sentences.

## Memory

Host link size from `pio run -e cardputer-adv` on this tree (the GitHub Actions build of the current commit):

| | |
| --- | --- |
| Static RAM | 118180 / 327680 bytes (36.1%) |
| Flash | 1217845 / 3342336 bytes (36.4%) |

The 32 KB microphone ring and the 8 KB PCM queue are in that static RAM. The CA bundle is in flash. Wi-Fi and mbedTLS allocate after boot, so those numbers are not the free heap during a call.

The firmware prints `heap <tag> free=… min=…` on serial at boot, after Wi-Fi, and around each TLS job. `/status` shows the same free and minimum. A new TLS job is refused below 40 KB free (`kMinFreeHeapForTls`). That floor is a guard, not a measured watermark.

On 10 December 2026 this firmware was built, installed with M5Launcher, and run end to end on a Cardputer-ADV in account mode: a typed request to a Grok Bot routine webhook, and the reply back through ntfy. Free-heap and minimum-heap figures from that run were not recorded. They are still to be measured on device.

## Security

The microSD card holds the Wi-Fi password, the xAI API key, the routine sender key, and the ntfy token. Anyone holding the card can task the bot and spend API quota. If the card is lost, rotate the sender key in the routine panel, rotate the ntfy token, and rotate the API key.

Do not commit `config.json`. Do not photograph the serial log from a device that has been patched to print headers. This tree does not log those values, and it redacts them if a response body echoes one.

## Layout

```text
src/logic/        parsers and matchers, host-tested
src/pipeline/     TLS, webhook, ntfy, STT, TTS, CA bundle
src/cardputer/    display, keyboard, codec, SD
src/app.cpp       bot-mode state machine
config.example.json
test/test_logic/  pio test -e native
```

## License

MIT. Copyright (c) 2026 hypernova256.
