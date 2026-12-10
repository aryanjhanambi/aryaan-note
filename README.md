<h1 align="center">Aryaan Note</h1>

<p align="center"><strong>A keychain voice recorder that turns spoken ideas into Notion notes.</strong></p>

<p align="center">
  Supabase Hackathon · ESP32-S3 · Edge Functions · Storage · Postgres
</p>

<p align="center">
  <img src="sites/aryaan-note/dist/assets/aryaan-note-studio.webp" width="258" alt="Aryaan Note, a small white e-paper recorder displaying its Ready screen with Note and Sync options">
</p>

<p align="center">
  <a href="#demo">Demo</a> · <a href="#how-it-uses-supabase">How it uses Supabase</a> · <a href="#try-the-web-demo">Web preview</a> · <a href="#build-and-deploy">Build and deploy</a>
</p>

Ideas often arrive when you’re walking or in the middle of something. Unlocking your phone, finding the right app, and typing can break your train of thought. Aryaan Note fits on a keychain. Press a button, say the idea, and get back to what you were doing. Sync it later to get a short title, a readable note, and the original transcript in Notion.

## Demo

1. **Record offline.** On the e-paper menu, use **BOOT** to highlight **Note** and press **PWR** to start. Press **PWR** again to save, or let the 30-second recording limit stop it automatically. The WAV stays in the device’s LittleFS outbox through a restart.
2. **Sync over Wi-Fi.** Select **Sync**. The board uploads the recording to a Supabase Edge Function and shows a transcript preview when Supabase confirms the save. It keeps the recording on the device if the upload fails.
3. **Open the note.** Inspect the original audio in **Supabase Storage** and the transcript in the **Supabase Table Editor**. With Notion configured, open the inbox for the polished title and note with the original transcript underneath.

**Sample recording**

> “Before the demo, I should try syncing, like, one note on my phone hotspot. Just make sure it actually shows up.”

**Polished note example**

> **Test sync on a phone hotspot**
>
> Before the demo, sync a voice note over a phone hotspot and check that it arrives in the inbox.

## How it uses Supabase

Aryaan Note uses three core Supabase services in the recording path. Edge Functions receive and process audio, Storage keeps the original WAV, and the Postgres Database tracks the note from transcription to delivery.

```mermaid
flowchart LR
    D["ESP32-S3 · offline WAV outbox"]
    A["OpenAI API · transcription and cleanup"]
    N["Notion inbox · edited note and original transcript"]

    subgraph SB["Supabase"]
        E["Edge Function · voice-note"]
        S["Private Storage · voice-note-audio"]
        P["Postgres Database · voice_notes"]
        Q["Edge Runtime · background Notion delivery"]
        E --> S
        E --> P
        P --> Q
    end

    D -->|HTTPS WAV upload| E
    E -->|Saved response and preview| D
    E <-->|Audio and transcript| A
    Q <-->|Transcript and structured edit| A
    Q --> N
```

| Supabase component | What it does in this project |
| --- | --- |
| **Edge Functions** | The Deno function `voice-note` authenticates the device with a shared token and validates the note UUID and 16 kHz mono PCM WAV. It reuses a saved note when the UUID and audio SHA-256 match, then acknowledges the board with a preview and the note ID. [Ingest code](supabase/functions/voice-note/index.ts) |
| **Storage** | The private `voice-note-audio` bucket keeps the exact recording at `<note-id>/<sha256>.wav`. The migration restricts it to WAV files and caps each upload at 960,044 bytes. [Storage migration](supabase/migrations/20261209000100_voice_notes.sql) |
| **Postgres Database and Row Level Security** | `public.voice_notes` stores the audio path, hash, duration, original transcript, polished text, and Notion delivery state. RLS is enabled, and the migration revokes table access for the `anon` and `authenticated` roles. [Database migrations](supabase/migrations) |
| **Edge Function Secrets and background tasks** | The OpenAI API key and Notion token are configured in Supabase. When Notion is configured, `EdgeRuntime.waitUntil()` processes due notes in the background. Postgres leases coordinate concurrent workers, and the Notion **Note ID** lookup lets retries reuse a page that was already created. [Delivery code](supabase/functions/voice-note/notion.ts) |

The Edge Function calls the **OpenAI Audio Transcriptions API** for speech-to-text. Background delivery uses the **OpenAI Responses API** with a JSON schema for the title and body. Postgres preserves the original transcript even if cleanup fails. Failed Notion deliveries become eligible for retry on a later successful device sync. [AI cleanup code](supabase/functions/voice-note/polish.ts)

## Try the web demo

