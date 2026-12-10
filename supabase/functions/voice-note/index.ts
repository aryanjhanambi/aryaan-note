import { deliverNotionInBackground, readNotionSettings } from "./notion.ts"

const MaxWavBytes = 44 + 30 * 16_000 * 2
const MinWavBytes = 44 + 4_800 * 2
const NoteId = /^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/

type Note = { audio_sha256: string; transcript: string }

function sameToken(expected: string, supplied: string): boolean {
  if (expected.length !== supplied.length) return false
  let difference = 0
  for (let i = 0; i < expected.length; i++) {
    difference |= expected.charCodeAt(i) ^ supplied.charCodeAt(i)
  }
  return difference === 0
}

async function readWav(request: Request) {
  if (!request.body) return new Uint8Array(0)
  const reader = request.body.getReader()
  const bytes = new Uint8Array(MaxWavBytes)
  let count = 0
  try {
    for (;;) {
      const { done, value } = await reader.read()
      if (done) return bytes.subarray(0, count)
      if (count + value.length > bytes.length) {
        await reader.cancel()
        return null
      }
      bytes.set(value, count)
      count += value.length
    }
  } finally {
    reader.releaseLock()
  }
}

function isPcmWav(bytes: Uint8Array): boolean {
  if (bytes.length < MinWavBytes || bytes.length % 2) return false
  const header = new DataView(bytes.buffer, bytes.byteOffset, 44)
  return header.getUint32(0) === 0x52494646 && // RIFF
    header.getUint32(4, true) === bytes.length - 8 &&
    header.getUint32(8) === 0x57415645 && // WAVE
    header.getUint32(12) === 0x666d7420 && // fmt
    header.getUint32(16, true) === 16 &&
    header.getUint16(20, true) === 1 && // PCM
    header.getUint16(22, true) === 1 && // Mono
    header.getUint32(24, true) === 16_000 &&
    header.getUint32(28, true) === 32_000 &&
    header.getUint16(32, true) === 2 &&
    header.getUint16(34, true) === 16 &&
    header.getUint32(36) === 0x64617461 && // data
    header.getUint32(40, true) === bytes.length - 44
}

async function sha256(bytes: BufferSource): Promise<string> {
  const digest = new Uint8Array(await crypto.subtle.digest("SHA-256", bytes))
  return Array.from(digest, (byte) => byte.toString(16).padStart(2, "0")).join("")
}

function savedNote(id: string, note: Note, digest: string): Response {
  if (note.audio_sha256 !== digest) return new Response("Note ID already used", { status: 409 })
  // The device's built-in font renders ASCII. Postgres holds the full transcript.
  const preview = note.transcript.normalize("NFKD").replace(/\p{Mark}/gu, "")
    .replace(/[^\x20-\x7e]+/g, " ").replace(/ +/g, " ").trim()
  return new Response(preview.length > 200 ? `${preview.slice(0, 197)}...` : preview, {
    headers: { "Content-Type": "text/plain; charset=utf-8", "Cache-Control": "no-store", "X-Note-Id": id },
  })
}

Deno.serve(async (request) => {
  if (request.method !== "POST") {
    return new Response("Use POST", { status: 405, headers: { Allow: "POST" } })
  }
  const expectedToken = Deno.env.get("VOICE_NOTE_TOKEN")
  const suppliedToken = request.headers.get("X-Voice-Note-Token") ?? ""
  if (!expectedToken || expectedToken.length < 32 || !sameToken(expectedToken, suppliedToken)) {
    return new Response("Unauthorized", { status: 401 })
  }

  const id = request.headers.get("X-Note-Id") ?? ""
  if (!NoteId.test(id)) return new Response("Invalid note ID", { status: 400 })
  if (request.headers.get("Content-Type")?.split(";")[0].trim().toLowerCase() !== "audio/wav") {
    return new Response("Expected audio/wav", { status: 415 })
  }

  const projectUrl = Deno.env.get("SUPABASE_URL")
  const serviceKey = Deno.env.get("SUPABASE_SERVICE_ROLE_KEY")
  const openaiKey = Deno.env.get("OPENAI_API_KEY")
  if (!projectUrl || !serviceKey || !openaiKey) {
    console.error("Voice note integration secrets are missing")
    return new Response("Server is missing configuration", { status: 500 })
  }

  try {
    const wav = await readWav(request)
    if (!wav) return new Response("Recording exceeds 30 seconds", { status: 413 })
    if (!isPcmWav(wav)) return new Response("Expected 16 kHz mono PCM WAV", { status: 400 })

    const digest = await sha256(wav)
    const audioPath = `${id}/${digest}.wav`
    const endpoint = `${projectUrl}/rest/v1/voice_notes`
    const select = "select=audio_sha256,transcript"
    const adminHeaders = { apikey: serviceKey, Authorization: `Bearer ${serviceKey}` }
    const notion = readNotionSettings()
    const acknowledge = (note: Note) => {
      const response = savedNote(id, note, digest)
      if (response.ok) deliverNotionInBackground(endpoint, adminHeaders, notion, openaiKey)
      return response
    }
    const lookup = async (): Promise<Note | undefined> => {
      const response = await fetch(`${endpoint}?id=eq.${id}&${select}`, { headers: adminHeaders })
      if (!response.ok) throw new Error(`Postgres lookup failed with ${response.status}`)
      const rows: Note[] = await response.json()
      return rows[0]
    }

    const existing = await lookup()
    if (existing) return acknowledge(existing)

    const audio = await fetch(`${projectUrl}/storage/v1/object/voice-note-audio/${audioPath}`, {
      method: "POST",
      headers: { ...adminHeaders, "Content-Type": "audio/wav", "x-upsert": "true" },
      body: wav,
    })
    if (!audio.ok) throw new Error(`Storage upload failed with ${audio.status}`)
    await audio.body?.cancel()

    const form = new FormData()
    form.set("file", new Blob([wav], { type: "audio/wav" }), "note.wav")
    form.set("model", Deno.env.get("OPENAI_TRANSCRIPTION_MODEL") || "gpt-transcribe")
    const transcription = await fetch("https://api.openai.com/v1/audio/transcriptions", {
      method: "POST",
      headers: { Authorization: `Bearer ${openaiKey}` },
      body: form,
      signal: AbortSignal.timeout(50_000),
    })
    if (!transcription.ok) throw new Error(`Transcription failed with ${transcription.status}`)
    const result = await transcription.json()
    if (typeof result.text !== "string") throw new Error("Transcription returned no text field")

    const insert = await fetch(`${endpoint}?on_conflict=id&${select}`, {
      method: "POST",
      headers: {
        ...adminHeaders,
        "Content-Type": "application/json",
        Prefer: "resolution=ignore-duplicates,return=representation",
      },
      body: JSON.stringify({
        id,
        audio_path: audioPath,
        audio_sha256: digest,
        duration_ms: Math.round((wav.length - 44) / 32),
        transcript: result.text.trim(),
        ...(notion ? { notion_next_attempt_at: new Date().toISOString() } : {}),
      }),
    })
    if (!insert.ok) throw new Error(`Postgres insert failed with ${insert.status}`)
    const rows: Note[] = await insert.json()
    const saved = rows[0] ?? await lookup()
    if (!saved) throw new Error("Saved note is missing")
    return acknowledge(saved)
  } catch (error) {
    console.error(error instanceof Error ? error.message : "Voice note sync failed")
    return new Response("Could not sync note. Retry from the device.", { status: 502 })
  }
})
