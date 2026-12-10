# Aryaan Note

A keychain-sized voice recorder that turns spoken ideas into transcripts and polished Notion notes. The repository includes the ESP32-S3 firmware, Supabase migrations and Edge Function, and the interactive project site.

## Preview the site

Run this from the repo root and open [http://localhost:8000](http://localhost:8000).

```sh
python3 -m http.server 8000 --directory sites/aryaan-note/dist
```

The Notion and Supabase previews show sample data.

## Use the recorder

The side button labeled **BOOT** in the Waveshare documentation moves between **Note** and **Sync**. Tap **PWR** on **Note** to start recording and tap **PWR** again to save. Select **Sync** to upload the saved note. The Edge Function stores the WAV in a private bucket, sends it to OpenAI for transcription, and saves the full text in `public.voice_notes`. The e-paper screen shows a short preview after sync.

Recording stops and saves automatically at **30 seconds** (about 960 KB). The board holds one unsynced recording, and a saved recording survives a restart. If sync fails, press **PWR** to return to the menu, then select **Sync** again. Once Supabase confirms the note, the board frees the slot for the next recording. The microSD slot can stay empty.

The sketch can record directly to internal flash if PSRAM is unavailable. The flash size and partition scheme still need to match the board revision.

## Flash the board

1. Open [VoiceNotes.ino](firmware/VoiceNotes/VoiceNotes.ino) in Arduino IDE. Install **esp32 by Espressif Systems 3.3.7** in Boards Manager and **GxEPD2 1.6.9** in Library Manager along with its Adafruit GFX dependencies.
2. Plug the board in with a USB-C data cable. Select **ESP32S3 Dev Module**, the board's USB serial port, and **USB CDC On Boot → Enabled**. Use the flash and PSRAM settings below. Waveshare marks V2 on the back or in the top-left of the PCB. [Waveshare board guide](https://docs.waveshare.com/ESP32-S3-ePaper-1.54)

   | Board | Flash Size | PSRAM | Partition Scheme |
   | --- | --- | --- | --- |
   | V1 | 4MB | QSPI PSRAM | No OTA (2MB APP/2MB SPIFFS) |
   | V2 | 8MB | OPI PSRAM | 8M with spiffs (3MB APP/1.5MB SPIFFS) |

3. Leave cloud settings blank for the first hardware check. Upload the sketch and open Serial Monitor at **115200 baud**. The file system initializes on first boot. Keep **Erase All Flash Before Sketch Upload** disabled on later uploads to preserve the pending note.
4. Wait for **Ready**, select **Note** with **PWR**, speak for a few seconds, then tap **PWR** again. Look for **1 note saved** and a captured sample count and peak in Serial Monitor. Restart and verify that **Sync** is highlighted. If the USB port is missing, hold BOOT while reconnecting the board to enter download mode. [Waveshare upload help](https://docs.waveshare.com/ESP32-S3-ePaper-1.54/FAQ)

## Connect Supabase

1. In your Supabase project, copy the project reference and publishable key. Generate a device token with `openssl rand -hex 32`. Put the token and your OpenAI API key in a local file named `.env.voice-notes` at the repo root.

   ```dotenv
   VOICE_NOTE_TOKEN=<generated-device-token>
   OPENAI_API_KEY=<openai-api-key>
   ```

2. With the Supabase CLI installed, run these commands from the repo root. Replace `YOUR_PROJECT_REF` with your project reference.

   ```sh
   supabase login
   supabase link --project-ref YOUR_PROJECT_REF
   supabase db push --remote
   supabase secrets set --env-file .env.voice-notes
   supabase functions deploy voice-note --use-api
   ```

3. Copy [secrets.example.h](firmware/VoiceNotes/secrets.example.h) to `firmware/VoiceNotes/secrets.h`. Enter the 2.4 GHz Wi-Fi SSID and password, project reference, publishable key, and the same `VOICE_NOTE_TOKEN`. The OpenAI API key stays in Supabase. Both local secrets files are gitignored.
4. Upload again using the same board settings. If the screen shows **1 note saved**, select **Sync** with **PWR**. Otherwise, choose **Note** to record, then select **Sync**. When the screen shows **Synced**, open `voice_notes` in Supabase Table Editor for the full transcript and `voice-note-audio` in Storage for the original WAV.

For an offline demo check, disable the Wi-Fi network, record a note, and select **Sync**. Wait for **Offline**, restore Wi-Fi, and select **Sync** again. If the upload fails, the USB serial log shows the HTTP status and the `voice-note` function logs show server-side errors. The ESP32 needs internet access to set its clock before the first HTTPS request.

## Send new notes to Notion

1. Create a Notion database named **Aryaan Note Inbox**. Keep the **Name** title property and add a **Note ID** property of type **Text**. In the database settings, open **Manage data sources** and copy the inbox's data source ID. [Notion data source guide](https://developers.notion.com/guides/get-started/upgrade-guide-2025-09-03)
2. Create an internal Notion connection in the same workspace, using **API token** authentication. Enable **Read content** and **Insert content**, then grant it access to the inbox under **Content access** and copy its token from **Configuration**. [Notion connection guide](https://developers.notion.com/guides/connections-and-tokens/internal-connections)
3. In Supabase **Edge Functions → Secrets**, set `NOTION_TOKEN` to the connection token and `NOTION_DATA_SOURCE_ID` to the copied ID. [Supabase Edge Function secrets](https://supabase.com/docs/guides/functions/secrets)
4. Run these commands in the linked repo to apply the migration and deploy the updated function.

   ```sh
   supabase db push --remote
   supabase functions deploy voice-note --use-api
   ```

Record a new note and choose **Sync**. Supabase saves the original transcript first, then uses the existing `OPENAI_API_KEY` to generate a polished title and note. The Notion page shows the polished note followed by **Original transcript**. In `voice_notes`, `polished_title` and `polished_note` hold the edits, and `notion_page_url` links to the result. If cleanup fails, `polish_error` records the reason and the original still goes to Notion. Check `notion_error` for delivery issues. Pending exports are retried on a later sync once their retry time has passed.

Board pin assignments and ES8311 settings follow the [Waveshare Audio Test examples](https://github.com/waveshareteam/ESP32-S3-ePaper-1.54/tree/main/02_Example/Arduino/08_Audio_Test). The capture flow was inspired by [Paul Lagier's Pala Note](https://www.youtube.com/watch?v=3t0k7E7WiOQ).