The static site has an interactive e-paper screen viewer, a sample sync sequence, and the tech stack diagram. Run it from the repo root and open [localhost:8000](http://localhost:8000).

```sh
python3 -m http.server 8000 --directory sites/aryaan-note/dist
```

## Hardware

<p align="center">
  <img src="sites/aryaan-note/dist/assets/aryaan-note-photo.jpg" width="295" alt="Original photo of the working Aryaan Note prototype in its white case">
  <br>
  <em>The physical prototype running the two-button menu.</em>
</p>

- **Board** · Waveshare ESP32-S3-ePaper-1.54 with onboard microphone and a 1.54-inch e-paper display.
- **Capture** · Up to 30 seconds per recording. Internal flash holds one unsynced note. The firmware streams to flash when PSRAM is unavailable.
- **Power** · E-paper needs no backlight. The firmware switches Wi-Fi on for sync and turns it off afterward.

## Build and deploy

### 1. Flash the device

Open [VoiceNotes.ino](firmware/VoiceNotes/VoiceNotes.ino) in Arduino IDE. Install **esp32 by Espressif Systems 3.3.7** and **GxEPD2 1.6.9** with its Adafruit GFX dependencies. Use a USB-C data cable, select **ESP32S3 Dev Module**, choose the board’s serial port, and enable **USB CDC On Boot**.

| Board | Flash | PSRAM | Partition scheme |
| --- | --- | --- | --- |
| V1 | 4 MB | QSPI PSRAM | No OTA (2MB APP/2MB SPIFFS) |
| V2 | 8 MB | OPI PSRAM | 8M with spiffs (3MB APP/1.5MB SPIFFS) |

Waveshare marks V2 on the board. Open Serial Monitor at **115200 baud** for the first recording check. The file system initializes on first boot. Keep **Erase All Flash Before Sketch Upload** disabled on later uploads to preserve the pending recording. If the serial port is missing, hold **BOOT** while reconnecting the board. [Waveshare setup guide](https://docs.waveshare.com/ESP32-S3-ePaper-1.54)

### 2. Connect Supabase

Copy [secrets.example.h](firmware/VoiceNotes/secrets.example.h) to `firmware/VoiceNotes/secrets.h`. Add your 2.4 GHz Wi-Fi credentials, Supabase project reference and publishable key, and a device token generated with `openssl rand -hex 32`. Put the same token and your OpenAI API key in a local `.env.voice-notes` file at the repo root.

```dotenv
VOICE_NOTE_TOKEN=<generated-device-token>
OPENAI_API_KEY=<openai-api-key>
```

From the repo root, run these commands with the Supabase CLI.

```sh
supabase login
supabase link --project-ref YOUR_PROJECT_REF
supabase db push --remote
supabase secrets set --env-file .env.voice-notes
supabase functions deploy voice-note --use-api
```

Upload the configured firmware with the same board settings. Record a note and select **Sync**. After **Synced** appears, open the `voice_notes` table and `voice-note-audio` bucket to verify the transcript and WAV. The ESP32 needs internet access to set its clock before the first HTTPS upload. Both local secrets files are Git-ignored.

### 3. Connect the Notion inbox

1. Create an **Aryaan Note Inbox** database in Notion. Keep **Name** as the title and add **Note ID** as a **Text** property. Copy its data source ID from **Manage data sources**. [Notion data source guide](https://developers.notion.com/guides/get-started/upgrade-guide-2025-09-03)
2. Create an internal Notion connection with **Read content** and **Insert content** capabilities. Grant it access to the inbox and copy its token. [Notion connection guide](https://developers.notion.com/guides/connections-and-tokens/internal-connections)
3. Set `NOTION_TOKEN` and `NOTION_DATA_SOURCE_ID` in the Supabase **Edge Function Secrets** settings and sync a new note. Check `notion_page_url` or `notion_error` in `voice_notes` for the delivery result. [Supabase Edge Function secrets](https://supabase.com/docs/guides/functions/secrets)

## Repository map

| Path | Contents |
| --- | --- |
| [`firmware/VoiceNotes`](firmware/VoiceNotes) | Arduino firmware, ES8311 microphone setup, LittleFS outbox, and e-paper UI |
| [`supabase/functions/voice-note`](supabase/functions/voice-note) | Upload validation, audio transcription, structured cleanup, and Notion delivery |
| [`supabase/migrations`](supabase/migrations) | Private WAV bucket, RLS-enabled notes table, and delivery index |
| [`sites/aryaan-note/dist`](sites/aryaan-note/dist) | Interactive web demo and original prototype assets |

Obsidian vault sync is planned. Notion is the working integration.

## Credits

Built for the Supabase Hackathon during [Launch Week 16](https://supabase.com/launch-week). Board pin assignments and audio settings follow the [Waveshare audio examples](https://github.com/waveshareteam/ESP32-S3-ePaper-1.54/tree/main/02_Example/Arduino/08_Audio_Test). The capture flow was inspired by [Paul Lagier’s Pala Note](https://www.youtube.com/watch?v=3t0k7E7WiOQ).
