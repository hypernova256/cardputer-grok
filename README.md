# cardputer-grok

A terminal, on an [M5Stack Cardputer-ADV](https://docs.m5stack.com/en/core/Cardputer-Adv), for firing tasks at a Grok Bot and, when you want it, chatting with Grok.

The home screen is bot mode. Type a line and press Enter, or hold **opt**, speak, release, then Enter. The device POSTs the task to a Grok Bot routine webhook. The routine does the work and publishes the reply to an ntfy topic. The Cardputer picks that up and can chime, and optionally speak it.

Grok chat is the other screen (`/grok`). It streams a short answer from xAI's public API.

This is an independent project. It uses xAI's public API and Grok Bot's documented routine webhooks. It is not affiliated with, endorsed by, or maintained by xAI.

## Screenshots

Shots from the device are not in the tree yet. Drop them on these paths when you have the board:

| | |
| --- | --- |
| Boot, bot home | `docs/screenshots/boot.png` |
| Task in flight | `docs/screenshots/pending.png` |
| Reply on screen | `docs/screenshots/reply.png` |
| Push-to-talk | `docs/screenshots/ptt.gif` |

## What it does

- Retro terminal on the 240×135 panel: monospace text, a prompt, a blinking cursor, scrollback, and a status bar (Wi-Fi, battery, mode, pending tasks, volume).
- **Bot mode** (default). One line, then Enter. That is the whole typed path.
- **Push-to-talk** for bot mode and Grok mode. Hold **opt**, speak, release. The transcript lands in the prompt. Enter sends it, Esc drops it. You can edit it first.
- **Grok mode** (`/grok`). Streamed chat against the public API, with a short rolling history.
- **Sound.** Key click, sent, and reply chimes, each toggleable. Volume from the keyboard, shown in the status bar, saved across reboots. The same playback path feeds the speaker and the 3.5 mm jack. Optional speech uses xAI text-to-speech and is off until `/voice on`.
- Config and secrets live on the microSD card. Nothing secret is in this repository, and the firmware does not print secrets on serial.

## Architecture

Two layers, on purpose.

`src/logic` and `src/pipeline` are the portable round trip: parse config, parse commands, parse SSE and ntfy, match a reply to a request id, open one TLS connection, POST the webhook, poll ntfy, stream speech-to-text, and pull PCM for speech. They do not include the display, the keyboard, or the codec.

`src/cardputer` is the ADV: the terminal, the TCA8418 keyboard, the ES8311 microphone and speaker. A later screenless "charm" (ESP32-S3, one push-to-talk button, a round display) would replace `src/cardputer` and keep calling `net_start`, `net_push_mic`, `net_submit_task`, and `net_take_pcm`.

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
  Card->>STT: PCM over wss://api.x.ai/v1/stt
  STT-->>Card: transcript
  You->>Card: Enter
  Card->>Hook: POST {"id","text","source":"cardputer"}
  Hook->>Bot: run starts (HTTP 200 means accepted, not finished)
  Bot->>Ntfy: POST {"id","text"}
  Card->>Ntfy: GET /topic/json?poll=1&since=...
  Ntfy-->>Card: reply, matched on id
  Card->>TTS: optional, POST /v1/tts as PCM
  TTS-->>Card: play on speaker or headphones
```

Grok mode is a separate call, not a bot run:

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

That 1.1.1 keyboard API reports Fn, Opt, Enter, and backspace (`del`). It does not report the arrow legends. The firmware reads those from the key coordinates, which match the caps: Fn+`` ` `` is Esc, Fn+`;` is volume up, Fn+`.` is volume down, Fn+`,` scrolls back, Fn+`/` scrolls forward.

### Speaker and headphone jack

Playback is one I2S stream into the ES8311. On the schematic, ES8311 `OUTP` (net `DAC_P`) feeds the NS4150B and the PJ-342 jack. `HP_DET` turns the amp off through a 2N7002 when a plug is inserted, which is the behavior M5Stack documents: headphones disable the speaker amp. The codec headphone driver stays enabled, so the same samples should be heard in the speaker or in the jack. This was checked against the schematic and the M5Unified register write. It has not been listened to on a board.

Chimes are short square waves. They do not use the network. Speech is optional and off by default.

## Build and flash

```bash
pio run -e cardputer-adv
pio test -e native
pio run -e cardputer-adv -t upload
pio device monitor
```

Download mode, from M5Stack: power switch **OFF**, hold **G0**, plug in USB-C, release G0 after the board powers. Then upload.

`pio test -e native` compiles the parsers on the host. It does not need the board. GitHub Actions runs that test and `pio run`.

Turn speech off at compile time with `-DCARDPUTER_GROK_ENABLE_TTS=0` in `platformio.ini` if a build or a heap trace says the PCM path is too tight. Chimes stay either way.

## Config

Copy `config.example.json` to the card as `/cardputer-grok/config.json`. FAT32. No real keys in git; `.gitignore` ignores `config.json` and `prefs.json`.

```json
{
  "wifi": [
    {"ssid": "home", "password": "PASTE_WIFI_PASSWORD"}
  ],
  "xai_api_key": "xai-PASTE",
  "model": "grok-4.7",
  "stt_language": "en",
  "tts_voice": "eve",
  "tts_language": "en",
  "webhook_url": "https://example.com/your-routine-webhook",
  "webhook_header_name": "Authorization",
  "webhook_header_value": "Bearer PASTE_THE_SENDER_KEY",
  "ntfy_base_url": "https://ntfy.example.com",
  "ntfy_topic": "cardputer",
  "ntfy_token": "tk_PASTE"
}
```

`ntfy_base_url` is the origin only (`https://host`), no path. The topic is a separate field. `webhook_header_name` and `webhook_header_value` are both configurable. The default matches the current routine panel: the header is `Authorization: Bearer <sender key>`. If the panel shows a different header, paste that name and value and do not change the firmware.

Volume and the chime toggles are stored in `/cardputer-grok/prefs.json`, which the device writes. That file is not a copy of the secrets. Optional `volume`, `key_click`, `sent_chime`, `reply_chime`, and `speak_replies` in `config.json` are the defaults used until prefs exist.

Every URL must be `https://`. The TLS client uses the ESP-IDF 4.4.7 CA bundle (135 roots, packed into `src/pipeline/ca_bundle.cpp`). `setInsecure` is not called. Serial logs run through a redactor, and `CORE_DEBUG_LEVEL` is 1 so the Arduino HTTP stack does not print headers.

## Keys

| Key | Action |
| --- | --- |
| Type, Enter | Send the line (a task, or a Grok message) |
| Hold **opt** | Record. Release to transcribe |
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
2. Store the ntfy token and the topic URL as bot secrets (`NTFY_TOKEN`, `NTFY_URL`). The routine can read secrets. The Cardputer cannot, and should not, see them.
3. Point the routine at the task, then at ntfy. A prompt that matches the body this firmware sends:

```text
A webhook JSON body arrives with "id", "text", and "source".
"source" is "cardputer". Do the task in "text".
Then POST the reply to the ntfy topic URL in the NTFY_URL secret.
Send header "Authorization: Bearer " plus the NTFY_TOKEN secret.
The body is plain text, not the ntfy JSON publish API, and it must be
exactly {"id":"<the same id>","text":"<short reply>"}.
Keep the reply under 300 characters, with no markdown.
```

The routine can publish with curl. `text/plain` matters: a JSON content type posted at the ntfy root is a different API.

```bash
curl -s \
  -H "Authorization: Bearer $NTFY_TOKEN" \
  -H "Content-Type: text/plain" \
  --data '{"id":"ab12","text":"Next event is standup at 10:30."}' \
  "$NTFY_URL"
```

`$NTFY_URL` is the topic URL, for example `https://ntfy.example.com/cardputer`.

HTTP 200 from the webhook means the run was accepted. It does not mean the run finished. The Cardputer shows `queued ab12` and waits. The reply is done when ntfy delivers a body whose `id` matches. If the body is plain text, it is matched only when exactly one task is waiting. Anything else is shown and left unmatched, so two in-flight tasks cannot get crossed.

## ntfy

Any ntfy server that speaks the [subscribe API](https://docs.ntfy.sh/subscribe/api/) works. This project assumes yours, behind a Cloudflare Tunnel, with an access token ([publish](https://docs.ntfy.sh/publish/) and token auth).

```bash
# on the server, or via the ntfy CLI / web UI
ntfy token add cardputer-device
```

Put the `tk_…` value in `ntfy_token`. The device sends `Authorization: Bearer <token>` and polls:

```text
GET /cardputer/json?poll=1&since=<last message id>
```

`poll=1` returns what is cached and closes. That is a normal request, which this chip handles more reliably than a connection that stays open for the JSON stream. Polling starts only while a task is pending, about every two seconds. On boot the device reads `since=latest` once and ignores that message, so old notes do not show up as replies.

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

Chat history keeps the last eight messages, each cut to 180 characters. `max_tokens` is 100. Reasoning deltas are not printed; the status note says `think` until answer text arrives. The system prompt asks for one or two short sentences.

## Memory

Link-time size from `pio run -e cardputer-adv` on this tree:

| | |
| --- | --- |
| Static RAM | 116284 / 327680 bytes (35.5%) |
| Flash | 1215761 / 3342336 bytes (36.4%) |

The 32 KB microphone ring and the 8 KB PCM queue are in that static RAM. The CA bundle is in flash. Wi-Fi and mbedTLS allocate after boot, so those numbers are not the free heap during a call.

The firmware prints `heap <tag> free=… min=…` on serial at boot, after Wi-Fi, and around each TLS job. `/status` shows the same free and minimum. A new TLS job is refused below 40 KB free. That floor is a guard, not a measurement from this hardware. Nothing here was run on a Cardputer, so there is no captured heap trace from a real handshake.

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

MIT. Copyright (c) 2026 Nova Driscoll.
